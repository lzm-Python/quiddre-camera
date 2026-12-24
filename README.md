# Quiddre Camera OS

树莓派上的自研相机系统，版本 0.2.1（阶段二 + libcamera 后端编译修复）。

界面 LVGL 9 直接画在帧缓冲上，相机走 libcamera 双流（预览 + 全分辨率静帧），照片存 JPEG 到 `DCIM/日期/`，手机连上热点打开浏览器就能下载照片和远程按快门。

版本清单在 `version.json`（供升级检查读取），每个版本改了什么写在 `docs/releases.md`。

## 一、装依赖

```bash
sudo apt update
sudo apt install -y build-essential cmake pkg-config git \
    libcamera-dev libjpeg-dev libfreetype-dev libdrm-dev fonts-noto-cjk
```

## 二、编译

```bash
./scripts/build-pi.sh
# 等价于：
# cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j4
```

LVGL 由 CMake 自动从 GitHub 拉取（v9.2.2），第一次编译需要联网。

## 三、跑起来

```bash
sudo ./build/qcamera --config ./config/qcamera.conf
```

需要 root 才能写 `/dev/fb0` 和读 `/dev/input/event*`。建议在纯控制台环境跑（Ctrl+Alt+F2 切到 tty2，或直接用 Lite 系统），桌面的 X11/Wayland 会抢屏幕。

程序起来后屏幕直接进入取景画面，手指可以直接点屏幕上的控件，键盘也同时可用。

触摸屏自动识别：启动时扫 `/dev/input/event*`，优先选带 `ABS_MT_POSITION_X/Y` 的多点面板，其次选带 `BTN_TOUCH` 的单点面板，坐标按 `EVIOCGABS` 的量程线性映射到帧缓冲分辨率（不装 libinput、不装 tslib、不需要 X）。识别不到就在配置里写死 `touch_dev = /dev/input/event2`，用 `evtest` 可以查出是哪个节点。

键盘按键对应：

| 按键 | 动作 |
| --- | --- |
| Enter / 空格 / C | 快门 |
| Esc / Backspace | 返回 |
| ← → | 相册翻页 |
| P | 打开相册 |
| S | 打开设置 |
| R | 开始 / 停止录像 |

## 三点五、录像

按 `R` 或点屏幕上的"录像"，右上角出现红底 `REC 00:12`，再按一次停止。文件落在 `/media/DCIM/VIDEO/日期/QV_0001.mp4`。

- 编码走硬件：libcamera 第三路 1920×1080 NV12 → bcm2835-codec（`/dev/video11`）出 H.264 → 自己写的 MP4 封装（moov 前置，手机浏览器能直接边下边播）。
- 相机线程只做一次 memcpy，编码和封装在独立线程；队列最多堆 3 帧，编码跟不上就丢老帧，不拖预览。
- 封装格式可切：`record_container = mp4`（默认，通用）或 `qiveo`（自研容器，顺序写、掉电安全，格式见 `docs/qiveo.md`）。
- 片子从网页上拿：同一局域网打开 `http://<树莓派IP>:8080`，页面下面的"录像"一节点开就能在线播或下载，服务端支持 Range。

## 四、网页控制

同一局域网访问 `http://<树莓派IP>:8080`，能看到照片列表和"按一下快门"按钮。开热点的话手机连 `Quiddre-Cam`（默认密码 `quiddrecam2026`）后访问 `http://10.42.0.1:8080`。

## 五、配置文件

`config/qcamera.conf`，全是 `键 = 值`：

- `still_w` / `still_h`：拍照分辨率。Pi Zero 2 W 内存小，建议不超过 2592×1944。
- `jpeg_quality`：初始画质，界面上也能调。
- `http_port`：网页服务端口，0 关闭。
- `wifi_ap`：1 开热点（需要 NetworkManager）。
- `input_dev` / `touch_dev`：留空自动探测；写死可以省掉启动扫描。
- `font_path`：中文字体路径。找不到就自动用英文界面，不会出方框。
- `record_enable`：是否给录像留第三路流。Pi Zero 2 W 上建议设 0，只在 3B+/4B/5 上开。
- `video_w` / `video_h` / `video_fps`：录制分辨率与帧率，默认 1920×1080@30。
- `video_bitrate`：码率，默认 8Mbps。1080p30 够了。
- `video_gop`：关键帧间隔，0 表示按帧率算（一秒一帧关键帧）。
- `encoder_dev`：硬件编码节点，树莓派上是 `/dev/video11`。
- `record_container`：`mp4` 或 `qiveo`。

## 六、开机自启

```bash
sudo mkdir -p /opt/qcamera /etc/qcamera
sudo cp build/qcamera /opt/qcamera/
sudo cp config/qcamera.conf /etc/qcamera/
sudo cp scripts/qcamera.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now qcamera
```

## 七、当前边界

已经能用：实时取景、拍照存 JPEG、相册浏览、设置（分辨率/质量/ISO/白平衡）、状态栏（剩余空间/温度/电量）、按键、触摸屏点按、网页传图与远程快门、1080p 硬件编码录像、MP4/QIVEO 两种封装、A/B 双槽升级与自动回滚。

还没有：录像的相册内预览与回放（要等解码器）、录像时长与剩余空间联动限制、DRM 直显、自研 init、镜像签名校验。

## 七点五、A/B 升级

分区方案、初始化步骤、`qcam-update` 用法和回滚机制写在 `docs/ab-update.md`。一句话版本：升级写到没在跑的那个槽，改 `cmdline.txt` 的 `root=PARTUUID=`，重启验证；连续 3 次起不来自动切回旧槽。

```bash
sudo qcam-update status
sudo qcam-update apply qcam-rootfs-0.3.0.img <sha256>
sudo reboot
```

## 八、排错

- **屏幕全黑**：确认没有桌面在跑；`cat /sys/class/graphics/fb0/virtual_size` 看帧缓冲分辨率。
- **报"没检测到相机"**：`rpicam-hello --list-cameras` 确认摄像头被识别；Bookworm 下要确认 `/boot/firmware/config.txt` 里 `camera_auto_detect=1`。
- **相机被占用**：先停掉 `libcamera` 或 `motion` 之类的服务。
- **中文变方框**：装 `fonts-noto-cjk`，或把 `font_path` 指到系统中已有的 ttf/ttc。
- **触摸没反应**：`sudo evtest` 选一遍设备，确认手指按下时能看到 `ABS_MT` 事件；再把对应节点写进 `touch_dev`。
- **录像起不来**：`v4l2-ctl -d /dev/video11 --info` 确认那个节点是 M2M 编码器；`dmesg | grep bcm2835` 看有没有 codec 报错。报"该节点不是 V4L2 M2M 编码器"说明 `encoder_dev` 指错了（`/dev/video10` 是解码、`11` 才是编码）。
- **录出来打不开**：先看 `ls -l` 文件大小，几 MB 以上说明编码有输出；再看 `dmesg` 有没有 `bcm2835-codec` 的 `Failed to allocate buffers`（内存不够，把 `video_h` 降到 720）。

## 版权

© 2026 Quiddre (LZM). All Rights Reserved. 本项目承诺 30 年内不闭源（2026–2056），协议见 LICENSE。
