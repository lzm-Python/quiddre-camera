#include "ui/fbdev.h"

#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstring>

namespace qc {

bool Display::open(const std::string& dev, std::string& err) {
    fd_ = ::open(dev.c_str(), O_RDWR);
    if (fd_ < 0) {
        err = "打不开帧缓冲 " + dev + "（检查内核 fbcon / vc4-kms-v3d 是否启用）";
        return false;
    }
    fb_var_screeninfo var{};
    if (ioctl(fd_, FBIOGET_VSCREENINFO, &var) < 0) {
        err = "FBIOGET_VSCREENINFO 失败";
        close();
        return false;
    }
    fb_fix_screeninfo fix{};
    if (ioctl(fd_, FBIOGET_FSCREENINFO, &fix) < 0) {
        err = "FBIOGET_FSCREENINFO 失败";
        close();
        return false;
    }
    w_ = static_cast<int>(var.xres);
    h_ = static_cast<int>(var.yres);
    bpp_ = static_cast<int>(var.bits_per_pixel);
    lineLen_ = static_cast<int>(fix.line_length);
    memLen_ = static_cast<size_t>(fix.smem_len);

    void* mapped = mmap(nullptr, memLen_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (mapped == MAP_FAILED) {
        err = "mmap 帧缓冲失败";
        close();
        return false;
    }
    mem_ = static_cast<uint8_t*>(mapped);
    if (bpp_ != 16 && bpp_ != 32) {
        err = "只支持 16/32 位帧缓冲，当前是 " + std::to_string(bpp_) + " 位";
        close();
        return false;
    }
    return true;
}

void Display::close() {
    if (mem_) {
        munmap(mem_, memLen_);
        mem_ = nullptr;
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

void Display::blit(int x1, int y1, int x2, int y2, const uint8_t* px, int pxStride) {
    if (!mem_ || !px) return;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > w_) x2 = w_;
    if (y2 > h_) y2 = h_;
    if (x2 <= x1 || y2 <= y1) return;

    const int rows = y2 - y1;
    if (bpp_ == 32) {
        for (int y = 0; y < rows; ++y) {
            const uint8_t* src = px + static_cast<size_t>(y) * pxStride + x1 * 4;
            uint8_t* dst = mem_ + static_cast<size_t>(y1 + y) * lineLen_ + x1 * 4;
            std::memcpy(dst, src, static_cast<size_t>(x2 - x1) * 4);
        }
    } else {  // 16bpp：XRGB8888 -> RGB565
        for (int y = 0; y < rows; ++y) {
            const uint8_t* src = px + static_cast<size_t>(y) * pxStride + x1 * 4;
            uint16_t* dst = reinterpret_cast<uint16_t*>(mem_ + static_cast<size_t>(y1 + y) * lineLen_) + x1;
            for (int x = 0; x < x2 - x1; ++x) {
                const uint8_t b = src[x * 4 + 0];
                const uint8_t g = src[x * 4 + 1];
                const uint8_t r = src[x * 4 + 2];
                dst[x] = static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
            }
        }
    }
}

}  // namespace qc
