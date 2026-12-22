// Quiddre Camera OS - MP4 封装实现
#include "store/mp4_muxer.h"

#include <cstring>

namespace qc {
namespace {

void putU8(std::vector<uint8_t>& b, uint8_t v) { b.push_back(v); }
void putU16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}
void putU32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v >> 24));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}
void putStr(std::vector<uint8_t>& b, const char* s, size_t n) { b.insert(b.end(), s, s + n); }
void putZeros(std::vector<uint8_t>& b, size_t n) { b.insert(b.end(), n, 0); }

// 打开一个 box，返回 size 字段位置；版本传 -1 表示不是 full box
size_t beginBox(std::vector<uint8_t>& b, const char* type, int version = -1, uint32_t flags = 0) {
    const size_t off = b.size();
    putU32(b, 0);
    putStr(b, type, 4);
    if (version >= 0) putU32(b, (static_cast<uint32_t>(version) << 24) | (flags & 0x00FFFFFF));
    return off;
}

void endBox(std::vector<uint8_t>& b, size_t off) {
    const uint32_t sz = static_cast<uint32_t>(b.size() - off);
    b[off] = static_cast<uint8_t>(sz >> 24);
    b[off + 1] = static_cast<uint8_t>((sz >> 16) & 0xFF);
    b[off + 2] = static_cast<uint8_t>((sz >> 8) & 0xFF);
    b[off + 3] = static_cast<uint8_t>(sz & 0xFF);
}

void putMatrix(std::vector<uint8_t>& b) {
    putU32(b, 0x00010000);
    putU32(b, 0);
    putU32(b, 0);
    putU32(b, 0);
    putU32(b, 0x00010000);
    putU32(b, 0);
    putU32(b, 0);
    putU32(b, 0);
    putU32(b, 0x40000000);
}

}  // namespace

Mp4Muxer::~Mp4Muxer() {
    if (f_) {
        std::fclose(f_);
        f_ = nullptr;
    }
}

std::unique_ptr<Muxer> make_mp4_muxer() { return std::make_unique<Mp4Muxer>(); }

bool Mp4Muxer::open(const std::string& path, int width, int height, int fps, std::string& err) {
    path_ = path;
    tmp_ = path + ".part";
    w_ = width;
    h_ = height;
    fps_ = fps > 0 ? fps : 30;
    sizes_.clear();
    offs_.clear();
    keys_.clear();
    sps_.clear();
    pps_.clear();

    f_ = std::fopen(tmp_.c_str(), "wb");
    if (!f_) {
        err = "打不开临时文件 " + tmp_;
        return false;
    }
    return true;
}

void Mp4Muxer::splitNals(const uint8_t* d, size_t n,
                         std::vector<std::pair<size_t, size_t>>& out) {
    out.clear();
    size_t pos = 0;
    size_t seg = SIZE_MAX;
    while (pos + 3 <= n) {
        const bool sc3 = d[pos] == 0 && d[pos + 1] == 0 && d[pos + 2] == 1;
        const bool sc4 = (pos + 4 <= n) && d[pos] == 0 && d[pos + 1] == 0 && d[pos + 2] == 0 &&
                         d[pos + 3] == 1;
        if (sc3 || sc4) {
            if (seg != SIZE_MAX && pos > seg) out.emplace_back(seg, pos - seg);
            pos += sc4 ? 4 : 3;
            seg = pos;
        } else {
            ++pos;
        }
    }
    if (seg != SIZE_MAX && seg < n) out.emplace_back(seg, n - seg);
}

bool Mp4Muxer::write(const uint8_t* data, size_t size, bool, std::string& err) {
    if (!f_) {
        err = "封装器未打开";
        return false;
    }
    if (!data || size < 5) return true;

    std::vector<std::pair<size_t, size_t>> nals;
    splitNals(data, size, nals);

    std::vector<uint8_t> sample;
    for (auto& nl : nals) {
        size_t len = nl.second;
        while (len > 0 && data[nl.first + len - 1] == 0) --len;  // 去掉拖尾零
        if (len < 1) continue;
        const int type = data[nl.first] & 0x1F;
        if (type == 7) {
            sps_.assign(data + nl.first, data + nl.first + len);
            continue;
        }
        if (type == 8) {
            pps_.assign(data + nl.first, data + nl.first + len);
            continue;
        }
        if (type == 9 || type == 12) continue;  // 分隔符 / 填充
        putU32(sample, static_cast<uint32_t>(len));
        sample.insert(sample.end(), data + nl.first, data + nl.first + len);
    }
    if (sample.empty()) return true;  // 这一帧只有参数集，不出样本

    const long pos = std::ftell(f_);
    if (pos < 0) {
        err = "写文件出错了";
        return false;
    }
    if (std::fwrite(sample.data(), 1, sample.size(), f_) != sample.size()) {
        err = "写临时文件失败（磁盘满了？）";
        return false;
    }
    offs_.push_back(static_cast<uint64_t>(pos));
    sizes_.push_back(static_cast<uint32_t>(sample.size()));

    bool key = false;
    for (auto& nl : nals) {
        if ((data[nl.first] & 0x1F) == 5) {
            key = true;
            break;
        }
    }
    if (key) keys_.push_back(static_cast<uint32_t>(sizes_.size()));
    return true;
}

std::vector<uint8_t> Mp4Muxer::buildMoov(uint64_t base) const {
    std::vector<uint8_t> m;
    const uint32_t ts = static_cast<uint32_t>(fps_) * 1000u;
    const uint32_t trackDur = static_cast<uint32_t>(sizes_.size() * 1000u);
    const uint32_t movieDur =
        static_cast<uint32_t>(sizes_.size() * 1000u / static_cast<uint32_t>(fps_));

    const size_t moov = beginBox(m, "moov");

    const size_t mvhd = beginBox(m, "mvhd", 0, 0);
    putU32(m, 0);
    putU32(m, 0);
    putU32(m, 1000);
    putU32(m, movieDur);
    putU32(m, 0x00010000);
    putU16(m, 0x0100);
    putU16(m, 0);
    putU32(m, 0);
    putU32(m, 0);
    putMatrix(m);
    putZeros(m, 24);
    putU32(m, 2);
    endBox(m, mvhd);

    const size_t trak = beginBox(m, "trak");
    const size_t tkhd = beginBox(m, "tkhd", 0, 7);
    putU32(m, 0);
    putU32(m, 0);
    putU32(m, 1);
    putU32(m, 0);
    putU32(m, movieDur);
    putU32(m, 0);
    putU32(m, 0);
    putU16(m, 0);
    putU16(m, 0);
    putU16(m, 0);
    putU16(m, 0);
    putMatrix(m);
    putU32(m, static_cast<uint32_t>(w_) << 16);
    putU32(m, static_cast<uint32_t>(h_) << 16);
    endBox(m, tkhd);

    const size_t mdia = beginBox(m, "mdia");
    const size_t mdhd = beginBox(m, "mdhd", 0, 0);
    putU32(m, 0);
    putU32(m, 0);
    putU32(m, ts);
    putU32(m, trackDur);
    putU16(m, 0x55C4);
    putU16(m, 0);
    endBox(m, mdhd);

    const size_t hdlr = beginBox(m, "hdlr", 0, 0);
    putU32(m, 0);
    putStr(m, "vide", 4);
    putZeros(m, 12);
    putStr(m, "Quiddre Camera", 14);
    putU8(m, 0);
    endBox(m, hdlr);

    const size_t minf = beginBox(m, "minf");
    const size_t vmhd = beginBox(m, "vmhd", 0, 1);
    putU16(m, 0);
    putU16(m, 0);
    putU16(m, 0);
    putU16(m, 0);
    endBox(m, vmhd);

    const size_t dinf = beginBox(m, "dinf");
    const size_t dref = beginBox(m, "dref", 0, 0);
    putU32(m, 1);
    const size_t url = beginBox(m, "url ", 0, 1);
    endBox(m, url);
    endBox(m, dref);
    endBox(m, dinf);

    const size_t stbl = beginBox(m, "stbl");
    const size_t stsd = beginBox(m, "stsd", 0, 0);
    putU32(m, 1);

    const size_t avc1 = beginBox(m, "avc1");
    putZeros(m, 6);
    putU16(m, 1);
    putU16(m, 0);
    putU16(m, 0);
    putZeros(m, 12);
    putU16(m, static_cast<uint16_t>(w_));
    putU16(m, static_cast<uint16_t>(h_));
    putU32(m, 0x00480000);
    putU32(m, 0x00480000);
    putU32(m, 0);
    putU16(m, 1);
    {
        const char* name = "Quiddre Camera";
        putU8(m, 14);
        putStr(m, name, 14);
        putZeros(m, 32 - 1 - 14);
    }
    putU16(m, 0x0018);
    putU16(m, 0xFFFF);

    const size_t avcC = beginBox(m, "avcC");
    putU8(m, 1);
    putU8(m, sps_.size() > 1 ? sps_[1] : 0x64);
    putU8(m, sps_.size() > 2 ? sps_[2] : 0x00);
    putU8(m, sps_.size() > 3 ? sps_[3] : 0x1F);
    putU8(m, 0xFC | 3);
    putU8(m, 0xE0 | 1);
    putU16(m, static_cast<uint16_t>(sps_.size()));
    m.insert(m.end(), sps_.begin(), sps_.end());
    putU8(m, 1);
    putU16(m, static_cast<uint16_t>(pps_.size()));
    m.insert(m.end(), pps_.begin(), pps_.end());
    endBox(m, avcC);

    endBox(m, avc1);
    endBox(m, stsd);

    const size_t stts = beginBox(m, "stts", 0, 0);
    putU32(m, 1);
    putU32(m, static_cast<uint32_t>(sizes_.size()));
    putU32(m, 1000);
    endBox(m, stts);

    if (!keys_.empty()) {
        const size_t stss = beginBox(m, "stss", 0, 0);
        putU32(m, static_cast<uint32_t>(keys_.size()));
        for (auto k : keys_) putU32(m, k);
        endBox(m, stss);
    }

    const size_t stsz = beginBox(m, "stsz", 0, 0);
    putU32(m, 0);
    putU32(m, static_cast<uint32_t>(sizes_.size()));
    for (auto s : sizes_) putU32(m, s);
    endBox(m, stsz);

    const size_t stsc = beginBox(m, "stsc", 0, 0);
    putU32(m, 1);
    putU32(m, 1);
    putU32(m, 1);
    putU32(m, 1);
    endBox(m, stsc);

    const size_t stco = beginBox(m, "stco", 0, 0);
    putU32(m, static_cast<uint32_t>(offs_.size()));
    for (auto o : offs_) putU32(m, static_cast<uint32_t>(base + o));
    endBox(m, stco);

    endBox(m, stbl);
    endBox(m, minf);
    endBox(m, mdia);
    endBox(m, trak);
    endBox(m, moov);
    return m;
}

bool Mp4Muxer::close(std::string& err) {
    if (!f_) return false;
    std::fclose(f_);
    f_ = nullptr;

    if (sizes_.empty()) {
        std::remove(tmp_.c_str());
        err = "没有录到有效帧";
        return false;
    }
    if (sps_.empty() || pps_.empty()) {
        std::remove(tmp_.c_str());
        err = "码流里没有 SPS/PPS，封装不了";
        return false;
    }

    std::vector<uint8_t> moov = buildMoov(0);
    const uint64_t base = 32 + moov.size() + 8;  // ftyp + moov + mdat 头
    for (auto o : offs_) {
        if (base + o > 0xFFFFFFFFull) {
            std::remove(tmp_.c_str());
            err = "单段录像超过 4GB，本版本不支持";
            return false;
        }
    }
    moov = buildMoov(base);

    std::vector<uint8_t> ftyp;
    const size_t ft = beginBox(ftyp, "ftyp");
    putStr(ftyp, "isom", 4);
    putU32(ftyp, 0x00000200);
    putStr(ftyp, "isomiso2avc1mp41", 16);
    endBox(ftyp, ft);

    FILE* out = std::fopen(path_.c_str(), "wb");
    if (!out) {
        std::remove(tmp_.c_str());
        err = "写不了 " + path_;
        return false;
    }
    std::fwrite(ftyp.data(), 1, ftyp.size(), out);
    std::fwrite(moov.data(), 1, moov.size(), out);

    const long mdatPos = std::ftell(out);
    uint8_t hdr[8] = {0, 0, 0, 0, 'm', 'd', 'a', 't'};
    std::fwrite(hdr, 1, 8, out);

    FILE* src = std::fopen(tmp_.c_str(), "rb");
    if (src) {
        std::vector<uint8_t> buf(256 * 1024);
        size_t got = 0;
        while ((got = std::fread(buf.data(), 1, buf.size(), src)) > 0) {
            std::fwrite(buf.data(), 1, got, out);
        }
        std::fclose(src);
    }
    const long endPos = std::ftell(out);
    const uint32_t mdatSize = static_cast<uint32_t>(endPos - mdatPos);
    std::fseek(out, mdatPos, SEEK_SET);
    const uint8_t sz[4] = {static_cast<uint8_t>(mdatSize >> 24),
                           static_cast<uint8_t>((mdatSize >> 16) & 0xFF),
                           static_cast<uint8_t>((mdatSize >> 8) & 0xFF),
                           static_cast<uint8_t>(mdatSize & 0xFF)};
    std::fwrite(sz, 1, 4, out);
    std::fclose(out);
    std::remove(tmp_.c_str());
    return true;
}

}  // namespace qc
