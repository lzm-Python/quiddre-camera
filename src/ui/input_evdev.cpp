#include "ui/input_evdev.h"

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstring>
#include <filesystem>
#include <system_error>

namespace qc {

std::string KeyInput::autoDetect() {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (auto& e : fs::directory_iterator("/dev/input", ec)) {
        const std::string p = e.path().string();
        if (p.find("event") == std::string::npos) continue;
        const int fd = ::open(p.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned long keys[16] = {0};  // 1024 位，足够覆盖 KEY_MAX(767)
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) >= 0) {
            // 有回车键或拍照键就当输入设备
            const bool hasEnter = keys[KEY_ENTER / (8 * sizeof(unsigned long))] &
                                  (1UL << (KEY_ENTER % (8 * sizeof(unsigned long))));
            if (hasEnter) {
                ::close(fd);
                return p;
            }
        }
        ::close(fd);
    }
    return "";
}

bool KeyInput::start(const std::string& dev, Handler h, std::string& err) {
    handler_ = std::move(h);
    std::string path = dev;
    if (path.empty()) path = autoDetect();
    if (path.empty()) {
        err = "没找到可用的输入设备";
        return false;
    }
    fd_ = ::open(path.c_str(), O_RDONLY);
    if (fd_ < 0) {
        err = "打不开输入设备 " + path;
        return false;
    }
    run_.store(true);
    th_ = std::thread([this] { loop(); });
    return true;
}

void KeyInput::stop() {
    run_.store(false);
    if (th_.joinable()) th_.join();
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

void KeyInput::loop() {
    input_event ev{};
    while (run_.load()) {
        const ssize_t n = ::read(fd_, &ev, sizeof(ev));
        if (n == sizeof(ev)) {
            if (ev.type == EV_KEY && ev.value == 1 && handler_) handler_(ev.code);
        } else {
            usleep(8000);
        }
    }
}

}  // namespace qc
