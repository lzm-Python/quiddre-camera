# Quiddre Camera OS 架构（阶段一）

版本 0.1.1。目标：在树莓派上跑通一台"能拍、能看、能传"的相机，同时把换硬件的地方一次性隔离干净。

## 一、定位

不是重写操作系统内核，而是：**内核和相机通路用 Linux 现成的，Quiddre 做上层系统。**

判断依据很直接——相机系统 90% 的工程量在传感器驱动、ISP 和 3A 调校，这三块在树莓派和国产 IPC 芯片上都有成熟实现，自己重写的收益远低于成本。真正能做差异的是交互、生态、格式和启动速度。

## 二、分层

```
┌────────────────────────────────────────────┐
│  UI 层（LVGL 9）                            │  取景 / 相册 / 设置 / 状态栏
├────────────────────────────────────────────┤
│  业务层（Ui + MediaStore + HttpServer）     │  快门、存图、列相册、网页传图
├────────────────────────────────────────────┤
│  CameraBackend 抽象接口（6 个动作）          │  open/start/stop/capture/record/callback
├──────────────────────┬─────────────────────┤
│  LibcameraBackend    │  V4l2Backend         │  树莓派 / 全志·瑞芯微（阶段二）
├──────────────────────┴─────────────────────┤
│  Linux 内核：V4L2 / DRM-KMS / bcm2835-codec │  驱动、ISP、硬件编码
├────────────────────────────────────────────┤
│  硬件：sensor + ISP + SoC + 屏 + 按键        │
└────────────────────────────────────────────┘
```

关键约束：**UI 和业务层不许出现 libcamera 的头文件**。换板子只替换 `libcamera_backend.cpp` 为 `v4l2_backend.cpp`，上层一行不改。

## 三、模块与文件

| 文件 | 职责 |
| --- | --- |
| `src/main.cpp` | 组装：配置 → 存储 → 界面 → 相机 → 网页服务；主循环 + 存图队列 |
| `src/core/config.h` | 配置解析（key = value） |
| `src/cam/camera_backend.h` | 抽象接口 + `FrameView`（NV12 视图）+ 工厂 |
| `src/cam/libcamera_backend.cpp` | 双流（预览 + 静帧）、请求循环、ISO/白平衡控制 |
| `src/cam/v4l2_backend.cpp` | 阶段二占位，含实现清单 |
| `src/cam/frame_convert.cpp` | NV12 → RGB565 缩放，供取景用 |
| `src/ui/ui.cpp` | 四个界面、事件、状态栏、按键映射 |
| `src/ui/fbdev.cpp` | 直接写 `/dev/fb0`，不跑 X11/Wayland |
| `src/ui/input_evdev.cpp` | 读 `/dev/input/event*` 的按键 |
| `src/ui/input_touch.cpp` | 读 evdev 多点触控，换算成屏幕坐标，挂成 LVGL 指针设备 |
| `src/store/media_store.cpp` | NV12 → JPEG（libjpeg）、目录扫描、JPEG 缩放解码 |
| `src/net/http_server.cpp` | 极简 HTTP：相册页、图片、远程快门 |

## 四、数据流

**预览**：sensor → ISP → NV12 帧 → `onFrame`（相机线程）→ 缩放转 RGB565 → 标脏 → UI 线程 `lv_obj_invalidate` → 刷屏。

**拍照**：按键 → `requestStill()` → 下一帧静帧到达（相机线程）→ memcpy 进队列（丢老帧，最多留 3 张）→ 存图线程编码 JPEG → 写 `/media/DCIM/YYYY-MM-DD/QD_0001.jpg` → 通知 UI 弹提示。

为什么拆两条线程：4608×2592 的 JPEG 编码在树莓派上要一两百毫秒，放在相机线程里会把预览卡死。

**输入**：evdev 事件 → `readCb`（LVGL 读输入时同步拉取）→ 原始坐标乘量程比 → 写 `lv_indev_data_t` → LVGL 自己派发到控件。按键走另一路：`KeyInput` 每帧 poll 一次，映射成 `Action` 投给 `Ui`。

**回放**：扫描目录 → libjpeg 用 1/2、1/4、1/8 缩放解码 → RGB565 → LVGL 直接显示。不依赖 LVGL 自带的图片解码器，避免版本差异。

## 五、关键设计决策

1. **显示走 fbdev，不走 DRM 原子模式设置。** 少一层依赖，Pi 上 `/dev/fb0` 稳定存在；代价是没有页翻转，预览是拷贝刷屏。1080p 以下够用，等上模组再评估 DRM。
2. **界面用 LVGL 而不是 Qt。** 相机界面是固定几屏加大按钮，不是多窗口应用；LVGL 内存占用五到十兆，V851s 那类 64–128MB 的板子才跑得动。Qt 光运行时就吃掉一半内存。
3. **中文字体运行时加载（FreeType），加载不到自动切英文。** 不把字体编进固件，省几兆；找不到字体时界面英文可用，不会出方框。
4. **自研 JPEG 存图，不依赖硬件编码器。** 硬件 JPEG 编码器要走 V4L2 M2M，代码量和坑都不小；软件编码在树莓派上一张几百毫秒，拍照场景完全可接受。视频录制进阶段二再上硬件编码。
5. **网页服务当第一优先级的"传输层"。** 手机连热点开浏览器就能下载照片，不需要客户端；对不识字的使用者，这一步比装 App 友好得多。
6. **触摸直接读 evdev，不引 libinput / tslib / X。** 相机没有多窗口，触摸只需要"一个指针的位置和按下状态"；libinput 会拖进 udev 和一堆依赖。做法是扫 `/dev/input/event*`，挑带 `ABS_MT_POSITION_X/Y` 的面板，用 `EVIOCGABS` 拿量程把原始坐标线性映射到 fb 分辨率；按下的判断分两种——多点（type B）看 `ABS_MT_TRACKING_ID` 是否为负，单点看 `BTN_TOUCH`/`BTN_LEFT`。这样面板换分辨率、换型号都只动配置不动代码。
7. **版本信息放在仓库里的 `version.json`。** 升级检查读这个文件，Release 页和 `docs/releases.md` 是人看的；程序和文档共用一处版本号来源，避免两处对不上。

## 六、阶段一路线

- 第 1 周：跑通取景 + 拍照 + 存 JPEG（树莓派 + 官方摄像头）
- 第 2 周：相册、设置、状态栏、按键映射
- 第 3 周：网页传图、热点、开机自启
- 第 4 周：稳定性（长时间预览温度、内存、连拍）、UI 打磨

## 七、阶段二预埋

- `V4l2Backend`：MPLANE、双平面 stride、厂商 ISP 私有 ioctl
- 硬件 H.264 编码 + 录像 + QIVEO 封装
- 双分区 A/B 升级、校验、回滚
- 自研 init（qc-init）替换 systemd，压开机时间
- 触摸的手势（滑动翻页、双指缩放），现在只有单指点按

## 八、已知风险

- libcamera 的 API 在 Debian 12 之后有小幅变动，版本要锁；`rpicam-apps` 改名不影响本工程（只用库，不用命令行工具）。
- Pi Zero 2 W 只有 512MB，静帧别超过 2592×1944，否则缓冲区会把内存吃紧。
- libcamera 的 NV12 在部分驱动上给两个平面，当前按"连续内存单平面"处理；换板子时要在 `FrameView` 里补平面描述。
- 手动曝光目前是简化实现（关自动、固定 1/30s、只调增益），完整手动曝光要等阶段二做曝光时间与增益联动。
- 触摸面板的 X/Y 若在硬件上是反的（少见，部分廉价屏），需要在 `input_touch.cpp` 的 `scaleAxis` 前加一次轴交换；先跑 `evtest` 看方向再决定。
