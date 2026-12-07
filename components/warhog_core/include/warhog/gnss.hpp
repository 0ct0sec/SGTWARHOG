#pragma once

#include "warhog/navigation.hpp"

#include <array>
#include <cstddef>

namespace warhog {

class GnssParser {
public:
    // Bounded mixed NMEA / UBX stream parser. Returns true for an accepted
    // navigation, status or configuration message, including a loss of fix.
    bool feed(uint8_t byte, uint64_t nowMs);
    // A transport discontinuity invalidates partial frames and cached evidence.
    // Diagnostic counters are retained; the application's trusted clock is separate.
    void resetStream();
    const Position& position() const { return position_; }
    // Receiver-valid NAV-PVT solution, including fixes outside the survey accuracy limit.
    PositionSource navPvtSource(uint64_t nowMs) const;
    FusionStatus fusionStatus(uint64_t nowMs) const;
    // One checked CFG-PRT response. Caller verifies it is for the active port.
    bool takePortConfig(std::array<uint8_t, 20>& payload);
    uint32_t navPvtMessages() const { return navPvtMessages_; }
    uint32_t esfStatusMessages() const { return esfStatusMessages_; }
    int64_t utc() const { return utc_; }
    uint16_t utcFractionMs() const { return utcFractionMs_; }
    uint64_t utcReceivedMs() const { return utcReceivedMs_; }
    uint32_t validMessages() const { return validMessages_; }
    uint32_t rejectedMessages() const { return rejectedMessages_; }
private:
    bool parseNmea(uint64_t nowMs);
    bool parseUbx(uint64_t nowMs);
    bool parseEsfStatus(const uint8_t* payload, size_t length, uint64_t nowMs);
    void resetFrame();
    bool updateUtc(int64_t value, uint16_t fractionMs, uint64_t nowMs);
    Position position_{};
    PositionSource navPvtSource_ = PositionSource::None;
    FusionStatus fusion_{};
    uint32_t esfTow_ = 0, esfStatusMessages_ = 0, navPvtMessages_ = 0;
    bool esfEpochConfirmed_ = false;
    uint64_t esfReceivedMs_ = 0, lastEsfMessageMs_ = 0;
    std::array<uint8_t, 20> portConfig_{};
    bool portConfigPending_ = false;
    int64_t utc_ = 0;
    uint16_t utcFractionMs_ = 0;
    uint64_t utcReceivedMs_ = 0, lastByteMs_ = 0, frameStartMs_ = 0;
    uint64_t lastUbxPositionMs_ = 0, lastUbxTimeMs_ = 0, ubxEpochReceivedMs_ = 0;
    uint64_t lastUbxMessageMs_ = 0, lastUtcMessageMs_ = 0, lastNmeaFixMessageMs_ = 0;
    uint32_t ubxTow_ = 0, ubxTimeTow_ = 0;
    bool haveUbxPosition_ = false, haveUbxTime_ = false, haveUbxEpoch_ = false, ubxResync_ = false;
    using NmeaBuffer = std::array<char, 128>;
    NmeaBuffer nmea_{};
    size_t nmeaLength_ = 0;
    std::array<uint8_t, 104> ubx_{};
    size_t ubxLength_ = 0, ubxExpected_ = 0, ubxSkipRemaining_ = 0;
    uint32_t validMessages_ = 0, rejectedMessages_ = 0;
    NmeaBuffer nmeaFixTime_{};
    std::array<char, 2> ggaTalker_{};
    Position gga_{};
    struct RmcMotion {
        NmeaBuffer time{};
        std::array<char, 2> talker{};
        double latitude = 0, longitude = 0;
        int64_t epoch = 0;
        uint64_t receivedMs = 0;
        float speedMps = 0;
        bool deadReckoning = false;
    };
    RmcMotion rmc_{};
    uint64_t lastRmcMessageMs_ = 0;
    void mergeRmcMotion(const RmcMotion& motion, uint64_t nowMs);
};

} // namespace warhog
