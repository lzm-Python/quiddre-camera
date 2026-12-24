// Quiddre Camera OS - 配置读取（header-only）
#pragma once

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>

namespace qc {

inline std::string qc_trim(std::string s) {
    auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

struct Config {
    // 相机
    std::string backend = "auto";   // auto | libcamera | v4l2
    int preview_w = 1280;
    int preview_h = 720;
    int still_w = 2592;
    int still_h = 1944;
    int jpeg_quality = 88;
    std::string v4l2_dev = "/dev/video0";

    // 录像（阶段二）：libcamera 第三路 video 流 + 硬件 H.264 编码
    bool record_enable = true;
    int video_w = 1920;
    int video_h = 1080;
    int video_fps = 30;
    int video_bitrate = 8000000;
    int video_gop = 0;                        // 0 = 按 fps 算
    std::string encoder_dev = "/dev/video11";
    std::string record_container = "mp4";     // mp4 | qiveo

    // 存储
    std::string media_root = "/media/DCIM";

    // 界面
    std::string fb_dev = "/dev/fb0";
    std::string input_dev = "";
    std::string touch_dev = "";
    std::string font_path = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc";

    // 网络
    int http_port = 8080;
    bool wifi_ap = false;
    std::string ap_ssid = "Quiddre-Cam";
    std::string ap_pass = "quiddrecam2026";

    std::string version = "0.2.1";

    static Config load(const std::string& path) {
        Config c;
        std::ifstream f(path);
        std::string line;
        while (std::getline(f, line)) {
            line = qc_trim(line);
            if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = qc_trim(line.substr(0, eq));
            std::string v = qc_trim(line.substr(eq + 1));
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
            if (v.empty()) continue;
            try {
                if (k == "backend") c.backend = v;
                else if (k == "preview_w") c.preview_w = std::stoi(v);
                else if (k == "preview_h") c.preview_h = std::stoi(v);
                else if (k == "still_w") c.still_w = std::stoi(v);
                else if (k == "still_h") c.still_h = std::stoi(v);
                else if (k == "jpeg_quality") c.jpeg_quality = std::stoi(v);
                else if (k == "v4l2_dev") c.v4l2_dev = v;
                else if (k == "record_enable") c.record_enable = (v == "1" || v == "true" || v == "on");
                else if (k == "video_w") c.video_w = std::stoi(v);
                else if (k == "video_h") c.video_h = std::stoi(v);
                else if (k == "video_fps") c.video_fps = std::stoi(v);
                else if (k == "video_bitrate") c.video_bitrate = std::stoi(v);
                else if (k == "video_gop") c.video_gop = std::stoi(v);
                else if (k == "encoder_dev") c.encoder_dev = v;
                else if (k == "record_container") c.record_container = v;
                else if (k == "media_root") c.media_root = v;
                else if (k == "fb_dev") c.fb_dev = v;
                else if (k == "input_dev") c.input_dev = v;
                else if (k == "touch_dev") c.touch_dev = v;
                else if (k == "font_path") c.font_path = v;
                else if (k == "http_port") c.http_port = std::stoi(v);
                else if (k == "wifi_ap") c.wifi_ap = (v == "1" || v == "true" || v == "on");
                else if (k == "ap_ssid") c.ap_ssid = v;
                else if (k == "ap_pass") c.ap_pass = v;
            } catch (...) {
                // 配置项写坏了就忽略，不让相机起不来
            }
        }
        return c;
    }
};

}  // namespace qc
