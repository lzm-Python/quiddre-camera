// Quiddre Camera OS - 录像封装接口
// 编码器给的是 H.264 Annex-B 帧，封装层负责落成文件。
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace qc {

struct Muxer {
    virtual ~Muxer() = default;

    virtual bool open(const std::string& path, int width, int height, int fps, std::string& err) = 0;
    virtual bool write(const uint8_t* annexb, size_t size, bool keyframe, std::string& err) = 0;
    virtual bool close(std::string& err) = 0;
};

// MP4（avc1），moov 前置，手机浏览器可以直接播
std::unique_ptr<Muxer> make_mp4_muxer();

// QIVEO：Quiddre 自研容器，头 + 逐帧索引
std::unique_ptr<Muxer> make_qiveo_muxer();

}  // namespace qc
