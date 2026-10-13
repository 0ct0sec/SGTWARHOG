#pragma once
#include "storage.hpp"
#include <cstdint>
#include <string>

namespace warhog {
struct Config {
    std::string ssid, password, apiName, apiToken, country = "PL";
    uint32_t gpsBaud = 9600;
    uint8_t brightness = 75;
    bool ddc = false, autoSync = false, donate = false, reducedMotion = false;
    bool credentials() const {
        return !apiName.empty() && !apiToken.empty();
    }
};
bool loadConfig(Config &, const char *path, std::string &error);
bool radioInit(const Config &);
bool networkConnected();
// Called by the single radio/storage owner between completed scans. It always
// disconnects before return, allowing the automatic survey to resume.
struct SyncResult {
    std::string message;
    int64_t ntpUtc = 0;
    uint64_t ntpReceivedMs = 0;
};
SyncResult synchronize(const Config &, Store &, bool clockValid);
} // namespace warhog
