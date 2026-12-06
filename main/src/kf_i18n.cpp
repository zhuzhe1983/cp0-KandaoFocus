#include "kf_i18n.h"

#include <cctype>
#include <cstdlib>

namespace kfocus {
namespace {

const UiStrings kEn = {
    .app_title = "Kandao Focus",
    .status_usb = "USB",
    .status_net = "NET",
    .status_offline = "OFFLINE",
    .status_moving = "MOVING",
    .ai_on = "AI ON",
    .ai_off = "AI OFF",
    .ai_unknown = "AI ?",
    .val_on = "ON",
    .val_off = "OFF",

    .qa_target = "Target",
    .qa_snap = "Snap",
    .qa_stop = "STOP",
    .qa_ai = "AI",
    .qa_more = "More",
    .qa_back = "Back",
    .qa_scan = "Scan",
    .qa_connect = "Link",
    .qa_add = "AddIP",
    .qa_wifi = "Wi-Fi",
    .qa_apply = "Apply",
    .qa_refresh = "Sync",

    .no_camera_title = "No Camera Connected",
    .no_camera_hint = "Press 4 Target for USB / LAN",
    .h264_preview_hint = "H.264 stream active\nSwitch to MJPEG in 8 More\nfor live LCD preview",
    .preview_paused = "Preview OFF (8 More)",
    .ptz_hint = "F/X/Z/C Move  Space STOP  Q/E Spd",

    .targets_title = "Camera Targets",
    .more_title = "Camera Settings",
    .video_title = "Video Modes",
    .controls_title = "Image Controls",
    .diag_title = "Diagnostics",
    .wifi_title = "Bridge Wi-Fi",
    .add_host_title = "Add Bridge Host",
    .wifi_pass_title = "Wi-Fi Password",

    .usb_direct = "USB Direct (3283:1110)",
    .usb_ready = "Ready",
    .usb_absent = "Not Found",
    .ap_default = "Bridge AP (192.168.4.1)",
    .scanning_lan = "Scanning LAN...",

    .opt_ptz_speed = "PTZ Speed",
    .opt_ptz_dur = "Step Duration",
    .opt_pause_ai = "Pause AI on Move",
    .opt_preview = "Live Preview",
    .opt_video_modes = "Video Modes",
    .opt_img_controls = "Image Controls",
    .opt_recover_usb = "Recover USB Camera",
    .opt_wifi_setup = "Bridge Wi-Fi Setup",
    .opt_diagnostics = "Status & Diagnostics",
    .opt_reboot = "Reboot Bridge",
    .opt_language = "Language",
    .opt_disconnect = "Disconnect",

    .hint_text_entry = "Enter Confirm   Bksp Del   Esc Back",
    .field_host = "Bridge IP or host:port",
    .field_ssid = "Wi-Fi SSID",
    .field_pass = "Password (empty = open)",
    .no_items = "No items available",
    .no_pos_feedback = "Note: No mechanical angle feedback",
};

const UiStrings kZhCn = {
    .app_title = "Kandao Focus",
    .status_usb = "USB",
    .status_net = "网络",
    .status_offline = "离线",
    .status_moving = "移动中",
    .ai_on = "AI开",
    .ai_off = "AI关",
    .ai_unknown = "AI?",
    .val_on = "开",
    .val_off = "关",

    .qa_target = "连接",
    .qa_snap = "拍照",
    .qa_stop = "急停",
    .qa_ai = "跟踪",
    .qa_more = "设置",
    .qa_back = "返回",
    .qa_scan = "扫描",
    .qa_connect = "连接",
    .qa_add = "加IP",
    .qa_wifi = "配网",
    .qa_apply = "应用",
    .qa_refresh = "刷新",

    .no_camera_title = "未连接摄像头",
    .no_camera_hint = "按 4 连接 USB 或局域网桥接",
    .h264_preview_hint = "当前为 H.264 编码\n按 8 设置切回 MJPEG\n即可在本机实时预览",
    .preview_paused = "实时预览已关闭（8 设置）",
    .ptz_hint = "F/X/Z/C云台  空格急停  Q/E速度",

    .targets_title = "摄像头连接",
    .more_title = "相机设置",
    .video_title = "视频模式",
    .controls_title = "画面参数",
    .diag_title = "状态与诊断",
    .wifi_title = "桥接 Wi-Fi 配网",
    .add_host_title = "添加桥接地址",
    .wifi_pass_title = "输入 Wi-Fi 密码",

    .usb_direct = "USB 直连 (3283:1110)",
    .usb_ready = "就绪",
    .usb_absent = "未检测到",
    .ap_default = "热点默认 (192.168.4.1)",
    .scanning_lan = "正在扫描局域网...",

    .opt_ptz_speed = "云台速度",
    .opt_ptz_dur = "单步时长",
    .opt_pause_ai = "移动时暂停AI",
    .opt_preview = "实时预览",
    .opt_video_modes = "视频分辨率/编码",
    .opt_img_controls = "画面与变焦参数",
    .opt_recover_usb = "软件恢复 USB",
    .opt_wifi_setup = "桥接 Wi-Fi 配网",
    .opt_diagnostics = "状态与诊断信息",
    .opt_reboot = "重启网络桥",
    .opt_language = "界面语言",
    .opt_disconnect = "断开连接",

    .hint_text_entry = "Enter 确认   Bksp 删除   Esc 返回",
    .field_host = "桥接 IP 或 host:port",
    .field_ssid = "Wi-Fi 名称",
    .field_pass = "密码（留空为开放网络）",
    .no_items = "暂无可用选项",
    .no_pos_feedback = "提示：云台无机械角度反馈",
};

const UiStrings kJa = {
    .app_title = "Kandao Focus",
    .status_usb = "USB",
    .status_net = "LAN",
    .status_offline = "未接続",
    .status_moving = "動作中",
    .ai_on = "AI入",
    .ai_off = "AI切",
    .ai_unknown = "AI?",
    .val_on = "オン",
    .val_off = "オフ",

    .qa_target = "接続",
    .qa_snap = "撮影",
    .qa_stop = "停止",
    .qa_ai = "追尾",
    .qa_more = "設定",
    .qa_back = "戻る",
    .qa_scan = "検索",
    .qa_connect = "接続",
    .qa_add = "追加",
    .qa_wifi = "Wi-Fi",
    .qa_apply = "適用",
    .qa_refresh = "更新",

    .no_camera_title = "カメラ未接続",
    .no_camera_hint = "4 接続 から USB / LAN を選択",
    .h264_preview_hint = "H.264 配信中\n8 設定 で MJPEG に切替すると\nライブ表示できます",
    .preview_paused = "プレビュー停止中 (8 設定)",
    .ptz_hint = "F/X/Z/C移動  Space停止  Q/E速度",

    .targets_title = "カメラ接続先",
    .more_title = "カメラ設定",
    .video_title = "映像モード",
    .controls_title = "画質設定",
    .diag_title = "診断情報",
    .wifi_title = "ブリッジ Wi-Fi",
    .add_host_title = "ホスト追加",
    .wifi_pass_title = "Wi-Fi パスワード",

    .usb_direct = "USB 直結 (3283:1110)",
    .usb_ready = "接続可",
    .usb_absent = "未検出",
    .ap_default = "AP 既定 (192.168.4.1)",
    .scanning_lan = "LAN を検索中...",

    .opt_ptz_speed = "PTZ 速度",
    .opt_ptz_dur = "ステップ時間",
    .opt_pause_ai = "移動時 AI 一時停止",
    .opt_preview = "ライブ映像",
    .opt_video_modes = "映像モード",
    .opt_img_controls = "画質・ズーム",
    .opt_recover_usb = "USB ソフト復帰",
    .opt_wifi_setup = "Wi-Fi 設定",
    .opt_diagnostics = "状態と診断",
    .opt_reboot = "ブリッジ再起動",
    .opt_language = "言語",
    .opt_disconnect = "切断",

    .hint_text_entry = "Enter 決定   Bksp 削除   Esc 戻る",
    .field_host = "ブリッジ IP または host:port",
    .field_ssid = "Wi-Fi SSID",
    .field_pass = "パスワード（空欄でオープン）",
    .no_items = "項目がありません",
    .no_pos_feedback = "注：ジンバル角度の絶対値取得は非対応",
};

UiLang detect_system_lang() {
    const char *vars[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    for (const char *v : vars) {
        const char *val = std::getenv(v);
        if (!val || !val[0]) continue;
        std::string s(val);
        for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (s.rfind("zh", 0) == 0) return UiLang::ZhCn;
        if (s.rfind("ja", 0) == 0) return UiLang::Ja;
        if (s.rfind("en", 0) == 0) return UiLang::En;
    }
    return UiLang::En;
}

}  // namespace

UiLang resolve_language(const std::string &pref) {
    if (pref == "zh-CN") return UiLang::ZhCn;
    if (pref == "ja") return UiLang::Ja;
    if (pref == "en") return UiLang::En;
    return detect_system_lang();
}

const UiStrings &ui_strings(UiLang lang) {
    switch (lang) {
    case UiLang::ZhCn: return kZhCn;
    case UiLang::Ja: return kJa;
    case UiLang::En:
    default: return kEn;
    }
}

std::string language_display_name(const std::string &pref, UiLang active) {
    if (pref == "auto") {
        if (active == UiLang::ZhCn) return "自动 (中文)";
        if (active == UiLang::Ja) return "自動 (日本語)";
        return "Auto (EN)";
    }
    if (pref == "zh-CN") return "简体中文";
    if (pref == "ja") return "日本語";
    return "English";
}

}  // namespace kfocus
