// Quiddre Camera OS - libcamera 后端（树莓派主线）
//
// 事件模型（这一点踩过一次坑，记在这里）：
//   libcamera 在 CameraManager::start() 里自建内部执行线程，事件处理与
//   应用主线程解耦。应用侧不需要、也没法手动 processEvents ——
//   CameraManager 的公开 API 里没有 eventDispatcher()。
//   所以本后端不开任何"帮忙泵事件"的线程：Request 完成回调直接由
//   libcamera 内部线程调用，回调里不再切线程。
//
// 流：Viewfinder 出预览，StillCapture 出全分辨率静帧，可选的
// VideoRecording 出录像用 NV12（喂给 V4L2 硬件编码器）。
#include "cam/camera_backend.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#if defined(QC_HAVE_LIBCAMERA)

#include <sys/mman.h>

#include <libcamera/camera.h>
#include <libcamera/camera_manager.h>
#include <libcamera/control_ids.h>
#include <libcamera/controls.h>
#include <libcamera/formats.h>
#include <libcamera/framebuffer_allocator.h>
#include <libcamera/request.h>
#include <libcamera/stream.h>

namespace qc {
namespace {

namespace lc = libcamera;

class LibcameraBackend : public CameraBackend {
public:
    ~LibcameraBackend() override { stop(); }

    bool open(const Config& cfg, std::string& err) override {
        stop();
        cfg_ = cfg;

        cm_ = std::make_unique<lc::CameraManager>();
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
        bool hasVideo = cfg_.record_enable;
        auto buildConfiguration = [&](bool withVideo) -> bool {
            std::vector<lc::StreamRole> roles{lc::StreamRole::Viewfinder,
                                              lc::StreamRole::StillCapture};
            if (withVideo) roles.insert(roles.begin() + 1, lc::StreamRole::VideoRecording);
            cfgv_ = cam_->generateConfiguration(roles);
            if (!cfgv_ || cfgv_->size() != roles.size()) return false;
            auto& v = cfgv_->at(0);
            auto& s = cfgv_->at(withVideo ? 2 : 1);
            v.pixelFormat = lc::formats::NV12;
            v.size = lc::Size(static_cast<unsigned>(cfg_.preview_w),
                              static_cast<unsigned>(cfg_.preview_h));
            v.bufferCount = 3;
            s.pixelFormat = lc::formats::NV12;
            s.size = lc::Size(static_cast<unsigned>(cfg_.still_w),
                              static_cast<unsigned>(cfg_.still_h));
            s.bufferCount = 2;
            if (withVideo) {
                auto& vv = cfgv_->at(1);
                vv.pixelFormat = lc::formats::NV12;
                vv.size = lc::Size(static_cast<unsigned>(cfg_.video_w),
                                   static_cast<unsigned>(cfg_.video_h));
                vv.bufferCount = 4;
            }
            return cfgv_->validate() != lc::CameraConfiguration::Invalid;
        };

        if (!buildConfiguration(hasVideo)) {
            if (hasVideo) {
                std::fprintf(stderr, "[qcamera] 三路流不被接受，退回预览+静帧（录像不可用）\n");
                hasVideo = false;
                if (!buildConfiguration(false)) {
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
        streams_.clear();
        streams_.push_back(viewStream_);
        if (videoStream_) streams_.push_back(videoStream_);
        streams_.push_back(stillStream_);

        alloc_ = std::make_unique<lc::FrameBufferAllocator>(cam_);
        for (lc::Stream* s : streams_) {
            if (alloc_->allocate(s) < 0) {
                err = "libcamera: 缓冲区分配失败";
                stop();
                return false;
            }
        }

        // 缓冲自己 mmap 一次、长期复用。不用 libcamera 的 MappedFrameBuffer：
        // 它只存在于 internal 头（<libcamera/internal/mapped_framebuffer.h>），
        // 属于私有 API，跨版本不稳，还得额外引 private.h。
        for (lc::Stream* s : streams_) {
            for (auto& b : alloc_->buffers(s)) {
                const auto& planes = b->planes();
                if (planes.empty() || planes[0].fd.get() < 0) {
                    err = "libcamera: 缓冲区没有可映射的 fd";
                    stop();
                    return false;
                }
                const size_t len =
                    static_cast<size_t>(planes[0].offset) + planes[0].length;
                void* base = mmap(nullptr, len, PROT_READ, MAP_SHARED,
                                  planes[0].fd.get(), 0);
                if (base == MAP_FAILED) {
                    err = "libcamera: mmap 失败";
                    stop();
                    return false;
                }
                BufMap bm;
                bm.base = base;
                bm.len = len;
                bm.addr = static_cast<uint8_t*>(base) + planes[0].offset;
                maps_[b.get()] = bm;
            }
        }

        cam_->requestCompleted.connect(this, &LibcameraBackend::onRequestCompleted);

        for (lc::Stream* s : streams_) {
            for (auto& buf : alloc_->buffers(s)) {
                std::unique_ptr<lc::Request> req = cam_->createRequest();
                if (!req) {
                    err = "libcamera: 创建请求失败";
                    stop();
                    return false;
                }
                if (req->addBuffer(s, buf.get())) {
                    err = "libcamera: 绑定缓冲失败";
                    stop();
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
        return true;
    }

    void stop() override {
        if (!cam_) {
            cm_.reset();
            return;
        }
        // 先停流：Camera::stop() 返回后不会再有完成回调进来，
        // 这时清缓冲/请求才安全（公开 API 里没有 isRunning() 可判，直接停）。
        running_.store(false);
        cam_->stop();
        requests_.clear();   // 请求持有缓冲引用，必须先放
        for (auto& kv : maps_) {
            if (kv.second.base) munmap(kv.second.base, kv.second.len);
        }
        maps_.clear();
        if (alloc_) {
            for (lc::Stream* s : streams_) alloc_->free(s);
            alloc_.reset();
        }
        cam_->release();
        cam_.reset();
        if (cm_) {
            cm_->stop();
            cm_.reset();
        }
        cfgv_.reset();
        viewStream_ = stillStream_ = videoStream_ = nullptr;
        streams_.clear();
    }

    void setPreviewCallback(PreviewFn fn) override { previewFn_ = std::move(fn); }
    void setStillCallback(StillFn fn) override { stillFn_ = std::move(fn); }
    void setVideoCallback(VideoFn fn) override { videoFn_ = std::move(fn); }

    void requestStill() override { stillPending_.store(true); }

    void setIso(int iso) override { iso_.store(iso); }
    void setAwb(int mode) override { awb_.store(mode); }

private:
    struct BufMap {
        void* base = nullptr;
        void* addr = nullptr;
        size_t len = 0;
    };

    // 阶段一简化：ISO 大于 0 就关自动曝光，固定 1/30s 快门再叠增益。
    // 完整的手动曝光留给后续做齿条式的曝光时间/增益联动。
    void applyControls(lc::Request* req) {
        lc::ControlList& c = req->controls();
        const int iso = iso_.load();
        if (iso > 0) {
            c.set(lc::controls::AeEnable, false);
            c.set(lc::controls::ExposureTime, 33333);
            c.set(lc::controls::AnalogueGain, iso / 100.0f);
        } else {
            c.set(lc::controls::AeEnable, true);
        }
        const int awb = awb_.load();
        if (awb > 0) {
            c.set(lc::controls::AwbEnable, false);
            static const int32_t modes[] = {
                static_cast<int32_t>(lc::controls::AwbAuto),
                static_cast<int32_t>(lc::controls::AwbDaylight),
                static_cast<int32_t>(lc::controls::AwbCloudy),
                static_cast<int32_t>(lc::controls::AwbTungsten),
                static_cast<int32_t>(lc::controls::AwbFluorescent),
                static_cast<int32_t>(lc::controls::AwbIndoor),
            };
            const int idx = (awb < 6) ? awb : 0;
            c.set(lc::controls::AwbMode, modes[idx]);
        } else {
            c.set(lc::controls::AwbEnable, true);
        }
    }

    // 由 libcamera 内部线程调用
    void onRequestCompleted(lc::Request* req) {
        if (req->status() == lc::Request::RequestCancelled) return;
        if (!running_.load()) return;

        for (const auto& kv : req->buffers()) {
            const lc::Stream* s = kv.first;   // buffers() 的 key 是 const Stream*
            lc::FrameBuffer* buf = kv.second;

            auto it = maps_.find(buf);
            if (it == maps_.end() || !it->second.addr) continue;

            const lc::StreamConfiguration& sc = s->configuration();
            FrameView fv;
            fv.data = static_cast<const uint8_t*>(it->second.addr);
            fv.width = static_cast<int>(sc.size.width);
            fv.height = static_cast<int>(sc.size.height);
            // stride 在流配置里，不在 FrameBuffer::Plane（Plane 只有 fd/offset/length）
            fv.stride = sc.stride > 0 ? static_cast<int>(sc.stride) : fv.width;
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

        if (!running_.load()) return;
        applyControls(req);
        cam_->queueRequest(req);  // 循环投递，保持流不断
    }

    Config cfg_;
    std::unique_ptr<lc::CameraManager> cm_;
    std::shared_ptr<lc::Camera> cam_;
    std::unique_ptr<lc::CameraConfiguration> cfgv_;
    std::unique_ptr<lc::FrameBufferAllocator> alloc_;
    std::map<lc::Stream*, std::vector<std::unique_ptr<lc::Request>>> requests_;
    std::vector<lc::Stream*> streams_;
    lc::Stream* viewStream_ = nullptr;
    lc::Stream* stillStream_ = nullptr;
    lc::Stream* videoStream_ = nullptr;
    std::map<lc::FrameBuffer*, BufMap> maps_;

    PreviewFn previewFn_;
    StillFn stillFn_;
    VideoFn videoFn_;
    std::mutex frameMtx_;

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
