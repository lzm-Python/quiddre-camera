// 按键输入：直接读 /dev/input/event*，不依赖 libinput
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace qc {

class KeyInput {
public:
    using Handler = std::function<void(int keycode)>;
    ~KeyInput() { stop(); }

    // dev 为空时自动挑选第一个能读到 EV_KEY 的节点
    bool start(const std::string& dev, Handler h, std::string& err);
    void stop();

private:
    void loop();
    static std::string autoDetect();

    int fd_ = -1;
    std::thread th_;
    std::atomic<bool> run_{false};
    Handler handler_;
};

}  // namespace qc
