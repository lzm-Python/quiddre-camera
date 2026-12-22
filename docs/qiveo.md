# QIVEO 容器格式

Quiddre 自研的视频容器，0.2.0 起可用（`record_container = qiveo`）。设计目标只有一个：**顺序写、零依赖、字段定长、任何语言十行代码能解析**。

MP4 是通用格式，但它的 box 嵌套和 moov 回填对嵌入式不友好（写的时候要回头改偏移，掉电就废）。QIVEO 全部顺序追加，掉电最多丢最后一帧。

## 文件头（32 字节，大端）

| 偏移 | 长度 | 含义 |
| --- | --- | --- |
| 0 | 6 | 魔数 `QIVEO\0` |
| 6 | 2 | 版本，当前 1 |
| 8 | 4 | 宽 |
| 12 | 4 | 高 |
| 16 | 4 | 帧率 |
| 20 | 4 | 编码，1 = H.264 Annex-B |
| 24 | 4 | 标志位，保留 |
| 28 | 4 | 保留 |

## 帧记录（16 字节头 + 数据）

| 偏移 | 长度 | 含义 |
| --- | --- | --- |
| 0 | 4 | 本帧字节数 N |
| 4 | 8 | 时间戳（微秒） |
| 12 | 1 | 1 = 关键帧 |
| 13 | 3 | 保留 |
| 16 | N | Annex-B 码流 |

结束标记是一条 `N = 0` 的记录，读到就停。没有结束标记也能读，读到文件尾为止。

## 十行解析（Python）

```python
import struct
f = open("QV_0001.qiveo", "rb")
magic, ver, w, h, fps, codec, flags, res = struct.unpack(">6sHIIIII4s", f.read(32))
assert magic == b"QIVEO\0"
while True:
    head = f.read(16)
    if len(head) < 16:
        break
    size, pts, key = struct.unpack(">IQB", head[:13])
    if size == 0:
        break
    data = f.read(size)
    # data 是 Annex-B 码流，直接喂解码器
```

## 为什么不做索引

顺序播放足够了；要随机跳转，读一遍记录头（每帧 16 字节，一小时 30fps 也就 1.7MB）建表比维护索引文件省心。等阶段三做自研播放器 `Quiddre Player` 时再引入分块索引，版本号进 2。

## 和 MP4 的关系

- 相机录像是给人看的：默认 `mp4`，手机连热点从网页直接播。
- `qiveo` 是给自研工具链和自己存档用的：写盘快、掉电安全、解析简单。
- 以后 `qcam-export` 会做 QIVEO ↔ MP4 互转；现在没有转换工具，选了 qiveo 就只能用自研工具读。
