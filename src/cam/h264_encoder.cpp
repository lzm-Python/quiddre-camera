// Quiddre Camera OS - 硬件 H.264 编码器（V4L2 M2M，bcm2835-codec）
#include "cam/h264_encoder.h"

#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace qc {
namespace {

int xioctl(int fd, unsigned long req, void* arg) {
    int r = 0;
    do {
        r = ioctl(fd, req, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

}  // namespace

H264Encoder::~H264Encoder() { close(); }

bool H264Encoder::open(const Config& cfg, int width, int height, std::string& err) {
    close();
    w_ = width;
    h_ = height;
    fps_ = cfg.video_fps > 0 ? cfg.video_fps : 30;
    bitrate_ = cfg.video_bitrate > 0 ? cfg.video_bitrate : 8000000;
    gop_ = cfg.video_gop > 0 ? cfg.video_gop : fps_;

    fd_ = ::open(cfg.encoder_dev.c_str(), O_RDWR | O_NONBLOCK);
    if (fd_ < 0) {
        err = "打不开编码器 " + cfg.encoder_dev + "：" + std::strerror(errno);
        return false;
    }

    v4l2_capability cap{};
    if (xioctl(fd_, VIDIOC_QUERYCAP, &cap) < 0) {
        err = "VIDIOC_QUERYCAP 失败";
        close();
        return false;
    }
    const uint32_t caps =
        (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_M2M_MPLANE) && !(caps & V4L2_CAP_VIDEO_M2M)) {
        err = "该节点不是 V4L2 M2M 编码器";
        close();
        return false;
    }

    if (!setupOutput(width, height, err) || !setupCapture(err)) {
        close();
        return false;
    }
    setControls();  // 控制项设不上不算致命，驱动会用默认值

    if (!startStreaming(err)) {
        close();
        return false;
    }
    return true;
}

bool H264Encoder::setupOutput(int width, int height, std::string& err) {
    v4l2_format f{};
    f.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    f.fmt.pix_mp.width = static_cast<uint32_t>(width);
    f.fmt.pix_mp.height = static_cast<uint32_t>(height);
    f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
    f.fmt.pix_mp.field = V4L2_FIELD_NONE;
    f.fmt.pix_mp.num_planes = 1;
    f.fmt.pix_mp.plane_fmt[0].bytesperline = static_cast<uint32_t>(width);
    f.fmt.pix_mp.plane_fmt[0].sizeimage = static_cast<uint32_t>(width * height * 3 / 2);
    if (xioctl(fd_, VIDIOC_S_FMT, &f) < 0) {
        err = "编码器不接受 NV12 输入尺寸";
        return false;
    }
    if (f.fmt.pix_mp.num_planes != 1) {
        err = "该编码器要求多平面输入，本版本只支持单平面 NV12";
        return false;
    }
    bypl_ = f.fmt.pix_mp.plane_fmt[0].bytesperline;
    if (bypl_ < static_cast<size_t>(width)) bypl_ = static_cast<size_t>(width);

    v4l2_requestbuffers rb{};
    rb.count = 4;
    rb.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    rb.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd_, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 2) {
        err = "编码器输入缓冲申请失败";
        return false;
    }
    out_.resize(rb.count);
    for (uint32_t i = 0; i < rb.count; ++i) {
        v4l2_buffer b{};
        v4l2_plane pl[1]{};
        b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(fd_, VIDIOC_QUERYBUF, &b) < 0) {
            err = "编码器输入缓冲查询失败";
            return false;
        }
        out_[i].len = pl[0].length;
        out_[i].ptr = mmap(nullptr, pl[0].length, PROT_READ | PROT_WRITE, MAP_SHARED, fd_,
                           static_cast<off_t>(pl[0].m.mem_offset));
        if (out_[i].ptr == MAP_FAILED) {
            out_[i].ptr = nullptr;
            err = "编码器输入缓冲映射失败";
            return false;
        }
    }
    return true;
}

bool H264Encoder::setupCapture(std::string& err) {
    v4l2_format f{};
    f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    f.fmt.pix_mp.width = static_cast<uint32_t>(w_);
    f.fmt.pix_mp.height = static_cast<uint32_t>(h_);
    f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_H264;
    f.fmt.pix_mp.field = V4L2_FIELD_NONE;
    f.fmt.pix_mp.num_planes = 1;
    f.fmt.pix_mp.plane_fmt[0].sizeimage = static_cast<uint32_t>(bitrate_ / 4);
    if (xioctl(fd_, VIDIOC_S_FMT, &f) < 0) {
        err = "编码器不接受 H.264 输出";
        return false;
    }
    capSize_ = f.fmt.pix_mp.plane_fmt[0].sizeimage;

    v4l2_requestbuffers rb{};
    rb.count = 6;
    rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    rb.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd_, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 2) {
        err = "编码器输出缓冲申请失败";
        return false;
    }
    cap_.resize(rb.count);
    for (uint32_t i = 0; i < rb.count; ++i) {
        v4l2_buffer b{};
        v4l2_plane pl[1]{};
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(fd_, VIDIOC_QUERYBUF, &b) < 0) {
            err = "编码器输出缓冲查询失败";
            return false;
        }
        cap_[i].len = pl[0].length;
        cap_[i].ptr = mmap(nullptr, pl[0].length, PROT_READ | PROT_WRITE, MAP_SHARED, fd_,
                           static_cast<off_t>(pl[0].m.mem_offset));
        if (cap_[i].ptr == MAP_FAILED) {
            cap_[i].ptr = nullptr;
            err = "编码器输出缓冲映射失败";
            return false;
        }
    }
    return true;
}

bool H264Encoder::setControls() {
    auto set = [this](uint32_t id, int32_t v) {
        v4l2_control c{};
        c.id = id;
        c.value = v;
        xioctl(fd_, VIDIOC_S_CTRL, &c);
    };
    set(V4L2_CID_MPEG_VIDEO_BITRATE, bitrate_);
    set(V4L2_CID_MPEG_VIDEO_H264_I_PERIOD, gop_);
    set(V4L2_CID_MPEG_VIDEO_GOP_SIZE, gop_);
    set(V4L2_CID_MPEG_VIDEO_REPEAT_SEQ_HEADER, 1);
    set(V4L2_CID_MPEG_VIDEO_H264_PROFILE, V4L2_MPEG_VIDEO_H264_PROFILE_HIGH);
    set(V4L2_CID_MPEG_VIDEO_H264_LEVEL, V4L2_MPEG_VIDEO_H264_LEVEL_4_1);
    const int32_t fps = fps_ > 0 ? fps_ : 30;
    v4l2_streamparm sp{};
    sp.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    sp.parm.output.timeperframe.numerator = 1;
    sp.parm.output.timeperframe.denominator = static_cast<uint32_t>(fps);
    xioctl(fd_, VIDIOC_S_PARM, &sp);
    return true;
}

bool H264Encoder::startStreaming(std::string& err) {
    // 输出缓冲先入队，保证开流后编码器有地方落码流
    for (size_t i = 0; i < cap_.size(); ++i) {
        v4l2_buffer b{};
        v4l2_plane pl[1]{};
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = static_cast<uint32_t>(i);
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(fd_, VIDIOC_QBUF, &b) < 0) {
            err = "编码器输出缓冲入队失败";
            return false;
        }
    }

    v4l2_buf_type ct = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    if (xioctl(fd_, VIDIOC_STREAMON, &ct) < 0) {
        err = "编码器开流失败（CAPTURE）";
        return false;
    }
    v4l2_buf_type ot = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    if (xioctl(fd_, VIDIOC_STREAMON, &ot) < 0) {
        err = "编码器开流失败（OUTPUT）";
        return false;
    }
    return true;
}

void H264Encoder::reclaimOutput() {
    for (;;) {
        v4l2_buffer b{};
        v4l2_plane pl[1]{};
        b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(fd_, VIDIOC_DQBUF, &b) < 0) return;
        if (b.index < out_.size()) out_[b.index].busy = false;
    }
}

void H264Encoder::drainCapture(bool) {
    for (;;) {
        v4l2_buffer b{};
        v4l2_plane pl[1]{};
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(fd_, VIDIOC_DQBUF, &b) < 0) return;

        const uint32_t used = pl[0].bytesused;
        const uint8_t* data = static_cast<const uint8_t*>(cap_[b.index].ptr);
        if (sink_ && used > 0 && data) {
            sink_(data, used, hasKeyframe(data, used), outPtsUs_);
        }
        outPtsUs_ += static_cast<uint64_t>(1000000 / (fps_ > 0 ? fps_ : 30));
        cap_[b.index].busy = false;

        v4l2_buffer q{};
        v4l2_plane qp[1]{};
        q.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        q.memory = V4L2_MEMORY_MMAP;
        q.index = b.index;
        q.m.planes = qp;
        q.length = 1;
        if (xioctl(fd_, VIDIOC_QBUF, &q) < 0) return;
    }
}

bool H264Encoder::push(const FrameView& f, std::string& err) {
    if (fd_ < 0) {
        err = "编码器未打开";
        return false;
    }
    if (!f.data) {
        err = "空帧";
        return false;
    }
    if (f.width != w_ || f.height != h_) {
        err = "送进编码器的帧尺寸与打开时不一致";
        return false;
    }

    reclaimOutput();
    int idx = -1;
    for (int t = 0; t < 40 && idx < 0; ++t) {
        for (size_t i = 0; i < out_.size(); ++i) {
            if (!out_[i].busy) {
                idx = static_cast<int>(i);
                break;
            }
        }
        if (idx >= 0) break;
        drainCapture(false);
        usleep(2000);
        reclaimOutput();
    }
    if (idx < 0) {
        err = "编码器输入缓冲全被占用";
        return false;
    }

    uint8_t* dst = static_cast<uint8_t*>(out_[idx].ptr);
    const uint8_t* src = f.data;
    const size_t sstride = f.stride > 0 ? static_cast<size_t>(f.stride) : static_cast<size_t>(w_);
    for (int y = 0; y < h_; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * bypl_, src + static_cast<size_t>(y) * sstride,
                    static_cast<size_t>(w_));
    }
    const uint8_t* suv = src + sstride * static_cast<size_t>(h_);
    uint8_t* duv = dst + bypl_ * static_cast<size_t>(h_);
    for (int y = 0; y < h_ / 2; ++y) {
        std::memcpy(duv + static_cast<size_t>(y) * bypl_, suv + static_cast<size_t>(y) * sstride,
                    static_cast<size_t>(w_));
    }

    v4l2_buffer b{};
    v4l2_plane pl[1]{};
    b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    b.memory = V4L2_MEMORY_MMAP;
    b.index = static_cast<uint32_t>(idx);
    b.m.planes = pl;
    b.length = 1;
    pl[0].bytesused = static_cast<uint32_t>(bypl_ * static_cast<size_t>(h_) +
                                            bypl_ * static_cast<size_t>(h_ / 2));
    out_[idx].busy = true;
    if (xioctl(fd_, VIDIOC_QBUF, &b) < 0) {
        out_[idx].busy = false;
        err = std::string("编码器投帧失败：") + std::strerror(errno);
        return false;
    }
    ptsUs_ += static_cast<uint64_t>(1000000 / (fps_ > 0 ? fps_ : 30));
    drainCapture(false);
    return true;
}

void H264Encoder::flush() {
    if (fd_ < 0) return;
    for (int i = 0; i < 20; ++i) {
        pollfd p{};
        p.fd = fd_;
        p.events = POLLIN;
        const int r = poll(&p, 1, 50);
        if (r > 0 && (p.revents & POLLIN)) {
            drainCapture(false);
        } else {
            break;
        }
    }
    drainCapture(false);
}

void H264Encoder::close() {
    if (fd_ < 0) {
        out_.clear();
        cap_.clear();
        return;
    }
    v4l2_buf_type ct = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    xioctl(fd_, VIDIOC_STREAMOFF, &ct);
    v4l2_buf_type ot = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    xioctl(fd_, VIDIOC_STREAMOFF, &ot);

    for (auto& b : out_) {
        if (b.ptr) munmap(b.ptr, b.len);
    }
    for (auto& b : cap_) {
        if (b.ptr) munmap(b.ptr, b.len);
    }
    out_.clear();
    cap_.clear();

    v4l2_requestbuffers rb{};
    rb.count = 0;
    rb.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    rb.memory = V4L2_MEMORY_MMAP;
    xioctl(fd_, VIDIOC_REQBUFS, &rb);
    rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    xioctl(fd_, VIDIOC_REQBUFS, &rb);

    ::close(fd_);
    fd_ = -1;
    sink_ = nullptr;
    ptsUs_ = 0;
    outPtsUs_ = 0;
}

bool H264Encoder::hasKeyframe(const uint8_t* d, size_t n) {
    if (!d || n < 5) return false;
    for (size_t i = 0; i + 3 < n; ++i) {
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) {
            const int type = d[i + 3] & 0x1F;
            if (type == 5) return true;  // IDR
        }
    }
    return false;
}

}  // namespace qc
