# 版本记录

## 0.2.1 — 2026-12-24（libcamera 后端编译修复）

这一版不添功能，只把 0.2.0 里从没被编译器检查过的那一半代码修到能编译。

**修复（`src/cam/libcamera_backend.cpp`，5 处真实错误）**
- `cam_->isRunning()` 不存在（`Camera` 公开 API 只有 `start()` / `stop()`）→ 改为直接 `stop()`，靠 `running_` 标志挡住回调
- `cm_->eventDispatcher()` 不存在（`CameraManager` 公开成员里没有它）→ 查证 libcamera 官方文档：`CameraManager::start()` 会自建内部执行线程，应用侧不需要、也无法手动泵事件。删掉整个 `eventLoop()` 线程，回调由 libcamera 内部线程直接调用
- `req->buffers()` 的 key 是 `const Stream *`，原来写成 `Stream *` → 修正
- `MappedFrameBuffer` 只存在于 internal 头（`<libcamera/internal/mapped_framebuffer.h>`，带私有头守卫）→ 改成分配后自己 `mmap` 一次长期复用，只用公开 API
- `FrameBuffer::Plane` 只有 `fd/offset/length`，没有 `stride` → stride 从 `StreamConfiguration::stride` 取

**遗留（未在这一版修）**
- `src/ui/ui.cpp` 里有一处重复的 `isos[5]` 静态数组没人用，`-Wall -Wextra` 会报 `unused variable`。改动很小但只影响一条警告，等下次动这个文件时顺手删。

**验证（云主机 Ubuntu 22.04.5 / g++ 11.4）**
- 14 个 `.cpp` 全部 `-c -O1 -Wall -Wextra` 通过（仅 `ui.cpp` 那一条已知的 `unused variable` 警告）
- LVGL 9.2.2 全库编译出 `liblvgl.a`，链接出 997480 字节的 x86-64 `qcamera` ELF
- libcamera 后端对 libcamera 0.3.2 真实头文件编译通过（67 个未定义符号全部来自 libcamera/libjpeg/libstdc++，没有本工程符号漏实现）
- 仍未上真机：三流 validate 是否被 Pi 接受、四路缓冲够不够，只能等硬件

## 0.2.0 — 2026-12-22（阶段二：录像 + A/B 升级）

**新增**
- 录像：libcamera 第三路 1080p 流 → `/dev/video11` 硬件 H.264 → 落盘，界面按 `R` 起停，右上角红底 `REC mm:ss`
- `src/cam/h264_encoder.cpp`：V4L2 M2M 编码器封装（MMAP、多平面、GOP/码率/级别控制、关键帧识别）
- `src/store/mp4_muxer.cpp`：自研 MP4 封装，moov 前置，Safari/Chrome 都能播
- `src/store/qiveo.cpp`：QIVEO 自研容器（头 32 字节 + 每帧 16 字节记录），格式见 `docs/qiveo.md`
- `src/store/recorder.cpp`：录像会话线程，队列最多 3 帧，编码跟不上丢老帧
- 网页新增录像列表与 `/video` 接口，支持 HTTP Range，手机可在线播
- `scripts/qcam-update.sh`：A/B 槽升级、启动计数、自动回滚；配 `qcam-ab-guard` / `qcam-ab-confirm` 两个服务
- `docs/ab-update.md`：分区方案、初始化步骤、升级与回滚流程
- 配置新增 `[record]` 段：`record_enable`、`video_w/h/fps/bitrate/gop`、`encoder_dev`、`record_container`

**已知限制**
- 机内不能回放录像（缺解码 + 播放器）
- 录像不检查剩余空间，长时间录制要自己盯
- A/B 无签名校验，只有 sha256 手工比对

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
