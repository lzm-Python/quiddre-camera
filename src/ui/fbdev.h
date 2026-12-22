// 帧缓冲显示：直接往 /dev/fb0 里写，不跑 X11/Wayland
#pragma once

#include <cstdint>
#include <string>

namespace qc {

class Display {
public:
    ~Display() { close(); }

    bool open(const std::string& dev, std::string& err);
    void close();

    int width() const { return w_; }
    int height() const { return h_; }
    int bpp() const { return bpp_; }

    // px 为 LVGL 32bpp XRGB8888 缓冲；目标 fb 是 16bpp 时自动降位
    void blit(int x1, int y1, int x2, int y2, const uint8_t* px, int pxStride);

private:
    int fd_ = -1;
    int w_ = 0;
    int h_ = 0;
    int bpp_ = 32;
    int lineLen_ = 0;
    uint8_t* mem_ = nullptr;
    size_t memLen_ = 0;
};

}  // namespace qc
