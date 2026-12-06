#include "kf_controller.h"

#include "kf_config.h"
#include "kf_image.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace kfocus {
namespace fs = std::filesystem;

namespace {

uint64_t steady_now_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string timestamp_filename(const std::string &dir) {
    std::time_t t = std::time(nullptr);
    std::tm lt{};
    localtime_r(&t, &lt);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "focus-%04d%02d%02d-%02d%02d%02d.jpg",
                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
                  lt.tm_hour, lt.tm_min, lt.tm_sec);
    fs::path base = fs::path(dir) / buf;
    std::error_code ec;
    if (!fs::exists(base, ec)) return base.string();
    for (int i = 1; i < 100; ++i) {
        char suf[80];
        std::snprintf(suf, sizeof(suf), "focus-%04d%02d%02d-%02d%02d%02d-%02d.jpg",
                      lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
                      lt.tm_hour, lt.tm_min, lt.tm_sec, i);
        fs::path cand = fs::path(dir) / suf;
        if (!fs::exists(cand, ec)) return cand.string();
    }
    return base.string();
}

}  // namespace

FocusController::FocusController(std::string config_path)
    : config_path_(config_path.empty() ? default_config_path() : std::move(config_path)) {
    load_app_config(config_path_, config_);
    if (config_.snapshot_dir.empty()) config_.snapshot_dir = default_snapshot_dir();
    count_snapshots_locked();
}

FocusController::~FocusController() {
    shutdown();
}

void FocusController::start() {
    std::lock_guard<std::mutex> lk(mutex_);
    if (started_) return;
    NetBridgeClient::global_init();
    stop_.store(false);
    move_cancel_.store(false);
    started_ = true;
    cmd_thread_ = std::thread(&FocusController::cmd_loop, this);
    preview_thread_ = std::thread(&FocusController::preview_loop, this);
    poll_thread_ = std::thread(&FocusController::poll_loop, this);
}

void FocusController::shutdown() {
    TransportMode mode_to_stop = TransportMode::None;
    std::string host_to_stop;
    bool was_moving = false;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!started_) return;
        mode_to_stop = active_mode_;
        host_to_stop = active_host_;
        was_moving = state_.moving;
        stop_.store(true);
        move_cancel_.store(true);
        preview_epoch_.fetch_add(1);
        queue_.clear();
        started_ = false;
    }
    cmd_cv_.notify_all();
    preview_cv_.notify_all();
    if (cmd_thread_.joinable()) cmd_thread_.join();
    if (preview_thread_.joinable()) preview_thread_.join();
    if (poll_thread_.joinable()) poll_thread_.join();

    // Final best-effort STOP if a move was in progress during shutdown
    if (was_moving) {
        std::string ignored;
        if (mode_to_stop == TransportMode::NetBridge && !host_to_stop.empty()) {
            NetBridgeClient::stop(host_to_stop, ignored, nullptr);
        } else if (mode_to_stop == TransportMode::UsbDirect) {
            usb_client_.stop(true, Direction::Up, ignored);
        }
    }
    NetBridgeClient::global_cleanup();
}

AppConfig FocusController::config() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return config_;
}

ControllerSnapshot FocusController::snapshot() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return state_;
}

std::shared_ptr<const PreviewFrame> FocusController::latest_preview() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return latest_frame_;
}

void FocusController::bump_revision_locked() {
    state_.revision++;
}

void FocusController::save_config_locked() {
    std::string ignored;
    save_app_config(config_path_, config_, ignored);
}

void FocusController::count_snapshots_locked() {
    int count = 0;
    std::error_code ec;
    if (!config_.snapshot_dir.empty() && fs::is_directory(config_.snapshot_dir, ec)) {
        for (const auto &ent : fs::directory_iterator(config_.snapshot_dir, ec)) {
            if (ent.is_regular_file(ec) && ent.path().extension() == ".jpg") count++;
        }
    }
    state_.snapshot_count = count;
}

void FocusController::enqueue(Command cmd, bool front) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (front) queue_.push_front(std::move(cmd));
        else queue_.push_back(std::move(cmd));
        state_.busy = true;
        bump_revision_locked();
    }
    cmd_cv_.notify_one();
}

void FocusController::auto_connect() {
    enqueue(Command{CmdKind::AutoConnect});
}

void FocusController::connect_usb() {
    enqueue(Command{CmdKind::ConnectUsb});
}

void FocusController::connect_bridge(const std::string &host) {
    Command c{CmdKind::ConnectBridge};
    c.a = host;
    enqueue(std::move(c));
}

void FocusController::disconnect() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        move_cancel_.store(true);
        active_mode_ = TransportMode::None;
        active_host_.clear();
        state_.status = CameraStatus{};
        state_.options = CameraOptions{};
        state_.moving = false;
        state_.move_direction.clear();
        latest_frame_.reset();
        preview_epoch_.fetch_add(1);
        bump_revision_locked();
    }
    preview_cv_.notify_all();
}

void FocusController::scan_targets() {
    enqueue(Command{CmdKind::ScanTargets});
}

void FocusController::refresh_status(bool include_options) {
    Command c{CmdKind::RefreshStatus};
    c.flag = include_options;
    enqueue(std::move(c));
}

void FocusController::move_step(Direction dir) {
    AppConfig cfg = config();
    move_step_custom(dir, cfg.ptz_speed, cfg.ptz_duration_ms);
}

void FocusController::move_step_custom(Direction dir, int speed, int duration_ms) {
    Command c{CmdKind::MoveStep};
    c.i1 = static_cast<int>(dir);
    c.i2 = std::max(kMinSpeed, std::min(kMaxSpeed, speed));
    c.i64 = std::max(kMinDurationMs, std::min(kMaxDurationMs, duration_ms));
    enqueue(std::move(c));
}

void FocusController::emergency_stop() {
    move_cancel_.store(true);
    // Drop queued MoveStep commands so STOP executes immediately
    {
        std::lock_guard<std::mutex> lk(mutex_);
        queue_.erase(std::remove_if(queue_.begin(), queue_.end(),
                                    [](const Command &c) { return c.kind == CmdKind::MoveStep; }),
                     queue_.end());
        queue_.push_front(Command{CmdKind::EmergencyStop});
        state_.busy = true;
        bump_revision_locked();
    }
    cmd_cv_.notify_one();
}

void FocusController::toggle_tracking() {
    bool cur = false;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        cur = state_.status.tracking_enabled;
    }
    set_tracking(!cur);
}

void FocusController::set_tracking(bool enabled) {
    Command c{CmdKind::SetTracking};
    c.flag = enabled;
    enqueue(std::move(c));
}

void FocusController::capture_snapshot() {
    enqueue(Command{CmdKind::CaptureSnapshot});
}

void FocusController::select_video_mode(int mode_id) {
    Command c{CmdKind::SelectVideoMode};
    c.i1 = mode_id;
    enqueue(std::move(c));
}

void FocusController::set_camera_control(const std::string &id, int64_t value) {
    Command c{CmdKind::SetCameraControl};
    c.a = id;
    c.i64 = value;
    enqueue(std::move(c));
}

void FocusController::recover_usb() {
    enqueue(Command{CmdKind::RecoverUsb});
}

void FocusController::reboot_bridge() {
    enqueue(Command{CmdKind::RebootBridge});
}

void FocusController::scan_wifi() {
    enqueue(Command{CmdKind::ScanWifi});
}

void FocusController::configure_wifi(const std::string &ssid, const std::string &password) {
    Command c{CmdKind::ConfigureWifi};
    c.a = ssid;
    c.b = password;
    enqueue(std::move(c));
}

void FocusController::set_ptz_speed(int speed) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.ptz_speed = std::max(kMinSpeed, std::min(kMaxSpeed, speed));
    save_config_locked();
    bump_revision_locked();
}

void FocusController::set_ptz_duration_ms(int duration_ms) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.ptz_duration_ms = std::max(kMinDurationMs, std::min(kMaxDurationMs, duration_ms));
    save_config_locked();
    bump_revision_locked();
}

void FocusController::set_pause_tracking_on_move(bool enabled) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.pause_tracking_on_move = enabled;
    save_config_locked();
    bump_revision_locked();
}

void FocusController::set_preview_enabled(bool enabled) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        config_.preview_enabled = enabled;
        if (!enabled) latest_frame_.reset();
        save_config_locked();
        preview_epoch_.fetch_add(1);
        bump_revision_locked();
    }
    preview_cv_.notify_all();
}

void FocusController::set_language(const std::string &lang) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.language = lang;
    save_config_locked();
    bump_revision_locked();
}

void FocusController::add_saved_host(const std::string &host) {
    std::string base, err;
    if (!normalize_bridge_host(host, base, err)) return;
    std::string bare = base.substr(7);
    std::lock_guard<std::mutex> lk(mutex_);
    if (std::find(config_.saved_hosts.begin(), config_.saved_hosts.end(), bare) == config_.saved_hosts.end()) {
        config_.saved_hosts.push_back(bare);
    }
    config_.last_host = bare;
    save_config_locked();
    bump_revision_locked();
}

void FocusController::clear_banners() {
    std::lock_guard<std::mutex> lk(mutex_);
    state_.status_banner.clear();
    state_.error_banner.clear();
    bump_revision_locked();
}

void FocusController::push_preview_frame(std::vector<uint8_t> &&rgb565, uint32_t w, uint32_t h) {
    auto frame = std::make_shared<PreviewFrame>();
    frame->width = w;
    frame->height = h;
    frame->rgb565 = std::move(rgb565);

    uint64_t now = steady_now_ms();
    std::lock_guard<std::mutex> lk(mutex_);
    frame->seq = ++preview_seq_;
    latest_frame_ = std::move(frame);
    state_.preview_seq = preview_seq_;
    if (fps_window_start_ms_ == 0) fps_window_start_ms_ = now;
    fps_window_frames_++;
    if (now - fps_window_start_ms_ >= 1000) {
        state_.preview_fps = static_cast<float>(fps_window_frames_) * 1000.0f /
                             static_cast<float>(now - fps_window_start_ms_);
        fps_window_start_ms_ = now;
        fps_window_frames_ = 0;
    }
    bump_revision_locked();
}

void FocusController::do_connect_usb() {
    UsbDeviceInfo probe = UsbCameraClient::probe_device();
    {
        std::lock_guard<std::mutex> lk(mutex_);
        state_.usb_probe = probe;
        bump_revision_locked();
    }
    if (!probe.present) {
        std::lock_guard<std::mutex> lk(mutex_);
        state_.error_banner = probe.error.empty() ? "USB camera not found" : probe.error;
        bump_revision_locked();
        return;
    }

    CameraStatus st;
    std::string err;
    bool ok = usb_client_.read_status(st, err);
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (ok) {
            active_mode_ = TransportMode::UsbDirect;
            active_host_.clear();
            config_.preferred_mode = "usb";
            save_config_locked();
            state_.status = st;
            state_.options = CameraOptions{};
            state_.error_banner.clear();
            state_.status_banner = "USB Connected";
            preview_epoch_.fetch_add(1);
        } else {
            state_.error_banner = err;
        }
        bump_revision_locked();
    }
    preview_cv_.notify_all();
}

void FocusController::do_connect_bridge(const std::string &host) {
    std::string base, norm_err;
    if (!normalize_bridge_host(host, base, norm_err)) {
        std::lock_guard<std::mutex> lk(mutex_);
        state_.error_banner = norm_err;
        bump_revision_locked();
        return;
    }
    std::string bare = base.substr(7);

    CameraStatus st;
    std::string err;
    auto cancel = [this]() { return stop_.load(); };
    if (!NetBridgeClient::get_status(bare, st, err, cancel)) {
        std::lock_guard<std::mutex> lk(mutex_);
        state_.error_banner = "Bridge " + bare + ": " + err;
        bump_revision_locked();
        return;
    }

    CameraOptions opts;
    std::string oerr;
    NetBridgeClient::get_options(bare, opts, oerr, cancel);

    {
        std::lock_guard<std::mutex> lk(mutex_);
        active_mode_ = TransportMode::NetBridge;
        active_host_ = bare;
        config_.preferred_mode = "net";
        config_.last_host = bare;
        if (std::find(config_.saved_hosts.begin(), config_.saved_hosts.end(), bare) == config_.saved_hosts.end()) {
            config_.saved_hosts.push_back(bare);
        }
        save_config_locked();
        state_.status = st;
        if (opts.loaded) state_.options = opts;
        state_.error_banner.clear();
        state_.status_banner = "Bridge " + bare;
        latest_frame_.reset();
        preview_epoch_.fetch_add(1);
        bump_revision_locked();
    }
    preview_cv_.notify_all();
}

void FocusController::do_refresh_status(bool include_options) {
    TransportMode mode;
    std::string host;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        mode = active_mode_;
        host = active_host_;
    }
    auto cancel = [this]() { return stop_.load(); };

    if (mode == TransportMode::UsbDirect) {
        UsbDeviceInfo probe = UsbCameraClient::probe_device();
        CameraStatus st;
        std::string err;
        bool ok = probe.present && usb_client_.read_status(st, err);
        std::lock_guard<std::mutex> lk(mutex_);
        state_.usb_probe = probe;
        if (ok) {
            state_.status = st;
            state_.error_banner.clear();
        } else if (!probe.present) {
            state_.status.connected = false;
            state_.status.control_ready = false;
            state_.status.streaming = false;
            state_.error_banner = probe.error;
        } else {
            state_.error_banner = err;
        }
        bump_revision_locked();
    } else if (mode == TransportMode::NetBridge && !host.empty()) {
        CameraStatus st;
        std::string err;
        bool ok = NetBridgeClient::get_status(host, st, err, cancel);
        CameraOptions opts;
        bool opts_ok = false;
        if (ok && include_options) {
            std::string oerr;
            opts_ok = NetBridgeClient::get_options(host, opts, oerr, cancel);
        }
        std::lock_guard<std::mutex> lk(mutex_);
        if (ok) {
            state_.status = st;
            if (opts_ok) state_.options = opts;
            state_.error_banner.clear();
        } else {
            state_.status.connected = false;
            state_.status.control_ready = false;
            state_.error_banner = err;
        }
        bump_revision_locked();
    }
}

void FocusController::cmd_loop() {
    auto cancel = [this]() { return stop_.load(); };

    while (!stop_.load()) {
        Command cmd{CmdKind::RefreshStatus};
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cmd_cv_.wait(lk, [this]() { return stop_.load() || !queue_.empty(); });
            if (stop_.load()) break;
            cmd = std::move(queue_.front());
            queue_.pop_front();
        }

        TransportMode mode;
        std::string host;
        AppConfig cfg;
        uint32_t epoch = 0;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            mode = active_mode_;
            host = active_host_;
            cfg = config_;
            epoch = state_.options.epoch;
        }

        switch (cmd.kind) {
        case CmdKind::AutoConnect: {
            UsbDeviceInfo usb = UsbCameraClient::probe_device();
            {
                std::lock_guard<std::mutex> lk(mutex_);
                state_.usb_probe = usb;
                bump_revision_locked();
            }
            if (cfg.preferred_mode != "net" && usb.present) {
                do_connect_usb();
                break;
            }
            if (!cfg.last_host.empty()) {
                CameraStatus st;
                std::string err;
                if (NetBridgeClient::get_status(cfg.last_host, st, err, cancel)) {
                    do_connect_bridge(cfg.last_host);
                    break;
                }
            }
            // Fall back to WS-Discovery on LAN
            auto found = NetBridgeClient::discover(1400, cancel);
            {
                std::lock_guard<std::mutex> lk(mutex_);
                state_.discovered_bridges = found;
                bump_revision_locked();
            }
            if (!found.empty()) {
                do_connect_bridge(found[0].host);
            } else if (usb.present) {
                do_connect_usb();
            } else {
                std::lock_guard<std::mutex> lk(mutex_);
                state_.status_banner = "No camera found — press 4 Target";
                bump_revision_locked();
            }
            break;
        }
        case CmdKind::ConnectUsb:
            do_connect_usb();
            break;
        case CmdKind::ConnectBridge:
            do_connect_bridge(cmd.a);
            break;
        case CmdKind::ScanTargets: {
            {
                std::lock_guard<std::mutex> lk(mutex_);
                state_.scanning = true;
                state_.error_banner.clear();
                bump_revision_locked();
            }
            UsbDeviceInfo usb = UsbCameraClient::probe_device();
            auto found = NetBridgeClient::discover(1800, cancel);
            std::lock_guard<std::mutex> lk(mutex_);
            state_.usb_probe = usb;
            state_.discovered_bridges = found;
            state_.scanning = false;
            bump_revision_locked();
            break;
        }
        case CmdKind::RefreshStatus:
            do_refresh_status(cmd.flag);
            break;
        case CmdKind::MoveStep: {
            Direction dir = static_cast<Direction>(cmd.i1);
            int speed = cmd.i2;
            int dur_ms = static_cast<int>(cmd.i64);
            move_cancel_.store(false);
            {
                std::lock_guard<std::mutex> lk(mutex_);
                state_.moving = true;
                state_.move_direction = direction_name(dir);
                state_.error_banner.clear();
                bump_revision_locked();
            }
            auto move_cancel = [this]() { return stop_.load() || move_cancel_.load(); };
            std::string err;
            bool ok = false;
            if (mode == TransportMode::UsbDirect) {
                ok = usb_client_.move(dir, speed, dur_ms, cfg.pause_tracking_on_move, move_cancel, err);
            } else if (mode == TransportMode::NetBridge && !host.empty()) {
                bool tracking_was_on = false;
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    tracking_was_on = state_.status.tracking_known && state_.status.tracking_enabled;
                }
                bool paused_ai = false;
                if (tracking_was_on && cfg.pause_tracking_on_move) {
                    std::string terr;
                    if (NetBridgeClient::set_tracking(host, false, terr, cancel)) {
                        paused_ai = true;
                        std::this_thread::sleep_for(std::chrono::milliseconds(120));
                    }
                }
                ok = NetBridgeClient::move(host, dir, speed, dur_ms, err, move_cancel);
                if (paused_ai) {
                    std::string rerr;
                    NetBridgeClient::set_tracking(host, true, rerr, cancel);
                }
            } else {
                err = "Not connected to a camera";
            }
            {
                std::lock_guard<std::mutex> lk(mutex_);
                state_.moving = false;
                state_.move_direction.clear();
                if (!ok) state_.error_banner = err;
                bump_revision_locked();
            }
            break;
        }
        case CmdKind::EmergencyStop: {
            std::string err;
            bool ok = false;
            if (mode == TransportMode::UsbDirect) {
                ok = usb_client_.stop(true, Direction::Up, err);
            } else if (mode == TransportMode::NetBridge && !host.empty()) {
                ok = NetBridgeClient::stop(host, err, nullptr);
            } else {
                err = "Not connected";
            }
            std::lock_guard<std::mutex> lk(mutex_);
            state_.moving = false;
            state_.move_direction.clear();
            if (ok) {
                state_.error_banner.clear();
                state_.status_banner = "STOP sent";
            } else {
                state_.error_banner = err;
            }
            bump_revision_locked();
            break;
        }
        case CmdKind::SetTracking: {
            std::string err;
            bool ok = false;
            if (mode == TransportMode::UsbDirect) {
                ok = usb_client_.set_tracking(cmd.flag, err);
            } else if (mode == TransportMode::NetBridge && !host.empty()) {
                ok = NetBridgeClient::set_tracking(host, cmd.flag, err, cancel);
            } else {
                err = "Not connected";
            }
            {
                std::lock_guard<std::mutex> lk(mutex_);
                if (ok) {
                    state_.status.tracking_known = true;
                    state_.status.tracking_enabled = cmd.flag;
                    state_.error_banner.clear();
                    state_.status_banner = cmd.flag ? "AI Tracking ON" : "AI Tracking OFF";
                } else {
                    state_.error_banner = err;
                }
                bump_revision_locked();
            }
            if (ok) do_refresh_status(false);
            break;
        }
        case CmdKind::CaptureSnapshot: {
            std::vector<uint8_t> jpg;
            std::string err;
            bool ok = false;
            if (mode == TransportMode::NetBridge && !host.empty()) {
                ok = NetBridgeClient::fetch_snapshot(host, jpg, err, cancel);
            } else if (mode == TransportMode::UsbDirect) {
                usb_client_.request_preview_pause(true);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                ok = usb_client_.capture_snapshot_jpeg(jpg, err);
                usb_client_.request_preview_pause(false);
            } else {
                err = "Not connected";
            }
            if (ok && !jpg.empty()) {
                std::error_code ec;
                fs::create_directories(cfg.snapshot_dir, ec);
                std::string path = timestamp_filename(cfg.snapshot_dir);
                std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
                ofs.write(reinterpret_cast<const char *>(jpg.data()), static_cast<std::streamsize>(jpg.size()));
                if (ofs.good()) {
                    // Also push decoded frame to preview immediately
                    std::vector<uint8_t> rgb;
                    uint32_t rw = 0, rh = 0;
                    if (decode_jpeg_to_rgb565(jpg.data(), jpg.size(), 222, 122, rgb, rw, rh)) {
                        push_preview_frame(std::move(rgb), rw, rh);
                    }
                    std::lock_guard<std::mutex> lk(mutex_);
                    state_.last_snapshot_path = path;
                    count_snapshots_locked();
                    state_.error_banner.clear();
                    state_.status_banner = "Saved " + fs::path(path).filename().string();
                    bump_revision_locked();
                } else {
                    std::lock_guard<std::mutex> lk(mutex_);
                    state_.error_banner = "Failed to save snapshot file";
                    bump_revision_locked();
                }
            } else {
                std::lock_guard<std::mutex> lk(mutex_);
                state_.error_banner = err.empty() ? "Snapshot failed" : err;
                bump_revision_locked();
            }
            break;
        }
        case CmdKind::SelectVideoMode: {
            if (mode == TransportMode::NetBridge && !host.empty()) {
                std::string err;
                if (NetBridgeClient::select_video(host, epoch, cmd.i1, err, cancel)) {
                    {
                        std::lock_guard<std::mutex> lk(mutex_);
                        state_.status_banner = "Video mode switching...";
                        state_.error_banner.clear();
                        preview_epoch_.fetch_add(1);
                        bump_revision_locked();
                    }
                    preview_cv_.notify_all();
                    std::this_thread::sleep_for(std::chrono::milliseconds(600));
                    do_refresh_status(true);
                } else {
                    std::lock_guard<std::mutex> lk(mutex_);
                    state_.error_banner = err;
                    bump_revision_locked();
                }
            }
            break;
        }
        case CmdKind::SetCameraControl: {
            if (mode == TransportMode::NetBridge && !host.empty()) {
                std::string err;
                if (NetBridgeClient::set_control(host, epoch, cmd.a, cmd.i64, err, cancel)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    do_refresh_status(true);
                } else {
                    std::lock_guard<std::mutex> lk(mutex_);
                    state_.error_banner = err;
                    bump_revision_locked();
                }
            }
            break;
        }
        case CmdKind::RecoverUsb: {
            if (mode == TransportMode::NetBridge && !host.empty()) {
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    state_.status_banner = "Recovering USB...";
                    state_.error_banner.clear();
                    bump_revision_locked();
                }
                std::string err;
                bool ok = NetBridgeClient::recover_usb(host, err, cancel);
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    if (ok) state_.status_banner = "USB recovered";
                    else state_.error_banner = err;
                    preview_epoch_.fetch_add(1);
                    bump_revision_locked();
                }
                preview_cv_.notify_all();
                do_refresh_status(true);
            }
            break;
        }
        case CmdKind::RebootBridge: {
            if (mode == TransportMode::NetBridge && !host.empty()) {
                std::string err;
                bool ok = NetBridgeClient::reboot(host, err, cancel);
                std::lock_guard<std::mutex> lk(mutex_);
                if (ok) state_.status_banner = "Bridge rebooting...";
                else state_.error_banner = err;
                bump_revision_locked();
            }
            break;
        }
        case CmdKind::ScanWifi: {
            if (mode == TransportMode::NetBridge && !host.empty()) {
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    state_.wifi_scanning = true;
                    bump_revision_locked();
                }
                std::vector<BridgeWifiNetwork> nets;
                std::string err;
                bool ok = NetBridgeClient::scan_wifi(host, nets, err, cancel);
                std::lock_guard<std::mutex> lk(mutex_);
                state_.wifi_scanning = false;
                if (ok) state_.wifi_networks = std::move(nets);
                else state_.error_banner = err;
                bump_revision_locked();
            }
            break;
        }
        case CmdKind::ConfigureWifi: {
            if (mode == TransportMode::NetBridge && !host.empty()) {
                std::string err;
                bool ok = NetBridgeClient::configure_wifi(host, cmd.a, cmd.b, err, cancel);
                std::lock_guard<std::mutex> lk(mutex_);
                if (ok) state_.status_banner = "Wi-Fi saved: " + cmd.a;
                else state_.error_banner = err;
                bump_revision_locked();
            }
            break;
        }
        }

        {
            std::lock_guard<std::mutex> lk(mutex_);
            state_.busy = !queue_.empty();
            bump_revision_locked();
        }
    }
}

void FocusController::preview_loop() {
    while (!stop_.load()) {
        TransportMode mode = TransportMode::None;
        std::string host;
        bool want_preview = false;
        std::string codec;
        uint64_t my_epoch = 0;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            preview_cv_.wait_for(lk, std::chrono::milliseconds(400), [this]() {
                return stop_.load() || (config_.preview_enabled && active_mode_ != TransportMode::None);
            });
            if (stop_.load()) break;
            mode = active_mode_;
            host = active_host_;
            want_preview = config_.preview_enabled && mode != TransportMode::None;
            codec = state_.status.codec;
            my_epoch = preview_epoch_.load();
        }
        if (!want_preview) continue;

        auto should_stop = [this, my_epoch]() {
            return stop_.load() || preview_epoch_.load() != my_epoch;
        };

        if (mode == TransportMode::NetBridge && !host.empty()) {
            if (codec == "H264") {
                // Bridge does not provide MJPEG snapshots while in H264 mode; wait quietly for mode change
                std::unique_lock<std::mutex> lk(mutex_);
                preview_cv_.wait_for(lk, std::chrono::milliseconds(1000), should_stop);
                continue;
            }
            std::string err;
            auto on_jpeg = [this, should_stop](const uint8_t *jpg, size_t len) {
                if (should_stop()) return;
                std::vector<uint8_t> rgb;
                uint32_t w = 0, h = 0;
                if (decode_jpeg_to_rgb565(jpg, len, 222, 122, rgb, w, h)) {
                    push_preview_frame(std::move(rgb), w, h);
                }
            };
            bool ok = NetBridgeClient::stream_mjpeg(host, on_jpeg, should_stop, err);
            if (!ok && !should_stop()) {
                // Fallback single snapshot poll when /stream.mjpg is busy (e.g. 2 viewers already active)
                std::vector<uint8_t> jpg;
                std::string serr;
                if (NetBridgeClient::fetch_snapshot(host, jpg, serr, should_stop)) {
                    on_jpeg(jpg.data(), jpg.size());
                }
                std::unique_lock<std::mutex> lk(mutex_);
                preview_cv_.wait_for(lk, std::chrono::milliseconds(500), should_stop);
            }
        } else if (mode == TransportMode::UsbDirect) {
            std::string err;
            auto on_frame = [this, should_stop](const uint8_t *data, size_t len, bool is_jpeg,
                                                uint32_t sw, uint32_t sh) {
                if (should_stop()) return;
                std::vector<uint8_t> rgb;
                uint32_t w = 0, h = 0;
                bool ok = is_jpeg ? decode_jpeg_to_rgb565(data, len, 222, 122, rgb, w, h)
                                  : convert_yuyv_to_rgb565(data, sw, sh, 222, 122, rgb, w, h);
                if (ok) push_preview_frame(std::move(rgb), w, h);
            };
            usb_client_.stream_v4l2_preview(on_frame, should_stop, err);
            if (!should_stop()) {
                std::unique_lock<std::mutex> lk(mutex_);
                preview_cv_.wait_for(lk, std::chrono::milliseconds(400), should_stop);
            }
        }
    }
}

void FocusController::poll_loop() {
    while (!stop_.load()) {
        for (int i = 0; i < 25 && !stop_.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (stop_.load()) break;
        bool should_poll = false;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            should_poll = (active_mode_ != TransportMode::None && !state_.moving && queue_.empty());
        }
        if (should_poll) {
            do_refresh_status(false);
        }
    }
}

}  // namespace kfocus
