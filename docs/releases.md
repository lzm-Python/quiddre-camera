# 版本记录

## 0.1.1 — 2026-12-22

在 0.1.0 的框架上补输入与版本信息。

**新增**
- 触摸屏输入：`src/ui/input_touch.cpp`，直接读 evdev 多点触控，挂成 LVGL 指针设备；不依赖 libinput / tslib / X
- 自动识别面板：先扫多点（`ABS_MT_POSITION_X/Y`），没有再退到单点（`BTN_TOUCH`/`BTN_LEFT`），量程用 `EVIOCGABS` 线性映射到 fb 分辨率
- 配置项 `touch_dev`，留空即自动探测
- `version.json`：版本清单，供升级检查读取
- `docs/releases.md`：本文件

**修复**
- 单点面板被误选为多点面板时的坐标不刷新问题（探测与挂载共用同一 fd，不再关掉重开）

## 0.1.0 — 2026-12-22（阶段一）

第一个可跑版本，树莓派 + 官方摄像头模组。

**能用的**
- libcamera 双流：1280×720 预览 + 2592×1944 静帧
- 取景直接画在 `/dev/fb0`，不依赖桌面
- 快门 → 独立线程编码 JPEG → `/media/DCIM/YYYY-MM-DD/QD_0001.jpg`
- 相册：3×4 缩略图、翻页、单张全屏
- 设置：分辨率（下次启动生效）、JPG 质量、ISO、白平衡
- 状态栏：剩余空间、SoC 温度、电池
- 输入：evdev 按键
- 网页：`http://<ip>:8080` 相册页、图片下载、远程快门

**还没有**
- 录像（阶段二上硬件 H.264 + QIVEO 封装）
- A/B 双分区升级
- 完整手动曝光（现在关自动、固定 1/30s、只调增益）
- V4L2 后端（等 V851s / RV1126 板子）

**构建**
```bash
./scripts/build-pi.sh
sudo ./build/qcamera --config ./config/qcamera.conf
```
