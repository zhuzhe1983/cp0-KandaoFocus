#include "kf_usb.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/usb/video.h>
#include <linux/usbdevice_fs.h>
#include <linux/uvcvideo.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif

namespace kfocus {
namespace fs = std::filesystem;

namespace {

class ControlLockGuard {
public:
    bool acquire(std::string &err) {
        const char *home = std::getenv("HOME");
        std::string dir = (home && home[0]) ? (std::string(home) + "/.cache/kandao-focus") : "/tmp/kandao-focus";
        std::error_code ec;
        fs::create_directories(dir, ec);
        ::chmod(dir.c_str(), 0700);
        std::string lock_path = dir + "/control.lock";
        fd_ = ::open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
        if (fd_ < 0) {
            err = "Cannot open control lock: " + std::string(std::strerror(errno));
            return false;
        }
        // Retry briefly in case a quick status query just completed
        for (int i = 0; i < 20; ++i) {
            if (::flock(fd_, LOCK_EX | LOCK_NB) == 0) {
                locked_ = true;
                return true;
            }
            if (errno != EWOULDBLOCK && errno != EAGAIN) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        err = "Another Kandao Focus command is active";
        ::close(fd_);
        fd_ = -1;
        return false;
    }

    ~ControlLockGuard() {
        if (fd_ >= 0) {
            if (locked_) ::flock(fd_, LOCK_UN);
            ::close(fd_);
        }
    }

private:
    int fd_ = -1;
    bool locked_ = false;
};

#ifdef __linux__

std::string read_trimmed_text(const fs::path &p) {
    std::ifstream ifs(p);
    if (!ifs.is_open()) return {};
    std::string s;
    std::getline(ifs, s);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

bool read_binary_file(const fs::path &p, std::vector<uint8_t> &out) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) return false;
    out.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    return !out.empty();
}

int xioctl(int fd, unsigned long req, void *arg) {
    int r;
    do {
        r = ::ioctl(fd, req, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

std::string find_v4l2_capture_for_usb_sysfs(const std::string &usb_sysfs_canonical) {
    std::error_code ec;
    fs::path v4l_dir("/sys/class/video4linux");
    if (!fs::is_directory(v4l_dir, ec)) return {};

    std::vector<std::string> candidates;
    for (const auto &ent : fs::directory_iterator(v4l_dir, ec)) {
        std::string name = ent.path().filename().string();
        if (name.rfind("video", 0) != 0) continue;
        fs::path dev_link = ent.path() / "device";
        fs::path canon = fs::weakly_canonical(dev_link, ec);
        if (ec) continue;
        std::string cs = canon.string();
        if (cs.rfind(usb_sysfs_canonical, 0) != 0) continue;
        candidates.push_back("/dev/" + name);
    }
    std::sort(candidates.begin(), candidates.end());
    for (const auto &dev : candidates) {
        int fd = ::open(dev.c_str(), O_RDWR | O_NONBLOCK);
        if (fd < 0) fd = ::open(dev.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        struct v4l2_capability cap{};
        bool ok = (xioctl(fd, VIDIOC_QUERYCAP, &cap) == 0);
        uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
        ::close(fd);
        if (ok && (caps & V4L2_CAP_VIDEO_CAPTURE) && (caps & V4L2_CAP_STREAMING)) {
            return dev;
        }
    }
    return {};
}

bool try_uvc_xu_ioctl(int vfd, uint8_t selector, uint8_t request,
                      const uint8_t *tx_data, size_t tx_len,
                      std::vector<uint8_t> *rx_buf, size_t rx_len,
                      std::string &out_err) {
    if (vfd < 0) {
        out_err = "no active video fd";
        return false;
    }
    // Query XU control length (Kandao Focus reports 60 bytes)
    uint8_t len_bytes[2] = {0, 0};
    struct uvc_xu_control_query lq{};
    lq.unit = kXuUnitId;
    lq.selector = selector;
    lq.query = UVC_GET_LEN;
    lq.size = 2;
    lq.data = len_bytes;
    uint16_t ctrl_len = kXuFrameCapacity;
    if (xioctl(vfd, UVCIOC_CTRL_QUERY, &lq) == 0) {
        uint16_t reported = static_cast<uint16_t>(len_bytes[0]) | (static_cast<uint16_t>(len_bytes[1]) << 8);
        if (reported >= 6 && reported <= 256) ctrl_len = reported;
    }

    if (request == kUvcSetCur) {
        if (!tx_data || tx_len > ctrl_len) {
            out_err = "XU write payload exceeds control length";
            return false;
        }
        std::vector<uint8_t> buf(ctrl_len, 0);
        std::memcpy(buf.data(), tx_data, tx_len);
        struct uvc_xu_control_query q{};
        q.unit = kXuUnitId;
        q.selector = selector;
        q.query = UVC_SET_CUR;
        q.size = ctrl_len;
        q.data = buf.data();
        if (xioctl(vfd, UVCIOC_CTRL_QUERY, &q) != 0) {
            out_err = "UVCIOC_CTRL_QUERY SET_CUR failed: " + std::string(std::strerror(errno));
            return false;
        }
        return true;
    } else if (request == kUvcGetCur) {
        if (!rx_buf || rx_len > ctrl_len) {
            out_err = "XU read exceeds control length";
            return false;
        }
        std::vector<uint8_t> buf(ctrl_len, 0);
        struct uvc_xu_control_query q{};
        q.unit = kXuUnitId;
        q.selector = selector;
        q.query = UVC_GET_CUR;
        q.size = ctrl_len;
        q.data = buf.data();
        if (xioctl(vfd, UVCIOC_CTRL_QUERY, &q) != 0) {
            out_err = "UVCIOC_CTRL_QUERY GET_CUR failed: " + std::string(std::strerror(errno));
            return false;
        }
        rx_buf->assign(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(rx_len));
        return true;
    }
    out_err = "unsupported XU request";
    return false;
}

class UsbfsSession {
public:
    bool open_and_claim(const UsbDeviceInfo &dev, std::string &err) {
        vc_ = dev.vc_interface;
        fd_ = ::open(dev.usbfs_path.c_str(), O_RDWR);
        if (fd_ < 0) {
            err = "Cannot open " + dev.usbfs_path + ": " + std::string(std::strerror(errno));
            return false;
        }
        // Check if kernel driver (uvcvideo) owns VC interface
        struct usbdevfs_getdriver gd{};
        gd.interface = vc_;
        if (xioctl(fd_, USBDEVFS_GETDRIVER, &gd) == 0 && gd.driver[0] != '\0') {
            struct usbdevfs_ioctl cmd{};
            cmd.ifno = static_cast<int>(vc_);
            cmd.ioctl_code = USBDEVFS_DISCONNECT;
            cmd.data = nullptr;
            if (xioctl(fd_, USBDEVFS_IOCTL, &cmd) == 0) {
                detached_ = true;
            }
        }
        unsigned int iface = vc_;
        if (xioctl(fd_, USBDEVFS_CLAIMINTERFACE, &iface) != 0) {
            err = "USBDEVFS_CLAIMINTERFACE failed: " + std::string(std::strerror(errno));
            close();
            return false;
        }
        claimed_ = true;
        return true;
    }

    bool ctrl_transfer(uint8_t selector, uint8_t request,
                       const uint8_t *tx_data, size_t tx_len,
                       std::vector<uint8_t> *rx_buf, size_t rx_len,
                       std::string &err) {
        bool is_read = (request & 0x80u) != 0;
        size_t len = is_read ? rx_len : tx_len;
        std::vector<uint8_t> buf(len, 0);
        if (!is_read && tx_data && len > 0) {
            std::memcpy(buf.data(), tx_data, len);
        }
        struct usbdevfs_ctrltransfer ct{};
        ct.bRequestType = is_read ? kBmReqTypeRead : kBmReqTypeWrite;
        ct.bRequest = request;
        ct.wValue = static_cast<uint16_t>(selector) << 8;
        ct.wIndex = static_cast<uint16_t>((static_cast<uint16_t>(kXuUnitId) << 8) | vc_);
        ct.wLength = static_cast<uint16_t>(len);
        ct.timeout = 1000;
        ct.data = buf.data();
        int r = xioctl(fd_, USBDEVFS_CONTROL, &ct);
        if (r < 0) {
            err = "USBDEVFS_CONTROL failed: " + std::string(std::strerror(errno));
            return false;
        }
        if (static_cast<size_t>(r) != len) {
            err = "short USB transfer: expected " + std::to_string(len) + ", got " + std::to_string(r);
            return false;
        }
        if (is_read && rx_buf) {
            *rx_buf = std::move(buf);
        }
        return true;
    }

    void close() {
        if (fd_ >= 0) {
            if (claimed_) {
                unsigned int iface = vc_;
                xioctl(fd_, USBDEVFS_RELEASEINTERFACE, &iface);
                claimed_ = false;
            }
            if (detached_) {
                struct usbdevfs_ioctl cmd{};
                cmd.ifno = static_cast<int>(vc_);
                cmd.ioctl_code = USBDEVFS_CONNECT;
                cmd.data = nullptr;
                xioctl(fd_, USBDEVFS_IOCTL, &cmd);
                detached_ = false;
            }
            ::close(fd_);
            fd_ = -1;
        }
    }

    ~UsbfsSession() { close(); }

private:
    int fd_ = -1;
    uint8_t vc_ = 0;
    bool claimed_ = false;
    bool detached_ = false;
};

#endif  // __linux__

}  // namespace

UsbDeviceInfo UsbCameraClient::probe_device() {
    UsbDeviceInfo info;
#ifdef __linux__
    std::error_code ec;
    fs::path usb_root("/sys/bus/usb/devices");
    if (!fs::is_directory(usb_root, ec)) {
        info.error = "USB sysfs unavailable";
        return info;
    }

    std::vector<UsbDeviceInfo> found;
    for (const auto &ent : fs::directory_iterator(usb_root, ec)) {
        fs::path dir = ent.path();
        std::string vid = read_trimmed_text(dir / "idVendor");
        std::string pid = read_trimmed_text(dir / "idProduct");
        if (vid != "3283" || pid != "1110") continue;

        UsbDeviceInfo item;
        item.sysfs_dir = fs::weakly_canonical(dir, ec).string();
        std::string bus_s = read_trimmed_text(dir / "busnum");
        std::string dev_s = read_trimmed_text(dir / "devnum");
        item.bus = std::atoi(bus_s.c_str());
        item.devnum = std::atoi(dev_s.c_str());
        char path_buf[64];
        std::snprintf(path_buf, sizeof(path_buf), "/dev/bus/usb/%03d/%03d", item.bus, item.devnum);
        item.usbfs_path = path_buf;

        std::vector<uint8_t> raw_desc;
        if (!read_binary_file(dir / "descriptors", raw_desc)) {
            item.error = "Cannot read USB descriptors";
        } else {
            uint8_t vc = 0;
            std::string derr;
            if (!find_kandao_vc_in_sysfs_descriptors(raw_desc.data(), raw_desc.size(), vc, derr)) {
                item.error = derr;
            } else {
                item.vc_interface = vc;
                item.present = true;
                item.video_device = find_v4l2_capture_for_usb_sysfs(item.sysfs_dir);
            }
        }
        found.push_back(std::move(item));
    }

    if (found.empty()) {
        info.error = "No Kandao Focus (3283:1110) USB camera detected";
        return info;
    }
    if (found.size() > 1) {
        info.error = "Multiple 3283:1110 devices detected (" + std::to_string(found.size()) + "); connect exactly one";
        return info;
    }
    return found[0];
#else
    info.error = "Direct Linux USB backend requires Linux (use LAN Focus Bridge on macOS)";
    return info;
#endif
}

void UsbCameraClient::request_preview_pause(bool paused) {
    preview_pause_req_.store(paused);
}

bool UsbCameraClient::xu_transfer(const UsbDeviceInfo &dev, uint8_t selector, uint8_t request,
                                  const uint8_t *tx_data, size_t tx_len,
                                  std::vector<uint8_t> *rx_buf, size_t rx_len,
                                  std::string &out_err) {
#ifdef __linux__
    // 1. If V4L2 live preview is currently streaming, try UVCIOC_CTRL_QUERY first so
    //    we never interrupt the live video feed unless the firmware rejects 60-byte XU packets.
    int vfd = active_v4l2_fd_.load();
    if (vfd >= 0) {
        std::string uvc_err;
        if (try_uvc_xu_ioctl(vfd, selector, request, tx_data, tx_len, rx_buf, rx_len, uvc_err)) {
            return true;
        }
        // Pause V4L2 preview briefly so usbfs can send exact wire-length packets safely
        preview_pause_req_.store(true);
        for (int i = 0; i < 40 && active_v4l2_fd_.load() >= 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    }

    // 2. Exact wire-length USBDEVFS_CONTROL (matches focus.py & kandao_protocol.h byte-for-byte)
    UsbfsSession sess;
    std::string usbfs_err;
    if (sess.open_and_claim(dev, usbfs_err)) {
        bool ok = sess.ctrl_transfer(selector, request, tx_data, tx_len, rx_buf, rx_len, usbfs_err);
        sess.close();
        if (preview_pause_req_.load()) preview_pause_req_.store(false);
        if (ok) return true;
        out_err = usbfs_err;
    } else {
        out_err = usbfs_err;
    }

    // 3. Fallback: if /dev/bus/usb lacks write permission (e.g. udev rule not reloaded yet),
    //    try opening /dev/video* directly for UVCIOC_CTRL_QUERY (works for members of 'video' group).
    if (!dev.video_device.empty()) {
        int tmp_vfd = ::open(dev.video_device.c_str(), O_RDWR | O_NONBLOCK);
        if (tmp_vfd >= 0) {
            std::string uvc_err;
            bool ok = try_uvc_xu_ioctl(tmp_vfd, selector, request, tx_data, tx_len, rx_buf, rx_len, uvc_err);
            ::close(tmp_vfd);
            if (preview_pause_req_.load()) preview_pause_req_.store(false);
            if (ok) return true;
            if (!out_err.empty()) out_err += "; ";
            out_err += uvc_err;
        }
    }

    if (preview_pause_req_.load()) preview_pause_req_.store(false);
    return false;
#else
    (void)dev; (void)selector; (void)request; (void)tx_data; (void)tx_len; (void)rx_buf; (void)rx_len;
    out_err = "USB direct control requires Linux";
    return false;
#endif
}

bool UsbCameraClient::xu_read(const UsbDeviceInfo &dev, uint8_t selector, uint8_t cmd,
                              size_t capacity, std::vector<uint8_t> &out_payload, std::string &out_err) {
    auto sel_frame = build_xu_read_select(cmd);
    if (!xu_transfer(dev, selector, kUvcSetCur, sel_frame.data(), sel_frame.size(), nullptr, 0, out_err)) {
        return false;
    }
    std::vector<uint8_t> raw;
    if (!xu_transfer(dev, selector, kUvcGetCur, nullptr, 0, &raw, capacity + 4, out_err)) {
        return false;
    }
    return parse_xu_response(raw.data(), raw.size(), capacity, out_payload, out_err);
}

bool UsbCameraClient::xu_write(const UsbDeviceInfo &dev, uint8_t selector,
                               const std::vector<uint8_t> &frame, std::string &out_err) {
    return xu_transfer(dev, selector, kUvcSetCur, frame.data(), frame.size(), nullptr, 0, out_err);
}

bool UsbCameraClient::read_status(CameraStatus &out_status, std::string &out_err) {
    std::lock_guard<std::mutex> lk(io_mutex_);
    UsbDeviceInfo dev = probe_device();
    if (!dev.present) {
        out_err = dev.error.empty() ? "USB camera not detected" : dev.error;
        return false;
    }
    ControlLockGuard lock;
    if (!lock.acquire(out_err)) return false;

    out_status = CameraStatus{};
    out_status.mode = TransportMode::UsbDirect;
    out_status.connected = true;
    out_status.target_label = "USB 3283:1110";
    out_status.usb_host_port = dev.usbfs_path;

    bool any_ok = false;
    std::string first_err;
    auto read_field = [&](uint8_t sel, uint8_t cmd, size_t cap, std::vector<uint8_t> &buf) -> bool {
        std::string ferr;
        if (xu_read(dev, sel, cmd, cap, buf, ferr)) {
            any_ok = true;
            return true;
        }
        if (first_err.empty()) first_err = ferr;
        return false;
    };

    std::vector<uint8_t> payload;
    if (read_field(kSelSystem, 1, 8, payload)) {
        while (!payload.empty() && payload.back() == 0) payload.pop_back();
        out_status.firmware_version.assign(reinterpret_cast<const char *>(payload.data()), payload.size());
    }
    if (read_field(kSelAi, 5, 5, payload) && payload.size() == 5) {
        out_status.tracking_known = true;
        out_status.tracking_enabled = (payload[0] != 0);
        std::memcpy(out_status.tracking_raw, payload.data(), 5);
    }
    if (read_field(kSelGestures, 5, 4, payload)) {
        out_status.gestures_hex = bytes_to_hex(payload.data(), payload.size());
    }
    if (read_field(kSelImage, 4, 12, payload)) {
        out_status.image_hex = bytes_to_hex(payload.data(), payload.size());
    }
    if (read_field(kSelMore, 10, 9, payload)) {
        out_status.more_hex = bytes_to_hex(payload.data(), payload.size());
    }
    if (read_field(kSelSystem, 6, 2, payload)) {
        out_status.desk_view_hex = bytes_to_hex(payload.data(), payload.size());
    }
    if (read_field(kSelStream, 1, 21, payload)) {
        out_status.stream_hex = bytes_to_hex(payload.data(), payload.size());
    }

    out_status.control_ready = any_ok;
    out_status.streaming = (active_v4l2_fd_.load() >= 0);
    if (!any_ok) {
        out_err = first_err.empty() ? "USB XU status read failed" : first_err;
        out_status.last_error = out_err;
        return false;
    }
    out_status.last_error = first_err;
    return true;
}

bool UsbCameraClient::set_tracking(bool enabled, std::string &out_err) {
    std::lock_guard<std::mutex> lk(io_mutex_);
    UsbDeviceInfo dev = probe_device();
    if (!dev.present) {
        out_err = dev.error.empty() ? "USB camera not detected" : dev.error;
        return false;
    }
    ControlLockGuard lock;
    if (!lock.acquire(out_err)) return false;

    if (!xu_write(dev, kSelAi, build_tracking_packet(enabled), out_err)) {
        return false;
    }
    std::vector<uint8_t> state;
    if (!xu_read(dev, kSelAi, 5, 5, state, out_err)) {
        return false;
    }
    if (state.size() != 5 || (state[0] != 0) != enabled) {
        out_err = "Tracking readback did not match requested state";
        return false;
    }
    return true;
}

bool UsbCameraClient::stop(bool all_directions, Direction single_dir, std::string &out_err) {
    std::lock_guard<std::mutex> lk(io_mutex_);
    UsbDeviceInfo dev = probe_device();
    if (!dev.present) {
        out_err = dev.error.empty() ? "USB camera not detected" : dev.error;
        return false;
    }
    ControlLockGuard lock;
    if (!lock.acquire(out_err)) return false;

    std::vector<Direction> dirs;
    if (all_directions) {
        dirs = {Direction::Up, Direction::Down, Direction::Left, Direction::Right};
    } else {
        dirs = {single_dir};
    }
    std::string combined_err;
    for (Direction d : dirs) {
        std::string derr;
        if (!xu_write(dev, kSelPtz, build_ptz_stop_packet(d), derr)) {
            if (!combined_err.empty()) combined_err += "; ";
            combined_err += std::string(direction_name(d)) + ": " + derr;
        }
    }
    if (!combined_err.empty()) {
        out_err = "STOP failed: " + combined_err;
        return false;
    }
    return true;
}

bool UsbCameraClient::move(Direction dir, int speed, int duration_ms, bool pause_tracking,
                           const std::function<bool()> &should_cancel, std::string &out_err) {
    std::vector<uint8_t> start_pkt;
    if (!build_ptz_start_packet(dir, speed, duration_ms, start_pkt, out_err)) {
        return false;
    }

    std::lock_guard<std::mutex> lk(io_mutex_);
    UsbDeviceInfo dev = probe_device();
    if (!dev.present) {
        out_err = dev.error.empty() ? "USB camera not detected" : dev.error;
        return false;
    }
    ControlLockGuard lock;
    if (!lock.acquire(out_err)) return false;

    std::vector<uint8_t> ai;
    if (!xu_read(dev, kSelAi, 5, 5, ai, out_err)) {
        return false;
    }
    if (ai.size() != 5) {
        out_err = "Unexpected AI tracking state length";
        return false;
    }
    bool tracking_was_on = (ai[0] != 0);
    if (tracking_was_on && !pause_tracking) {
        out_err = "AI tracking is ON; disable AI tracking or enable pause-tracking";
        return false;
    }

    bool disabled_tracking = false;
    bool move_ok = false;
    std::string err;

    if (tracking_was_on) {
        // Mark before OUT submission because a timeout has ambiguous device completion
        disabled_tracking = true;
        if (!xu_write(dev, kSelAi, build_tracking_packet(false), err)) {
            std::string restore_err;
            xu_write(dev, kSelAi, build_tracking_packet(true), restore_err);
            out_err = err;
            return false;
        }
    }

    if (xu_write(dev, kSelPtz, start_pkt, err)) {
        // Host monotonic deadline: TIME field is not a verified hardware auto-stop watchdog
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(duration_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            if (should_cancel && should_cancel()) break;
            auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now()).count();
            if (rem <= 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(std::min<long long>(rem, 15)));
        }
        move_ok = true;
    }

    // Always send STOP regardless of cancellation or start failure
    std::string stop_err;
    if (!xu_write(dev, kSelPtz, build_ptz_stop_packet(dir), stop_err)) {
        // Retry all 4 directions as defense-in-depth
        for (Direction d : {Direction::Up, Direction::Down, Direction::Left, Direction::Right}) {
            std::string ignored;
            xu_write(dev, kSelPtz, build_ptz_stop_packet(d), ignored);
        }
        if (err.empty()) err = "STOP failed: " + stop_err;
        move_ok = false;
    }

    if (disabled_tracking) {
        std::string restore_err;
        if (!xu_write(dev, kSelAi, build_tracking_packet(true), restore_err)) {
            if (err.empty()) err = "Tracking restore failed: " + restore_err;
            move_ok = false;
        }
    }

    if (!move_ok) {
        out_err = err.empty() ? "USB PTZ move failed" : err;
        return false;
    }
    return true;
}

bool UsbCameraClient::capture_snapshot_jpeg(std::vector<uint8_t> &out_jpeg, std::string &out_err) {
#ifdef __linux__
    UsbDeviceInfo dev = probe_device();
    if (!dev.present || dev.video_device.empty()) {
        out_err = "No V4L2 video capture node for Kandao Focus";
        return false;
    }
    int fd = ::open(dev.video_device.c_str(), O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        out_err = "Cannot open " + dev.video_device + ": " + std::string(std::strerror(errno));
        return false;
    }

    struct v4l2_format fmt{};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = 1280;
    fmt.fmt.pix.height = 720;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
    fmt.fmt.pix.field = V4L2_FIELD_ANY;
    if (xioctl(fd, VIDIOC_S_FMT, &fmt) != 0 || fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_MJPEG) {
        ::close(fd);
        out_err = "MJPEG format unsupported on " + dev.video_device;
        return false;
    }

    struct v4l2_requestbuffers req{};
    req.count = 4;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd, VIDIOC_REQBUFS, &req) != 0 || req.count == 0) {
        ::close(fd);
        out_err = "VIDIOC_REQBUFS failed";
        return false;
    }

    struct MappedBuf { void *ptr = nullptr; size_t len = 0; };
    std::vector<MappedBuf> bufs(req.count);
    bool ok = true;
    for (unsigned i = 0; i < req.count; ++i) {
        struct v4l2_buffer b{};
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        if (xioctl(fd, VIDIOC_QUERYBUF, &b) != 0) { ok = false; break; }
        bufs[i].len = b.length;
        bufs[i].ptr = ::mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (bufs[i].ptr == MAP_FAILED) { bufs[i].ptr = nullptr; ok = false; break; }
        if (xioctl(fd, VIDIOC_QBUF, &b) != 0) { ok = false; break; }
    }

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ok && xioctl(fd, VIDIOC_STREAMON, &type) != 0) ok = false;

    bool got_frame = false;
    if (ok) {
        // Warm up 5 frames so AE/AWB settles and buffer holds a complete JPEG
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        int frames = 0;
        while (std::chrono::steady_clock::now() < deadline && frames < 6) {
            struct pollfd pfd{fd, POLLIN, 0};
            if (::poll(&pfd, 1, 500) <= 0) continue;
            struct v4l2_buffer b{};
            b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            if (xioctl(fd, VIDIOC_DQBUF, &b) != 0) break;
            const auto *bytes = static_cast<const uint8_t *>(bufs[b.index].ptr);
            if (b.bytesused >= 4 && bytes[0] == 0xFF && bytes[1] == 0xD8) {
                frames++;
                if (frames >= 5) {
                    out_jpeg.assign(bytes, bytes + b.bytesused);
                    got_frame = true;
                }
            }
            xioctl(fd, VIDIOC_QBUF, &b);
            if (got_frame) break;
        }
        xioctl(fd, VIDIOC_STREAMOFF, &type);
    }

    for (auto &mb : bufs) {
        if (mb.ptr) ::munmap(mb.ptr, mb.len);
    }
    ::close(fd);
    if (!got_frame) {
        out_err = "Failed to capture MJPEG frame from V4L2";
        return false;
    }
    return true;
#else
    (void)out_jpeg;
    out_err = "V4L2 snapshot requires Linux";
    return false;
#endif
}

bool UsbCameraClient::stream_v4l2_preview(const FrameCallback &on_frame,
                                          const std::function<bool()> &should_stop,
                                          std::string &out_err) {
#ifdef __linux__
    UsbDeviceInfo dev = probe_device();
    if (!dev.present || dev.video_device.empty()) {
        out_err = dev.error.empty() ? "No V4L2 video device" : dev.error;
        return false;
    }
    int fd = ::open(dev.video_device.c_str(), O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        out_err = "Cannot open " + dev.video_device + ": " + std::string(std::strerror(errno));
        return false;
    }

    struct v4l2_format fmt{};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = 640;
    fmt.fmt.pix.height = 360;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
    fmt.fmt.pix.field = V4L2_FIELD_ANY;
    bool is_jpeg = true;
    if (xioctl(fd, VIDIOC_S_FMT, &fmt) != 0 || fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_MJPEG) {
        fmt.fmt.pix.width = 640;
        fmt.fmt.pix.height = 360;
        fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
        if (xioctl(fd, VIDIOC_S_FMT, &fmt) != 0) {
            ::close(fd);
            out_err = "Unsupported V4L2 preview format";
            return false;
        }
        is_jpeg = (fmt.fmt.pix.pixelformat == V4L2_PIX_FMT_MJPEG);
    }

    struct v4l2_requestbuffers req{};
    req.count = 4;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd, VIDIOC_REQBUFS, &req) != 0 || req.count == 0) {
        ::close(fd);
        out_err = "VIDIOC_REQBUFS failed";
        return false;
    }

    struct MappedBuf { void *ptr = nullptr; size_t len = 0; };
    std::vector<MappedBuf> bufs(req.count);
    bool ok = true;
    for (unsigned i = 0; i < req.count; ++i) {
        struct v4l2_buffer b{};
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        if (xioctl(fd, VIDIOC_QUERYBUF, &b) != 0) { ok = false; break; }
        bufs[i].len = b.length;
        bufs[i].ptr = ::mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (bufs[i].ptr == MAP_FAILED) { bufs[i].ptr = nullptr; ok = false; break; }
        if (xioctl(fd, VIDIOC_QBUF, &b) != 0) { ok = false; break; }
    }

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ok && xioctl(fd, VIDIOC_STREAMON, &type) != 0) ok = false;

    if (ok) {
        active_v4l2_fd_.store(fd);
        auto last_emit = std::chrono::steady_clock::now() - std::chrono::seconds(1);
        while (!should_stop() && !preview_pause_req_.load()) {
            struct pollfd pfd{fd, POLLIN, 0};
            int pr = ::poll(&pfd, 1, 100);
            if (pr < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (pr == 0) continue;
            struct v4l2_buffer b{};
            b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            if (xioctl(fd, VIDIOC_DQBUF, &b) != 0) {
                if (errno == EAGAIN) continue;
                break;
            }
            auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_emit).count() >= 75) {
                if (on_frame && b.bytesused > 0) {
                    on_frame(static_cast<const uint8_t *>(bufs[b.index].ptr), b.bytesused,
                             is_jpeg, fmt.fmt.pix.width, fmt.fmt.pix.height);
                }
                last_emit = now;
            }
            if (xioctl(fd, VIDIOC_QBUF, &b) != 0) break;
        }
        active_v4l2_fd_.store(-1);
        xioctl(fd, VIDIOC_STREAMOFF, &type);
    }

    for (auto &mb : bufs) {
        if (mb.ptr) ::munmap(mb.ptr, mb.len);
    }
    ::close(fd);
    return ok;
#else
    (void)on_frame; (void)should_stop;
    out_err = "V4L2 preview requires Linux";
    return false;
#endif
}

}  // namespace kfocus
