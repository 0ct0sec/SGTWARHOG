#pragma once

#include "warhog/config.hpp"

namespace warhog {
inline constexpr char ConfigPath[] = "/sdcard/warhog.json";

// Callers serialize SD access. A failed load preserves the active configuration.
bool loadConfig(Config &, const char *path, std::string &error);
bool saveConfig(const Config &, const char *path, std::string &error);
} // namespace warhog
