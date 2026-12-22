// Quiddre Camera OS - V4L2 后端（阶段二：全志 V851s / 瑞芯微 RV1126）
// 现在只落骨架，等板子到手接厂商 ISP 再填。
#include "cam/camera_backend.h"

#include <string>

namespace qc {
namespace {

class V4l2Backend : public CameraBackend {
public:
    bool open(const Config& cfg, std::string& err) override {
        cfg_ = cfg;
        // 阶段二实现清单：
        //  1. open(cfg.v4l2_dev)，VIDIOC_QUERYCAP 确认 V4L2_CAP_VIDEO_CAPTURE_MPLANE
        //  2. VIDIOC_S_FMT 申请 NV12 + 双平面（Y / UV 各自有 stride，注意和 libcamera 不同）
        //  3. VIDIOC_REQBUFS(4, MMAP) + mmap + VIDIOC_QBUF
        //  4. VIDIOC_STREAMON，独立线程 poll + VIDIOC_DQBUF 出帧
        //  5. 静帧：另开一个 video 节点走高分辨率，或者切 S_FMT 前后各起一次流
        //  6. 曝光/白平衡：厂商 ISP 走私有 ioctl 或 /proc 节点，具体看 SDK 手册
        err = "V4L2 后端尚未实现（阶段二接板子时补），当前请用 libcamera";
        return false;
    }
    bool start(std::string& err) override {
        err = "V4L2 后端尚未实现";
        return false;
    }
    void stop() override {}
    void setPreviewCallback(PreviewFn) override {}
    void setStillCallback(StillFn) override {}
    void requestStill() override {}

private:
    Config cfg_;
};

}  // namespace

std::unique_ptr<CameraBackend> make_v4l2_backend() { return std::make_unique<V4l2Backend>(); }

}  // namespace qc
