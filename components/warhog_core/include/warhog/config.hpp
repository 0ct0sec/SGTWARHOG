#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace warhog {
struct WifiProfile {
    std::string ssid, password;
    bool hidden = false;
};

struct Config {
    static constexpr size_t MaxWifiNetworks = 5;
    static constexpr uint16_t MaxScreenTimeoutSeconds = 3600;
    std::vector<WifiProfile> wifiNetworks;
    size_t activeWifi = 0;
    std::string apiName, apiToken, country = "PL";
    uint32_t gpsBaud = 9600;
    uint8_t brightness = 75;
    bool daylight = false;
    uint16_t screenTimeoutSeconds = 60;
    bool ddc = true, autoSync = false, donate = false, reducedMotion = false;
    const WifiProfile *wifi() const {
        return activeWifi < wifiNetworks.size() ? &wifiNetworks[activeWifi] : nullptr;
    }
    bool credentials() const {
        return !apiName.empty() && !apiToken.empty();
    }
};

// Credentials are validated byte-for-byte, including leading and trailing spaces.
bool validateConfig(const Config &, std::string &error);
} // namespace warhog
