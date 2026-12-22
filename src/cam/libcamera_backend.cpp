// Quiddre Camera OS - libcamera 后端（树莓派主线）
// 双流：Viewfinder 出预览，StillCapture 出全分辨率静帧。
#include "cam/camera_backend.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(QC_HAVE_LIBCAMERA)

#include <libcamera/camera.h>
#include <libcamera/camera_manager.h>
#include <libcamera/control_ids.h>
#include <libcamera/controls.h>
#include <libcamera/formats.h>
#include <libcamera/framebuffer_allocator.h>
#include <libcamera/request.h>
#include <libcamera/stream.h>

using namespace libcamera;

namespace qc {
namespace {

class LibcameraBackend : public CameraBackend {
public:
    ~LibcameraBackend() override { stop(); }

    bool open(const Config& cfg, std::string& err) override {
        cfg_ = cfg;
        cm_ = std::make_unique<CameraManager>();
        if (cm_->start()) {
            err = "libcamera: CameraManager 启动失败";
            return false;
        }
        auto cams = cm_->cameras();
        if (cams.empty()) {
            err = "libcamera: 没检测到相机";
            return false;
        }
        cam_ = cams.front();
        if (cam_->acquire()) {
            err = "libcamera: 相机被占用";
            return false;
        }

        // 阶段二：开了录像就加第三路 video 流，给硬件编码器喂 NV12。
        // 有些机型/分辨率组合不接受三路，那就退回两路，相机照用、录像不可用。
        bool hasVideo = cfg.record_enable;
        auto buildConfig = [&](bool withVideo) -> bool {
            std::vector<StreamRole> roles{StreamRole::Viewfinder, StreamRole::StillCapture};
            if (withVideo) roles.insert(roles.begin() + 1, StreamRole::VideoRecording);
            cfgv_ = cam_->generateConfiguration(roles);
            if (!cfgv_ || cfgv_->size() != roles.size()) return false;
            auto& v = cfgv_->at(0);
            auto& s = cfgv_->at(withVideo ? 2 : 1);
            v.pixelFormat = formats::NV12;
            v.size = Size(static_cast<unsigned>(cfg.preview_w), static_cast<unsigned>(cfg.preview_h));
            v.bufferCount = 3;
            s.pixelFormat = formats::NV12;
            s.size = Size(static_cast<unsigned>(cfg.still_w), static_cast<unsigned>(cfg.still_h));
            s.bufferCount = 2;
            if (withVideo) {
                auto& vv = cfgv_->at(1);
                vv.pixelFormat = formats::NV12;
                vv.size = Size(static_cast<unsigned>(cfg.video_w), static_cast<unsigned>(cfg.video_h));
                vv.bufferCount = 4;
            }
            return cfgv_->validate() != CameraConfiguration::Invalid;
        };

        if (!buildConfig(hasVideo)) {
            if (hasVideo) {
                std::fprintf(stderr, "[qcamera] 三路流不被接受，退回预览+静帧（录像不可用）\n");
                hasVideo = false;
                if (!buildConfig(false)) {
                    err = "libcamera: 该分辨率组合不被支持";
                    return false;
                }
            } else {
                err = "libcamera: 该分辨率组合不被支持";
                return false;
            }
        }
        if (cam_->configure(cfgv_.get())) {
            err = "libcamera: configure 失败";
            return false;
        }

        viewStream_ = cfgv_->at(0).stream();
        if (hasVideo) {
            videoStream_ = cfgv_->at(1).stream();
            stillStream_ = cfgv_->at(2).stream();
        } else {
            stillStream_ = cfgv_->at(1).stream();
        }
        streams_ = {viewStream_, stillStream_};
        if (videoStream_) streams_.push_back(videoStream_);

        alloc_ = std::make_unique<FrameBufferAllocator>(cam_);
        for (Stream* s : streams_) {
            if (alloc_->allocate(s) < 0) {
                err = "libcamera: 缓冲区分配失败";
                return false;
            }
        }

        cam_->requestCompleted.connect(this, &LibcameraBackend::onRequestCompleted);

        for (Stream* s : streams_) {
            for (auto& buf : alloc_->buffers(s)) {
                std::unique_ptr<Request> req = cam_->createRequest();
                if (!req) {
                    err = "libcamera: 创建请求失败";
                    return false;
                }
                if (req->addBuffer(s, buf.get())) {
                    err = "libcamera: 绑定缓冲失败";
                    return false;
                }
                requests_[s].push_back(std::move(req));
            }
        }
        return true;
    }

    bool start(std::string& err) override {
        if (!cam_) {
            err = "libcamera: 尚未 open";
            return false;
        }
        if (cam_->start()) {
            err = "libcamera: start 失败";
            return false;
        }
        running_.store(true);
        for (auto& kv : requests_) {
            for (auto& req : kv.second) {
                applyControls(req.get());
                cam_->queueRequest(req.get());
            }
        }
        loop_ = std::thread([this] { eventLoop(); });
        return true;
    }

    void stop() override {
        if (!cam_) return;
        running_.store(false);
        if (loop_.joinable()) loop_.join();
        if (cam_->isRunning()) cam_->stop();
        requests_.clear();
        alloc_.reset();
        cam_->release();
        cam_.reset();
        if (cm_) {
            cm_->stop();
            cm_.reset();
        }
        viewStream_ = nullptr;
        stillStream_ = nullptr;
        videoStream_ = nullptr;
        streams_.clear();
    }

    void setPreviewCallback(PreviewFn fn) override { previewFn_ = std::move(fn); }
    void setStillCallback(StillFn fn) override { stillFn_ = std::move(fn); }
    void setVideoCallback(VideoFn fn) override { videoFn_ = std::move(fn); }

    void requestStill() override { stillPending_.store(true); }

    void setIso(int iso) override { iso_.store(iso); }
    void setAwb(int mode) override { awb_.store(mode); }

private:
    void eventLoop() {
        while (running_.load()) {
            if (cm_ && cm_->eventDispatcher()) {
                cm_->eventDispatcher()->processEvents();
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
    }

    // 阶段一简化：ISO 大于 0 就关自动曝光，固定 1/30s 快门再叠增益。
    // 完整手动曝光留给阶段二（要做齿条式的曝光时间/增益联动）。
    void applyControls(Request* req) {
        ControlList& c = req->controls();
        const int iso = iso_.load();
        if (iso > 0) {
            c.set(controls::AeEnable, false);
            c.set(controls::ExposureTime, 33333);
            c.set(controls::AnalogueGain, iso / 100.0f);
        } else {
            c.set(controls::AeEnable, true);
        }
        const int awb = awb_.load();
        if (awb > 0) {
            c.set(controls::AwbEnable, false);
            static const int32_t modes[] = {
                static_cast<int32_t>(controls::AwbAuto),
                static_cast<int32_t>(controls::AwbDaylight),
                static_cast<int32_t>(controls::AwbCloudy),
                static_cast<int32_t>(controls::AwbTungsten),
                static_cast<int32_t>(controls::AwbFluorescent),
                static_cast<int32_t>(controls::AwbIndoor),
            };
            const int idx = (awb < 6) ? awb : 0;
            c.set(controls::AwbMode, modes[idx]);
        } else {
            c.set(controls::AwbEnable, true);
        }
    }

    void onRequestCompleted(Request* req) {
        if (req->status() == Request::RequestCancelled) return;

        for (auto& kv : req->buffers()) {
            Stream* s = kv.first;
            FrameBuffer* buf = kv.second;

            MappedFrameBuffer mapped(buf, MappedFrameBuffer::MapFlag::Read);
            if (!mapped.isValid()) continue;
            const auto& planes = mapped.planes();
            if (planes.empty()) continue;

            FrameView fv;
            fv.data = planes[0].data();
            fv.width = static_cast<int>(s->configuration().size.width);
            fv.height = static_cast<int>(s->configuration().size.height);
            fv.stride = buf->planes()[0].stride > 0 ? static_cast<int>(buf->planes()[0].stride) : fv.width;
            fv.fmt = PixFmt::NV12;
            fv.seq = ++seq_;

            if (s == viewStream_) {
                if (previewFn_) {
                    std::lock_guard<std::mutex> lk(frameMtx_);
                    previewFn_(fv);
                }
            } else if (s == stillStream_) {
                if (stillPending_.exchange(false) && stillFn_) {
                    std::lock_guard<std::mutex> lk(frameMtx_);
                    stillFn_(fv, fv.seq);
                }
            } else if (s == videoStream_) {
                if (videoFn_) {
                    std::lock_guard<std::mutex> lk(frameMtx_);
                    videoFn_(fv);
                }
            }
        }

        applyControls(req);
        cam_->queueRequest(req);  // 循环投递，保持流不断
    }

    Config cfg_;
    std::unique_ptr<CameraManager> cm_;
    std::shared_ptr<Camera> cam_;
    std::unique_ptr<CameraConfiguration> cfgv_;
    std::unique_ptr<FrameBufferAllocator> alloc_;
    std::map<Stream*, std::vector<std::unique_ptr<Request>>> requests_;
    std::vector<Stream*> streams_;
    Stream* viewStream_ = nullptr;
    Stream* stillStream_ = nullptr;
    Stream* videoStream_ = nullptr;

    PreviewFn previewFn_;
    StillFn stillFn_;
    VideoFn videoFn_;
    std::mutex frameMtx_;

    std::thread loop_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stillPending_{false};
    std::atomic<int> iso_{-1};
    std::atomic<int> awb_{-1};
    uint64_t seq_ = 0;
};

}  // namespace

std::unique_ptr<CameraBackend> make_libcamera_backend() {
    return std::make_unique<LibcameraBackend>();
}

}  // namespace qc

#else  // 没编进 libcamera

namespace qc {
namespace {
class NullBackend : public CameraBackend {
public:
    bool open(const Config&, std::string& err) override {
        err = "本次构建未启用 libcamera（Configure 时没找到，或加了 -DQC_NO_LIBCAMERA）";
        return false;
    }
    bool start(std::string&) override { return false; }
    void stop() override {}
    void setPreviewCallback(PreviewFn) override {}
    void setStillCallback(StillFn) override {}
    void requestStill() override {}
};
}  // namespace

std::unique_ptr<CameraBackend> make_libcamera_backend() {
    return std::make_unique<NullBackend>();
}
}  // namespace qc

#endif
