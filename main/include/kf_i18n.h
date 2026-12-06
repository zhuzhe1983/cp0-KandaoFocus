#pragma once

#include <string>

namespace kfocus {

enum class UiLang {
    En = 0,
    ZhCn = 1,
    Ja = 2,
};

struct UiStrings {
    const char *app_title;
    const char *status_usb;
    const char *status_net;
    const char *status_offline;
    const char *status_moving;
    const char *ai_on;
    const char *ai_off;
    const char *ai_unknown;
    const char *val_on;
    const char *val_off;

    // Bottom 4/5/6/7/8 quick-action labels (fit 54px lane)
    const char *qa_target;
    const char *qa_snap;
    const char *qa_stop;
    const char *qa_ai;
    const char *qa_more;
    const char *qa_back;
    const char *qa_scan;
    const char *qa_connect;
    const char *qa_add;
    const char *qa_wifi;
    const char *qa_apply;
    const char *qa_refresh;

    // Live screen hints & overlays
    const char *no_camera_title;
    const char *no_camera_hint;
    const char *h264_preview_hint;
    const char *preview_paused;
    const char *ptz_hint;

    // Screen titles
    const char *targets_title;
    const char *more_title;
    const char *video_title;
    const char *controls_title;
    const char *diag_title;
    const char *wifi_title;
    const char *add_host_title;
    const char *wifi_pass_title;

    // Target items
    const char *usb_direct;
    const char *usb_ready;
    const char *usb_absent;
    const char *ap_default;
    const char *scanning_lan;

    // Settings/More items
    const char *opt_ptz_speed;
    const char *opt_ptz_dur;
    const char *opt_pause_ai;
    const char *opt_preview;
    const char *opt_video_modes;
    const char *opt_img_controls;
    const char *opt_recover_usb;
    const char *opt_wifi_setup;
    const char *opt_diagnostics;
    const char *opt_reboot;
    const char *opt_language;
    const char *opt_disconnect;

    // Form hints
    const char *hint_text_entry;
    const char *field_host;
    const char *field_ssid;
    const char *field_pass;
    const char *no_items;
    const char *no_pos_feedback;
};

UiLang resolve_language(const std::string &pref);
const UiStrings &ui_strings(UiLang lang);
std::string language_display_name(const std::string &pref, UiLang active);

}  // namespace kfocus
