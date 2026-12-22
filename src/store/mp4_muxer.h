// Quiddre Camera OS - MP4 封装（H.264 / avc1）
// 自己写 box，不依赖 ffmpeg；moov 前置，手机浏览器能边下边播。
#pragma once

#include <cstdio>
#include <utility>
#include <vector>

#include "store/muxer.h"

namespace qc {

class Mp4Muxer : public Muxer {
public:
    ~Mp4Muxer() override;

    bool open(const std::string& path, int width, int height, int fps, std::string& err) override;
    bool write(const uint8_t* annexb, size_t size, bool keyframe, std::string& err) override;
    bool close(std::string& err) override;

private:
    std::vector<uint8_t> buildMoov(uint64_t base) const;
    static void splitNals(const uint8_t* d, size_t n, std::vector<std::pair<size_t, size_t>>& out);

    std::string path_;
    std::string tmp_;
    FILE* f_ = nullptr;
    int w_ = 0;
    int h_ = 0;
    int fps_ = 30;
    std::vector<uint32_t> sizes_;
    std::vector<uint64_t> offs_;
    std::vector<uint32_t> keys_;  // 关键帧的 1 基序号
    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;
};

}  // namespace qc
