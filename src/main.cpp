// Quiddre Camera OS - 入口
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <csignal>

#include "cam/camera_backend.h"
#include "core/config.h"
#include "net/http_server.h"
#include "net/wifi_ap.h"
#include "store/media_store.h"
#include "store/recorder.h"
#include "ui/input_touch.h"
#include "ui/ui.h"

using namespace qc;

namespace {

volatile sig_atomic_t g_stop = 0;
void onSignal(int) { g_stop = 1; }

// 存图队列：相机线程只做 memcpy，JPEG 编码交给独立线程，不拖预览
class SaveQueue {
public:
    using Sink = std::function<void(const FrameView&)>;

    ~SaveQueue() { stop(); }

    void start(Sink sink) {
        sink_ = std::move(sink);
        th_ = std::thread([this] { loop(); });
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(m_);
            run_ = false;
        }
        cv_.notify_all();
        if (th_.joinable()) th_.join();
    }

    void push(const FrameView& f) {
        if (!f.data) return;
        Job j;
        j.w = f.width;
        j.h = f.height;
        j.stride = f.stride;
        const size_t ySize = static_cast<size_t>(f.stride) * f.height;
        j.buf.resize(ySize + ySize / 2);
        std::memcpy(j.buf.data(), f.data, ySize);
        std::memcpy(j.buf.data() + ySize, f.data + ySize, ySize / 2);

        {
            std::lock_guard<std::mutex> lk(m_);
            if (jobs_.size() > 2) jobs_.pop_front();  // 连拍时丢老帧，不堆内存
            jobs_.push_back(std::move(j));
        }
        cv_.notify_one();
    }

private:
    struct Job {
        std::vector<uint8_t> buf;
        int w = 0, h = 0, stride = 0;
    };

    void loop() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [this] { return !run_ || !jobs_.empty(); });
                if (!run_ && jobs_.empty()) return;
                j = std::move(jobs_.front());
                jobs_.pop_front();
            }
            FrameView fv;
            fv.data = j.buf.data();
            fv.width = j.w;
            fv.height = j.h;
            fv.stride = j.stride;
            fv.fmt = PixFmt::NV12;
            if (sink_) sink_(fv);
        }
    }

    Sink sink_;
    std::deque<Job> jobs_;
    std::mutex m_;
    std::condition_variable cv_;
    std::thread th_;
    bool run_ = true;
};

}  // namespace

int main(int argc, char** argv) {
    std::string cfgPath = "/etc/qcamera/qcamera.conf";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--config") == 0 && i + 1 < argc) cfgPath = argv[++i];
        else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf("Quiddre Camera OS %s\n", "0.2.1");
            std::printf("用法: qcamera [--config 配置文件路径]\n");
            return 0;
        }
    }

    Config cfg = Config::load(cfgPath);
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    std::string err;
    MediaStore store;
    if (!store.init(cfg.media_root, err)) std::fprintf(stderr, "[qcamera] %s\n", err.c_str());

    Ui& ui = Ui::instance();
    if (!ui.init(cfg, &store, err)) {
        std::fprintf(stderr, "[qcamera] 界面初始化失败：%s\n", err.c_str());
        return 1;
    }

    // 触摸屏：挂不上不致命，按键和网页仍可操作
    if (!touch_attach(cfg.touch_dev)) {
        std::fprintf(stderr, "[qcamera] 未检测到触摸屏，改用按键/网页控制\n");
    }

    // 录像：界面按 R 或点“录像”，这里负责起停，编码与封装在 Recorder 内部线程
    Recorder rec;
    ui.setRecordToggle([&] {
        if (rec.active()) {
            rec.stop();
            ui.setRecording(false);
            const std::string e = rec.lastError();
            if (!e.empty()) {
                std::fprintf(stderr, "[qcamera] 录像失败：%s\n", e.c_str());
            } else {
                ui.notifySaved();
            }
            return;
        }
        if (!cfg.record_enable) {
            std::fprintf(stderr, "[qcamera] 配置里关了录像（record_enable = 0）\n");
            return;
        }
        std::string e;
        if (rec.start(cfg, cfg.video_w, cfg.video_h, e)) {
            ui.setRecording(true);
            ui.setRecordSeconds(0);
        } else {
            std::fprintf(stderr, "[qcamera] 开始录像失败：%s\n", e.c_str());
        }
    });

    SaveQueue saves;
    saves.start([&](const FrameView& f) {
        std::string e;
        const std::string p = store.save(f, ui.jpegQuality(), e);
        if (p.empty()) {
            std::fprintf(stderr, "[qcamera] 存图失败：%s\n", e.c_str());
        } else {
            ui.notifySaved();
        }
    });

    auto cam = CameraBackend::create(cfg.backend);
    bool camOk = false;
    if (cam) {
        if (!cam->open(cfg, err)) {
            std::fprintf(stderr, "[qcamera] 相机打开失败：%s\n", err.c_str());
        } else {
            cam->setPreviewCallback([&](const FrameView& f) { ui.onFrame(f); });
            cam->setStillCallback([&](const FrameView& f, uint64_t) { saves.push(f); });
            cam->setVideoCallback([&](const FrameView& f) {
                if (rec.active()) rec.push(f);  // 不录的时候直接丢，省一次拷贝
            });
            if (!cam->start(err)) {
                std::fprintf(stderr, "[qcamera] 相机启动失败：%s\n", err.c_str());
            } else {
                camOk = true;
                ui.attachCamera(cam.get());
            }
        }
    }

    HttpServer http;
    if (cfg.http_port > 0) {
        if (!http.start(cfg.http_port, &store, [&ui] { ui.postAction(Action::Shutter); }, err)) {
            std::fprintf(stderr, "[qcamera] 网页服务未启动：%s\n", err.c_str());
        }
    }
    if (cfg.wifi_ap && !wifi_ap_start(cfg)) std::fprintf(stderr, "[qcamera] 热点启动失败\n");

    while (!g_stop) {
        ui.setRecordSeconds(rec.seconds());
        ui.loopOnce();
        usleep(3000);
    }

    rec.stop();
    saves.stop();
    http.stop();
    if (camOk) cam->stop();
    return 0;
}
