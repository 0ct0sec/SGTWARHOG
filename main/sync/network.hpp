#pragma once
#include "warhog/journal_store.hpp"
#include "warhog/config.hpp"
#include <cstdint>
#include <string>

namespace warhog {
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
SyncResult synchronize(const Config &, Store &, const NetworkClock &,
                       const NetworkObserver & = {});
} // namespace warhog
