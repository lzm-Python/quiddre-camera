// Quiddre Camera OS - 录像会话实现
#include "store/recorder.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>

namespace qc {
namespace fs = std::filesystem;

Recorder::~Recorder() { stop(); }

std::string Recorder::makePath(const std::string& root, const std::string& ext) {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
    localtime_r(&t, &tmv);
    char day[16] = {0};
    std::strftime(day, sizeof(day), "%Y-%m-%d", &tmv);

    const fs::path dir = fs::path(root) / "VIDEO" / day;
    std::error_code ec;
    fs::create_directories(dir, ec);

    int n = 1;
    for (;;) {
        char name[32] = {0};
        std::snprintf(name, sizeof(name), "QV_%04d.", n);
        const fs::path p = dir / (std::string(name) + ext);
        if (!fs::exists(p, ec)) return p.string();
        ++n;
        if (n > 9999) break;
    }
    return (dir / ("QV_9999." + ext)).string();
}

bool Recorder::start(const Config& cfg, int width, int height, std::string& err) {
    if (active_.load()) {
        err = "已经在录了";
        return false;
    }
    fps_ = cfg.video_fps > 0 ? cfg.video_fps : 30;

    const std::string ext = (cfg.record_container == "qiveo") ? "qiveo" : "mp4";
    file_ = makePath(cfg.media_root, ext);

    mux_ = (ext == "qiveo") ? make_qiveo_muxer() : make_mp4_muxer();
    if (!mux_->open(file_, width, height, fps_, err)) {
        mux_.reset();
        file_.clear();
        return false;
    }

    if (!enc_.open(cfg, width, height, err)) {
        mux_->close(err);
        mux_.reset();
        std::remove(file_.c_str());
        file_.clear();
        return false;
    }

    err_.clear();
    enc_.setSink([this](const uint8_t* d, size_t n, bool key, uint64_t) {
        if (!mux_) return;
        std::string e;
        if (!mux_->write(d, n, key, e)) err_ = e;
    });

    {
        std::lock_guard<std::mutex> lk(m_);
        jobs_.clear();
        run_ = true;
    }
    active_.store(true);
    t0_ = std::chrono::steady_clock::now();
    th_ = std::thread([this] { loop(); });
    return true;
}

void Recorder::push(const FrameView& f) {
    if (!active_.load() || !f.data) return;
    Job j;
    j.w = f.width;
    j.h = f.height;
    j.stride = f.stride > 0 ? f.stride : f.width;
    const size_t y = static_cast<size_t>(j.stride) * static_cast<size_t>(j.h);
    j.buf.resize(y + y / 2);
    std::memcpy(j.buf.data(), f.data, y);
    std::memcpy(j.buf.data() + y, f.data + y, y / 2);

    {
        std::lock_guard<std::mutex> lk(m_);
        if (jobs_.size() > 3) jobs_.pop_front();  // 编码跟不上就丢老帧，别把内存吃光
        jobs_.push_back(std::move(j));
    }
    cv_.notify_one();
}

void Recorder::loop() {
    for (;;) {
        Job j;
        {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [this] { return !run_ || !jobs_.empty(); });
            if (jobs_.empty() && !run_) break;
            j = std::move(jobs_.front());
            jobs_.pop_front();
        }
        FrameView fv;
        fv.data = j.buf.data();
        fv.width = j.w;
        fv.height = j.h;
        fv.stride = j.stride;
        std::string e;
        if (!enc_.push(fv, e)) {
            err_ = e;
            break;
        }
    }

    enc_.flush();
    enc_.close();
    if (mux_) {
        std::string e;
        if (!mux_->close(e)) err_ = e;
        mux_.reset();
    }
    active_.store(false);
}

void Recorder::stop() {
    if (!th_.joinable()) {
        active_.store(false);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(m_);
        run_ = false;
    }
    cv_.notify_all();
    th_.join();
    active_.store(false);
}

int Recorder::seconds() const {
    if (!active_.load()) return 0;
    const auto d = std::chrono::steady_clock::now() - t0_;
    return static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(d).count());
}

std::string Recorder::lastFile() const { return file_; }

std::string Recorder::lastError() const { return err_; }

}  // namespace qc
