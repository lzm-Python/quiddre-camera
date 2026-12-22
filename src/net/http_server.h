// 内置网页服务：手机连上热点打开浏览器就能看照片、按快门
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace qc {

class MediaStore;

class HttpServer {
public:
    ~HttpServer() { stop(); }

    bool start(int port, MediaStore* store, std::function<void()> onShutter, std::string& err);
    void stop();

private:
    void loop();
    void handle(int fd);

    MediaStore* store_ = nullptr;
    std::function<void()> shutter_;
    int listenFd_ = -1;
    std::atomic<bool> run_{false};
    std::thread th_;
};

}  // namespace qc
