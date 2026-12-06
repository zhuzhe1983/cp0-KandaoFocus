#pragma once

#include "kf_protocol.h"
#include "kf_types.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace kfocus {

// Native Linux USB direct controller for Kandao Focus (3283:1110).
// - Discovers device via /sys/bus/usb/devices and validates XU ID 2 + GUID + PTZ bit.
// - Sends EP0 UVC XU control transfers via USBDEVFS_CONTROL (exact wire packet length)
//   with seamless UVCIOC_CTRL_QUERY support when V4L2 video streaming is active.
// - Captures MJPEG/YUYV snapshots and live preview frames from the matched /dev/video* node.
class UsbCameraClient {
public:
    using FrameCallback = std::function<void(const uint8_t *data, size_t len, bool is_jpeg,
                                             uint32_t width, uint32_t height)>;

    UsbCameraClient() = default;
    ~UsbCameraClient() = default;

    // Non-destructive sysfs probe (does not open or detach USB interfaces).
    static UsbDeviceInfo probe_device();

    // Read full camera status (firmware, tracking, gestures, image, more, desk_view, stream).
    bool read_status(CameraStatus &out_status, std::string &out_err);

    // Toggle AI tracking and verify via readback.
    bool set_tracking(bool enabled, std::string &out_err);

    // Bounded manual PTZ move with host monotonic sleep and guaranteed STOP cleanup.
    // Refuses when AI tracking is ON unless pause_tracking is true (temporarily disables & restores).
    bool move(Direction dir, int speed, int duration_ms, bool pause_tracking,
              const std::function<bool()> &should_cancel, std::string &out_err);

    // Send STOP to one direction or all four directions (never skips remaining directions on error).
    bool stop(bool all_directions, Direction single_dir, std::string &out_err);

    // Capture a single JPEG snapshot from the matched V4L2 capture node (or MJPEG frame).
    bool capture_snapshot_jpeg(std::vector<uint8_t> &out_jpeg, std::string &out_err);

    // Blocking V4L2 live preview loop until should_stop() returns true or fatal error.
    // While streaming is active, XU queries try UVCIOC_CTRL_QUERY on the active video fd first.
    bool stream_v4l2_preview(const FrameCallback &on_frame,
                             const std::function<bool()> &should_stop,
                             std::string &out_err);

    // Temporarily pause V4L2 preview if an exact-length usbfs transfer needs VC0 detach.
    void request_preview_pause(bool paused);

private:
    bool xu_transfer(const UsbDeviceInfo &dev, uint8_t selector, uint8_t request,
                     const uint8_t *tx_data, size_t tx_len,
                     std::vector<uint8_t> *rx_buf, size_t rx_len,
                     std::string &out_err);
    bool xu_read(const UsbDeviceInfo &dev, uint8_t selector, uint8_t cmd,
                 size_t capacity, std::vector<uint8_t> &out_payload, std::string &out_err);
    bool xu_write(const UsbDeviceInfo &dev, uint8_t selector,
                  const std::vector<uint8_t> &frame, std::string &out_err);

    std::mutex io_mutex_;
    std::atomic<int> active_v4l2_fd_{-1};
    std::atomic<bool> preview_pause_req_{false};
    std::atomic<bool> preview_is_paused_{false};
};

}  // namespace kfocus
