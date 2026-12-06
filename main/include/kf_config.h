#pragma once

#include "kf_types.h"
#include <string>

namespace kfocus {

std::string default_config_path();
std::string default_snapshot_dir();
bool load_app_config(const std::string &path, AppConfig &out_cfg);
bool save_app_config(const std::string &path, const AppConfig &cfg, std::string &out_err);

}  // namespace kfocus
