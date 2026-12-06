#pragma once

#include "keyboard_input.h"
#include "kf_controller.h"
#include "kf_i18n.h"
#include "lvgl/lvgl.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kfocus {

class KandaoFocusApp {
public:
    KandaoFocusApp(FocusController &controller, std::string exe_dir);
    ~KandaoFocusApp();

    void init();
    void tick();
    void handle_key(const struct key_item &item);
    bool quit_requested() const { return quit_requested_; }
    bool capture_png(const std::string &path);

private:
    enum class Screen {
        Live,
        Targets,
        More,
        VideoModes,
        ImageControls,
        Diagnostics,
        WifiList,
        AddHost,
        WifiPassword,
    };

    struct QuickAction {
        const char *label = nullptr;
        uint32_t accent_color = 0;  // 0 = normal surface
        bool enabled = false;
    };

    static uint64_t now_ms();
    static void keyboard_event_cb(lv_event_t *e);
    static void sdl_key_cb(lv_event_t *e);

    void init_fonts();
    void rebuild_fonts_for_lang(UiLang lang);
    const lv_font_t *font_body() const;
    const lv_font_t *font_title() const;
    const lv_font_t *font_quick() const;
    const lv_font_t *font_mono() const;

    void switch_screen(Screen next);
    void rebuild_screen();
    void refresh_live_preview_only();
    void show_toast(const std::string &msg, bool is_err, uint64_t duration_ms = 2200);

    void build_header(lv_obj_t *root, const std::string &title,
                      const std::string &badge_text, uint32_t badge_color);
    void build_quick_bar(lv_obj_t *root, const QuickAction slots[5]);
    void build_hint_bar(lv_obj_t *root, const char *text);

    void build_live_screen(lv_obj_t *root);
    void build_targets_screen(lv_obj_t *root);
    void build_more_screen(lv_obj_t *root);
    void build_video_modes_screen(lv_obj_t *root);
    void build_controls_screen(lv_obj_t *root);
    void build_diagnostics_screen(lv_obj_t *root);
    void build_wifi_list_screen(lv_obj_t *root);
    void build_text_entry_screen(lv_obj_t *root, const std::string &title,
                                 const std::string &field_label,
                                 const std::string &initial_val, bool password);

    void handle_live_key(const struct key_item &item);
    void handle_targets_key(const struct key_item &item);
    void handle_more_key(const struct key_item &item);
    void handle_video_modes_key(const struct key_item &item);
    void handle_controls_key(const struct key_item &item);
    void handle_diagnostics_key(const struct key_item &item);
    void handle_wifi_list_key(const struct key_item &item);
    void handle_text_entry_key(const struct key_item &item);

    bool is_text_entry_screen() const {
        return screen_ == Screen::AddHost || screen_ == Screen::WifiPassword;
    }

    FocusController &ctrl_;
    std::string exe_dir_;
    UiLang ui_lang_ = UiLang::En;
    Screen screen_ = Screen::Live;

    ControllerSnapshot snap_;
    uint64_t last_revision_ = 0;
    uint64_t rendered_preview_seq_ = 0;
    std::string last_status_banner_;
    std::string last_error_banner_;

    // Live screen fast-update widgets
    lv_obj_t *preview_img_ = nullptr;
    lv_obj_t *preview_placeholder_ = nullptr;
    lv_obj_t *fps_label_ = nullptr;
    lv_image_dsc_t preview_dsc_{};
    std::shared_ptr<const PreviewFrame> active_frame_;

    // Toast state
    std::string toast_text_;
    bool toast_error_ = false;
    uint64_t toast_until_ms_ = 0;
    lv_obj_t *toast_obj_ = nullptr;

    // Navigation indices
    int target_index_ = 0;
    int more_index_ = 0;
    int video_index_ = 0;
    int control_index_ = 0;
    int wifi_index_ = 0;

    // Text-entry state
    lv_obj_t *text_area_ = nullptr;
    std::string pending_wifi_ssid_;
    std::string draft_text_;

    // Long-Esc exit tracking
    bool esc_down_ = false;
    uint64_t esc_down_ms_ = 0;
    bool quit_requested_ = false;

    struct FontSet {
        bool attempted = false;
        std::vector<unsigned char> data;
        lv_font_t *f12 = nullptr;
        lv_font_t *f14 = nullptr;
    };
    FontSet font_latin_;
    FontSet font_mono_;
    FontSet font_sc_;
    FontSet font_jp_;
};

}  // namespace kfocus
