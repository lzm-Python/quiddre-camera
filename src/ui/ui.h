// Quiddre Camera OS - 界面层（LVGL 9）
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "cam/camera_backend.h"
#include "core/config.h"
#include "lvgl.h"
#include "store/media_store.h"
#include "ui/fbdev.h"

namespace qc {

class KeyInput;

enum class Action { Shutter, Back, Up, Down, Left, Right, Ok, Gallery, Settings, Record };

class Ui {
public:
    ~Ui();
    static Ui& instance();

    int jpegQuality() const { return jpegQuality_; }
    void openPhoto(size_t idx);

    bool init(const Config& cfg, MediaStore* store, std::string& err);
    void attachCamera(CameraBackend* cam) { cam_ = cam; }

    void onFrame(const FrameView& f);        // 相机线程调用
    void handleAction(Action a);             // 只在 UI 线程调用
    void postAction(Action a);               // 其它线程投递
    void loopOnce();
    void notifySaved() { savedFlag_.store(true); }

    // 录像：界面只管发请求和显示状态，真正的开始/停止由外面接
    void setRecordToggle(std::function<void()> cb) { recordToggle_ = std::move(cb); }
    void setRecording(bool on);
    void setRecordSeconds(int s) { recSec_ = s; }
    bool recording() const { return recording_; }
    void flushDisplay(int x1, int y1, int x2, int y2, const uint8_t* px);

    bool cjk() const { return cjk_; }

private:
    enum class Screen { Live, Gallery, Viewer, Settings };

    void buildLive();
    void buildGallery();
    void buildViewer();
    void buildSettings();
    void recomputeLiveArea();
    void updateStatus();
    void doShutter();
    void showToast(const std::string& text);
    void fillGalleryPage();
    void openViewer(size_t idx);
    void onKey(int code);
    void applySettingsRow(int row, int delta);
    void refreshSettingsValues();

    Config cfg_;
    MediaStore* store_ = nullptr;
    CameraBackend* cam_ = nullptr;

    Display disp_;
    lv_display_t* lvDisp_ = nullptr;
    std::unique_ptr<KeyInput> keys_;
    lv_font_t* fontCjk_ = nullptr;
    bool cjk_ = false;

    // 取景
    lv_obj_t* liveScr_ = nullptr;
    lv_obj_t* imgLive_ = nullptr;
    lv_image_dsc_t liveDsc_{};
    std::vector<uint16_t> liveBuf_;
    int liveW_ = 0;
    int liveH_ = 0;
    std::mutex frameMtx_;
    std::atomic<bool> frameDirty_{false};

    lv_obj_t* statusLab_ = nullptr;
    lv_obj_t* toastLab_ = nullptr;
    lv_obj_t* recLab_ = nullptr;

    // 相册
    lv_obj_t* galleryScr_ = nullptr;
    lv_obj_t* grid_ = nullptr;
    lv_obj_t* pageLab_ = nullptr;
    std::vector<Photo> curPhotos_;
    std::vector<std::shared_ptr<DecodedImage>> thumbs_;
    std::vector<std::unique_ptr<lv_image_dsc_t>> dscs_;
    size_t page_ = 0;

    // 单张查看
    lv_obj_t* viewerScr_ = nullptr;
    lv_obj_t* viewerImg_ = nullptr;
    lv_obj_t* viewerName_ = nullptr;
    lv_image_dsc_t viewerDsc_{};
    std::vector<uint16_t> viewerBuf_;

    // 设置
    lv_obj_t* settingsScr_ = nullptr;
    lv_obj_t* rowVal_[4] = {nullptr, nullptr, nullptr, nullptr};

    // 状态
    Screen cur_ = Screen::Live;
    std::atomic<bool> shutterReq_{false};
    std::atomic<bool> savedFlag_{false};
    uint32_t lastStatus_ = 0;
    uint32_t toastUntil_ = 0;
    int jpegQuality_ = 88;
    int iso_ = 0;
    int awb_ = 0;
    int stillPreset_ = 0;

    std::function<void()> recordToggle_;
    bool recording_ = false;
    int recSec_ = 0;

    std::mutex qMtx_;
    std::vector<Action> queue_;
};

}  // namespace qc
