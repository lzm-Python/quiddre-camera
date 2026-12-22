#pragma once

#include <cstdlib>
#include <fstream>
#include <string>

namespace qc {

struct Config {
    std::string backend = "auto";
    int previewW = 1280;
    int previewH = 720;
    int stillW = 2592;
    int stillH = 1944;
    int jpegQuality = 88;
    int fbIndex = 0;
    std::string v4l2Dev = "/dev/video0";
    std::string mediaRoot = "/media/DCIM";
    std::string fbDev = "/dev/fb0";
    std::string inputDev;
    std::string touchDev;
    std::string fontPath = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc";
    int httpPort = 8080;
    bool wifiAp = false;
    std::string apSsid = "Quiddre-Cam";
    std::string apPass = "quiddrecam2026";
};

inline std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// 极简 ini：只认 key = value，节名忽略
inline bool loadConfig(const std::string& path, Config& c, std::string& err) {
    std::ifstream f(path);
    if (!f) {
        err = "配置文件打不开：" + path;
        return false;
    }
    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq));
        const std::string v = trim(line.substr(eq + 1));
        if (k == "backend") c.backend = v;
        else if (k == "preview_w") c.previewW = std::atoi(v.c_str());
        else if (k == "preview_h") c.previewH = std::atoi(v.c_str());
        else if (k == "still_w") c.stillW = std::atoi(v.c_str());
        else if (k == "still_h") c.stillH = std::atoi(v.c_str());
        else if (k == "jpeg_quality") c.jpegQuality = std::atoi(v.c_str());
        else if (k == "v4l2_dev") c.v4l2Dev = v;
        else if (k == "media_root") c.mediaRoot = v;
        else if (k == "fb_dev") c.fbDev = v;
        else if (k == "input_dev") c.inputDev = v;
        else if (k == "touch_dev") c.touchDev = v;
        else if (k == "font_path") c.fontPath = v;
        else if (k == "http_port") c.httpPort = std::atoi(v.c_str());
        else if (k == "wifi_ap") c.wifiAp = (v == "1" || v == "true" || v == "yes");
        else if (k == "ap_ssid") c.apSsid = v;
        else if (k == "ap_pass") c.apPass = v;
    }
    if (c.jpegQuality < 30) c.jpegQuality = 30;
    if (c.jpegQuality > 100) c.jpegQuality = 100;
    return true;
}

}  // namespace qc
