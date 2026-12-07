#include "m8_output.hpp"

#include <cstring>

namespace warhog::recon {

bool M8OutputSetup::Stream::expired(uint32_t total, uint64_t now) {
    if (total != count) {
        count = total;
        lastMs = now;
        seen = true;
    } else if (seen && now - lastMs >= 10000) {
        seen = false;
        return true;
    }
    return false;
}

void M8OutputSetup::restart(const GnssParser &gps) {
    pvt_ = {gps.navPvtMessages(), 0, false};
    esf_ = {gps.esfStatusMessages(), 0, false};
    attempts_ = 0;
    nextAttemptMs_ = 0;
    awaitingPort_ = false;
}

bool M8OutputSetup::command(uint8_t id, const uint8_t *payload, size_t size) const {
    // CFG-PRT is the largest payload emitted here (20 bytes).
    uint8_t frame[28] = {0xb5, 0x62, 0x06, id, static_cast<uint8_t>(size), 0};
    std::memcpy(frame + 6, payload, size);
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < size + 6; ++i) {
        a += frame[i];
        b += a;
    }
    frame[size + 6] = a;
    frame[size + 7] = b;
    return write_(frame, size + 8) == 0;
}

bool M8OutputSetup::update(GnssParser &gps, uint64_t now) {
    const bool lostPvt = pvt_.expired(gps.navPvtMessages(), now);
    const bool lostEsf = esf_.expired(gps.esfStatusMessages(), now);
    if (lostPvt || lostEsf) {
        // A powered receiver can restart while its DDC/UART transport stays up.
        attempts_ = 0;
        nextAttemptMs_ = now;
    }
    bool sent = true;
    std::array<uint8_t, 20> port;
    if (gps.takePortConfig(port) && awaitingPort_ && port[0] == port_) {
        awaitingPort_ = false;
        if (!(port[12] & 1) || !(port[14] & 1)) {
            // Preserve address, baud, NMEA, other protocols and all port flags.
            port[12] |= 1; // inProtoMask.inUbx
            port[14] |= 1; // outProtoMask.outUbx
            sent = command(0x00, port.data(), port.size());
        }
    }
    if ((pvt_.seen && esf_.seen) || now < nextAttemptMs_) return sent;

    // A UART write can succeed while the receiver is unplugged. After three
    // quick attempts, keep probing at a low rate in case it starts up later.
    if (attempts_ < 3) ++attempts_;
    nextAttemptMs_ = now + (attempts_ < 3 ? 3000 : 60000);
    awaitingPort_ = command(0x00, &port_, 1); // CFG-PRT poll
    sent = awaitingPort_ && sent;
    // The three-byte CFG-MSG form addresses only the current port. Its rate
    // is in navigation epochs. An ACK alone does not demonstrate delivery.
    const uint8_t navPvt[] = {0x01, 0x07, 1};
    const uint8_t esfStatus[] = {0x10, 0x10, 1};
    if (!pvt_.seen && !command(0x01, navPvt, sizeof(navPvt))) sent = false;
    if (!esf_.seen && !command(0x01, esfStatus, sizeof(esfStatus))) sent = false;
    return sent;
}

} // namespace warhog::recon
