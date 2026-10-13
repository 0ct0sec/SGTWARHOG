#pragma once
#include "storage.hpp"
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
SyncResult synchronize(const Config &, Store &, const NetworkClock &);
} // namespace warhog
