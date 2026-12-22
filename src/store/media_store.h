// 存储层：NV12 存 JPEG、列相册、解 JPEG 给界面用
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "cam/camera_backend.h"

namespace qc {

struct Photo {
    std::string path;
    std::string name;
    long long mtime = 0;
};

struct DecodedImage {
    int w = 0;
    int h = 0;
    std::vector<uint16_t> px;  // RGB565
};

class MediaStore {
public:
    bool init(const std::string& root, std::string& err);

    // 把一帧 NV12 存成 JPEG，返回文件路径；失败返回空
    std::string save(const FrameView& f, int quality, std::string& err);

    // 新到旧
    std::vector<Photo> list(size_t max = 500) const;

    bool remove(const std::string& path);
    long long freeMB() const;

    const std::string& root() const { return root_; }

    // 按最长边缩放解码，给缩略图和全屏查看共用
    static std::shared_ptr<DecodedImage> decodeJpeg(const std::string& path, int maxW, int maxH);

private:
    std::string todayDir() const;
    std::string root_;
    int seq_ = 0;
};

}  // namespace qc
