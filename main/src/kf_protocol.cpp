#include "kf_protocol.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace kfocus {
namespace {

inline void put_le32(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline uint32_t get_le32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline uint16_t get_le16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

}  // namespace

const char *direction_name(Direction dir) {
    switch (dir) {
    case Direction::Up: return "up";
    case Direction::Down: return "down";
    case Direction::Left: return "left";
    case Direction::Right: return "right";
    }
    return "unknown";
}

bool parse_direction(const std::string &name, Direction &out) {
    std::string lower;
    lower.reserve(name.size());
    for (char c : name) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (lower == "up") { out = Direction::Up; return true; }
    if (lower == "down") { out = Direction::Down; return true; }
    if (lower == "left") { out = Direction::Left; return true; }
    if (lower == "right") { out = Direction::Right; return true; }
    return false;
}

std::vector<uint8_t> build_xu_frame(bool write, uint8_t command, const uint8_t *payload, size_t len) {
    if (len > kMaxXuPayload) return {};
    std::vector<uint8_t> out(6 + len, 0);
    put_le32(out.data(), static_cast<uint32_t>(len));
    out[4] = write ? 1u : 0u;
    out[5] = command;
    if (len > 0 && payload) {
        std::memcpy(out.data() + 6, payload, len);
    }
    return out;
}

std::vector<uint8_t> build_xu_read_select(uint8_t command) {
    return build_xu_frame(false, command, nullptr, 0);
}

bool build_ptz_start_packet(Direction dir, int speed, int duration_ms, std::vector<uint8_t> &out, std::string &err) {
    if (speed < kMinSpeed || speed > kMaxSpeed) {
        err = "speed must be 1..20";
        return false;
    }
    if (duration_ms < kMinDurationMs || duration_ms > kMaxDurationMs) {
        err = "duration_ms must be 1..1000";
        return false;
    }
    uint8_t payload[12];
    put_le32(payload + 0, static_cast<uint32_t>(dir));
    put_le32(payload + 4, static_cast<uint32_t>(speed));
    put_le32(payload + 8, static_cast<uint32_t>(duration_ms));
    out = build_xu_frame(true, 1, payload, sizeof(payload));
    return !out.empty();
}

std::vector<uint8_t> build_ptz_stop_packet(Direction dir) {
    uint8_t payload[4];
    put_le32(payload, static_cast<uint32_t>(dir));
    return build_xu_frame(true, 2, payload, sizeof(payload));
}

std::vector<uint8_t> build_tracking_packet(bool enabled) {
    uint8_t payload[1] = {enabled ? static_cast<uint8_t>(1) : static_cast<uint8_t>(0)};
    return build_xu_frame(true, 1, payload, sizeof(payload));
}

std::array<uint8_t, 8> build_usb_setup(uint8_t request, uint8_t selector,
                                       uint8_t unit, uint8_t vc_interface, uint16_t length) {
    std::array<uint8_t, 8> p{};
    p[0] = (request & 0x80u) ? kBmReqTypeRead : kBmReqTypeWrite;
    p[1] = request;
    p[2] = 0;
    p[3] = selector;
    p[4] = vc_interface;
    p[5] = unit;
    p[6] = static_cast<uint8_t>(length & 0xFFu);
    p[7] = static_cast<uint8_t>((length >> 8) & 0xFFu);
    return p;
}

bool parse_xu_response(const uint8_t *raw, size_t raw_len, size_t capacity,
                       std::vector<uint8_t> &out_payload, std::string &err) {
    if (!raw || raw_len < 4) {
        err = "short XU response header";
        return false;
    }
    uint32_t actual = get_le32(raw);
    if (actual > capacity || actual > raw_len - 4) {
        err = "invalid XU response size: " + std::to_string(actual) + " (cap " + std::to_string(capacity) + ")";
        return false;
    }
    out_payload.assign(raw + 4, raw + 4 + actual);
    return true;
}

bool find_kandao_vc_interface(const uint8_t *raw, size_t size,
                              uint8_t &out_vc_interface, std::string &err) {
    if (!raw || size < 9 || raw[0] != 9 || (raw[1] != 2 && raw[1] != 7)) {
        err = "invalid USB configuration descriptor header";
        return false;
    }
    size_t total = get_le16(raw + 2);
    if (total != size) {
        err = "truncated or overlong USB configuration descriptor";
        return false;
    }
    bool video = false;
    bool found = false;
    uint8_t current_iface = 0;
    uint8_t matched_iface = 0;

    for (size_t pos = 0; pos < size;) {
        const uint8_t *d = raw + pos;
        size_t len = d[0];
        if (len < 2 || pos + len > size) {
            err = "invalid descriptor length";
            return false;
        }
        if (d[1] == 4) {
            if (len < 9) {
                err = "short interface descriptor";
                return false;
            }
            video = (d[5] == 14 && d[6] == 1 && d[3] == 0);
            current_iface = d[2];
        } else if (video && d[1] == 0x24) {
            if (len < 3) {
                err = "short VC descriptor";
                return false;
            }
            if (d[2] == 6) {  // VC_EXTENSION_UNIT
                if (len < 23) {
                    err = "short XU descriptor";
                    return false;
                }
                size_t pins = d[21];
                if (len < 24 + pins) {
                    err = "truncated XU pins";
                    return false;
                }
                size_t control_size = d[22 + pins];
                if (len != 24 + pins + control_size) {
                    err = "invalid XU control bitmap";
                    return false;
                }
                if (d[3] == kXuUnitId && std::memcmp(d + 4, kXuGuid.data(), 16) == 0) {
                    if (control_size == 0 || (d[23 + pins] & (1u << 2)) == 0) {
                        err = "Kandao XU found but PTZ selector 3 not advertised";
                        return false;
                    }
                    if (found) {
                        err = "multiple matching Kandao XU descriptors";
                        return false;
                    }
                    found = true;
                    matched_iface = current_iface;
                }
            }
        }
        pos += len;
    }
    if (!found) {
        err = "expected Kandao XU ID 2 with known GUID";
        return false;
    }
    out_vc_interface = matched_iface;
    return true;
}

bool find_kandao_vc_in_sysfs_descriptors(const uint8_t *raw, size_t size,
                                         uint8_t &out_vc_interface, std::string &err) {
    if (!raw || size < 18 || raw[0] != 18 || raw[1] != 1) {
        err = "invalid sysfs USB device descriptor";
        return false;
    }
    uint16_t vid = get_le16(raw + 8);
    uint16_t pid = get_le16(raw + 10);
    if (vid != kVendorId || pid != kProductId) {
        err = "USB device VID:PID mismatch";
        return false;
    }
    size_t pos = raw[0];
    while (pos + 9 <= size) {
        if (raw[pos] == 9 && (raw[pos + 1] == 2 || raw[pos + 1] == 7)) {
            size_t total = get_le16(raw + pos + 2);
            if (total >= 9 && pos + total <= size) {
                std::string cerr;
                if (find_kandao_vc_interface(raw + pos, total, out_vc_interface, cerr)) {
                    return true;
                }
                err = cerr;
                pos += total;
                continue;
            }
        }
        break;
    }
    if (err.empty()) err = "no valid Kandao Focus configuration descriptor found";
    return false;
}

float speed_to_bridge_velocity(int speed) {
    int clamped = std::max(kMinSpeed, std::min(kMaxSpeed, speed));
    return static_cast<float>(clamped) / 20.0f;
}

int bridge_velocity_to_speed(float velocity) {
    float v = std::fabs(velocity);
    int s = static_cast<int>(std::lround(v * 20.0f));
    return std::max(kMinSpeed, std::min(kMaxSpeed, s));
}

std::string bytes_to_hex(const uint8_t *data, size_t len) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2u);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2u] = kHex[(data[i] >> 4) & 0xFu];
        out[i * 2u + 1u] = kHex[data[i] & 0xFu];
    }
    return out;
}

bool normalize_bridge_host(const std::string &raw, std::string &out_base_url, std::string &err) {
    std::string s = raw;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (s.empty()) {
        err = "Host is empty";
        return false;
    }
    if (s.find("://") == std::string::npos) {
        s = "http://" + s;
    }
    if (s.rfind("http://", 0) != 0) {
        err = "Bridge requires local http:// host";
        return false;
    }
    std::string rest = s.substr(7);
    while (!rest.empty() && rest.back() == '/') rest.pop_back();
    if (rest.empty() || rest.find('/') != std::string::npos ||
        rest.find('?') != std::string::npos || rest.find('#') != std::string::npos ||
        rest.find('@') != std::string::npos) {
        err = "Use host or host:port without credentials or path";
        return false;
    }
    for (char c : rest) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (uc <= 0x20 || uc >= 0x7F) {
            err = "Invalid character in host";
            return false;
        }
    }
    out_base_url = "http://" + rest;
    return true;
}

}  // namespace kfocus
