#pragma once
#include <cstdint>
#include <string>

namespace warhog {
struct Config;
class Store;

bool radioInit(const Config &);
bool networkConnected();
struct SyncResult {
    std::string message;
};
// The application owns both trusted UTC and the system clock under one lock.
// SNTP candidates must pass through that owner before TLS can use them.
struct NetworkClock {
    bool (*ready)();
    void (*receive)(int64_t utc, uint64_t receivedMs);
};
// Called synchronously by the radio owner. Messages contain no credentials or
// location data; observers must not start another radio/storage operation.
struct NetworkObserver {
    void (*progress)(const char *message, void *context) = nullptr;
    void *context = nullptr;
    void report(const char *message) const {
        if (progress)
            progress(message, context);
    }
};
// The radio/storage owner calls this between scans. It disconnects before returning.
SyncResult synchronize(const Config &, Store &, const NetworkClock &,
                       const NetworkObserver & = {});
} // namespace warhog
