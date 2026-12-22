// Quiddre Camera OS - QIVEO 容器写入
#include "store/qiveo.h"

#include <cstring>

namespace qc {
namespace {

constexpr uint16_t kQiveoVersion = 1;
constexpr uint32_t kCodecH264 = 1;

void putU32be(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[3] = static_cast<uint8_t>(v & 0xFF);
}

void putU64be(uint8_t* p, uint64_t v) {
    putU32be(p, static_cast<uint32_t>(v >> 32));
    putU32be(p + 4, static_cast<uint32_t>(v & 0xFFFFFFFFull));
}

}  // namespace

QiveoWriter::~QiveoWriter() {
    if (f_) {
        std::fclose(f_);
        f_ = nullptr;
    }
}

std::unique_ptr<Muxer> make_qiveo_muxer() { return std::make_unique<QiveoWriter>(); }

bool QiveoWriter::open(const std::string& path, int width, int height, int fps, std::string& err) {
    path_ = path;
    fps_ = fps > 0 ? fps : 30;
    frames_ = 0;
    closed_ = false;

    f_ = std::fopen(path.c_str(), "wb");
    if (!f_) {
        err = "打不开 " + path;
        return false;
    }

    uint8_t h[32] = {0};
    std::memcpy(h, "QIVEO", 5);
    h[5] = 0;
    h[6] = static_cast<uint8_t>(kQiveoVersion >> 8);
    h[7] = static_cast<uint8_t>(kQiveoVersion & 0xFF);
    putU32be(h + 8, static_cast<uint32_t>(width));
    putU32be(h + 12, static_cast<uint32_t>(height));
    putU32be(h + 16, static_cast<uint32_t>(fps_));
    putU32be(h + 20, kCodecH264);
    putU32be(h + 24, 0);  // flags
    if (std::fwrite(h, 1, sizeof(h), f_) != sizeof(h)) {
        err = "写 QIVEO 文件头失败";
        return false;
    }
    return true;
}

bool QiveoWriter::write(const uint8_t* data, size_t size, bool keyframe, std::string& err) {
    if (!f_ || closed_) {
        err = "QIVEO 封装器未打开";
        return false;
    }
    if (!data || size == 0) return true;

    uint8_t rec[16] = {0};
    putU32be(rec, static_cast<uint32_t>(size));
    const uint64_t ptsUs =
        static_cast<uint64_t>(frames_) * 1000000ull / static_cast<uint64_t>(fps_);
    putU64be(rec + 4, ptsUs);
    rec[12] = keyframe ? 1 : 0;

    if (std::fwrite(rec, 1, sizeof(rec), f_) != sizeof(rec)) {
        err = "写 QIVEO 帧头失败";
        return false;
    }
    if (std::fwrite(data, 1, size, f_) != size) {
        err = "写 QIVEO 帧数据失败（磁盘满了？）";
        return false;
    }
    ++frames_;
    return true;
}

bool QiveoWriter::close(std::string& err) {
    if (!f_) return false;
    if (!closed_) {
        const uint8_t end[16] = {0};
        std::fwrite(end, 1, sizeof(end), f_);
        closed_ = true;
    }
    std::fflush(f_);
    std::fclose(f_);
    f_ = nullptr;
    if (frames_ == 0) {
        std::remove(path_.c_str());
        err = "没有录到有效帧";
        return false;
    }
    return true;
}

}  // namespace qc
