// Quiddre Camera OS - 相机后端抽象层
// 上层只依赖这个接口，换硬件只换实现。
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "core/config.h"

namespace qc {

enum class PixFmt { NV12, YUV420 };

struct FrameView {
    const uint8_t* data = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;              // 亮度行跨度；NV12 色度行按同跨度处理
    PixFmt fmt = PixFmt::NV12;
    uint64_t seq = 0;
};

using PreviewFn = std::function<void(const FrameView&)>;
using StillFn = std::function<void(const FrameView&, uint64_t)>;
using VideoFn = std::function<void(const FrameView&)>;

class CameraBackend {
public:
    virtual ~CameraBackend() = default;

    virtual bool open(const Config& cfg, std::string& err) = 0;
    virtual bool start(std::string& err) = 0;
    virtual void stop() = 0;

    virtual void setPreviewCallback(PreviewFn fn) = 0;
    virtual void setStillCallback(StillFn fn) = 0;
    // 录像流回调（阶段二）。没有第三路流的后端不用实现
    virtual void setVideoCallback(VideoFn fn) { (void)fn; }

    // 请求一张全分辨率静帧，下一帧静帧流到达后回调
    virtual void requestStill() = 0;

    // 手动控制；-1 表示交回自动
    virtual void setIso(int iso) { (void)iso; }
    virtual void setAwb(int mode) { (void)mode; }
    virtual void setExposureComp(float ev) { (void)ev; }

    static std::unique_ptr<CameraBackend> create(const std::string& kind);
};

std::unique_ptr<CameraBackend> make_libcamera_backend();
std::unique_ptr<CameraBackend> make_v4l2_backend();

// 预览用：NV12 -> RGB565，最近邻 + 行内盒式取样
void nv12_to_rgb565(const FrameView& f, uint16_t* dst, int dw, int dh);

inline std::unique_ptr<CameraBackend> CameraBackend::create(const std::string& kind) {
    if (kind == "v4l2") return make_v4l2_backend();
    if (kind == "libcamera") return make_libcamera_backend();
    auto be = make_libcamera_backend();
    // auto：先用 libcamera 试，失败再由调用方降级到 v4l2
    return be;
}

}  // namespace qc
