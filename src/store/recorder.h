// Quiddre Camera OS - 录像会话
// 相机线程只把帧拷进队列，编码 + 封装在独立线程里做，不拖预览。
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "cam/camera_backend.h"
#include "cam/h264_encoder.h"
#include "core/config.h"
#include "store/muxer.h"

namespace qc {

class Recorder {
public:
    ~Recorder();

    bool start(const Config& cfg, int width, int height, std::string& err);
    void push(const FrameView& f);  // 相机线程调用
    void stop();

    bool active() const { return active_.load(); }
    int seconds() const;
    std::string lastFile() const;
    std::string lastError() const;

private:
    struct Job {
        std::vector<uint8_t> buf;
        int w = 0;
        int h = 0;
        int stride = 0;
    };

    void loop();
    static std::string makePath(const std::string& root, const std::string& ext);

    H264Encoder enc_;
    std::unique_ptr<Muxer> mux_;
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    bool run_ = false;

    std::atomic<bool> active_{false};
    std::string file_;
    std::string err_;
    std::chrono::steady_clock::time_point t0_{};
    int fps_ = 30;
};

}  // namespace qc
