#pragma once

#include "kf_net.h"
#include "kf_protocol.h"
#include "kf_types.h"
#include "kf_usb.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace kfocus {

class FocusController {
public:
    explicit FocusController(std::string config_path = {});
    ~FocusController();

    void start();
    void shutdown();

    AppConfig config() const;
    ControllerSnapshot snapshot() const;
    std::shared_ptr<const PreviewFrame> latest_preview() const;

    // Actions (all async, non-blocking for UI thread)
    void auto_connect();
    void connect_usb();
    void connect_bridge(const std::string &host);
    void disconnect();

    void scan_targets();
    void refresh_status(bool include_options = true);
    void move_step(Direction dir);
    void move_step_custom(Direction dir, int speed, int duration_ms);
    void emergency_stop();
    void toggle_tracking();
    void set_tracking(bool enabled);
    void capture_snapshot();

    void select_video_mode(int mode_id);
    void set_camera_control(const std::string &id, int64_t value);
    void recover_usb();
    void reboot_bridge();
    void scan_wifi();
    void configure_wifi(const std::string &ssid, const std::string &password);

    // Config mutations (persisted immediately)
    void set_ptz_speed(int speed);
    void set_ptz_duration_ms(int duration_ms);
    void set_pause_tracking_on_move(bool enabled);
    void set_preview_enabled(bool enabled);
    void set_language(const std::string &lang);
    void add_saved_host(const std::string &host);
    void clear_banners();

private:
    enum class CmdKind {
        AutoConnect,
        ConnectUsb,
        ConnectBridge,
        ScanTargets,
        RefreshStatus,
        MoveStep,
        EmergencyStop,
        SetTracking,
        CaptureSnapshot,
        SelectVideoMode,
        SetCameraControl,
        RecoverUsb,
        RebootBridge,
        ScanWifi,
        ConfigureWifi,
    };

    struct Command {
        CmdKind kind;
        std::string a;
        std::string b;
        int i1 = 0;
        int i2 = 0;
        int64_t i64 = 0;
        bool flag = false;
    };

    void enqueue(Command cmd, bool front = false);
    void bump_revision_locked();
    void save_config_locked();
    void count_snapshots_locked();
    void push_preview_frame(std::vector<uint8_t> &&rgb565, uint32_t w, uint32_t h);

    void cmd_loop();
    void preview_loop();
    void poll_loop();

    void do_connect_usb();
    void do_connect_bridge(const std::string &host);
    void do_refresh_status(bool include_options);

    std::string config_path_;
    mutable std::mutex mutex_;
    std::condition_variable cmd_cv_;
    std::condition_variable preview_cv_;

    AppConfig config_;
    ControllerSnapshot state_;
    std::string active_host_;
    TransportMode active_mode_ = TransportMode::None;

    std::deque<Command> queue_;
    std::shared_ptr<const PreviewFrame> latest_frame_;
    uint64_t preview_seq_ = 0;
    uint64_t fps_window_start_ms_ = 0;
    int fps_window_frames_ = 0;

    UsbCameraClient usb_client_;

    std::atomic<bool> stop_{false};
    std::atomic<bool> move_cancel_{false};
    std::atomic<uint64_t> preview_epoch_{0};
    bool started_ = false;

    std::thread cmd_thread_;
    std::thread preview_thread_;
    std::thread poll_thread_;
};

}  // namespace kfocus
