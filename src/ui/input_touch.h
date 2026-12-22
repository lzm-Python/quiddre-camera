// 触摸屏输入：直接读 evdev 多点触控，挂成 LVGL 指针设备
#pragma once

#include <string>

namespace qc {

// dev 为空时自动探测第一个多点触控面板；返回 false 表示没找到，界面仍可用按键
bool touch_attach(const std::string& dev);

}  // namespace qc
