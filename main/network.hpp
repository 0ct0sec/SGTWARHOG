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
};
// The application owns both trusted UTC and the system clock under one lock.
// SNTP candidates must pass through that owner before TLS can use them.
struct NetworkClock {
    bool (*ready)();
    void (*receive)(int64_t utc, uint64_t receivedMs);
};
SyncResult synchronize(const Config &, Store &, const NetworkClock &);
} // namespace warhog
