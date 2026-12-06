#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kfocus {

enum class TransportMode {
    None = 0,
    UsbDirect = 1,
    NetBridge = 2,
};

struct VideoMode {
    int id = 0;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    std::string codec;  // "MJPEG", "H264", "YUYV"
};

struct ControlChoice {
    int value = 0;
    std::string label;
};

struct CameraControl {
    std::string id;
    std::string label;
    std::string kind;   // "range", "bool", "enum"
    std::string unit;
    bool ready = false;
    bool writable = false;
    std::string blocked_by;
    int64_t value = 0;
    int64_t min_val = 0;
    int64_t max_val = 0;
    int64_t step = 1;
    bool has_default = false;
    int64_t default_val = 0;
    std::vector<ControlChoice> choices;
};

struct BridgeWifiNetwork {
    std::string ssid;
    int rssi = 0;
    std::string auth;
};

struct DiscoveredBridge {
    std::string host;       // e.g. "192.168.199.88" or "192.168.199.88:80"
    std::string xaddr;      // e.g. "http://192.168.199.88/onvif/device_service"
    std::string source_ip;
};

struct UsbDeviceInfo {
    bool present = false;
    int bus = 0;
    int devnum = 0;
    uint8_t vc_interface = 0;
    std::string usbfs_path;   // /dev/bus/usb/BBB/DDD
    std::string video_device; // /dev/videoN
    std::string sysfs_dir;
    std::string error;
};

struct CameraStatus {
    TransportMode mode = TransportMode::None;
    bool connected = false;
    bool control_ready = false;
    bool streaming = false;
    bool maintenance = false;
    bool settings_pending = false;
    bool usb_recovering = false;

    std::string target_label;   // "USB 3283:1110" or "http://192.168.4.1"
    std::string codec;          // "MJPEG" / "H264" / "none"
    int width = 0;
    int height = 0;
    double fps = 0.0;
    uint32_t sequence = 0;

    bool tracking_known = false;
    bool tracking_enabled = false;
    uint8_t tracking_raw[5] = {0};

    std::string firmware_version;   // e.g. "v1.2.1" (USB) or bridge firmware version
    std::string board_profile;      // bridge profile
    std::string usb_host_port;      // bridge port
    std::string last_error;

    // Extra USB XU readouts (hex)
    std::string gestures_hex;
    std::string image_hex;
    std::string more_hex;
    std::string desk_view_hex;
    std::string stream_hex;

    // Bridge network + system telemetry
    std::string sta_ip;
    std::string ap_ip;
    std::string ap_ssid;
    std::string sta_ssid;
    bool sta_connected = false;
    uint64_t uptime_ms = 0;
    uint64_t free_internal_bytes = 0;
    uint64_t free_psram_bytes = 0;
    uint32_t usb_timeouts = 0;
    uint32_t usb_recoveries = 0;
};

struct CameraOptions {
    bool loaded = false;
    uint32_t epoch = 0;
    bool probe_enabled = false;
    bool video_pending = false;
    bool control_pending = false;
    int selected_mode = -1;
    std::string video_error;
    std::string control_error;
    std::vector<VideoMode> modes;
    std::vector<CameraControl> controls;
};

struct PreviewFrame {
    uint64_t seq = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgb565;  // width * height * 2 bytes
};

struct AppConfig {
    std::string preferred_mode = "auto";  // "auto", "usb", "net"
    std::string last_host = "192.168.4.1";
    std::vector<std::string> saved_hosts = {"192.168.4.1"};
    int ptz_speed = 5;           // 1..20
    int ptz_duration_ms = 150;   // 1..1000
    bool pause_tracking_on_move = false;
    bool preview_enabled = true;
    std::string language = "auto";  // "auto", "zh-CN", "en", "ja"
    std::string snapshot_dir;       // default ~/Pictures/KandaoFocus
};

struct ControllerSnapshot {
    uint64_t revision = 0;
    bool busy = false;
    bool scanning = false;
    bool moving = false;
    std::string move_direction;
    std::string status_banner;
    std::string error_banner;
    std::string last_snapshot_path;
    int snapshot_count = 0;

    CameraStatus status;
    CameraOptions options;
    UsbDeviceInfo usb_probe;
    std::vector<DiscoveredBridge> discovered_bridges;
    std::vector<BridgeWifiNetwork> wifi_networks;
    bool wifi_scanning = false;

    uint64_t preview_seq = 0;
    float preview_fps = 0.0f;
};

}  // namespace kfocus
