// Quiddre Camera OS - 硬件 H.264 编码器（V4L2 M2M）
// 树莓派上是 bcm2835-codec（/dev/video11），NV12 进、Annex-B 出。
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "cam/camera_backend.h"
#include "core/config.h"

namespace qc {

class H264Encoder {
public:
    using Sink = std::function<void(const uint8_t*, size_t, bool keyframe, uint64_t ptsUs)>;

    ~H264Encoder();

    bool open(const Config& cfg, int width, int height, std::string& err);
    void close();
    bool ok() const { return fd_ >= 0; }

    void setSink(Sink s) { sink_ = std::move(s); }

    // 送一帧 NV12；返回 false 表示编码器已不可用，调用方应停止录像
    bool push(const FrameView& f, std::string& err);

    // 把编码器里滞留的帧取干净（停录像时调用）
    void flush();

private:
    struct Buf {
        void* ptr = nullptr;
        size_t len = 0;
        bool busy = false;
    };

    bool setupOutput(int width, int height, std::string& err);
    bool setupCapture(std::string& err);
    bool setControls();
    bool startStreaming(std::string& err);
    void drainCapture(bool reportIdle);
    void reclaimOutput();
    static bool hasKeyframe(const uint8_t* d, size_t n);

    int fd_ = -1;
    int w_ = 0;
    int h_ = 0;
    int fps_ = 30;
    int bitrate_ = 8000000;
    int gop_ = 30;
    size_t bypl_ = 0;
    size_t capSize_ = 0;
    std::vector<Buf> out_;
    std::vector<Buf> cap_;
    Sink sink_;
    uint64_t ptsUs_ = 0;
    uint64_t outPtsUs_ = 0;
};

}  // namespace qc
