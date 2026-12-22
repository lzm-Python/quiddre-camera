// Quiddre Camera OS - 触摸屏输入
// 不依赖 libinput/tslib：直接读 evdev 的 ABS_MT_* 事件，自己换算到屏幕坐标。
#include "ui/input_touch.h"

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstring>
#include <filesystem>
#include <system_error>

#include "lvgl.h"

namespace qc {
namespace {

struct TouchState {
    int fd = -1;
    int rawMinX = 0, rawMaxX = 0;
    int rawMinY = 0, rawMaxY = 0;
    int rawX = 0, rawY = 0;
    int sw = 0, sh = 0;
    int x = 0, y = 0;
    bool pressed = false;
    bool multitouch = false;
};

TouchState g_touch;

inline void clampInt(int& v, int lo, int hi) {
    if (v < lo) v = lo;
    if (v > hi) v = hi;
}

int scaleAxis(int raw, int rmin, int rmax, int smax) {
    if (rmax <= rmin || smax <= 0) return 0;
    int v = static_cast<int>((static_cast<long long>(raw - rmin) * smax) / (rmax - rmin));
    clampInt(v, 0, smax - 1);
    return v;
}

bool hasBit(const unsigned long* bits, int bit) {
    return bits[bit / (8 * sizeof(unsigned long))] & (1UL << (bit % (8 * sizeof(unsigned long))));
}

// 打开一个候选设备，确认它能给出坐标
bool probe(const std::string& path, bool& multitouch) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
    if (fd < 0) return false;

    unsigned long absBits[16] = {0};
    unsigned long keyBits[16] = {0};
    bool ok = false;
    multitouch = false;

    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absBits)), absBits) >= 0) {
        const bool hasMt = hasBit(absBits, ABS_MT_POSITION_X) && hasBit(absBits, ABS_MT_POSITION_Y);
        const bool hasSt = hasBit(absBits, ABS_X) && hasBit(absBits, ABS_Y);
        if (hasMt || hasSt) {
            ok = true;
            multitouch = hasMt;
        }
    }
    if (!ok) {
        ::close(fd);
        return false;
    }

    // 单点触摸必须有 BTN_TOUCH 或 BTN_LEFT；多点（type B）靠 ABS_MT_TRACKING_ID 判断按下，不必有按键位
    if (!multitouch) {
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) < 0 ||
            (!hasBit(keyBits, BTN_TOUCH) && !hasBit(keyBits, BTN_LEFT))) {
            ::close(fd);
            return false;
        }
    }

    input_absinfo xi{};
    input_absinfo yi{};
    const int xAxis = multitouch ? ABS_MT_POSITION_X : ABS_X;
    const int yAxis = multitouch ? ABS_MT_POSITION_Y : ABS_Y;
    if (ioctl(fd, EVIOCGABS(xAxis), &xi) < 0 || ioctl(fd, EVIOCGABS(yAxis), &yi) < 0) {
        ::close(fd);
        return false;
    }
    g_touch.rawMinX = xi.minimum;
    g_touch.rawMaxX = xi.maximum;
    g_touch.rawMinY = yi.minimum;
    g_touch.rawMaxY = yi.maximum;
    g_touch.fd = fd;
    g_touch.multitouch = multitouch;
    return true;
}

std::string detect() {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::string fallback;
    for (auto& e : fs::directory_iterator("/dev/input", ec)) {
        const std::string p = e.path().string();
        if (p.find("event") == std::string::npos) continue;
        bool mt = false;
        if (probe(p, mt)) {
            if (mt) return p;  // fd 保持打开，交给 attach 直接用
            // 单点触摸先记着，继续找多点
            if (fallback.empty()) fallback = p;
            ::close(g_touch.fd);
            g_touch.fd = -1;
        }
    }
    if (!fallback.empty()) {
        bool mt = false;
        if (probe(fallback, mt)) return fallback;
    }
    return "";
}

// 读掉设备里积压的事件，更新按下状态和坐标
void drain() {
    input_event ev{};
    while (g_touch.fd >= 0 && ::read(g_touch.fd, &ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type == EV_ABS) {
            if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) g_touch.rawX = ev.value;
            else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) g_touch.rawY = ev.value;
            else if (ev.code == ABS_MT_TRACKING_ID) g_touch.pressed = (ev.value >= 0);
        } else if (ev.type == EV_KEY && (ev.code == BTN_TOUCH || ev.code == BTN_LEFT)) {
            g_touch.pressed = (ev.value != 0);
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT && g_touch.pressed) {
            g_touch.x = scaleAxis(g_touch.rawX, g_touch.rawMinX, g_touch.rawMaxX, g_touch.sw);
            g_touch.y = scaleAxis(g_touch.rawY, g_touch.rawMinY, g_touch.rawMaxY, g_touch.sh);
        }
    }
}

void readCb(lv_indev_t* indev, lv_indev_data_t* data) {
    (void)indev;
    drain();
    if (g_touch.pressed) {
        data->state = LV_INDEV_STATE_PRESSED;
        data->point.x = static_cast<int32_t>(g_touch.x);
        data->point.y = static_cast<int32_t>(g_touch.y);
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
        data->point.x = static_cast<int32_t>(g_touch.x);
        data->point.y = static_cast<int32_t>(g_touch.y);
    }
}

}  // namespace

bool touch_attach(const std::string& dev) {
    lv_display_t* disp = lv_display_get_default();
    if (!disp) return false;
    g_touch.sw = lv_display_get_horizontal_resolution(disp);
    g_touch.sh = lv_display_get_vertical_resolution(disp);

    std::string path = dev;
    bool mt = false;
    if (path.empty()) {
        path = detect();
        if (path.empty()) return false;
        // detect 已经把设备填进 g_touch
        mt = g_touch.multitouch;
    } else if (!probe(path, mt)) {
        return false;
    }
    (void)mt;

    lv_indev_t* indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, readCb);
    lv_indev_set_display(indev, disp);
    return true;
}

}  // namespace qc
