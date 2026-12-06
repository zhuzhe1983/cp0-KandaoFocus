#include "kf_ui.h"

#include "compat/input_keys.h"
#include "font_policy.h"
#include "kf_image.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

namespace kfocus {
namespace {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;
constexpr int kHeaderH = 22;
constexpr int kQuickBarH = 23;
constexpr int kHintBarH = 20;
constexpr uint64_t kLongEscMs = 850;

// Exact CardputerZero framebuffer-local centers aligned over physical keys 4/5/6/7/8
constexpr int kQuickSlotCenters[5] = {48, 104, 160, 216, 272};
constexpr int kQuickLaneW = 54;

// Camera Monitor Dark Palette
constexpr uint32_t kColBg        = 0x0F1216;
constexpr uint32_t kColHeader    = 0x161B22;
constexpr uint32_t kColSurface   = 0x1C222B;
constexpr uint32_t kColCardFocus = 0x1D2D3E;
constexpr uint32_t kColBorder    = 0x2B3340;
constexpr uint32_t kColCyan      = 0x29A8FF;  // Focus Reticle Cyan
constexpr uint32_t kColAmber     = 0xFF8A2B;  // Active PTZ / Warning Amber
constexpr uint32_t kColOk        = 0x35B56B;  // Connected / AI Active Green
constexpr uint32_t kColDanger    = 0xE5484D;  // Emergency STOP / Error Red
constexpr uint32_t kColText      = 0xF3F6FA;
constexpr uint32_t kColMuted     = 0x94A0B2;
constexpr uint32_t kColFaint     = 0x5E6A7A;
constexpr uint32_t kColBarBg     = 0x141920;

bool read_file_bytes(const std::string &path, std::vector<unsigned char> &out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > 32 * 1024 * 1024) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(ifs.read(reinterpret_cast<char *>(out.data()), sz));
}

std::string env_str(const char *name) {
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

void reset_box(lv_obj_t *obj) {
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
}

bool is_nav_up(const struct key_item &it) {
    return it.key_code == KEY_UP || it.key_code == KEY_F || it.utf8[0] == 'f' || it.utf8[0] == 'F';
}
bool is_nav_down(const struct key_item &it) {
    return it.key_code == KEY_DOWN || it.key_code == KEY_X || it.utf8[0] == 'x' || it.utf8[0] == 'X';
}
bool is_nav_left(const struct key_item &it) {
    return it.key_code == KEY_LEFT || it.key_code == KEY_Z || it.utf8[0] == 'z' || it.utf8[0] == 'Z';
}
bool is_nav_right(const struct key_item &it) {
    return it.key_code == KEY_RIGHT || it.key_code == KEY_C || it.utf8[0] == 'c' || it.utf8[0] == 'C';
}
bool is_enter_key(const struct key_item &it) {
    return it.key_code == KEY_ENTER || it.key_code == KEY_KPENTER ||
           it.codepoint == '\r' || it.codepoint == '\n' || it.codepoint == LV_KEY_ENTER;
}
int quick_slot_for_key(const struct key_item &it) {
    if (it.key_code == KEY_4 || (it.utf8[0] == '4' && it.utf8[1] == '\0')) return 0;
    if (it.key_code == KEY_5 || (it.utf8[0] == '5' && it.utf8[1] == '\0')) return 1;
    if (it.key_code == KEY_6 || (it.utf8[0] == '6' && it.utf8[1] == '\0')) return 2;
    if (it.key_code == KEY_7 || (it.utf8[0] == '7' && it.utf8[1] == '\0')) return 3;
    if (it.key_code == KEY_8 || (it.utf8[0] == '8' && it.utf8[1] == '\0')) return 4;
    return -1;
}
bool is_printable_utf8(const struct key_item &it) {
    if (it.utf8[0] == '\0') return false;
    unsigned char b0 = static_cast<unsigned char>(it.utf8[0]);
    return b0 >= 32 && b0 != 127;
}

std::string format_duration_uptime(uint64_t ms) {
    uint64_t sec = ms / 1000;
    uint64_t h = sec / 3600;
    uint64_t m = (sec % 3600) / 60;
    uint64_t s = sec % 60;
    char buf[32];
    if (h > 0) std::snprintf(buf, sizeof(buf), "%lluh%02llum%02llus",
                             static_cast<unsigned long long>(h),
                             static_cast<unsigned long long>(m),
                             static_cast<unsigned long long>(s));
    else std::snprintf(buf, sizeof(buf), "%llum%02llus",
                       static_cast<unsigned long long>(m),
                       static_cast<unsigned long long>(s));
    return buf;
}

}  // namespace

uint64_t KandaoFocusApp::now_ms() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}

KandaoFocusApp::KandaoFocusApp(FocusController &controller, std::string exe_dir)
    : ctrl_(controller), exe_dir_(std::move(exe_dir)) {}

KandaoFocusApp::~KandaoFocusApp() {
#if LV_USE_TINY_TTF
    auto destroy_set = [](FontSet &fs) {
        if (fs.f12) { lv_tiny_ttf_destroy(fs.f12); fs.f12 = nullptr; }
        if (fs.f14) { lv_tiny_ttf_destroy(fs.f14); fs.f14 = nullptr; }
    };
    destroy_set(font_latin_);
    destroy_set(font_mono_);
    destroy_set(font_sc_);
    destroy_set(font_jp_);
#endif
}

void KandaoFocusApp::init_fonts() {
    auto load_set = [&](FontProfile prof, FontSet &fs) {
        if (fs.attempted) return;
        fs.attempted = true;
#if LV_USE_TINY_TTF
        std::string ov = env_str(font_profile_environment(prof));
        for (const auto &path : font_candidates(prof, exe_dir_, ov)) {
            std::vector<unsigned char> bytes;
            if (!read_file_bytes(path, bytes)) continue;
            lv_font_t *f12 = lv_tiny_ttf_create_data(bytes.data(), bytes.size(), 12);
            lv_font_t *f14 = lv_tiny_ttf_create_data(bytes.data(), bytes.size(), 14);
            if (!f12 || !f14) {
                if (f12) lv_tiny_ttf_destroy(f12);
                if (f14) lv_tiny_ttf_destroy(f14);
                continue;
            }
            fs.data.swap(bytes);
            fs.f12 = f12;
            fs.f14 = f14;
            return;
        }
#endif
    };
    load_set(FontProfile::UiSans, font_latin_);
    load_set(FontProfile::TechnicalMono, font_mono_);
    rebuild_fonts_for_lang(ui_lang_);
}

void KandaoFocusApp::rebuild_fonts_for_lang(UiLang lang) {
    auto load_cjk = [&](FontProfile prof, FontSet &fs) {
        if (fs.attempted) return;
        fs.attempted = true;
#if LV_USE_TINY_TTF
        std::string ov = env_str(font_profile_environment(prof));
        for (const auto &path : font_candidates(prof, exe_dir_, ov)) {
            std::vector<unsigned char> bytes;
            if (!read_file_bytes(path, bytes)) continue;
            lv_font_t *f12 = lv_tiny_ttf_create_data(bytes.data(), bytes.size(), 12);
            lv_font_t *f14 = lv_tiny_ttf_create_data(bytes.data(), bytes.size(), 14);
            if (!f12 || !f14) {
                if (f12) lv_tiny_ttf_destroy(f12);
                if (f14) lv_tiny_ttf_destroy(f14);
                continue;
            }
            fs.data.swap(bytes);
            fs.f12 = f12;
            fs.f14 = f14;
            return;
        }
#endif
    };

    lv_font_t *cjk12 = nullptr;
    lv_font_t *cjk14 = nullptr;
    if (lang == UiLang::Ja) {
        load_cjk(FontProfile::CjkJapanese, font_jp_);
        cjk12 = font_jp_.f12;
        cjk14 = font_jp_.f14;
    } else {
        load_cjk(FontProfile::CjkSimplifiedChinese, font_sc_);
        cjk12 = font_sc_.f12;
        cjk14 = font_sc_.f14;
#if LV_FONT_SOURCE_HAN_SANS_SC_14_CJK
        if (!cjk14) cjk14 = const_cast<lv_font_t *>(&lv_font_source_han_sans_sc_14_cjk);
        if (!cjk12) cjk12 = cjk14;
#endif
    }
    if (font_latin_.f12) font_latin_.f12->fallback = cjk12;
    if (font_latin_.f14) font_latin_.f14->fallback = cjk14;
    if (font_mono_.f12) font_mono_.f12->fallback = cjk12;
}

const lv_font_t *KandaoFocusApp::font_body() const {
    if (ui_lang_ == UiLang::ZhCn && font_sc_.f12) return font_sc_.f12;
    if (ui_lang_ == UiLang::Ja && font_jp_.f12) return font_jp_.f12;
    if (font_latin_.f12) return font_latin_.f12;
    return &lv_font_montserrat_12;
}

const lv_font_t *KandaoFocusApp::font_title() const {
    if (ui_lang_ == UiLang::ZhCn && font_sc_.f14) return font_sc_.f14;
    if (ui_lang_ == UiLang::Ja && font_jp_.f14) return font_jp_.f14;
    if (font_latin_.f14) return font_latin_.f14;
    return &lv_font_montserrat_14;
}

const lv_font_t *KandaoFocusApp::font_quick() const {
    return font_body();
}

const lv_font_t *KandaoFocusApp::font_mono() const {
    if (font_mono_.f12) return font_mono_.f12;
    return font_body();
}

void KandaoFocusApp::init() {
    ui_lang_ = resolve_language(ctrl_.config().language);
    init_fonts();
    snap_ = ctrl_.snapshot();
    last_revision_ = snap_.revision;
    rebuild_screen();
    ctrl_.auto_connect();
}

void KandaoFocusApp::keyboard_event_cb(lv_event_t *e) {
    auto *app = static_cast<KandaoFocusApp *>(lv_event_get_user_data(e));
    auto *item = static_cast<struct key_item *>(lv_event_get_param(e));
    if (app && item) app->handle_key(*item);
}

void KandaoFocusApp::sdl_key_cb(lv_event_t *e) {
    auto *app = static_cast<KandaoFocusApp *>(lv_event_get_user_data(e));
    if (!app) return;
    uint32_t k = lv_indev_get_key(lv_indev_active());
    struct key_item item{};
    item.key_state = KBD_KEY_PRESSED;
    item.codepoint = k;
    switch (k) {
    case LV_KEY_UP:        item.key_code = KEY_UP; break;
    case LV_KEY_DOWN:      item.key_code = KEY_DOWN; break;
    case LV_KEY_LEFT:      item.key_code = KEY_LEFT; break;
    case LV_KEY_RIGHT:     item.key_code = KEY_RIGHT; break;
    case LV_KEY_ENTER:     item.key_code = KEY_ENTER; break;
    case LV_KEY_ESC:       item.key_code = KEY_ESC; break;
    case LV_KEY_BACKSPACE: item.key_code = KEY_BACKSPACE; break;
    case LV_KEY_DEL:       item.key_code = KEY_DELETE; break;
    case LV_KEY_NEXT:      item.key_code = KEY_TAB; break;
    default:
        if (k >= 32 && k < 127) {
            item.utf8[0] = static_cast<char>(k);
            item.utf8[1] = '\0';
            if (k == ' ') item.key_code = KEY_SPACE;
            else if (k == '4') item.key_code = KEY_4;
            else if (k == '5') item.key_code = KEY_5;
            else if (k == '6') item.key_code = KEY_6;
            else if (k == '7') item.key_code = KEY_7;
            else if (k == '8') item.key_code = KEY_8;
            else if (k == 'f' || k == 'F') item.key_code = KEY_F;
            else if (k == 'x' || k == 'X') item.key_code = KEY_X;
            else if (k == 'z' || k == 'Z') item.key_code = KEY_Z;
            else if (k == 'c' || k == 'C') item.key_code = KEY_C;
            else if (k == 'q' || k == 'Q') item.key_code = KEY_Q;
            else if (k == 'e' || k == 'E') item.key_code = KEY_E;
            else if (k == 'a' || k == 'A') item.key_code = KEY_A;
            else if (k == 'd' || k == 'D') item.key_code = KEY_D;
            else if (k == 't' || k == 'T') item.key_code = KEY_T;
            else if (k == 's' || k == 'S') item.key_code = KEY_S;
        }
        break;
    }
    app->handle_key(item);
    item.key_state = KBD_KEY_RELEASED;
    app->handle_key(item);
}

void KandaoFocusApp::show_toast(const std::string &msg, bool is_err, uint64_t duration_ms) {
    toast_text_ = msg;
    toast_error_ = is_err;
    toast_until_ms_ = now_ms() + duration_ms;
    rebuild_screen();
}

void KandaoFocusApp::switch_screen(Screen next) {
    if (screen_ != next) {
        screen_ = next;
        rebuild_screen();
    }
}

void KandaoFocusApp::tick() {
    uint64_t now = now_ms();
    if (esc_down_ && (now - esc_down_ms_) >= kLongEscMs) {
        esc_down_ = false;
        quit_requested_ = true;
        return;
    }

    if (!toast_text_.empty() && now >= toast_until_ms_) {
        toast_text_.clear();
        if (toast_obj_) {
            lv_obj_add_flag(toast_obj_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    ControllerSnapshot cur = ctrl_.snapshot();
    if (cur.revision == last_revision_) return;

    bool only_preview_changed =
        (screen_ == Screen::Live) &&
        (cur.preview_seq != snap_.preview_seq) &&
        (cur.busy == snap_.busy) &&
        (cur.moving == snap_.moving) &&
        (cur.move_direction == snap_.move_direction) &&
        (cur.status.connected == snap_.status.connected) &&
        (cur.status.mode == snap_.status.mode) &&
        (cur.status.codec == snap_.status.codec) &&
        (cur.status.tracking_known == snap_.status.tracking_known) &&
        (cur.status.tracking_enabled == snap_.status.tracking_enabled) &&
        (cur.status_banner == snap_.status_banner) &&
        (cur.error_banner == snap_.error_banner) &&
        (cur.snapshot_count == snap_.snapshot_count);

    snap_ = std::move(cur);
    last_revision_ = snap_.revision;

    if (!snap_.error_banner.empty() && snap_.error_banner != last_error_banner_) {
        last_error_banner_ = snap_.error_banner;
        toast_text_ = snap_.error_banner;
        toast_error_ = true;
        toast_until_ms_ = now + 2600;
        only_preview_changed = false;
    } else if (!snap_.status_banner.empty() && snap_.status_banner != last_status_banner_) {
        last_status_banner_ = snap_.status_banner;
        toast_text_ = snap_.status_banner;
        toast_error_ = false;
        toast_until_ms_ = now + 2000;
        only_preview_changed = false;
    }

    if (only_preview_changed && preview_img_) {
        refresh_live_preview_only();
    } else {
        rebuild_screen();
    }
}

void KandaoFocusApp::refresh_live_preview_only() {
    auto frame = ctrl_.latest_preview();
    if (!frame || frame->width == 0 || frame->height == 0 || frame->rgb565.empty()) return;
    active_frame_ = frame;
    rendered_preview_seq_ = frame->seq;

    std::memset(&preview_dsc_, 0, sizeof(preview_dsc_));
    preview_dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    preview_dsc_.header.cf = LV_COLOR_FORMAT_RGB565;
    preview_dsc_.header.w = frame->width;
    preview_dsc_.header.h = frame->height;
    preview_dsc_.header.stride = frame->width * 2u;
    preview_dsc_.data_size = static_cast<uint32_t>(frame->rgb565.size());
    preview_dsc_.data = frame->rgb565.data();

    if (preview_img_) {
        lv_image_set_src(preview_img_, &preview_dsc_);
        lv_obj_remove_flag(preview_img_, LV_OBJ_FLAG_HIDDEN);
    }
    if (preview_placeholder_) {
        lv_obj_add_flag(preview_placeholder_, LV_OBJ_FLAG_HIDDEN);
    }
    if (fps_label_) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.0ffps · %d pic", snap_.preview_fps, snap_.snapshot_count);
        lv_label_set_text(fps_label_, buf);
    }
}

void KandaoFocusApp::build_header(lv_obj_t *root, const std::string &title,
                                  const std::string &badge_text, uint32_t badge_color) {
    lv_obj_t *hdr = lv_obj_create(root);
    reset_box(hdr);
    lv_obj_set_pos(hdr, 0, 0);
    lv_obj_set_size(hdr, kScreenW, kHeaderH);
    lv_obj_set_style_bg_color(hdr, lv_color_hex(kColHeader), 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(hdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(hdr, 1, 0);
    lv_obj_set_style_border_color(hdr, lv_color_hex(kColBorder), 0);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *dot = lv_obj_create(hdr);
    reset_box(dot);
    lv_obj_set_size(dot, 6, 6);
    lv_obj_set_style_radius(dot, 3, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(badge_color), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_align(dot, LV_ALIGN_LEFT_MID, 6, 0);

    lv_obj_t *tl = lv_label_create(hdr);
    lv_obj_set_style_text_font(tl, font_title(), 0);
    lv_obj_set_style_text_color(tl, lv_color_hex(kColText), 0);
    lv_obj_set_width(tl, 200);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
    lv_obj_align(tl, LV_ALIGN_LEFT_MID, 16, 0);
    lv_label_set_text(tl, title.c_str());

    if (!badge_text.empty()) {
        lv_obj_t *pill = lv_obj_create(hdr);
        reset_box(pill);
        lv_obj_set_size(pill, LV_SIZE_CONTENT, 16);
        lv_obj_set_style_pad_hor(pill, 5, 0);
        lv_obj_set_style_bg_color(pill, lv_color_hex(badge_color), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_20, 0);
        lv_obj_set_style_border_width(pill, 1, 0);
        lv_obj_set_style_border_color(pill, lv_color_hex(badge_color), 0);
        lv_obj_set_style_radius(pill, 4, 0);
        lv_obj_align(pill, LV_ALIGN_RIGHT_MID, -5, 0);
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *bl = lv_label_create(pill);
        lv_obj_set_style_text_font(bl, font_body(), 0);
        lv_obj_set_style_text_color(bl, lv_color_hex(badge_color), 0);
        lv_obj_center(bl);
        lv_label_set_text(bl, badge_text.c_str());
    }
}

void KandaoFocusApp::build_quick_bar(lv_obj_t *root, const QuickAction slots[5]) {
    lv_obj_t *bar = lv_obj_create(root);
    reset_box(bar);
    lv_obj_set_pos(bar, 0, kScreenH - kQuickBarH);
    lv_obj_set_size(bar, kScreenW, kQuickBarH);
    lv_obj_set_style_bg_color(bar, lv_color_hex(kColBarBg), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(kColBorder), 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 5; ++i) {
        if (!slots[i].enabled || !slots[i].label || !slots[i].label[0]) continue;
        int cx = kQuickSlotCenters[i];
        int x0 = cx - kQuickLaneW / 2;

        lv_obj_t *btn = lv_obj_create(bar);
        reset_box(btn);
        lv_obj_set_pos(btn, x0, 2);
        lv_obj_set_size(btn, kQuickLaneW, 17);
        uint32_t bg = slots[i].accent_color ? slots[i].accent_color : kColSurface;
        lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
        lv_obj_set_style_bg_opa(btn, slots[i].accent_color ? LV_OPA_30 : LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(slots[i].accent_color ? slots[i].accent_color : kColBorder), 0);
        lv_obj_set_style_radius(btn, 4, 0);
        lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *lbl = lv_label_create(btn);
        lv_obj_set_style_text_font(lbl, font_quick(), 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(slots[i].accent_color ? slots[i].accent_color : kColText), 0);
        lv_obj_set_width(lbl, kQuickLaneW - 4);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(lbl);
        lv_label_set_text(lbl, slots[i].label);

        // Short vertical key-alignment tick pointing directly to physical key 4/5/6/7/8
        lv_obj_t *tick = lv_obj_create(bar);
        reset_box(tick);
        lv_obj_set_pos(tick, cx - 1, 19);
        lv_obj_set_size(tick, 2, 3);
        lv_obj_set_style_bg_color(tick, lv_color_hex(slots[i].accent_color ? slots[i].accent_color : kColFaint), 0);
        lv_obj_set_style_bg_opa(tick, LV_OPA_COVER, 0);
    }
}

void KandaoFocusApp::build_hint_bar(lv_obj_t *root, const char *text) {
    lv_obj_t *bar = lv_obj_create(root);
    reset_box(bar);
    lv_obj_set_pos(bar, 0, kScreenH - kHintBarH);
    lv_obj_set_size(bar, kScreenW, kHintBarH);
    lv_obj_set_style_bg_color(bar, lv_color_hex(kColBarBg), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(kColBorder), 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl = lv_label_create(bar);
    lv_obj_set_style_text_font(lbl, font_body(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(kColMuted), 0);
    lv_obj_center(lbl);
    lv_label_set_text(lbl, text);
}

void KandaoFocusApp::build_live_screen(lv_obj_t *root) {
    const UiStrings &s = ui_strings(ui_lang_);
    AppConfig cfg = ctrl_.config();

    std::string title = s.app_title;
    std::string badge = s.status_offline;
    uint32_t badge_col = kColMuted;
    if (snap_.status.mode == TransportMode::UsbDirect && snap_.status.connected) {
        title = "USB · 3283:1110";
        badge = snap_.moving ? s.status_moving : s.status_usb;
        badge_col = snap_.moving ? kColAmber : kColOk;
    } else if (snap_.status.mode == TransportMode::NetBridge && snap_.status.connected) {
        title = snap_.status.target_label;
        if (snap_.status.width > 0 && snap_.status.height > 0) {
            char res[32];
            std::snprintf(res, sizeof(res), "%dp %s", snap_.status.height, snap_.status.codec.c_str());
            badge = snap_.moving ? s.status_moving : res;
        } else {
            badge = snap_.moving ? s.status_moving : s.status_net;
        }
        badge_col = snap_.moving ? kColAmber : kColCyan;
    }
    build_header(root, title, badge, badge_col);

    // Left 16:9 Viewfinder Box (222 x 122 at x=2, y=23)
    lv_obj_t *vf = lv_obj_create(root);
    reset_box(vf);
    lv_obj_set_pos(vf, 2, kHeaderH + 1);
    lv_obj_set_size(vf, 222, 122);
    lv_obj_set_style_bg_color(vf, lv_color_hex(0x090B0E), 0);
    lv_obj_set_style_bg_opa(vf, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(vf, 1, 0);
    lv_obj_set_style_border_color(vf, lv_color_hex(snap_.moving ? kColAmber : kColBorder), 0);
    lv_obj_set_style_radius(vf, 3, 0);
    lv_obj_remove_flag(vf, LV_OBJ_FLAG_SCROLLABLE);

    preview_img_ = lv_image_create(vf);
    lv_obj_center(preview_img_);
    lv_obj_add_flag(preview_img_, LV_OBJ_FLAG_HIDDEN);

    preview_placeholder_ = lv_label_create(vf);
    lv_obj_set_width(preview_placeholder_, 206);
    lv_obj_set_style_text_align(preview_placeholder_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(preview_placeholder_, font_body(), 0);
    lv_obj_set_style_text_color(preview_placeholder_, lv_color_hex(kColMuted), 0);
    lv_obj_center(preview_placeholder_);

    if (!snap_.status.connected) {
        std::string msg = std::string(s.no_camera_title) + "\n" + s.no_camera_hint;
        lv_label_set_text(preview_placeholder_, msg.c_str());
    } else if (!cfg.preview_enabled) {
        lv_label_set_text(preview_placeholder_, s.preview_paused);
    } else if (snap_.status.codec == "H264") {
        lv_label_set_text(preview_placeholder_, s.h264_preview_hint);
    } else {
        lv_label_set_text(preview_placeholder_, "Connecting video...");
    }

    auto frame = ctrl_.latest_preview();
    if (frame && frame->width > 0 && frame->height > 0 && !frame->rgb565.empty() &&
        snap_.status.connected && cfg.preview_enabled) {
        refresh_live_preview_only();
    }

    // Viewfinder corner reticle brackets (top-left & bottom-right)
    auto add_bar = [&](int x, int y, int w, int h) {
        lv_obj_t *b = lv_obj_create(vf);
        reset_box(b);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_size(b, w, h);
        lv_obj_set_style_bg_color(b, lv_color_hex(kColCyan), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_60, 0);
    };
    add_bar(4, 4, 10, 1);   add_bar(4, 4, 1, 10);
    add_bar(206, 4, 10, 1); add_bar(215, 4, 1, 10);
    add_bar(4, 115, 10, 1); add_bar(4, 106, 1, 10);
    add_bar(206, 115, 10, 1); add_bar(215, 106, 1, 10);

    // Direction badge during active PTZ move
    if (snap_.moving && !snap_.move_direction.empty()) {
        lv_obj_t *mb = lv_obj_create(vf);
        reset_box(mb);
        lv_obj_set_size(mb, LV_SIZE_CONTENT, 18);
        lv_obj_set_style_pad_hor(mb, 6, 0);
        lv_obj_set_style_bg_color(mb, lv_color_hex(kColAmber), 0);
        lv_obj_set_style_bg_opa(mb, LV_OPA_90, 0);
        lv_obj_set_style_radius(mb, 4, 0);
        lv_obj_align(mb, LV_ALIGN_TOP_MID, 0, 6);
        lv_obj_t *ml = lv_label_create(mb);
        lv_obj_set_style_text_font(ml, font_body(), 0);
        lv_obj_set_style_text_color(ml, lv_color_hex(0x0B0E12), 0);
        lv_obj_center(ml);
        std::string txt = "PTZ " + snap_.move_direction;
        lv_label_set_text(ml, txt.c_str());
    }

    // Toast overlay at bottom of viewfinder
    if (!toast_text_.empty() && now_ms() < toast_until_ms_) {
        toast_obj_ = lv_obj_create(vf);
        reset_box(toast_obj_);
        lv_obj_set_size(toast_obj_, 212, 18);
        lv_obj_set_style_bg_color(toast_obj_, lv_color_hex(toast_error_ ? kColDanger : kColHeader), 0);
        lv_obj_set_style_bg_opa(toast_obj_, LV_OPA_90, 0);
        lv_obj_set_style_border_width(toast_obj_, 1, 0);
        lv_obj_set_style_border_color(toast_obj_, lv_color_hex(toast_error_ ? kColDanger : kColCyan), 0);
        lv_obj_set_style_radius(toast_obj_, 3, 0);
        lv_obj_align(toast_obj_, LV_ALIGN_BOTTOM_MID, 0, -4);
        lv_obj_remove_flag(toast_obj_, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *tl = lv_label_create(toast_obj_);
        lv_obj_set_width(tl, 202);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(tl, font_body(), 0);
        lv_obj_set_style_text_color(tl, lv_color_hex(kColText), 0);
        lv_obj_center(tl);
        lv_label_set_text(tl, toast_text_.c_str());
    }

    // Right Telemetry & PTZ HUD Panel (92 x 122 at x=226, y=23)
    lv_obj_t *hud = lv_obj_create(root);
    reset_box(hud);
    lv_obj_set_pos(hud, 226, kHeaderH + 1);
    lv_obj_set_size(hud, 92, 122);
    lv_obj_set_style_bg_color(hud, lv_color_hex(kColSurface), 0);
    lv_obj_set_style_bg_opa(hud, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hud, 1, 0);
    lv_obj_set_style_border_color(hud, lv_color_hex(kColBorder), 0);
    lv_obj_set_style_radius(hud, 3, 0);
    lv_obj_remove_flag(hud, LV_OBJ_FLAG_SCROLLABLE);

    // Compact D-pad keymap visualizer (F / Z / C / X)
    auto add_key_cell = [&](int x, int y, const char *txt, bool active, uint32_t col) {
        lv_obj_t *c = lv_obj_create(hud);
        reset_box(c);
        lv_obj_set_pos(c, x, y);
        lv_obj_set_size(c, 24, 17);
        lv_obj_set_style_bg_color(c, lv_color_hex(active ? col : kColHeader), 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(active ? col : kColBorder), 0);
        lv_obj_set_style_radius(c, 3, 0);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *l = lv_label_create(c);
        lv_obj_set_style_text_font(l, font_mono(), 0);
        lv_obj_set_style_text_color(l, lv_color_hex(active ? 0x0B0E12 : kColText), 0);
        lv_obj_center(l);
        lv_label_set_text(l, txt);
    };
    add_key_cell(33, 4,  "F^", snap_.move_direction == "up", kColAmber);
    add_key_cell(7,  23, "Z<", snap_.move_direction == "left", kColAmber);
    add_key_cell(33, 23, "OK", false, kColCyan);
    add_key_cell(59, 23, "C>", snap_.move_direction == "right", kColAmber);
    add_key_cell(33, 42, "Xv", snap_.move_direction == "down", kColAmber);

    // AI Tracking badge
    lv_obj_t *ai_box = lv_obj_create(hud);
    reset_box(ai_box);
    lv_obj_set_pos(ai_box, 6, 63);
    lv_obj_set_size(ai_box, 78, 17);
    bool ai_on = snap_.status.tracking_known && snap_.status.tracking_enabled;
    uint32_t ai_col = snap_.status.tracking_known ? (ai_on ? kColOk : kColMuted) : kColFaint;
    lv_obj_set_style_bg_color(ai_box, lv_color_hex(ai_col), 0);
    lv_obj_set_style_bg_opa(ai_box, LV_OPA_20, 0);
    lv_obj_set_style_border_width(ai_box, 1, 0);
    lv_obj_set_style_border_color(ai_box, lv_color_hex(ai_col), 0);
    lv_obj_set_style_radius(ai_box, 3, 0);
    lv_obj_remove_flag(ai_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *ai_lbl = lv_label_create(ai_box);
    lv_obj_set_style_text_font(ai_lbl, font_body(), 0);
    lv_obj_set_style_text_color(ai_lbl, lv_color_hex(ai_col), 0);
    lv_obj_center(ai_lbl);
    lv_label_set_text(ai_lbl, snap_.status.tracking_known ? (ai_on ? s.ai_on : s.ai_off) : s.ai_unknown);

    // Speed & Step Duration telemetry (sized to fit 92px HUD panel without clipping)
    lv_obj_t *spd = lv_label_create(hud);
    lv_obj_set_pos(spd, 4, 83);
    lv_obj_set_width(spd, 82);
    lv_obj_set_style_text_align(spd, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(spd, font_body(), 0);
    lv_obj_set_style_text_color(spd, lv_color_hex(kColText), 0);
    char spdbuf[32];
    std::snprintf(spdbuf, sizeof(spdbuf), "S%d · %dms", cfg.ptz_speed, cfg.ptz_duration_ms);
    lv_label_set_text(spd, spdbuf);

    fps_label_ = lv_label_create(hud);
    lv_obj_set_pos(fps_label_, 4, 100);
    lv_obj_set_width(fps_label_, 82);
    lv_obj_set_style_text_align(fps_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(fps_label_, font_body(), 0);
    lv_obj_set_style_text_color(fps_label_, lv_color_hex(kColMuted), 0);
    char fbuf[32];
    std::snprintf(fbuf, sizeof(fbuf), "%.0ffps · %d pic", snap_.preview_fps, snap_.snapshot_count);
    lv_label_set_text(fps_label_, fbuf);

    // Bottom 4/5/6/7/8 Quick-Action Bar
    bool conn = snap_.status.connected;
    QuickAction slots[5];
    slots[0] = {s.qa_target, 0, true};
    slots[1] = {s.qa_snap, kColCyan, conn};
    slots[2] = {s.qa_stop, kColDanger, conn};
    slots[3] = {s.qa_ai, ai_on ? kColOk : 0, conn};
    slots[4] = {s.qa_more, 0, true};
    build_quick_bar(root, slots);
}

void KandaoFocusApp::build_targets_screen(lv_obj_t *root) {
    const UiStrings &s = ui_strings(ui_lang_);
    AppConfig cfg = ctrl_.config();
    build_header(root, s.targets_title,
                 snap_.scanning ? s.scanning_lan : (snap_.status.connected ? s.status_net : s.status_offline),
                 snap_.scanning ? kColAmber : (snap_.status.connected ? kColOk : kColMuted));

    lv_obj_t *list = lv_obj_create(root);
    reset_box(list);
    lv_obj_set_pos(list, 0, kHeaderH);
    lv_obj_set_size(list, kScreenW, kScreenH - kHeaderH - kQuickBarH);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_hor(list, 6, 0);
    lv_obj_set_style_pad_ver(list, 4, 0);
    lv_obj_set_style_pad_row(list, 3, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);

    struct Row { std::string title; std::string sub; uint32_t col; };
    std::vector<Row> rows;
    rows.push_back({s.usb_direct,
                    snap_.usb_probe.present ? s.usb_ready : s.usb_absent,
                    snap_.usb_probe.present ? kColOk : kColFaint});

    std::vector<std::string> listed_hosts;
    for (const auto &b : snap_.discovered_bridges) {
        listed_hosts.push_back(b.host);
        rows.push_back({"LAN · " + b.host, "ONVIF / REST", kColCyan});
    }
    for (const auto &h : cfg.saved_hosts) {
        if (std::find(listed_hosts.begin(), listed_hosts.end(), h) != listed_hosts.end()) continue;
        listed_hosts.push_back(h);
        rows.push_back({h == "192.168.4.1" ? std::string(s.ap_default) : ("Host · " + h),
                        h == snap_.status.target_label ? "Active" : "Saved",
                        h == snap_.status.target_label ? kColOk : kColMuted});
    }

    if (target_index_ >= static_cast<int>(rows.size())) target_index_ = std::max(0, static_cast<int>(rows.size()) - 1);

    lv_obj_t *focus = nullptr;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        bool sel = (i == target_index_);
        lv_obj_t *card = lv_obj_create(list);
        reset_box(card);
        lv_obj_set_size(card, kScreenW - 12, 26);
        lv_obj_set_style_bg_color(card, lv_color_hex(sel ? kColCardFocus : kColSurface), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(sel ? kColCyan : kColBorder), 0);
        lv_obj_set_style_radius(card, 4, 0);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *kl = lv_label_create(card);
        lv_obj_align(kl, LV_ALIGN_LEFT_MID, 6, 0);
        lv_obj_set_width(kl, 195);
        lv_label_set_long_mode(kl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(kl, font_body(), 0);
        lv_obj_set_style_text_color(kl, lv_color_hex(kColText), 0);
        lv_label_set_text(kl, rows[i].title.c_str());

        lv_obj_t *vl = lv_label_create(card);
        lv_obj_align(vl, LV_ALIGN_RIGHT_MID, -6, 0);
        lv_obj_set_style_text_font(vl, font_mono(), 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(rows[i].col), 0);
        lv_label_set_text(vl, rows[i].sub.c_str());

        if (sel) focus = card;
    }
    if (focus) lv_obj_scroll_to_view(focus, LV_ANIM_OFF);

    bool is_bridge = (snap_.status.mode == TransportMode::NetBridge && snap_.status.connected);
    QuickAction slots[5];
    slots[0] = {s.qa_back, 0, true};
    slots[1] = {s.qa_scan, kColCyan, true};
    slots[2] = {s.qa_connect, kColOk, !rows.empty()};
    slots[3] = {s.qa_add, 0, true};
    slots[4] = {s.qa_wifi, 0, is_bridge};
    build_quick_bar(root, slots);
}

void KandaoFocusApp::build_more_screen(lv_obj_t *root) {
    const UiStrings &s = ui_strings(ui_lang_);
    AppConfig cfg = ctrl_.config();
    bool is_bridge = (snap_.status.mode == TransportMode::NetBridge && snap_.status.connected);
    build_header(root, s.more_title, snap_.status.target_label, snap_.status.connected ? kColCyan : kColMuted);

    lv_obj_t *list = lv_obj_create(root);
    reset_box(list);
    lv_obj_set_pos(list, 0, kHeaderH);
    lv_obj_set_size(list, kScreenW, kScreenH - kHeaderH - kQuickBarH);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_hor(list, 6, 0);
    lv_obj_set_style_pad_ver(list, 4, 0);
    lv_obj_set_style_pad_row(list, 3, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);

    std::string mode_summary = std::to_string(snap_.options.modes.size()) + " modes";
    if (snap_.status.width > 0) {
        mode_summary = std::to_string(snap_.status.width) + "x" + std::to_string(snap_.status.height) + " " + snap_.status.codec;
    }

    struct Row { std::string key; std::string val; uint32_t col; bool danger; };
    std::vector<Row> rows = {
        {s.opt_ptz_speed, std::to_string(cfg.ptz_speed) + " / 20", kColCyan, false},
        {s.opt_ptz_dur, std::to_string(cfg.ptz_duration_ms) + " ms", kColCyan, false},
        {s.opt_pause_ai, cfg.pause_tracking_on_move ? s.val_on : s.val_off, cfg.pause_tracking_on_move ? kColOk : kColMuted, false},
        {s.opt_preview, cfg.preview_enabled ? s.val_on : s.val_off, cfg.preview_enabled ? kColOk : kColMuted, false},
        {s.opt_video_modes, is_bridge ? mode_summary : "-", is_bridge ? kColText : kColFaint, false},
        {s.opt_img_controls, is_bridge ? (std::to_string(snap_.options.controls.size()) + " ctrls") : "-", is_bridge ? kColText : kColFaint, false},
        {s.opt_recover_usb, is_bridge ? "Run" : "-", is_bridge ? kColAmber : kColFaint, false},
        {s.opt_wifi_setup, is_bridge ? (snap_.status.sta_connected ? snap_.status.sta_ssid : "AP") : "-", is_bridge ? kColCyan : kColFaint, false},
        {s.opt_diagnostics, snap_.status.firmware_version.empty() ? "View" : snap_.status.firmware_version, kColText, false},
        {s.opt_language, language_display_name(cfg.language, ui_lang_), kColText, false},
        {s.opt_reboot, is_bridge ? "ESP32" : "-", is_bridge ? kColDanger : kColFaint, is_bridge},
        {s.opt_disconnect, "", kColDanger, true},
    };
    if (more_index_ >= static_cast<int>(rows.size())) more_index_ = static_cast<int>(rows.size()) - 1;

    lv_obj_t *focus = nullptr;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        bool sel = (i == more_index_);
        lv_obj_t *card = lv_obj_create(list);
        reset_box(card);
        lv_obj_set_size(card, kScreenW - 12, 26);
        lv_obj_set_style_bg_color(card, lv_color_hex(sel ? kColCardFocus : kColSurface), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(sel ? (rows[i].danger ? kColDanger : kColCyan) : kColBorder), 0);
        lv_obj_set_style_radius(card, 4, 0);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *kl = lv_label_create(card);
        lv_obj_align(kl, LV_ALIGN_LEFT_MID, 6, 0);
        lv_obj_set_style_text_font(kl, font_body(), 0);
        lv_obj_set_style_text_color(kl, lv_color_hex(rows[i].danger ? kColDanger : kColText), 0);
        lv_label_set_text(kl, rows[i].key.c_str());

        if (!rows[i].val.empty()) {
            lv_obj_t *vl = lv_label_create(card);
            lv_obj_align(vl, LV_ALIGN_RIGHT_MID, -6, 0);
            lv_obj_set_width(vl, 130);
            lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
            lv_label_set_long_mode(vl, LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_font(vl, font_mono(), 0);
            lv_obj_set_style_text_color(vl, lv_color_hex(rows[i].col), 0);
            lv_label_set_text(vl, rows[i].val.c_str());
        }
        if (sel) focus = card;
    }
    if (focus) lv_obj_scroll_to_view(focus, LV_ANIM_OFF);

    QuickAction slots[5];
    slots[0] = {s.qa_back, 0, true};
    slots[1] = {s.qa_refresh, kColCyan, snap_.status.connected};
    build_quick_bar(root, slots);
}

void KandaoFocusApp::build_video_modes_screen(lv_obj_t *root) {
    const UiStrings &s = ui_strings(ui_lang_);
    build_header(root, s.video_title, snap_.status.codec, kColCyan);

    lv_obj_t *list = lv_obj_create(root);
    reset_box(list);
    lv_obj_set_pos(list, 0, kHeaderH);
    lv_obj_set_size(list, kScreenW, kScreenH - kHeaderH - kQuickBarH);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_hor(list, 6, 0);
    lv_obj_set_style_pad_ver(list, 4, 0);
    lv_obj_set_style_pad_row(list, 3, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);

    const auto &modes = snap_.options.modes;
    if (modes.empty()) {
        lv_obj_t *empty = lv_label_create(list);
        lv_obj_set_style_text_font(empty, font_body(), 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(kColMuted), 0);
        lv_label_set_text(empty, s.no_items);
    } else {
        if (video_index_ >= static_cast<int>(modes.size())) video_index_ = static_cast<int>(modes.size()) - 1;
        lv_obj_t *focus = nullptr;
        for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
            bool sel = (i == video_index_);
            bool active = (modes[i].id == snap_.options.selected_mode);
            lv_obj_t *card = lv_obj_create(list);
            reset_box(card);
            lv_obj_set_size(card, kScreenW - 12, 26);
            lv_obj_set_style_bg_color(card, lv_color_hex(sel ? kColCardFocus : kColSurface), 0);
            lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(sel ? kColCyan : (active ? kColOk : kColBorder)), 0);
            lv_obj_set_style_radius(card, 4, 0);
            lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

            char left[64];
            std::snprintf(left, sizeof(left), "%dx%d  %s  %.0ffps%s",
                          modes[i].width, modes[i].height, modes[i].codec.c_str(),
                          modes[i].fps, (modes[i].width >= 3840 ? " 4K" : ""));
            lv_obj_t *kl = lv_label_create(card);
            lv_obj_align(kl, LV_ALIGN_LEFT_MID, 6, 0);
            lv_obj_set_style_text_font(kl, font_mono(), 0);
            lv_obj_set_style_text_color(kl, lv_color_hex(kColText), 0);
            lv_label_set_text(kl, left);

            if (active) {
                lv_obj_t *vl = lv_label_create(card);
                lv_obj_align(vl, LV_ALIGN_RIGHT_MID, -6, 0);
                lv_obj_set_style_text_font(vl, font_body(), 0);
                lv_obj_set_style_text_color(vl, lv_color_hex(kColOk), 0);
                lv_label_set_text(vl, "ACTIVE");
            }
            if (sel) focus = card;
        }
        if (focus) lv_obj_scroll_to_view(focus, LV_ANIM_OFF);
    }

    QuickAction slots[5];
    slots[0] = {s.qa_back, 0, true};
    slots[1] = {s.qa_refresh, 0, true};
    slots[2] = {s.qa_apply, kColCyan, !modes.empty()};
    build_quick_bar(root, slots);
}

void KandaoFocusApp::build_controls_screen(lv_obj_t *root) {
    const UiStrings &s = ui_strings(ui_lang_);
    build_header(root, s.controls_title, snap_.options.probe_enabled ? "UVC" : "Probe OFF",
                 snap_.options.probe_enabled ? kColCyan : kColMuted);

    lv_obj_t *list = lv_obj_create(root);
    reset_box(list);
    lv_obj_set_pos(list, 0, kHeaderH);
    lv_obj_set_size(list, kScreenW, kScreenH - kHeaderH - kQuickBarH);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_hor(list, 6, 0);
    lv_obj_set_style_pad_ver(list, 4, 0);
    lv_obj_set_style_pad_row(list, 3, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);

    const auto &ctrls = snap_.options.controls;
    if (ctrls.empty()) {
        lv_obj_t *empty = lv_label_create(list);
        lv_obj_set_width(empty, 300);
        lv_obj_set_style_text_font(empty, font_body(), 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(kColMuted), 0);
        lv_label_set_text(empty, s.no_items);
    } else {
        if (control_index_ >= static_cast<int>(ctrls.size())) control_index_ = static_cast<int>(ctrls.size()) - 1;
        lv_obj_t *focus = nullptr;
        for (int i = 0; i < static_cast<int>(ctrls.size()); ++i) {
            bool sel = (i == control_index_);
            const auto &c = ctrls[i];
            lv_obj_t *card = lv_obj_create(list);
            reset_box(card);
            lv_obj_set_size(card, kScreenW - 12, 26);
            lv_obj_set_style_bg_color(card, lv_color_hex(sel ? kColCardFocus : kColSurface), 0);
            lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(sel ? kColCyan : kColBorder), 0);
            lv_obj_set_style_radius(card, 4, 0);
            lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

            lv_obj_t *kl = lv_label_create(card);
            lv_obj_align(kl, LV_ALIGN_LEFT_MID, 6, 0);
            lv_obj_set_width(kl, 165);
            lv_label_set_long_mode(kl, LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_font(kl, font_body(), 0);
            lv_obj_set_style_text_color(kl, lv_color_hex(c.writable ? kColText : kColFaint), 0);
            lv_label_set_text(kl, c.label.c_str());

            std::string val_str = std::to_string(c.value);
            if (!c.writable && !c.blocked_by.empty()) val_str = "Auto (" + c.blocked_by + ")";
            else if (c.kind == "bool") val_str = c.value ? s.val_on : s.val_off;
            else if (!c.choices.empty()) {
                for (const auto &ch : c.choices) {
                    if (ch.value == c.value) { val_str = ch.label; break; }
                }
            }
            lv_obj_t *vl = lv_label_create(card);
            lv_obj_align(vl, LV_ALIGN_RIGHT_MID, -6, 0);
            lv_obj_set_style_text_font(vl, font_mono(), 0);
            lv_obj_set_style_text_color(vl, lv_color_hex(c.writable ? kColCyan : kColFaint), 0);
            lv_label_set_text(vl, val_str.c_str());

            if (sel) focus = card;
        }
        if (focus) lv_obj_scroll_to_view(focus, LV_ANIM_OFF);
    }

    QuickAction slots[5];
    slots[0] = {s.qa_back, 0, true};
    slots[1] = {s.qa_refresh, kColCyan, true};
    build_quick_bar(root, slots);
}

void KandaoFocusApp::build_diagnostics_screen(lv_obj_t *root) {
    const UiStrings &s = ui_strings(ui_lang_);
    build_header(root, s.diag_title, snap_.status.firmware_version, kColCyan);

    lv_obj_t *box = lv_obj_create(root);
    reset_box(box);
    lv_obj_set_pos(box, 0, kHeaderH);
    lv_obj_set_size(box, kScreenW, kScreenH - kHeaderH - kQuickBarH);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(box, 6, 0);

    std::ostringstream oss;
    oss << "Mode: " << (snap_.status.mode == TransportMode::UsbDirect ? "USB Direct"
                      : snap_.status.mode == TransportMode::NetBridge ? "LAN Bridge" : "None")
        << "  Target: " << (snap_.status.target_label.empty() ? "-" : snap_.status.target_label) << "\n";
    oss << "Firmware: " << (snap_.status.firmware_version.empty() ? "-" : snap_.status.firmware_version);
    if (!snap_.status.board_profile.empty()) oss << " (" << snap_.status.board_profile << ")";
    oss << "\n";
    oss << "Video: " << snap_.status.width << "x" << snap_.status.height << " " << snap_.status.codec
        << " @" << static_cast<int>(snap_.status.fps) << "fps  seq=" << snap_.status.sequence << "\n";
    oss << "AI Tracking: " << (snap_.status.tracking_known ? (snap_.status.tracking_enabled ? "ON" : "OFF") : "unknown") << "\n";
    if (snap_.status.mode == TransportMode::NetBridge) {
        oss << "STA: " << (snap_.status.sta_ip.empty() ? "-" : snap_.status.sta_ip)
            << "  AP: " << (snap_.status.ap_ip.empty() ? "192.168.4.1" : snap_.status.ap_ip) << "\n";
        oss << "RTSP: rtsp://" << snap_.status.target_label << ":8554/live\n";
        oss << "Uptime: " << format_duration_uptime(snap_.status.uptime_ms)
            << "  USB TO/Rec: " << snap_.status.usb_timeouts << "/" << snap_.status.usb_recoveries << "\n";
    } else if (snap_.status.mode == TransportMode::UsbDirect) {
        oss << "Port: " << snap_.status.usb_host_port << "\n";
        if (!snap_.status.gestures_hex.empty()) oss << "Gestures: " << snap_.status.gestures_hex << "\n";
        if (!snap_.status.image_hex.empty()) oss << "Image: " << snap_.status.image_hex << "\n";
    }
    oss << "Snapshots: " << snap_.snapshot_count << "  (" << s.no_pos_feedback << ")";

    lv_obj_t *lbl = lv_label_create(box);
    lv_obj_set_width(lbl, kScreenW - 14);
    lv_obj_set_style_text_font(lbl, font_mono(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(kColText), 0);
    lv_label_set_text(lbl, oss.str().c_str());

    QuickAction slots[5];
    slots[0] = {s.qa_back, 0, true};
    slots[1] = {s.qa_refresh, kColCyan, snap_.status.connected};
    build_quick_bar(root, slots);
}

void KandaoFocusApp::build_wifi_list_screen(lv_obj_t *root) {
    const UiStrings &s = ui_strings(ui_lang_);
    build_header(root, s.wifi_title, snap_.wifi_scanning ? s.scanning_lan : snap_.status.sta_ssid,
                 snap_.wifi_scanning ? kColAmber : kColCyan);

    lv_obj_t *list = lv_obj_create(root);
    reset_box(list);
    lv_obj_set_pos(list, 0, kHeaderH);
    lv_obj_set_size(list, kScreenW, kScreenH - kHeaderH - kQuickBarH);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_hor(list, 6, 0);
    lv_obj_set_style_pad_ver(list, 4, 0);
    lv_obj_set_style_pad_row(list, 3, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);

    const auto &nets = snap_.wifi_networks;
    if (nets.empty()) {
        lv_obj_t *empty = lv_label_create(list);
        lv_obj_set_style_text_font(empty, font_body(), 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(kColMuted), 0);
        lv_label_set_text(empty, snap_.wifi_scanning ? s.scanning_lan : s.no_items);
    } else {
        if (wifi_index_ >= static_cast<int>(nets.size())) wifi_index_ = static_cast<int>(nets.size()) - 1;
        lv_obj_t *focus = nullptr;
        for (int i = 0; i < static_cast<int>(nets.size()); ++i) {
            bool sel = (i == wifi_index_);
            lv_obj_t *card = lv_obj_create(list);
            reset_box(card);
            lv_obj_set_size(card, kScreenW - 12, 26);
            lv_obj_set_style_bg_color(card, lv_color_hex(sel ? kColCardFocus : kColSurface), 0);
            lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(sel ? kColCyan : kColBorder), 0);
            lv_obj_set_style_radius(card, 4, 0);
            lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

            lv_obj_t *kl = lv_label_create(card);
            lv_obj_align(kl, LV_ALIGN_LEFT_MID, 6, 0);
            lv_obj_set_width(kl, 200);
            lv_label_set_long_mode(kl, LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_font(kl, font_body(), 0);
            lv_obj_set_style_text_color(kl, lv_color_hex(kColText), 0);
            lv_label_set_text(kl, nets[i].ssid.c_str());

            char rbuf[32];
            std::snprintf(rbuf, sizeof(rbuf), "%d dBm", nets[i].rssi);
            lv_obj_t *vl = lv_label_create(card);
            lv_obj_align(vl, LV_ALIGN_RIGHT_MID, -6, 0);
            lv_obj_set_style_text_font(vl, font_mono(), 0);
            lv_obj_set_style_text_color(vl, lv_color_hex(kColMuted), 0);
            lv_label_set_text(vl, rbuf);
            if (sel) focus = card;
        }
        if (focus) lv_obj_scroll_to_view(focus, LV_ANIM_OFF);
    }

    QuickAction slots[5];
    slots[0] = {s.qa_back, 0, true};
    slots[1] = {s.qa_scan, kColCyan, true};
    slots[2] = {s.qa_connect, kColOk, !nets.empty()};
    build_quick_bar(root, slots);
}

void KandaoFocusApp::build_text_entry_screen(lv_obj_t *root, const std::string &title,
                                             const std::string &field_label,
                                             const std::string &initial_val, bool password) {
    const UiStrings &s = ui_strings(ui_lang_);
    build_header(root, title, "", kColCyan);

    lv_obj_t *lbl = lv_label_create(root);
    lv_obj_set_pos(lbl, 10, kHeaderH + 16);
    lv_obj_set_style_text_font(lbl, font_body(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(kColMuted), 0);
    lv_label_set_text(lbl, field_label.c_str());

    text_area_ = lv_textarea_create(root);
    lv_obj_set_pos(text_area_, 10, kHeaderH + 38);
    lv_obj_set_size(text_area_, kScreenW - 20, 34);
    lv_textarea_set_one_line(text_area_, true);
    lv_textarea_set_password_mode(text_area_, password);
    lv_textarea_set_text(text_area_, initial_val.c_str());
    lv_obj_set_style_bg_color(text_area_, lv_color_hex(kColSurface), 0);
    lv_obj_set_style_bg_opa(text_area_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(text_area_, 1, 0);
    lv_obj_set_style_border_color(text_area_, lv_color_hex(kColCyan), 0);
    lv_obj_set_style_text_font(text_area_, font_mono(), 0);
    lv_obj_set_style_text_color(text_area_, lv_color_hex(kColText), 0);
    lv_obj_add_state(text_area_, LV_STATE_FOCUSED);

    build_hint_bar(root, s.hint_text_entry);
}

void KandaoFocusApp::rebuild_screen() {
    preview_img_ = nullptr;
    preview_placeholder_ = nullptr;
    fps_label_ = nullptr;
    toast_obj_ = nullptr;
    text_area_ = nullptr;

    lv_obj_t *old_scr = lv_screen_active();
    lv_obj_t *scr = lv_obj_create(nullptr);
    reset_box(scr);
    lv_obj_set_size(scr, kScreenW, kScreenH);
    lv_obj_set_style_bg_color(scr, lv_color_hex(kColBg), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    if (LV_EVENT_KEYBOARD != 0) {
        lv_obj_add_event_cb(scr, keyboard_event_cb, static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), this);
    }
    lv_obj_add_event_cb(scr, sdl_key_cb, LV_EVENT_KEY, this);

    const UiStrings &s = ui_strings(ui_lang_);
    switch (screen_) {
    case Screen::Live:          build_live_screen(scr); break;
    case Screen::Targets:       build_targets_screen(scr); break;
    case Screen::More:          build_more_screen(scr); break;
    case Screen::VideoModes:    build_video_modes_screen(scr); break;
    case Screen::ImageControls: build_controls_screen(scr); break;
    case Screen::Diagnostics:   build_diagnostics_screen(scr); break;
    case Screen::WifiList:      build_wifi_list_screen(scr); break;
    case Screen::AddHost:
        build_text_entry_screen(scr, s.add_host_title, s.field_host, draft_text_, false);
        break;
    case Screen::WifiPassword:
        build_text_entry_screen(scr, s.wifi_pass_title, pending_wifi_ssid_ + " · " + s.field_pass, draft_text_, true);
        break;
    }

    lv_screen_load(scr);
    if (old_scr) lv_obj_delete_async(old_scr);

    // Attach SDL keypad indev group when running on macOS SDL
    lv_indev_t *indev = lv_indev_get_next(nullptr);
    while (indev) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD) {
            lv_group_t *g = lv_indev_get_group(indev);
            if (!g) {
                g = lv_group_create();
                lv_indev_set_group(indev, g);
            }
            lv_group_remove_all_objs(g);
            lv_group_add_obj(g, scr);
            lv_group_focus_obj(scr);
        }
        indev = lv_indev_get_next(indev);
    }
}

void KandaoFocusApp::handle_key(const struct key_item &item) {
    // Handle Esc short-press (back) vs long-press (clean exit)
    if (item.key_code == KEY_ESC || item.codepoint == LV_KEY_ESC) {
        if (item.key_state == KBD_KEY_PRESSED) {
            if (!esc_down_) {
                esc_down_ = true;
                esc_down_ms_ = now_ms();
            }
        } else if (item.key_state == KBD_KEY_RELEASED) {
            bool was_down = esc_down_;
            uint64_t held = was_down ? (now_ms() - esc_down_ms_) : 0;
            esc_down_ = false;
            if (held >= kLongEscMs) {
                quit_requested_ = true;
                return;
            }
            if (was_down) {
                if (screen_ == Screen::AddHost) switch_screen(Screen::Targets);
                else if (screen_ == Screen::WifiPassword) switch_screen(Screen::WifiList);
                else if (screen_ == Screen::VideoModes || screen_ == Screen::ImageControls ||
                         screen_ == Screen::Diagnostics || screen_ == Screen::WifiList) {
                    switch_screen(Screen::More);
                } else if (screen_ != Screen::Live) {
                    switch_screen(Screen::Live);
                } else if (snap_.moving) {
                    ctrl_.emergency_stop();
                }
            }
        }
        return;
    }

    if (item.key_state != KBD_KEY_PRESSED && item.key_state != KBD_KEY_REPEATED) return;

    if (is_text_entry_screen()) {
        handle_text_entry_key(item);
        return;
    }

    switch (screen_) {
    case Screen::Live:          handle_live_key(item); break;
    case Screen::Targets:       handle_targets_key(item); break;
    case Screen::More:          handle_more_key(item); break;
    case Screen::VideoModes:    handle_video_modes_key(item); break;
    case Screen::ImageControls: handle_controls_key(item); break;
    case Screen::Diagnostics:   handle_diagnostics_key(item); break;
    case Screen::WifiList:      handle_wifi_list_key(item); break;
    default: break;
    }
}

void KandaoFocusApp::handle_live_key(const struct key_item &item) {
    int slot = quick_slot_for_key(item);
    if (slot == 0) {
        ctrl_.scan_targets();
        switch_screen(Screen::Targets);
        return;
    }
    if (slot == 1 && snap_.status.connected) {
        ctrl_.capture_snapshot();
        return;
    }
    if (slot == 2 && snap_.status.connected) {
        ctrl_.emergency_stop();
        return;
    }
    if (slot == 3 && snap_.status.connected) {
        ctrl_.toggle_tracking();
        return;
    }
    if (slot == 4) {
        if (snap_.status.connected) ctrl_.refresh_status(true);
        switch_screen(Screen::More);
        return;
    }

    // Space = instant emergency STOP
    if (item.key_code == KEY_SPACE || item.utf8[0] == ' ') {
        ctrl_.emergency_stop();
        return;
    }

    // PTZ directional cluster (F=up, X=down, Z=left, C=right + hardware arrows)
    if (is_nav_up(item))    { ctrl_.move_step(Direction::Up); return; }
    if (is_nav_down(item))  { ctrl_.move_step(Direction::Down); return; }
    if (is_nav_left(item))  { ctrl_.move_step(Direction::Left); return; }
    if (is_nav_right(item)) { ctrl_.move_step(Direction::Right); return; }

    // Enter or S = snapshot
    if ((is_enter_key(item) || item.key_code == KEY_S || item.utf8[0] == 's' || item.utf8[0] == 'S') &&
        snap_.status.connected) {
        ctrl_.capture_snapshot();
        return;
    }
    // T = toggle AI tracking
    if ((item.key_code == KEY_T || item.utf8[0] == 't' || item.utf8[0] == 'T') && snap_.status.connected) {
        ctrl_.toggle_tracking();
        return;
    }
    // Q/E = decrease/increase speed (1..20)
    if (item.key_code == KEY_Q || item.utf8[0] == 'q' || item.utf8[0] == 'Q') {
        ctrl_.set_ptz_speed(ctrl_.config().ptz_speed - 1);
        rebuild_screen();
        return;
    }
    if (item.key_code == KEY_E || item.utf8[0] == 'e' || item.utf8[0] == 'E') {
        ctrl_.set_ptz_speed(ctrl_.config().ptz_speed + 1);
        rebuild_screen();
        return;
    }
    // A/D = cycle step duration (100/150/250/400/600/800/1000ms)
    if (item.key_code == KEY_A || item.utf8[0] == 'a' || item.utf8[0] == 'A' ||
        item.key_code == KEY_D || item.utf8[0] == 'd' || item.utf8[0] == 'D') {
        static const int kSteps[] = {100, 150, 250, 400, 600, 800, 1000};
        int cur = ctrl_.config().ptz_duration_ms;
        int idx = 1;
        for (int i = 0; i < 7; ++i) if (kSteps[i] == cur) idx = i;
        bool inc = (item.key_code == KEY_D || item.utf8[0] == 'd' || item.utf8[0] == 'D');
        idx = std::max(0, std::min(6, idx + (inc ? 1 : -1)));
        ctrl_.set_ptz_duration_ms(kSteps[idx]);
        rebuild_screen();
        return;
    }
}

void KandaoFocusApp::handle_targets_key(const struct key_item &item) {
    AppConfig cfg = ctrl_.config();
    std::vector<std::string> hosts;
    for (const auto &b : snap_.discovered_bridges) hosts.push_back(b.host);
    for (const auto &h : cfg.saved_hosts) {
        if (std::find(hosts.begin(), hosts.end(), h) == hosts.end()) hosts.push_back(h);
    }
    int total = 1 + static_cast<int>(hosts.size());

    if (is_nav_up(item)) {
        target_index_ = (target_index_ - 1 + total) % total;
        rebuild_screen();
        return;
    }
    if (is_nav_down(item)) {
        target_index_ = (target_index_ + 1) % total;
        rebuild_screen();
        return;
    }
    int slot = quick_slot_for_key(item);
    if (slot == 0) { switch_screen(Screen::Live); return; }
    if (slot == 1) { ctrl_.scan_targets(); return; }
    if (slot == 3) {
        draft_text_.clear();
        switch_screen(Screen::AddHost);
        return;
    }
    if (slot == 4 && snap_.status.mode == TransportMode::NetBridge && snap_.status.connected) {
        ctrl_.scan_wifi();
        switch_screen(Screen::WifiList);
        return;
    }
    if (slot == 2 || is_enter_key(item)) {
        if (target_index_ == 0) {
            ctrl_.connect_usb();
        } else if (target_index_ - 1 < static_cast<int>(hosts.size())) {
            ctrl_.connect_bridge(hosts[static_cast<size_t>(target_index_ - 1)]);
        }
        switch_screen(Screen::Live);
    }
}

void KandaoFocusApp::handle_more_key(const struct key_item &item) {
    constexpr int kRows = 12;
    if (is_nav_up(item)) {
        more_index_ = (more_index_ - 1 + kRows) % kRows;
        rebuild_screen();
        return;
    }
    if (is_nav_down(item)) {
        more_index_ = (more_index_ + 1) % kRows;
        rebuild_screen();
        return;
    }
    int slot = quick_slot_for_key(item);
    if (slot == 0) { switch_screen(Screen::Live); return; }
    if (slot == 1 && snap_.status.connected) { ctrl_.refresh_status(true); return; }

    if (is_enter_key(item) || is_nav_left(item) || is_nav_right(item)) {
        AppConfig cfg = ctrl_.config();
        bool is_bridge = (snap_.status.mode == TransportMode::NetBridge && snap_.status.connected);
        int delta = is_nav_left(item) ? -1 : 1;

        switch (more_index_) {
        case 0:
            ctrl_.set_ptz_speed(cfg.ptz_speed + delta);
            rebuild_screen();
            break;
        case 1: {
            static const int kSteps[] = {100, 150, 250, 400, 600, 800, 1000};
            int idx = 1;
            for (int i = 0; i < 7; ++i) if (kSteps[i] == cfg.ptz_duration_ms) idx = i;
            idx = (idx + delta + 7) % 7;
            ctrl_.set_ptz_duration_ms(kSteps[idx]);
            rebuild_screen();
            break;
        }
        case 2:
            ctrl_.set_pause_tracking_on_move(!cfg.pause_tracking_on_move);
            rebuild_screen();
            break;
        case 3:
            ctrl_.set_preview_enabled(!cfg.preview_enabled);
            rebuild_screen();
            break;
        case 4:
            if (is_enter_key(item) && is_bridge) {
                ctrl_.refresh_status(true);
                video_index_ = 0;
                switch_screen(Screen::VideoModes);
            }
            break;
        case 5:
            if (is_enter_key(item) && is_bridge) {
                ctrl_.refresh_status(true);
                control_index_ = 0;
                switch_screen(Screen::ImageControls);
            }
            break;
        case 6:
            if (is_enter_key(item) && is_bridge) {
                ctrl_.recover_usb();
                switch_screen(Screen::Live);
            }
            break;
        case 7:
            if (is_enter_key(item) && is_bridge) {
                ctrl_.scan_wifi();
                wifi_index_ = 0;
                switch_screen(Screen::WifiList);
            }
            break;
        case 8:
            if (is_enter_key(item)) {
                switch_screen(Screen::Diagnostics);
            }
            break;
        case 9: {
            static const char *kLangs[] = {"auto", "zh-CN", "en", "ja"};
            int idx = 0;
            for (int i = 0; i < 4; ++i) if (cfg.language == kLangs[i]) idx = i;
            int next = (idx + delta + 4) % 4;
            ctrl_.set_language(kLangs[next]);
            ui_lang_ = resolve_language(kLangs[next]);
            rebuild_fonts_for_lang(ui_lang_);
            rebuild_screen();
            break;
        }
        case 10:
            if (is_enter_key(item) && is_bridge) {
                ctrl_.reboot_bridge();
                switch_screen(Screen::Live);
            }
            break;
        case 11:
            if (is_enter_key(item)) {
                ctrl_.disconnect();
                switch_screen(Screen::Live);
            }
            break;
        }
    }
}

void KandaoFocusApp::handle_video_modes_key(const struct key_item &item) {
    const auto &modes = snap_.options.modes;
    int count = static_cast<int>(modes.size());
    if (count > 0 && is_nav_up(item)) {
        video_index_ = (video_index_ - 1 + count) % count;
        rebuild_screen();
        return;
    }
    if (count > 0 && is_nav_down(item)) {
        video_index_ = (video_index_ + 1) % count;
        rebuild_screen();
        return;
    }
    int slot = quick_slot_for_key(item);
    if (slot == 0) { switch_screen(Screen::More); return; }
    if (slot == 1) { ctrl_.refresh_status(true); return; }
    if ((slot == 2 || is_enter_key(item)) && count > 0 && video_index_ < count) {
        ctrl_.select_video_mode(modes[static_cast<size_t>(video_index_)].id);
        switch_screen(Screen::Live);
    }
}

void KandaoFocusApp::handle_controls_key(const struct key_item &item) {
    const auto &ctrls = snap_.options.controls;
    int count = static_cast<int>(ctrls.size());
    if (count > 0 && is_nav_up(item)) {
        control_index_ = (control_index_ - 1 + count) % count;
        rebuild_screen();
        return;
    }
    if (count > 0 && is_nav_down(item)) {
        control_index_ = (control_index_ + 1) % count;
        rebuild_screen();
        return;
    }
    int slot = quick_slot_for_key(item);
    if (slot == 0) { switch_screen(Screen::More); return; }
    if (slot == 1) { ctrl_.refresh_status(true); return; }

    if (count > 0 && control_index_ < count &&
        (is_nav_left(item) || is_nav_right(item) || is_enter_key(item))) {
        const auto &c = ctrls[static_cast<size_t>(control_index_)];
        if (!c.writable) return;
        int64_t next = c.value;
        if (c.kind == "bool") {
            next = c.value ? 0 : 1;
        } else if (!c.choices.empty()) {
            int ci = 0;
            for (int i = 0; i < static_cast<int>(c.choices.size()); ++i) {
                if (c.choices[static_cast<size_t>(i)].value == c.value) { ci = i; break; }
            }
            int d = is_nav_left(item) ? -1 : 1;
            int nc = (ci + d + static_cast<int>(c.choices.size())) % static_cast<int>(c.choices.size());
            next = c.choices[static_cast<size_t>(nc)].value;
        } else {
            int64_t step = std::max<int64_t>(1, c.step);
            int64_t span = c.max_val - c.min_val;
            if (span > step * 25) step = ((span / 20) / step) * step;
            if (step < 1) step = 1;
            int d = is_nav_left(item) ? -1 : 1;
            next = std::max(c.min_val, std::min(c.max_val, c.value + d * step));
        }
        if (next != c.value) {
            ctrl_.set_camera_control(c.id, next);
        }
    }
}

void KandaoFocusApp::handle_diagnostics_key(const struct key_item &item) {
    int slot = quick_slot_for_key(item);
    if (slot == 0) { switch_screen(Screen::More); return; }
    if (slot == 1 && snap_.status.connected) { ctrl_.refresh_status(true); return; }
}

void KandaoFocusApp::handle_wifi_list_key(const struct key_item &item) {
    const auto &nets = snap_.wifi_networks;
    int count = static_cast<int>(nets.size());
    if (count > 0 && is_nav_up(item)) {
        wifi_index_ = (wifi_index_ - 1 + count) % count;
        rebuild_screen();
        return;
    }
    if (count > 0 && is_nav_down(item)) {
        wifi_index_ = (wifi_index_ + 1) % count;
        rebuild_screen();
        return;
    }
    int slot = quick_slot_for_key(item);
    if (slot == 0) { switch_screen(Screen::More); return; }
    if (slot == 1) { ctrl_.scan_wifi(); return; }
    if ((slot == 2 || is_enter_key(item)) && count > 0 && wifi_index_ < count) {
        pending_wifi_ssid_ = nets[static_cast<size_t>(wifi_index_)].ssid;
        draft_text_.clear();
        switch_screen(Screen::WifiPassword);
    }
}

void KandaoFocusApp::handle_text_entry_key(const struct key_item &item) {
    if (!text_area_) return;
    if (item.key_code == KEY_BACKSPACE || item.codepoint == LV_KEY_BACKSPACE) {
        lv_textarea_delete_char(text_area_);
        return;
    }
    if (item.key_code == KEY_DELETE || item.codepoint == LV_KEY_DEL) {
        lv_textarea_delete_char_forward(text_area_);
        return;
    }
    if (item.key_code == KEY_LEFT) {
        lv_textarea_cursor_left(text_area_);
        return;
    }
    if (item.key_code == KEY_RIGHT) {
        lv_textarea_cursor_right(text_area_);
        return;
    }
    if (is_enter_key(item)) {
        std::string val = lv_textarea_get_text(text_area_);
        if (screen_ == Screen::AddHost) {
            std::string base, err;
            if (normalize_bridge_host(val, base, err)) {
                ctrl_.add_saved_host(val);
                ctrl_.connect_bridge(val);
                switch_screen(Screen::Live);
            } else {
                show_toast(err, true, 2200);
            }
        } else if (screen_ == Screen::WifiPassword) {
            ctrl_.configure_wifi(pending_wifi_ssid_, val);
            switch_screen(Screen::Live);
        }
        return;
    }
    if (is_printable_utf8(item)) {
        lv_textarea_add_text(text_area_, item.utf8);
    }
}

bool KandaoFocusApp::capture_png(const std::string &path) {
#if LV_USE_SNAPSHOT
    lv_obj_t *scr = lv_screen_active();
    if (!scr) return false;
    lv_refr_now(nullptr);
    lv_draw_buf_t *buf = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB888);
    if (!buf) return false;

    const uint32_t w = buf->header.w;
    const uint32_t h = buf->header.h;
    const uint32_t stride = buf->header.stride;
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3u);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *row = buf->data + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < w; ++x) {
            size_t dst = (static_cast<size_t>(y) * w + x) * 3u;
            rgb[dst + 0] = row[x * 3u + 2u];
            rgb[dst + 1] = row[x * 3u + 1u];
            rgb[dst + 2] = row[x * 3u + 0u];
        }
    }
    lv_draw_buf_destroy(buf);
    return write_rgb24_png(path, rgb.data(), w, h);
#else
    (void)path;
    return false;
#endif
}

}  // namespace kfocus
