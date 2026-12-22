// Quiddre Camera OS - 主界面实现
#include "ui/ui.h"

#include <linux/input-event-codes.h>
#include <time.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "ui/input_evdev.h"

#if LV_USE_FREETYPE
#  if __has_include("src/libs/freetype/lv_freetype.h")
#    include "src/libs/freetype/lv_freetype.h"
#    define QC_HAS_FT_HEADER 1
#  elif __has_include("lvgl/src/libs/freetype/lv_freetype.h")
#    include "lvgl/src/libs/freetype/lv_freetype.h"
#    define QC_HAS_FT_HEADER 1
#  endif
#endif

namespace qc {
namespace {

constexpr int kBarH = 96;
constexpr uint32_t kAccent = 0x16C79A;
constexpr uint32_t kBg = 0x0B0F14;

// 中文/英文兜底：字体加载不到就全走英文，绝不出现方框
inline const char* T(bool zh, const char* cn, const char* en) { return zh ? cn : en; }

uint32_t tickCb() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint32_t>(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

void flushCb(lv_display_t* d, const lv_area_t* area, uint8_t* px) {
    Ui::instance().flushDisplay(area->x1, area->y1, area->x2, area->y2, px);
    lv_display_flush_ready(d);
}

void onActionBtn(lv_event_t* e) {
    auto a = static_cast<Action>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    Ui::instance().handleAction(a);
}

void onThumb(lv_event_t* e) {
    auto idx = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    Ui::instance().openPhoto(idx);
}

lv_font_t* makeCjkFont(const std::string& path) {
#if defined(QC_HAS_FT_HEADER) && LV_USE_FREETYPE
    std::ifstream probe(path);
    if (!probe.good()) return nullptr;
    return lv_freetype_font_create(path.c_str(), LV_FREETYPE_FONT_RENDER_MODE_BITMAP, 22,
                                   LV_FREETYPE_FONT_STYLE_NORMAL);
#else
    (void)path;
    return nullptr;
#endif
}

lv_obj_t* makeButton(lv_obj_t* parent, const char* text, Action a, int w, int h) {
    lv_obj_t* btn = lv_button_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_add_event_cb(btn, onActionBtn, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(a)));
    lv_obj_t* lab = lv_label_create(btn);
    lv_label_set_text(lab, text);
    lv_obj_center(lab);
    return btn;
}

}  // namespace

Ui::~Ui() = default;

Ui& Ui::instance() {
    static Ui ui;
    return ui;
}

void Ui::openPhoto(size_t idx) { openViewer(idx); }

bool Ui::init(const Config& cfg, MediaStore* store, std::string& err) {
    cfg_ = cfg;
    store_ = store;
    jpegQuality_ = cfg.jpeg_quality;

    if (!disp_.open(cfg.fb_dev, err)) return false;

    lv_init();
    lv_tick_set_cb(tickCb);

    static uint8_t* drawBuf = nullptr;
    const size_t bufSize = static_cast<size_t>(disp_.width()) * 40 * 4;
    drawBuf = static_cast<uint8_t*>(malloc(bufSize));
    if (!drawBuf) {
        err = "LVGL 绘制缓冲分配失败";
        return false;
    }
    lvDisp_ = lv_display_create(disp_.width(), disp_.height());
    lv_display_set_buffers(lvDisp_, drawBuf, nullptr, bufSize, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(lvDisp_, flushCb);

    fontCjk_ = makeCjkFont(cfg.font_path);
    cjk_ = fontCjk_ != nullptr;

    buildLive();
    buildGallery();
    buildViewer();
    buildSettings();
    lv_screen_load(liveScr_);
    cur_ = Screen::Live;

    keys_ = std::make_unique<KeyInput>();
    std::string kerr;
    keys_->start(cfg.input_dev, [](int code) { Ui::instance().onKey(code); }, kerr);

    return true;
}

void Ui::buildLive() {
    liveScr_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(liveScr_, lv_color_hex(kBg), 0);
    lv_obj_set_style_bg_opa(liveScr_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(liveScr_, lv_color_white(), 0);
    if (fontCjk_) lv_obj_set_style_text_font(liveScr_, fontCjk_, 0);

    statusLab_ = lv_label_create(liveScr_);
    lv_label_set_text(statusLab_, "...");
    lv_obj_align(statusLab_, LV_ALIGN_TOP_LEFT, 14, 8);

    recomputeLiveArea();
    imgLive_ = lv_image_create(liveScr_);
    lv_image_set_src(imgLive_, &liveDsc_);
    lv_obj_set_size(imgLive_, liveW_, liveH_);
    lv_obj_align(imgLive_, LV_ALIGN_TOP_MID, 0, 30);

    lv_obj_t* bar = lv_obj_create(liveScr_);
    lv_obj_set_size(bar, disp_.width(), kBarH);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x12171D), 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    makeButton(bar, T(cjk_, "相册", "Album"), Action::Gallery, 110, 60);
    lv_obj_t* shutter = makeButton(bar, T(cjk_, "拍照", "Shoot"), Action::Shutter, 150, 72);
    lv_obj_set_style_bg_color(shutter, lv_color_hex(kAccent), 0);
    makeButton(bar, T(cjk_, "录像", "REC"), Action::Record, 110, 60);
    makeButton(bar, T(cjk_, "设置", "Setup"), Action::Settings, 110, 60);

    // 录像状态角标
    recLab_ = lv_label_create(liveScr_);
    lv_label_set_text(recLab_, "");
    lv_obj_set_style_bg_color(recLab_, lv_color_hex(0xD32F2F), 0);
    lv_obj_set_style_bg_opa(recLab_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(recLab_, lv_color_white(), 0);
    lv_obj_set_style_pad_all(recLab_, 6, 0);
    lv_obj_set_style_radius(recLab_, 6, 0);
    lv_obj_align(recLab_, LV_ALIGN_TOP_RIGHT, -14, 8);
    lv_obj_add_flag(recLab_, LV_OBJ_FLAG_HIDDEN);

    toastLab_ = lv_label_create(liveScr_);
    lv_label_set_text(toastLab_, "");
    lv_obj_set_style_bg_color(toastLab_, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(toastLab_, LV_OPA_70, 0);
    lv_obj_set_style_pad_all(toastLab_, 10, 0);
    lv_obj_set_style_radius(toastLab_, 8, 0);
    lv_obj_align(toastLab_, LV_ALIGN_BOTTOM_MID, 0, -(kBarH + 16));
    lv_obj_add_flag(toastLab_, LV_OBJ_FLAG_HIDDEN);
}

void Ui::recomputeLiveArea() {
    const int availW = disp_.width();
    const int availH = disp_.height() - kBarH - 40;
    liveW_ = availW & ~1;
    liveH_ = liveW_ * 9 / 16;
    if (liveH_ > availH) {
        liveH_ = availH & ~1;
        liveW_ = (liveH_ * 16 / 9) & ~1;
    }
    liveBuf_.assign(static_cast<size_t>(liveW_) * liveH_, 0);

    memset(&liveDsc_, 0, sizeof(liveDsc_));
    liveDsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    liveDsc_.header.cf = LV_COLOR_FORMAT_RGB565;
    liveDsc_.header.w = static_cast<uint32_t>(liveW_);
    liveDsc_.header.h = static_cast<uint32_t>(liveH_);
    liveDsc_.header.stride = static_cast<uint32_t>(liveW_ * 2);
    liveDsc_.data_size = static_cast<uint32_t>(liveBuf_.size() * 2);
    liveDsc_.data = reinterpret_cast<const uint8_t*>(liveBuf_.data());
}

void Ui::onFrame(const FrameView& f) {
    if (liveBuf_.empty() || !f.data) return;
    std::lock_guard<std::mutex> lk(frameMtx_);
    nv12_to_rgb565(f, liveBuf_.data(), liveW_, liveH_);
    frameDirty_.store(true);
}

void Ui::loopOnce() {
    if (frameDirty_.exchange(false) && imgLive_) lv_obj_invalidate(imgLive_);
    if (savedFlag_.exchange(false)) showToast(T(cjk_, "已保存", "saved"));

    std::vector<Action> pending;
    {
        std::lock_guard<std::mutex> lk(qMtx_);
        pending.swap(queue_);
    }
    for (auto a : pending) handleAction(a);

    const uint32_t now = lv_tick_get();
    if (now - lastStatus_ > 500) {
        updateStatus();
        lastStatus_ = now;
    }
    if (toastUntil_ && static_cast<int32_t>(now - toastUntil_) >= 0) {
        lv_obj_add_flag(toastLab_, LV_OBJ_FLAG_HIDDEN);
        toastUntil_ = 0;
    }
    lv_timer_handler();
}

void Ui::updateStatus() {
    const long long mb = store_ ? store_->freeMB() : 0;
    int temp = -1;
    {
        std::ifstream f("/sys/class/thermal/thermal_zone0/temp");
        int t = 0;
        if (f >> t) temp = t / 1000;
    }
    int batt = -1;
    for (const char* n : {"battery", "BAT0", "axp20x-battery"}) {
        std::ifstream f(std::string("/sys/class/power_supply/") + n + "/capacity");
        int c = 0;
        if (f >> c) {
            batt = c;
            break;
        }
    }
    char isob[16];
    if (iso_ > 0)
        snprintf(isob, sizeof(isob), "%d", iso_);
    else
        snprintf(isob, sizeof(isob), "AUTO");

    char tb[20] = "";
    if (temp >= 0) snprintf(tb, sizeof(tb), "  %dC", temp);
    char bb[16] = "";
    if (batt >= 0) snprintf(bb, sizeof(bb), "  %d%%", batt);

    char buf[160];
    snprintf(buf, sizeof(buf), "%lldMB%s%s   ISO %s   JPG %d", mb, tb, bb, isob, jpegQuality_);
    lv_label_set_text(statusLab_, buf);

    if (recording_ && recLab_) {
        char rb[24];
        snprintf(rb, sizeof(rb), "REC %02d:%02d", recSec_ / 60, recSec_ % 60);
        lv_label_set_text(recLab_, rb);
    }
}

void Ui::showToast(const std::string& text) {
    if (!toastLab_) return;
    lv_label_set_text(toastLab_, text.c_str());
    lv_obj_remove_flag(toastLab_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(toastLab_, LV_ALIGN_BOTTOM_MID, 0, -(kBarH + 16));
    toastUntil_ = lv_tick_get() + 1400;
}

void Ui::setRecording(bool on) {
    recording_ = on;
    if (!recLab_) return;
    if (on) {
        lv_label_set_text(recLab_, "REC 00:00");
        lv_obj_remove_flag(recLab_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(recLab_, LV_OBJ_FLAG_HIDDEN);
    }
}

void Ui::doShutter() {
    if (!cam_) {
        showToast(T(cjk_, "相机未就绪", "camera not ready"));
        return;
    }
    cam_->requestStill();
    showToast(T(cjk_, "拍摄中…", "capturing..."));
}

void Ui::postAction(Action a) {
    std::lock_guard<std::mutex> lk(qMtx_);
    queue_.push_back(a);
}

void Ui::handleAction(Action a) {
    switch (cur_) {
        case Screen::Live:
            if (a == Action::Shutter || a == Action::Ok) doShutter();
            else if (a == Action::Record) {
                if (recordToggle_) recordToggle_();
            } else if (a == Action::Gallery) {
                page_ = 0;
                fillGalleryPage();
                lv_screen_load(galleryScr_);
                cur_ = Screen::Gallery;
            } else if (a == Action::Settings) {
                refreshSettingsValues();
                lv_screen_load(settingsScr_);
                cur_ = Screen::Settings;
            }
            break;

        case Screen::Gallery:
            if (a == Action::Back) {
                lv_screen_load(liveScr_);
                cur_ = Screen::Live;
            } else if (a == Action::Left) {
                if (page_ > 0) {
                    --page_;
                    fillGalleryPage();
                }
            } else if (a == Action::Right) {
                ++page_;
                fillGalleryPage();
            }
            break;

        case Screen::Viewer:
        case Screen::Settings:
            if (a == Action::Back) {
                if (cur_ == Screen::Viewer) {
                    lv_screen_load(galleryScr_);
                    cur_ = Screen::Gallery;
                } else {
                    lv_screen_load(liveScr_);
                    cur_ = Screen::Live;
                }
            }
            break;
    }
}

void Ui::onKey(int code) {
    switch (code) {
        case KEY_ENTER:
        case KEY_KPENTER:
        case KEY_SPACE:
            postAction(Action::Ok);
            break;
        case KEY_ESC:
        case KEY_BACKSPACE:
            postAction(Action::Back);
            break;
        case KEY_LEFT:
            postAction(Action::Left);
            break;
        case KEY_RIGHT:
            postAction(Action::Right);
            break;
        case KEY_UP:
            postAction(Action::Up);
            break;
        case KEY_DOWN:
            postAction(Action::Down);
            break;
        case KEY_P:
            postAction(Action::Gallery);
            break;
        case KEY_S:
            postAction(Action::Settings);
            break;
        case KEY_C:
            postAction(Action::Shutter);
            break;
        case KEY_R:
            postAction(Action::Record);
            break;
        default:
            break;
    }
}

// ---------------- 相册 ----------------

void Ui::buildGallery() {
    galleryScr_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(galleryScr_, lv_color_hex(kBg), 0);
    lv_obj_set_style_bg_opa(galleryScr_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(galleryScr_, lv_color_white(), 0);
    if (fontCjk_) lv_obj_set_style_text_font(galleryScr_, fontCjk_, 0);

    lv_obj_t* title = lv_label_create(galleryScr_);
    lv_label_set_text(title, T(cjk_, "相册", "Album"));
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 16, 12);

    pageLab_ = lv_label_create(galleryScr_);
    lv_label_set_text(pageLab_, "1/1");
    lv_obj_align(pageLab_, LV_ALIGN_TOP_RIGHT, -16, 12);

    grid_ = lv_obj_create(galleryScr_);
    lv_obj_set_size(grid_, disp_.width() - 24, disp_.height() - 150);
    lv_obj_align(grid_, LV_ALIGN_TOP_MID, 0, 52);
    lv_obj_set_style_bg_opa(grid_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid_, 0, 0);
    lv_obj_set_flex_flow(grid_, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_all(grid_, 6, 0);
    lv_obj_set_style_pad_gap(grid_, 8, 0);

    lv_obj_t* back = makeButton(galleryScr_, T(cjk_, "返回", "Back"), Action::Back, 100, 56);
    lv_obj_align(back, LV_ALIGN_BOTTOM_LEFT, 26, -18);
    lv_obj_t* left = makeButton(galleryScr_, "<", Action::Left, 76, 56);
    lv_obj_align(left, LV_ALIGN_BOTTOM_MID, -60, -18);
    lv_obj_t* right = makeButton(galleryScr_, ">", Action::Right, 76, 56);
    lv_obj_align(right, LV_ALIGN_BOTTOM_MID, 60, -18);
}

void Ui::fillGalleryPage() {
    if (!grid_ || !store_) return;
    lv_obj_clean(grid_);
    thumbs_.clear();
    dscs_.clear();

    curPhotos_ = store_->list();
    const size_t perPage = 12;
    const size_t pages = (curPhotos_.size() + perPage - 1) / perPage;
    if (pages == 0) {
        page_ = 0;
        lv_label_set_text(pageLab_, "0/0");
        return;
    }
    if (page_ >= pages) page_ = pages - 1;
    lv_label_set_text_fmt(pageLab_, "%zu/%zu", page_ + 1, pages);

    const int cellW = (disp_.width() - 60) / 4;
    const int cellH = cellW * 3 / 4;

    for (size_t i = page_ * perPage; i < curPhotos_.size() && i < (page_ + 1) * perPage; ++i) {
        auto img = MediaStore::decodeJpeg(curPhotos_[i].path, cellW - 12, cellH - 12);

        lv_obj_t* cell = lv_button_create(grid_);
        lv_obj_set_size(cell, cellW, cellH);
        lv_obj_set_style_pad_all(cell, 0, 0);
        lv_obj_set_style_bg_color(cell, lv_color_hex(0x1A2028), 0);
        lv_obj_add_event_cb(cell, onThumb, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<uintptr_t>(i)));

        if (img && !img->px.empty()) {
            auto dsc = std::make_unique<lv_image_dsc_t>();
            memset(dsc.get(), 0, sizeof(lv_image_dsc_t));
            dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
            dsc->header.cf = LV_COLOR_FORMAT_RGB565;
            dsc->header.w = static_cast<uint32_t>(img->w);
            dsc->header.h = static_cast<uint32_t>(img->h);
            dsc->header.stride = static_cast<uint32_t>(img->w * 2);
            dsc->data_size = static_cast<uint32_t>(img->px.size() * 2);
            dsc->data = reinterpret_cast<const uint8_t*>(img->px.data());

            lv_obj_t* im = lv_image_create(cell);
            lv_image_set_src(im, dsc.get());
            lv_obj_center(im);

            thumbs_.push_back(img);
            dscs_.push_back(std::move(dsc));
        }
    }
}

void Ui::buildViewer() {
    viewerScr_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(viewerScr_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(viewerScr_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(viewerScr_, lv_color_white(), 0);
    if (fontCjk_) lv_obj_set_style_text_font(viewerScr_, fontCjk_, 0);

    viewerImg_ = lv_image_create(viewerScr_);
    lv_obj_center(viewerImg_);

    viewerName_ = lv_label_create(viewerScr_);
    lv_label_set_text(viewerName_, "");
    lv_obj_align(viewerName_, LV_ALIGN_BOTTOM_LEFT, 16, -10);
}

void Ui::openViewer(size_t idx) {
    if (idx >= curPhotos_.size()) return;
    auto img = MediaStore::decodeJpeg(curPhotos_[idx].path, disp_.width(), disp_.height() - 60);
    if (!img || img->px.empty()) return;

    viewerBuf_ = img->px;
    memset(&viewerDsc_, 0, sizeof(viewerDsc_));
    viewerDsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    viewerDsc_.header.cf = LV_COLOR_FORMAT_RGB565;
    viewerDsc_.header.w = static_cast<uint32_t>(img->w);
    viewerDsc_.header.h = static_cast<uint32_t>(img->h);
    viewerDsc_.header.stride = static_cast<uint32_t>(img->w * 2);
    viewerDsc_.data_size = static_cast<uint32_t>(viewerBuf_.size() * 2);
    viewerDsc_.data = reinterpret_cast<const uint8_t*>(viewerBuf_.data());

    lv_image_set_src(viewerImg_, &viewerDsc_);
    lv_obj_center(viewerImg_);
    lv_label_set_text(viewerName_, curPhotos_[idx].name.c_str());
    lv_screen_load(viewerScr_);
    cur_ = Screen::Viewer;
}

// ---------------- 设置 ----------------

void Ui::buildSettings() {
    settingsScr_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(settingsScr_, lv_color_hex(kBg), 0);
    lv_obj_set_style_bg_opa(settingsScr_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(settingsScr_, lv_color_white(), 0);
    if (fontCjk_) lv_obj_set_style_text_font(settingsScr_, fontCjk_, 0);

    lv_obj_t* title = lv_label_create(settingsScr_);
    lv_label_set_text(title, T(cjk_, "设置", "Settings"));
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 16, 12);

    const char* names[4] = {
        T(cjk_, "分辨率", "Resolution"),
        T(cjk_, "JPG 质量", "JPG quality"),
        T(cjk_, "ISO", "ISO"),
        T(cjk_, "白平衡", "White balance"),
    };

    for (int i = 0; i < 4; ++i) {
        lv_obj_t* row = lv_obj_create(settingsScr_);
        lv_obj_set_size(row, disp_.width() - 40, 78);
        lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 60 + i * 86);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x1A2028), 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 10, 0);

        lv_obj_t* name = lv_label_create(row);
        lv_label_set_text(name, names[i]);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 14, 0);

        rowVal_[i] = lv_label_create(row);
        lv_label_set_text(rowVal_[i], "-");
        lv_obj_align(rowVal_[i], LV_ALIGN_CENTER, 40, 0);

        lv_obj_t* minus = lv_button_create(row);
        lv_obj_set_size(minus, 54, 54);
        lv_obj_align(minus, LV_ALIGN_RIGHT_MID, -80, 0);
        lv_obj_t* ml = lv_label_create(minus);
        lv_label_set_text(ml, "-");
        lv_obj_center(ml);
        lv_obj_add_event_cb(minus, [](lv_event_t* e) {
            const int row = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
            Ui::instance().applySettingsRow(row, -1);
        }, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(i)));

        lv_obj_t* plus = lv_button_create(row);
        lv_obj_set_size(plus, 54, 54);
        lv_obj_align(plus, LV_ALIGN_RIGHT_MID, -14, 0);
        lv_obj_t* pl = lv_label_create(plus);
        lv_label_set_text(pl, "+");
        lv_obj_center(pl);
        lv_obj_add_event_cb(plus, [](lv_event_t* e) {
            const int row = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
            Ui::instance().applySettingsRow(row, +1);
        }, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    }

    lv_obj_t* back = makeButton(settingsScr_, T(cjk_, "返回", "Back"), Action::Back, 110, 56);
    lv_obj_align(back, LV_ALIGN_BOTTOM_LEFT, 26, -18);

    refreshSettingsValues();
}

void Ui::refreshSettingsValues() {
    static const int presets[3][2] = {{2592, 1944}, {1920, 1080}, {640, 480}};
    static const int isos[5] = {0, 100, 200, 400, 800};
    static const char* awbsCn[6] = {"自动", "日光", "阴天", "白炽灯", "荧光灯", "室内"};
    static const char* awbsEn[6] = {"auto", "daylight", "cloudy", "tungsten", "fluorescent", "indoor"};

    if (!rowVal_[0]) return;
    lv_label_set_text_fmt(rowVal_[0], "%dx%d", presets[stillPreset_][0], presets[stillPreset_][1]);
    lv_label_set_text_fmt(rowVal_[1], "%d", jpegQuality_);
    if (iso_ == 0)
        lv_label_set_text(rowVal_[2], T(cjk_, "自动", "auto"));
    else
        lv_label_set_text_fmt(rowVal_[2], "%d", iso_);
    lv_label_set_text(rowVal_[3], T(cjk_, awbsCn[awb_], awbsEn[awb_]));
}

void Ui::applySettingsRow(int row, int delta) {
    switch (row) {
        case 0: {
            stillPreset_ = (stillPreset_ + delta + 3) % 3;
            showToast(T(cjk_, "分辨率下次启动生效", "resolution on next boot"));
            break;
        }
        case 1: {
            jpegQuality_ += delta * 5;
            if (jpegQuality_ < 60) jpegQuality_ = 60;
            if (jpegQuality_ > 95) jpegQuality_ = 95;
            break;
        }
        case 2: {
            static const int isos[5] = {0, 100, 200, 400, 800};
            int idx = 0;
            for (int i = 0; i < 5; ++i)
                if (isos[i] == iso_) idx = i;
            idx = (idx + delta + 5) % 5;
            iso_ = isos[idx];
            if (cam_) cam_->setIso(iso_);
            break;
        }
        case 3: {
            awb_ = (awb_ + delta + 6) % 6;
            if (cam_) cam_->setAwb(awb_);
            break;
        }
        default:
            break;
    }
    refreshSettingsValues();
}

void Ui::flushDisplay(int x1, int y1, int x2, int y2, const uint8_t* px) {
    const int stride = (x2 - x1 + 1) * 4;
    disp_.blit(x1, y1, x2 + 1, y2 + 1, px, stride);
}

}  // namespace qc
