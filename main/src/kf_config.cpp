#include "kf_config.h"
#include "kf_protocol.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sys/stat.h>

namespace kfocus {
namespace fs = std::filesystem;

namespace {
std::string home_dir() {
    const char *h = std::getenv("HOME");
    return (h && h[0]) ? std::string(h) : std::string("/tmp");
}
}  // namespace

std::string default_config_path() {
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    std::string base = (xdg && xdg[0]) ? std::string(xdg) : (home_dir() + "/.config");
    return base + "/cardputerzero-kandao-focus/config.json";
}

std::string default_snapshot_dir() {
    return home_dir() + "/Pictures/KandaoFocus";
}

bool load_app_config(const std::string &path, AppConfig &out_cfg) {
    out_cfg = AppConfig{};
    out_cfg.snapshot_dir = default_snapshot_dir();
    std::ifstream ifs(path);
    if (!ifs.is_open()) return false;
    try {
        auto j = nlohmann::json::parse(ifs);
        if (!j.is_object()) return false;
        if (j.contains("preferred_mode") && j["preferred_mode"].is_string()) {
            std::string m = j["preferred_mode"].get<std::string>();
            if (m == "auto" || m == "usb" || m == "net") out_cfg.preferred_mode = m;
        }
        if (j.contains("last_host") && j["last_host"].is_string()) {
            out_cfg.last_host = j["last_host"].get<std::string>();
        }
        if (j.contains("saved_hosts") && j["saved_hosts"].is_array()) {
            out_cfg.saved_hosts.clear();
            for (const auto &h : j["saved_hosts"]) {
                if (h.is_string() && !h.get<std::string>().empty()) {
                    out_cfg.saved_hosts.push_back(h.get<std::string>());
                }
            }
            if (out_cfg.saved_hosts.empty()) out_cfg.saved_hosts.push_back("192.168.4.1");
        }
        if (j.contains("ptz_speed") && j["ptz_speed"].is_number_integer()) {
            out_cfg.ptz_speed = std::max(kMinSpeed, std::min(kMaxSpeed, j["ptz_speed"].get<int>()));
        }
        if (j.contains("ptz_duration_ms") && j["ptz_duration_ms"].is_number_integer()) {
            out_cfg.ptz_duration_ms = std::max(kMinDurationMs, std::min(kMaxDurationMs, j["ptz_duration_ms"].get<int>()));
        }
        if (j.contains("pause_tracking_on_move") && j["pause_tracking_on_move"].is_boolean()) {
            out_cfg.pause_tracking_on_move = j["pause_tracking_on_move"].get<bool>();
        }
        if (j.contains("preview_enabled") && j["preview_enabled"].is_boolean()) {
            out_cfg.preview_enabled = j["preview_enabled"].get<bool>();
        }
        if (j.contains("language") && j["language"].is_string()) {
            std::string l = j["language"].get<std::string>();
            if (l == "auto" || l == "zh-CN" || l == "en" || l == "ja") out_cfg.language = l;
        }
        if (j.contains("snapshot_dir") && j["snapshot_dir"].is_string() && !j["snapshot_dir"].get<std::string>().empty()) {
            out_cfg.snapshot_dir = j["snapshot_dir"].get<std::string>();
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool save_app_config(const std::string &path, const AppConfig &cfg, std::string &out_err) {
    try {
        fs::path p(path);
        std::error_code ec;
        if (p.has_parent_path()) {
            fs::create_directories(p.parent_path(), ec);
        }
        nlohmann::json j = {
            {"preferred_mode", cfg.preferred_mode},
            {"last_host", cfg.last_host},
            {"saved_hosts", cfg.saved_hosts},
            {"ptz_speed", std::max(kMinSpeed, std::min(kMaxSpeed, cfg.ptz_speed))},
            {"ptz_duration_ms", std::max(kMinDurationMs, std::min(kMaxDurationMs, cfg.ptz_duration_ms))},
            {"pause_tracking_on_move", cfg.pause_tracking_on_move},
            {"preview_enabled", cfg.preview_enabled},
            {"language", cfg.language},
            {"snapshot_dir", cfg.snapshot_dir},
        };
        std::string tmp = path + ".tmp";
        {
            std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                out_err = "Failed to open config temp file";
                return false;
            }
            ofs << j.dump(2) << "\n";
            if (!ofs.good()) {
                out_err = "Failed to write config";
                return false;
            }
        }
        ::chmod(tmp.c_str(), 0600);
        fs::rename(tmp, path, ec);
        if (ec) {
            out_err = "Failed to save config: " + ec.message();
            return false;
        }
        return true;
    } catch (const std::exception &e) {
        out_err = e.what();
        return false;
    }
}

}  // namespace kfocus
