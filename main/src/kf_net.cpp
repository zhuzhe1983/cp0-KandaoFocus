#include "kf_net.h"

#include <arpa/inet.h>
#include <curl/curl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <nlohmann/json.hpp>
#include <random>
#include <sstream>
#include <thread>

namespace kfocus {
namespace {

struct HttpResult {
    long status = 0;
    std::string body;
    std::string error;
};

struct WriteCtx {
    std::string *out = nullptr;
    size_t max_bytes = 4u * 1024u * 1024u;
    bool overflow = false;
};

size_t write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    auto *ctx = static_cast<WriteCtx *>(userdata);
    size_t total = size * nmemb;
    if (ctx->out->size() + total > ctx->max_bytes) {
        ctx->overflow = true;
        return 0;
    }
    ctx->out->append(ptr, total);
    return total;
}

int progress_cb(void *clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto *fn = static_cast<NetBridgeClient::CancelFn *>(clientp);
    return (fn && *fn && (*fn)()) ? 1 : 0;
}

std::string make_uuid_v4() {
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint32_t> dist(0, 255);
    uint8_t b[16];
    for (int i = 0; i < 16; ++i) b[i] = static_cast<uint8_t>(dist(gen));
    b[6] = static_cast<uint8_t>((b[6] & 0x0Fu) | 0x40u);
    b[8] = static_cast<uint8_t>((b[8] & 0x3Fu) | 0x80u);
    char out[40];
    std::snprintf(out, sizeof(out),
                  "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
                  b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return out;
}

std::string optional_basic_auth() {
    const char *pw = std::getenv("FOCUS_PASSWORD");
    if (!pw || !pw[0]) return {};
    return std::string("admin:") + pw;
}

HttpResult http_request(const std::string &method,
                        const std::string &url,
                        const std::vector<std::string> &extra_headers,
                        const std::string &body,
                        long connect_timeout_ms,
                        long total_timeout_ms,
                        const NetBridgeClient::CancelFn &should_cancel,
                        size_t max_bytes = 4u * 1024u * 1024u) {
    HttpResult res;
    CURL *curl = curl_easy_init();
    if (!curl) {
        res.error = "curl_easy_init failed";
        return res;
    }

    WriteCtx wctx{&res.body, max_bytes, false};
    struct curl_slist *hdrs = nullptr;
    for (const auto &h : extra_headers) {
        hdrs = curl_slist_append(hdrs, h.c_str());
    }
    if (!body.empty()) {
        hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wctx);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, connect_timeout_ms);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, total_timeout_ms);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);  // Never forward across origins
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    std::string auth = optional_basic_auth();
    if (!auth.empty()) {
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
        curl_easy_setopt(curl, CURLOPT_USERPWD, auth.c_str());
    }

    if (method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    }

    NetBridgeClient::CancelFn cancel_copy = should_cancel;
    if (cancel_copy) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &cancel_copy);
    }

    CURLcode rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &res.status);
    if (rc != CURLE_OK) {
        res.error = wctx.overflow ? "Response exceeds size limit" : curl_easy_strerror(rc);
    }
    if (hdrs) curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    return res;
}

std::string extract_json_error(const HttpResult &res) {
    if (!res.error.empty()) return res.error;
    try {
        auto j = nlohmann::json::parse(res.body);
        if (j.is_object() && j.contains("error") && j["error"].is_string()) {
            return j["error"].get<std::string>();
        }
    } catch (...) {
    }
    return res.status > 0 ? ("HTTP " + std::to_string(res.status)) : "Bridge request failed";
}

std::string extract_xml_tag(const std::string &xml, const std::string &local_name) {
    // Match <prefix:local_name ...>value</prefix:local_name> or <local_name>value</local_name>
    size_t pos = 0;
    while (pos < xml.size()) {
        size_t open = xml.find('<', pos);
        if (open == std::string::npos) break;
        size_t close = xml.find('>', open + 1);
        if (close == std::string::npos) break;
        std::string tag = xml.substr(open + 1, close - open - 1);
        if (!tag.empty() && tag[0] != '/' && tag[0] != '?' && tag[0] != '!') {
            size_t sp = tag.find_first_of(" \t\r\n/");
            std::string full_name = (sp == std::string::npos) ? tag : tag.substr(0, sp);
            size_t colon = full_name.rfind(':');
            std::string lname = (colon == std::string::npos) ? full_name : full_name.substr(colon + 1);
            if (lname == local_name) {
                std::string end_needle = "</" + full_name + ">";
                size_t end_pos = xml.find(end_needle, close + 1);
                if (end_pos != std::string::npos) {
                    return xml.substr(close + 1, end_pos - (close + 1));
                }
            }
        }
        pos = close + 1;
    }
    return {};
}

std::string host_from_url(const std::string &url) {
    size_t sep = url.find("://");
    if (sep == std::string::npos) return {};
    std::string rest = url.substr(sep + 3);
    size_t slash = rest.find('/');
    return (slash == std::string::npos) ? rest : rest.substr(0, slash);
}

}  // namespace

void NetBridgeClient::global_init() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

void NetBridgeClient::global_cleanup() {
    curl_global_cleanup();
}

std::vector<DiscoveredBridge> NetBridgeClient::discover(int timeout_ms, const CancelFn &should_cancel) {
    std::vector<DiscoveredBridge> out;
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return out;

    unsigned char ttl = 1;
    ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    int reuse = 1;
    ::setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    std::string msg_id = "urn:uuid:" + make_uuid_v4();
    std::string probe =
        "<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" "
        "xmlns:a=\"http://schemas.xmlsoap.org/ws/2004/08/addressing\" "
        "xmlns:d=\"http://schemas.xmlsoap.org/ws/2005/04/discovery\" "
        "xmlns:dn=\"http://www.onvif.org/ver10/network/wsdl\">"
        "<s:Header><a:MessageID>" + msg_id + "</a:MessageID>"
        "<a:To>urn:schemas-xmlsoap-org:ws:2005:04/discovery</a:To>"
        "<a:Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</a:Action></s:Header>"
        "<s:Body><d:Probe><d:Types>dn:NetworkVideoTransmitter</d:Types></d:Probe></s:Body></s:Envelope>";

    struct sockaddr_in mcast{};
    mcast.sin_family = AF_INET;
    mcast.sin_port = htons(3702);
    ::inet_pton(AF_INET, "239.255.255.250", &mcast.sin_addr);

    ::sendto(sock, probe.data(), probe.size(), 0,
             reinterpret_cast<struct sockaddr *>(&mcast), sizeof(mcast));

    std::map<std::string, DiscoveredBridge> seen;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(200, timeout_ms));
    char buf[16384];

    while (std::chrono::steady_clock::now() < deadline) {
        if (should_cancel && should_cancel()) break;
        auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (rem <= 0) break;
        struct pollfd pfd{sock, POLLIN, 0};
        int pr = ::poll(&pfd, 1, static_cast<int>(std::min<long long>(rem, 150)));
        if (pr <= 0) continue;

        struct sockaddr_in peer{};
        socklen_t plen = sizeof(peer);
        ssize_t n = ::recvfrom(sock, buf, sizeof(buf) - 1, 0,
                               reinterpret_cast<struct sockaddr *>(&peer), &plen);
        if (n <= 0) continue;
        buf[n] = '\0';
        std::string xml(buf, static_cast<size_t>(n));
        if (extract_xml_tag(xml, "RelatesTo") != msg_id) continue;
        std::string types = extract_xml_tag(xml, "Types");
        bool is_nvt = (types.find("NetworkVideoTransmitter") != std::string::npos);

        char ip_str[INET_ADDRSTRLEN] = {0};
        ::inet_ntop(AF_INET, &peer.sin_addr, ip_str, sizeof(ip_str));
        std::string xaddrs = extract_xml_tag(xml, "XAddrs");
        std::istringstream iss(xaddrs);
        std::string addr;
        while (iss >> addr) {
            if (!is_nvt && addr.find("/onvif/") == std::string::npos) continue;
            std::string h = host_from_url(addr);
            if (h.empty()) h = ip_str;
            if (seen.find(h) == seen.end()) {
                DiscoveredBridge b;
                b.host = h;
                b.xaddr = addr;
                b.source_ip = ip_str;
                seen[h] = std::move(b);
            }
        }
    }
    ::close(sock);
    for (auto &kv : seen) out.push_back(std::move(kv.second));
    return out;
}

bool NetBridgeClient::get_status(const std::string &host, CameraStatus &out_status,
                                 std::string &out_err, const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    HttpResult res = http_request("GET", base + "/api/status", {}, "", 2000, 3500, should_cancel, 256u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    try {
        auto j = nlohmann::json::parse(res.body);
        if (!j.is_object()) { out_err = "Invalid status JSON"; return false; }

        out_status = CameraStatus{};
        out_status.mode = TransportMode::NetBridge;
        out_status.target_label = base.substr(7);  // strip http://

        if (j.contains("camera") && j["camera"].is_object()) {
            const auto &c = j["camera"];
            out_status.connected = c.value("connected", false);
            out_status.streaming = c.value("streaming", false);
            out_status.control_ready = c.value("control_ready", false);
            out_status.maintenance = c.value("maintenance", false);
            out_status.settings_pending = c.value("settings_pending", false);
            out_status.usb_host_port = c.value("usb_host_port", "");
            out_status.codec = c.value("codec", "none");
            out_status.width = c.value("width", 0);
            out_status.height = c.value("height", 0);
            out_status.fps = c.value("fps", 0.0);
            out_status.sequence = c.value("sequence", 0u);
            if (c.contains("tracking") && c["tracking"].is_boolean()) {
                out_status.tracking_known = true;
                out_status.tracking_enabled = c["tracking"].get<bool>();
            }
            out_status.last_error = c.value("last_error", "");
            if (c.contains("usb") && c["usb"].is_object()) {
                const auto &u = c["usb"];
                out_status.usb_recovering = u.value("recovering", false);
                out_status.usb_timeouts = u.value("timeouts", 0u);
                out_status.usb_recoveries = u.value("recoveries", 0u);
            }
        }
        if (j.contains("network") && j["network"].is_object()) {
            const auto &n = j["network"];
            out_status.sta_ip = n.value("sta_ip", "");
            out_status.ap_ip = n.value("ap_ip", "");
            out_status.ap_ssid = n.value("ap_ssid", "");
            out_status.sta_ssid = n.value("sta_ssid", "");
            out_status.sta_connected = n.value("sta_connected", false);
        }
        if (j.contains("firmware") && j["firmware"].is_object()) {
            const auto &f = j["firmware"];
            out_status.firmware_version = f.value("version", "");
            out_status.board_profile = f.value("profile", "");
        }
        if (j.contains("system") && j["system"].is_object()) {
            const auto &s = j["system"];
            out_status.uptime_ms = static_cast<uint64_t>(s.value("uptime_ms", 0.0));
            out_status.free_internal_bytes = static_cast<uint64_t>(s.value("internal_free_bytes", 0.0));
            out_status.free_psram_bytes = static_cast<uint64_t>(s.value("psram_free_bytes", 0.0));
        }
        return true;
    } catch (const std::exception &e) {
        out_err = std::string("Status parse error: ") + e.what();
        return false;
    }
}

bool NetBridgeClient::get_options(const std::string &host, CameraOptions &out_options,
                                  std::string &out_err, const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    HttpResult res = http_request("GET", base + "/api/camera/options", {}, "", 2000, 3500, should_cancel, 512u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    try {
        auto j = nlohmann::json::parse(res.body);
        if (!j.is_object()) { out_err = "Invalid options JSON"; return false; }

        out_options = CameraOptions{};
        out_options.loaded = true;
        out_options.epoch = j.value("epoch", 0u);
        out_options.probe_enabled = j.value("probe_enabled", false);
        out_options.control_pending = j.value("control_pending", false);
        out_options.control_error = j.value("control_error", "");

        if (j.contains("video") && j["video"].is_object()) {
            const auto &v = j["video"];
            out_options.video_pending = v.value("pending", false);
            out_options.video_error = v.value("error", "");
            if (v.contains("selected") && v["selected"].is_number_integer()) {
                out_options.selected_mode = v["selected"].get<int>();
            }
            if (v.contains("modes") && v["modes"].is_array()) {
                for (const auto &m : v["modes"]) {
                    if (!m.is_object()) continue;
                    VideoMode vm;
                    vm.id = m.value("id", 0);
                    vm.width = m.value("width", 0);
                    vm.height = m.value("height", 0);
                    vm.fps = m.value("fps", 0.0);
                    vm.codec = m.value("codec", "MJPEG");
                    out_options.modes.push_back(std::move(vm));
                }
            }
        }
        if (j.contains("controls") && j["controls"].is_array()) {
            for (const auto &c : j["controls"]) {
                if (!c.is_object()) continue;
                CameraControl cc;
                cc.id = c.value("id", "");
                cc.label = c.value("label", cc.id);
                cc.kind = c.value("kind", "range");
                cc.unit = c.value("unit", "");
                cc.ready = c.value("ready", false);
                cc.writable = c.value("writable", false);
                cc.blocked_by = c.value("blocked_by", "");
                cc.value = c.value("value", int64_t{0});
                cc.min_val = c.value("min", int64_t{0});
                cc.max_val = c.value("max", int64_t{0});
                cc.step = std::max<int64_t>(1, c.value("step", int64_t{1}));
                if (c.contains("default") && c["default"].is_number_integer()) {
                    cc.has_default = true;
                    cc.default_val = c["default"].get<int64_t>();
                }
                if (c.contains("choices") && c["choices"].is_array()) {
                    for (const auto &ch : c["choices"]) {
                        if (!ch.is_object()) continue;
                        ControlChoice item;
                        item.value = ch.value("value", 0);
                        item.label = ch.value("label", std::to_string(item.value));
                        cc.choices.push_back(std::move(item));
                    }
                }
                out_options.controls.push_back(std::move(cc));
            }
        }
        return true;
    } catch (const std::exception &e) {
        out_err = std::string("Options parse error: ") + e.what();
        return false;
    }
}

bool NetBridgeClient::stop(const std::string &host, std::string &out_err, const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    HttpResult res = http_request("POST", base + "/api/stop", {}, "", 2000, 3000, should_cancel, 16u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::move(const std::string &host, Direction dir, int speed, int duration_ms,
                           std::string &out_err, const CancelFn &should_cancel) {
    if (speed < kMinSpeed || speed > kMaxSpeed || duration_ms < kMinDurationMs || duration_ms > kMaxDurationMs) {
        out_err = "speed must be 1..20, duration_ms 1..1000";
        return false;
    }
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;

    float v = speed_to_bridge_velocity(speed);
    float pan = 0.0f, tilt = 0.0f;
    switch (dir) {
    case Direction::Left:  pan = -v; break;
    case Direction::Right: pan = v; break;
    case Direction::Up:    tilt = v; break;
    case Direction::Down:  tilt = -v; break;
    }

    nlohmann::json body = {{"pan", pan}, {"tilt", tilt}, {"duration_ms", duration_ms}};
    HttpResult res = http_request("POST", base + "/api/ptz", {}, body.dump(), 2000, 3000, should_cancel, 16u * 1024u);
    bool start_ok = (res.error.empty() && res.status == 200);
    if (start_ok) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(duration_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            if (should_cancel && should_cancel()) break;
            auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now()).count();
            if (rem <= 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(std::min<long long>(rem, 15)));
        }
    }

    // Always issue explicit /api/stop after movement (matching focus_net.py safety contract)
    std::string stop_err;
    stop(host, stop_err, nullptr);

    if (!start_ok) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::set_tracking(const std::string &host, bool enabled,
                                   std::string &out_err, const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    nlohmann::json body = {{"enabled", enabled}};
    HttpResult res = http_request("POST", base + "/api/tracking", {}, body.dump(), 2000, 3500, should_cancel, 16u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::select_video(const std::string &host, uint32_t epoch, int mode_id,
                                   std::string &out_err, const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    nlohmann::json body = {{"epoch", epoch}, {"mode", mode_id}};
    HttpResult res = http_request("POST", base + "/api/camera/video", {}, body.dump(), 2000, 4000, should_cancel, 16u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::set_control(const std::string &host, uint32_t epoch, const std::string &id,
                                  int64_t value, std::string &out_err, const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    nlohmann::json body = {{"epoch", epoch}, {"id", id}, {"value", value}};
    HttpResult res = http_request("POST", base + "/api/camera/control", {}, body.dump(), 2000, 4000, should_cancel, 16u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::recover_usb(const std::string &host, std::string &out_err,
                                  const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    HttpResult res = http_request("POST", base + "/api/camera/recover", {"X-Focus-USB: 1"}, "",
                                  2000, 16000, should_cancel, 32u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::reboot(const std::string &host, std::string &out_err,
                             const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    HttpResult res = http_request("POST", base + "/api/reboot", {"X-Focus-OTA: 1"}, "",
                                  2000, 4000, should_cancel, 16u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::scan_wifi(const std::string &host, std::vector<BridgeWifiNetwork> &out_nets,
                                std::string &out_err, const CancelFn &should_cancel) {
    out_nets.clear();
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    HttpResult res = http_request("GET", base + "/api/wifi/scan", {}, "", 2000, 10000, should_cancel, 256u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    try {
        auto j = nlohmann::json::parse(res.body);
        if (j.is_object() && j.contains("networks") && j["networks"].is_array()) {
            for (const auto &n : j["networks"]) {
                if (!n.is_object()) continue;
                BridgeWifiNetwork item;
                item.ssid = n.value("ssid", "");
                item.rssi = n.value("rssi", 0);
                item.auth = n.value("auth", "");
                if (!item.ssid.empty()) out_nets.push_back(std::move(item));
            }
        }
        return true;
    } catch (const std::exception &e) {
        out_err = std::string("Wi-Fi scan parse error: ") + e.what();
        return false;
    }
}

bool NetBridgeClient::configure_wifi(const std::string &host, const std::string &ssid,
                                     const std::string &password, std::string &out_err,
                                     const CancelFn &should_cancel) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    nlohmann::json body = {{"ssid", ssid}, {"password", password}};
    HttpResult res = http_request("POST", base + "/api/wifi", {}, body.dump(), 2000, 5000, should_cancel, 16u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    return true;
}

bool NetBridgeClient::fetch_snapshot(const std::string &host, std::vector<uint8_t> &out_jpeg,
                                     std::string &out_err, const CancelFn &should_cancel) {
    out_jpeg.clear();
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;
    HttpResult res = http_request("GET", base + "/snapshot.jpg", {}, "", 2000, 6000, should_cancel, 4u * 1024u * 1024u);
    if (!res.error.empty() || res.status != 200) {
        out_err = extract_json_error(res);
        return false;
    }
    if (res.body.size() < 4 ||
        static_cast<uint8_t>(res.body[0]) != 0xFF || static_cast<uint8_t>(res.body[1]) != 0xD8 ||
        static_cast<uint8_t>(res.body[res.body.size() - 2]) != 0xFF ||
        static_cast<uint8_t>(res.body[res.body.size() - 1]) != 0xD9) {
        out_err = "Incomplete JPEG snapshot";
        return false;
    }
    out_jpeg.assign(res.body.begin(), res.body.end());
    return true;
}

namespace {

struct MjpegStreamCtx {
    NetBridgeClient::JpegFrameFn on_frame;
    NetBridgeClient::CancelFn should_stop;
    std::vector<uint8_t> buf;
    bool in_frame = false;
};

size_t mjpeg_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    auto *ctx = static_cast<MjpegStreamCtx *>(userdata);
    if (ctx->should_stop && ctx->should_stop()) return 0;
    size_t n = size * nmemb;
    const auto *data = reinterpret_cast<const uint8_t *>(ptr);

    if (ctx->buf.size() + n > 4u * 1024u * 1024u) {
        ctx->buf.clear();
        ctx->in_frame = false;
    }
    ctx->buf.insert(ctx->buf.end(), data, data + n);

    // Extract complete JPEG frames bounded by SOI (FF D8) .. EOI (FF D9)
    // or Content-Length headers from multipart/x-mixed-replace.
    while (true) {
        size_t hdr_end = std::string::npos;
        // Try Content-Length delimited multipart part first (fastest & avoids false FF D9 inside EXIF)
        const uint8_t *b = ctx->buf.data();
        size_t sz = ctx->buf.size();
        for (size_t i = 0; i + 3 < sz; ++i) {
            if (b[i] == '\r' && b[i + 1] == '\n' && b[i + 2] == '\r' && b[i + 3] == '\n') {
                hdr_end = i;
                break;
            }
        }
        if (hdr_end == std::string::npos) {
            // Keep header search bounded
            if (sz > 8192) ctx->buf.clear();
            break;
        }
        std::string hdr(reinterpret_cast<const char *>(b), hdr_end);
        size_t content_len = 0;
        {
            std::istringstream iss(hdr);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                std::string low = line;
                for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (low.rfind("content-length:", 0) == 0) {
                    content_len = static_cast<size_t>(std::strtoull(low.c_str() + 15, nullptr, 10));
                    break;
                }
            }
        }
        size_t payload_start = hdr_end + 4;
        if (content_len >= 4 && content_len <= 4u * 1024u * 1024u) {
            if (sz < payload_start + content_len) break;  // Wait for full JPEG payload
            const uint8_t *jpg = b + payload_start;
            if (jpg[0] == 0xFF && jpg[1] == 0xD8 && ctx->on_frame) {
                ctx->on_frame(jpg, content_len);
            }
            size_t consume = payload_start + content_len;
            if (consume + 2 <= sz && b[consume] == '\r' && b[consume + 1] == '\n') consume += 2;
            ctx->buf.erase(ctx->buf.begin(), ctx->buf.begin() + static_cast<std::ptrdiff_t>(consume));
            continue;
        }
        // Fallback when Content-Length is absent: find SOI..EOI
        size_t soi = std::string::npos;
        for (size_t i = payload_start; i + 1 < sz; ++i) {
            if (b[i] == 0xFF && b[i + 1] == 0xD8) { soi = i; break; }
        }
        if (soi == std::string::npos) {
            ctx->buf.erase(ctx->buf.begin(), ctx->buf.begin() + static_cast<std::ptrdiff_t>(payload_start));
            break;
        }
        size_t eoi = std::string::npos;
        for (size_t i = soi + 2; i + 1 < sz; ++i) {
            if (b[i] == 0xFF && b[i + 1] == 0xD9) { eoi = i + 2; break; }
        }
        if (eoi == std::string::npos) break;
        if (ctx->on_frame) ctx->on_frame(b + soi, eoi - soi);
        ctx->buf.erase(ctx->buf.begin(), ctx->buf.begin() + static_cast<std::ptrdiff_t>(eoi));
    }
    return n;
}

}  // namespace

bool NetBridgeClient::stream_mjpeg(const std::string &host, const JpegFrameFn &on_frame,
                                   const CancelFn &should_stop, std::string &out_err) {
    std::string base;
    if (!normalize_bridge_host(host, base, out_err)) return false;

    CURL *curl = curl_easy_init();
    if (!curl) {
        out_err = "curl_easy_init failed";
        return false;
    }

    MjpegStreamCtx ctx;
    ctx.on_frame = on_frame;
    ctx.should_stop = should_stop;

    curl_easy_setopt(curl, CURLOPT_URL, (base + "/stream.mjpg").c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mjpeg_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 2500L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 6L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    std::string auth = optional_basic_auth();
    if (!auth.empty()) {
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
        curl_easy_setopt(curl, CURLOPT_USERPWD, auth.c_str());
    }

    CancelFn stop_copy = should_stop;
    if (stop_copy) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &stop_copy);
    }

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);

    if (should_stop && should_stop()) return true;
    if (rc != CURLE_OK || status != 200) {
        out_err = (rc != CURLE_OK) ? curl_easy_strerror(rc) : ("MJPEG HTTP " + std::to_string(status));
        return false;
    }
    return true;
}

}  // namespace kfocus
