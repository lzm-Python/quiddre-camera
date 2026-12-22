# A/B 双槽升级

相机装在现场，不能每次升级都拆卡刷写。做法是把 rootfs 分成两份，升级写"没在用的那一份"，改内核命令行指过去，重启验证；起不来就自动回滚。

## 一、分区方案

| 分区 | 大小 | 内容 |
| --- | --- | --- |
| p1 | 512MB FAT32 | boot：固件、内核、cmdline.txt、qcam-slots.conf |
| p2 | 剩余一半 | rootfs 槽 A（qcamera 正常运行在这） |
| p3 | 另一半 | rootfs 槽 B（升级时才写） |
| p4 | 按需 | 数据盘，挂 `/media`，两个槽共用，升级不碰照片 |

数据分区单独放是关键：照片和录像不能因为换槽丢掉。

## 二、初始化（在一台能正常跑的系统上做一次）

1. 缩容 p2 腾出空间，新建 p3、p4，把 p2 内容整块复制到 p3：

```bash
sudo sfdisk --dump /dev/mmcblk0 > /root/parts.bak      # 先备份分区表
sudo e2fsck -f /dev/mmcblk0p2
sudo resize2fs /dev/mmcblk0p2 8G                        # 缩到 8G，剩下给新分区
# 用 fdisk 建 p3（与前一块同大小）和 p4（数据盘），保存后 partprobe
sudo dd if=/dev/mmcblk0p2 of=/dev/mmcblk0p3 bs=4M status=progress
sudo e2fsck -f /dev/mmcblk0p3
sudo mkfs.ext4 /dev/mmcblk0p4
```

2. 拿两个槽的 PARTUUID 和分区设备名：

```bash
sudo blkid /dev/mmcblk0p2 /dev/mmcblk0p3    # 记下 PARTUUID
```

3. 写 `/boot/firmware/qcam-slots.conf`：

```
active=a
pending=
boot_count=0
max_boot=3
part_a=/dev/mmcblk0p2
part_b=/dev/mmcblk0p3
uuid_a=12345678-01
uuid_b=12345678-02
rollbacks=0
```

4. 装工具与两个服务：

```bash
sudo install -m 755 scripts/qcam-update.sh /opt/qcamera/qcam-update
sudo install -m 644 scripts/qcam-ab-guard.service scripts/qcam-ab-confirm.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable qcam-ab-guard qcam-ab-confirm
sudo qcam-update status
```

## 三、发一版升级

1. 在一台 Linux 上做新 rootfs 镜像（在 p2 的现有系统上改完，用 `dd` 或 `e2image` 取出来），算好校验：

```bash
sha256sum qcam-rootfs-0.3.0.img
```

2. 现场（或远程 ssh）执行：

```bash
sudo qcam-update apply qcam-rootfs-0.3.0.img <上一步的 sha256>
sudo reboot
```

`apply` 会：校验镜像 → 写到非活动槽 → 把 `cmdline.txt` 的 `root=PARTUUID=` 指到新槽（旧文件备份成 `cmdline.txt.bak`）→ 记 `pending=<新槽>`、`boot_count=0`。

## 四、确认与回滚

- 重启后 `qcam-ab-guard` 先跑 `boot-check`，把 `boot_count` 加一。
- 相机起来 90 秒还活着，`qcam-ab-confirm` 调 `confirm`：`active` 变成新槽，`pending` 清空，计数归零。
- 起不来（相机服务崩、网也不通）就再来一次重启；`boot_count` 超过 `max_boot` 时 `boot-check` 自动把 `cmdline.txt` 指回旧槽，`pending` 清空。
- 手工回滚：`sudo qcam-update rollback && sudo reboot`。

## 五、注意事项

- `apply` 里的 `dd` 目标是 `slots.conf` 里的分区名，写之前务必 `qcam-update status` 核对一遍；写错盘会直接把系统写坏。
- `cmdline.txt` 必须是单行；本工具用 `sed` 原地替换，改坏有 `.bak` 可回。
- 树莓派没有板载看门狗，回滚完全靠启动计数。所以 `qcamera.service` 要有 `Restart=always`，否则一次崩溃就白攒计数。
- 数据分区（p4）不要放进任何一个 rootfs 里，`/etc/fstab` 里按 PARTUUID 挂到 `/media`。
- 两个槽的内核参数建议完全一致，只差 `root=`，避免"新槽能起、旧槽不能起"这种不对称。

## 六、当前边界

这套是**软件级 A/B**：靠 `cmdline.txt` 切 root，不是 bootloader 原生双槽。优点是树莓派现成固件就能用，缺点是切换过程中掉电会停在旧槽（安全方向），以及没有任何签名校验——镜像完整性只靠 `sha256` 手工核对。要做签名校验和真正的原子切换，得等阶段三把 bootloader 换成 U-Boot 或上自研 qc-init。
