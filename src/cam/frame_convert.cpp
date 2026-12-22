// NV12 -> RGB565 缩放转换（预览用，纯 CPU，够轻）
#include "cam/camera_backend.h"

#include <cstring>
#include <vector>

namespace qc {
namespace {
inline int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
inline uint16_t rgb565(int r, int g, int b) {
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
}  // namespace

// 说明：NV12 的 UV 平面紧跟 Y 平面，色度行跨度按亮度跨度处理。
// 树莓派 libcamera 输出的 NV12 满足这个前提；换板子若色度跨度不同，需要改这里。
void nv12_to_rgb565(const FrameView& f, uint16_t* dst, int dw, int dh) {
    if (!f.data || !dst || dw <= 0 || dh <= 0 || f.width <= 0 || f.height <= 0) return;

    const uint8_t* yPlane = f.data;
    const uint8_t* uvPlane = f.data + static_cast<size_t>(f.stride) * f.height;
    const int cStride = f.stride;

    std::vector<int> xs(static_cast<size_t>(dw));
    std::vector<int> ys(static_cast<size_t>(dh));
    for (int i = 0; i < dw; ++i) xs[i] = static_cast<int>(static_cast<int64_t>(i) * f.width / dw);
    for (int j = 0; j < dh; ++j) ys[j] = static_cast<int>(static_cast<int64_t>(j) * f.height / dh);

    for (int j = 0; j < dh; ++j) {
        const int sy = ys[j];
        const uint8_t* yRow = yPlane + static_cast<size_t>(sy) * f.stride;
        const uint8_t* uvRow = uvPlane + static_cast<size_t>(sy / 2) * cStride;
        uint16_t* out = dst + static_cast<size_t>(j) * dw;
        for (int i = 0; i < dw; ++i) {
            const int sx = xs[i];
            const int Y = yRow[sx];
            const int u = static_cast<int>(uvRow[(sx >> 1) * 2]) - 128;
            const int v = static_cast<int>(uvRow[(sx >> 1) * 2 + 1]) - 128;
            const int r = clamp255(Y + ((359 * v) >> 8));
            const int g = clamp255(Y - ((88 * u + 183 * v) >> 8));
            const int b = clamp255(Y + ((454 * u) >> 8));
            out[i] = rgb565(r, g, b);
        }
    }
}

}  // namespace qc
