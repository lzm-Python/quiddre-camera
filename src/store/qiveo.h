// Quiddre Camera OS - QIVEO 自研视频容器（写）
// 设计目标：顺序写、零依赖、字段定长，方便以后自研播放器和剪辑工具直接解析。
#pragma once

#include <cstdio>
#include <string>

#include "store/muxer.h"

namespace qc {

// 文件头 32 字节：
//   magic "QIVEO\0" | u16 version | u32 w | u32 h | u32 fps | u32 codec | u32 flags | 4 字节保留
// 每帧记录 16 字节：
//   u32 帧字节数 | u64 时间戳(微秒) | u8 是否关键帧 | 3 字节保留 | 之后是 Annex-B 数据
// 结尾：一条 size = 0 的记录
class QiveoWriter : public Muxer {
public:
    ~QiveoWriter() override;

    bool open(const std::string& path, int width, int height, int fps, std::string& err) override;
    bool write(const uint8_t* annexb, size_t size, bool keyframe, std::string& err) override;
    bool close(std::string& err) override;

private:
    std::string path_;
    FILE* f_ = nullptr;
    int fps_ = 30;
    uint64_t frames_ = 0;
    bool closed_ = false;
};

}  // namespace qc
