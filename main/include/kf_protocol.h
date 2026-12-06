#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kfocus {

// Verified hardware identity for Kandao Focus (3283:1110, firmware v1.2.1+)
constexpr uint16_t kVendorId = 0x3283;
constexpr uint16_t kProductId = 0x1110;
constexpr uint8_t kXuUnitId = 2;
constexpr uint8_t kUvcSetCur = 0x01;
constexpr uint8_t kUvcGetCur = 0x81;
constexpr uint8_t kUvcGetLen = 0x85;
constexpr uint8_t kUvcGetInfo = 0x86;
constexpr uint8_t kBmReqTypeWrite = 0x21;
constexpr uint8_t kBmReqTypeRead = 0xA1;

constexpr uint8_t kSelAi = 1;
constexpr uint8_t kSelGestures = 2;
constexpr uint8_t kSelPtz = 3;
constexpr uint8_t kSelImage = 4;
constexpr uint8_t kSelMore = 5;
constexpr uint8_t kSelSystem = 6;
constexpr uint8_t kSelStream = 7;

constexpr int kMinSpeed = 1;
constexpr int kMaxSpeed = 20;
constexpr int kMinDurationMs = 1;
constexpr int kMaxDurationMs = 1000;
constexpr size_t kMaxXuPayload = 54;
constexpr size_t kXuFrameCapacity = 60;

// Raw little-endian GUID bytes for 2c49d16a-32b8-4485-3ea8-643a152362f2
constexpr std::array<uint8_t, 16> kXuGuid = {
    0x6a, 0xd1, 0x49, 0x2c, 0xb8, 0x32, 0x85, 0x44,
    0x3e, 0xa8, 0x64, 0x3a, 0x15, 0x23, 0x62, 0xf2,
};

enum class Direction : uint32_t {
    Up = 0,
    Down = 1,
    Left = 2,
    Right = 3,
};

const char *direction_name(Direction dir);
bool parse_direction(const std::string &name, Direction &out);

// Encode/decode helpers matching kandao_protocol.h byte-for-byte
std::vector<uint8_t> build_xu_frame(bool write, uint8_t command, const uint8_t *payload, size_t len);
std::vector<uint8_t> build_xu_read_select(uint8_t command);
bool build_ptz_start_packet(Direction dir, int speed, int duration_ms, std::vector<uint8_t> &out, std::string &err);
std::vector<uint8_t> build_ptz_stop_packet(Direction dir);
std::vector<uint8_t> build_tracking_packet(bool enabled);

// Build 8-byte USB setup packet (bmRequestType, bRequest, wValue, wIndex, wLength)
std::array<uint8_t, 8> build_usb_setup(uint8_t request, uint8_t selector,
                                       uint8_t unit, uint8_t vc_interface, uint16_t length);

// Parse GET_CUR response: [uint32 actual_len][payload...][optional zero pad]
bool parse_xu_response(const uint8_t *raw, size_t raw_len, size_t capacity,
                       std::vector<uint8_t> &out_payload, std::string &err);

// Validate entire USB configuration descriptor (or sysfs device+config descriptor stream)
// and locate the single VC interface hosting Kandao XU ID 2 with GUID + PTZ selector 3 bit.
bool find_kandao_vc_interface(const uint8_t *config_desc, size_t size,
                              uint8_t &out_vc_interface, std::string &err);

// Parse /sys/bus/usb/devices/<dev>/descriptors (18-byte device descriptor + one or more configs)
bool find_kandao_vc_in_sysfs_descriptors(const uint8_t *raw, size_t size,
                                         uint8_t &out_vc_interface, std::string &err);

// Convert speed (1..20) <-> bridge normalized velocity (0.05..1.0)
float speed_to_bridge_velocity(int speed);
int bridge_velocity_to_speed(float velocity);

// Utility hex encoding
std::string bytes_to_hex(const uint8_t *data, size_t len);

// Normalize bridge host input (e.g. "192.168.4.1" -> "http://192.168.4.1")
bool normalize_bridge_host(const std::string &raw, std::string &out_base_url, std::string &err);

}  // namespace kfocus
