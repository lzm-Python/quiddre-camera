#include "store/media_store.h"

#include <jpeglib.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace qc {
namespace {

// libjpeg 默认错误处理会直接 exit()，这里换成 longjmp
struct QcJpegErr {
    jpeg_error_mgr pub;
    jmp_buf jb;
};

void qcJpegErrorExit(j_common_ptr cinfo) {
    auto* e = reinterpret_cast<QcJpegErr*>(cinfo->err);
    longjmp(e->jb, 1);
}

inline int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

// NV12 一行 -> RGB888 一行
void nv12RowToRgb(const uint8_t* yRow, const uint8_t* uvRow, int w, uint8_t* rgb) {
    for (int x = 0; x < w; ++x) {
        const int Y = yRow[x];
        const int u = static_cast<int>(uvRow[(x >> 1) * 2]) - 128;
        const int v = static_cast<int>(uvRow[(x >> 1) * 2 + 1]) - 128;
        rgb[x * 3 + 0] = static_cast<uint8_t>(clamp255(Y + ((359 * v) >> 8)));
        rgb[x * 3 + 1] = static_cast<uint8_t>(clamp255(Y - ((88 * u + 183 * v) >> 8)));
        rgb[x * 3 + 2] = static_cast<uint8_t>(clamp255(Y + ((454 * u) >> 8)));
    }
}

}  // namespace

bool MediaStore::init(const std::string& root, std::string& err) {
    root_ = root;
    std::error_code ec;
    std::filesystem::create_directories(root_, ec);
    if (ec) {
        err = "无法创建存储目录 " + root_ + "：" + ec.message();
        return false;
    }
    return true;
}

std::string MediaStore::todayDir() const {
    char day[32];
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(day, sizeof(day), "%Y-%m-%d", &tm);
    return root_ + "/" + day;
}

std::string MediaStore::save(const FrameView& f, int quality, std::string& err) {
    if (!f.data || f.width <= 0 || f.height <= 0) {
        err = "空帧";
        return {};
    }
    const std::string dir = todayDir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        err = "建目录失败：" + ec.message();
        return {};
    }

    // 序号：扫目录里已有的 QD_ 文件，取最大值 +1
    int next = 1;
    for (auto& e : std::filesystem::directory_iterator(dir, ec)) {
        const std::string n = e.path().filename().string();
        if (n.rfind("QD_", 0) != 0) continue;
        try {
            next = std::max(next, std::stoi(n.substr(3, 4)) + 1);
        } catch (...) {
        }
    }
    char name[64];
    snprintf(name, sizeof(name), "QD_%04d.jpg", next);
    const std::string full = dir + "/" + name;

    jpeg_compress_struct cinfo{};
    QcJpegErr jerr{};
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = qcJpegErrorExit;

    unsigned char* outBuf = nullptr;
    unsigned long outSize = 0;

    if (setjmp(jerr.jb)) {
        jpeg_destroy_compress(&cinfo);
        if (outBuf) free(outBuf);
        err = "JPEG 编码失败";
        return {};
    }

    jpeg_create_compress(&cinfo);
    jpeg_mem_dest(&cinfo, &outBuf, &outSize);
    cinfo.image_width = f.width;
    cinfo.image_height = f.height;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    const uint8_t* yPlane = f.data;
    const uint8_t* uvPlane = f.data + static_cast<size_t>(f.stride) * f.height;
    std::vector<uint8_t> rgb(static_cast<size_t>(f.width) * 3);

    while (cinfo.next_scanline < cinfo.image_height) {
        const uint32_t row = cinfo.next_scanline;
        nv12RowToRgb(yPlane + static_cast<size_t>(row) * f.stride,
                     uvPlane + static_cast<size_t>(row / 2) * f.stride, f.width, rgb.data());
        JSAMPROW p = rgb.data();
        jpeg_write_scanlines(&cinfo, &p, 1);
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);

    std::ofstream ofs(full, std::ios::binary);
    if (!ofs) {
        free(outBuf);
        err = "写文件失败 " + full;
        return {};
    }
    ofs.write(reinterpret_cast<const char*>(outBuf), static_cast<std::streamsize>(outSize));
    ofs.close();
    free(outBuf);

    if (!ofs) {
        err = "写文件失败 " + full;
        return {};
    }
    return full;
}

std::vector<Photo> MediaStore::list(size_t max) const {
    std::vector<Photo> out;
    std::error_code ec;
    if (!std::filesystem::exists(root_, ec)) return out;

    for (auto it = std::filesystem::recursive_directory_iterator(root_, ec);
         it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file()) continue;
        if (it->path().extension() != ".jpg") continue;
        Photo p;
        p.path = it->path().string();
        p.name = it->path().filename().string();
        p.mtime = static_cast<long long>(it->last_write_time().time_since_epoch().count());
        out.push_back(std::move(p));
    }
    std::sort(out.begin(), out.end(), [](const Photo& a, const Photo& b) { return a.path > b.path; });
    if (out.size() > max) out.resize(max);
    return out;
}

bool MediaStore::remove(const std::string& path) {
    std::error_code ec;
    return std::filesystem::remove(path, ec);
}

long long MediaStore::freeMB() const {
    struct statvfs st{};
    if (statvfs(root_.c_str(), &st) != 0) return 0;
    return static_cast<long long>(st.f_bavail) * st.f_frsize / (1024 * 1024);
}

std::shared_ptr<DecodedImage> MediaStore::decodeJpeg(const std::string& path, int maxW, int maxH) {
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp) return nullptr;

    jpeg_decompress_struct dinfo{};
    QcJpegErr jerr{};
    dinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = qcJpegErrorExit;

    if (setjmp(jerr.jb)) {
        jpeg_destroy_decompress(&dinfo);
        fclose(fp);
        return nullptr;
    }

    jpeg_create_decompress(&dinfo);
    jpeg_stdio_src(&dinfo, fp);
    jpeg_read_header(&dinfo, TRUE);

    // 用 libjpeg 自带的 1/2、1/4、1/8 缩放，缩略图快很多
    dinfo.scale_num = 1;
    dinfo.scale_denom = 1;
    while (dinfo.image_width / (dinfo.scale_denom * 2) >= static_cast<unsigned>(maxW) &&
           dinfo.image_height / (dinfo.scale_denom * 2) >= static_cast<unsigned>(maxH) &&
           dinfo.scale_denom < 8) {
        dinfo.scale_denom *= 2;
    }
    dinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&dinfo);

    const int sw = static_cast<int>(dinfo.output_width);
    const int sh = static_cast<int>(dinfo.output_height);
    const int ch = dinfo.output_components;

    // 再按需最近邻缩到目标框内
    int dw = sw, dh = sh;
    if (sw > maxW || sh > maxH) {
        const double s = std::min(static_cast<double>(maxW) / sw, static_cast<double>(maxH) / sh);
        dw = std::max(1, static_cast<int>(sw * s));
        dh = std::max(1, static_cast<int>(sh * s));
    }

    auto img = std::make_shared<DecodedImage>();
    img->w = dw;
    img->h = dh;
    img->px.resize(static_cast<size_t>(dw) * dh);

    std::vector<uint8_t> row(static_cast<size_t>(sw) * ch);
    std::vector<int> xmap(static_cast<size_t>(dw));
    for (int i = 0; i < dw; ++i) xmap[i] = std::min(sw - 1, i * sw / dw);

    int lastSy = -1;
    while (dinfo.output_scanline < dinfo.output_height) {
        JSAMPROW p = row.data();
        jpeg_read_scanlines(&dinfo, &p, 1);
        const int sy = static_cast<int>(dinfo.output_scanline) - 1;
        const int dy = (dw == sw) ? sy : sy * dh / sh;
        if (dw == sw && dy == lastSy) continue;
        lastSy = dy;
        if (dy >= dh) continue;
        uint16_t* dst = img->px.data() + static_cast<size_t>(dy) * dw;
        for (int i = 0; i < dw; ++i) {
            const uint8_t* s = row.data() + static_cast<size_t>(xmap[i]) * ch;
            const int r = s[0];
            const int g = ch >= 3 ? s[1] : s[0];
            const int b = ch >= 3 ? s[2] : s[0];
            dst[i] = static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
    }

    jpeg_finish_decompress(&dinfo);
    jpeg_destroy_decompress(&dinfo);
    fclose(fp);
    return img;
}

}  // namespace qc
