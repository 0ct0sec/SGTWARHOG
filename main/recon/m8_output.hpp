#pragma once

#include "warhog/gnss.hpp"

namespace warhog::recon {

// Configure periodic messages only on the port the receiver is connected to.
// Each command changes live RAM. Success is established by the incoming stream.
class M8OutputSetup {
public:
    using Write = int (*)(const uint8_t *, size_t); // zero on a complete write
    M8OutputSetup(bool ddc, Write write) : port_(ddc ? 0 : 1), write_(write) {}
    void restart(const GnssParser &gps);
    bool update(GnssParser &gps, uint64_t now);

private:
    struct Stream {
        uint32_t count = 0;
        uint64_t lastMs = 0;
        bool seen = false;
        bool expired(uint32_t total, uint64_t now);
    };
    bool command(uint8_t id, const uint8_t *payload, size_t size) const;
    uint8_t port_;
    Write write_;
    Stream pvt_, esf_;
    unsigned attempts_ = 0;
    uint64_t nextAttemptMs_ = 0;
    bool awaitingPort_ = false;
};

} // namespace warhog::recon
