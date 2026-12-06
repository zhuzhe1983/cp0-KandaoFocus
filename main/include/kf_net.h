#pragma once

#include "kf_protocol.h"
#include "kf_types.h"

#include <functional>
#include <string>
#include <vector>

namespace kfocus {

// LAN HTTP / REST / MJPEG / WS-Discovery client for ESP32 Kandao Focus Bridge.
class NetBridgeClient {
public:
    using CancelFn = std::function<bool()>;
    using JpegFrameFn = std::function<void(const uint8_t *jpeg, size_t len)>;

    static void global_init();
    static void global_cleanup();

    // WS-Discovery UDP multicast probe (239.255.255.250:3702, dn:NetworkVideoTransmitter).
    static std::vector<DiscoveredBridge> discover(int timeout_ms = 1800,
                                                  const CancelFn &should_cancel = nullptr);

    static bool get_status(const std::string &host, CameraStatus &out_status, std::string &out_err,
                           const CancelFn &should_cancel = nullptr);

    static bool get_options(const std::string &host, CameraOptions &out_options, std::string &out_err,
                            const CancelFn &should_cancel = nullptr);

    static bool move(const std::string &host, Direction dir, int speed, int duration_ms,
                     std::string &out_err, const CancelFn &should_cancel = nullptr);

    static bool stop(const std::string &host, std::string &out_err,
                     const CancelFn &should_cancel = nullptr);

    static bool set_tracking(const std::string &host, bool enabled, std::string &out_err,
                             const CancelFn &should_cancel = nullptr);

    static bool select_video(const std::string &host, uint32_t epoch, int mode_id,
                             std::string &out_err, const CancelFn &should_cancel = nullptr);

    static bool set_control(const std::string &host, uint32_t epoch, const std::string &id,
                            int64_t value, std::string &out_err, const CancelFn &should_cancel = nullptr);

    static bool recover_usb(const std::string &host, std::string &out_err,
                            const CancelFn &should_cancel = nullptr);

    static bool reboot(const std::string &host, std::string &out_err,
                       const CancelFn &should_cancel = nullptr);

    static bool scan_wifi(const std::string &host, std::vector<BridgeWifiNetwork> &out_nets,
                          std::string &out_err, const CancelFn &should_cancel = nullptr);

    static bool configure_wifi(const std::string &host, const std::string &ssid,
                               const std::string &password, std::string &out_err,
                               const CancelFn &should_cancel = nullptr);

    static bool fetch_snapshot(const std::string &host, std::vector<uint8_t> &out_jpeg,
                               std::string &out_err, const CancelFn &should_cancel = nullptr);

    // Blocking multipart MJPEG stream reader (/stream.mjpg) calling on_frame per complete JPEG.
    static bool stream_mjpeg(const std::string &host, const JpegFrameFn &on_frame,
                             const CancelFn &should_stop, std::string &out_err);
};

}  // namespace kfocus
