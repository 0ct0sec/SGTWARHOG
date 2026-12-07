#include "warhog/gnss.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace warhog {
namespace {
constexpr uint64_t kEpochRestartSilenceMs = 10000;
constexpr uint32_t kGpsWeekMs = 604800000;
uint32_t forwardTowDelta(uint32_t tow, uint32_t previous) {
    return (tow + kGpsWeekMs - previous) % kGpsWeekMs;
}
bool nearbyEpochs(uint32_t tow, uint32_t other) {
    const uint32_t delta = forwardTowDelta(tow, other);
    return std::min(delta, kGpsWeekMs - delta) <= kPositionMaxAgeMs;
}
int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
bool number(const char* s, double& result, bool signedValue = false) {
    if (!s || !*s) return false;
    const char* p = s;
    if (signedValue && *p == '-') ++p;
    bool digits = false;
    while (*p >= '0' && *p <= '9') { digits = true; ++p; }
    if (!digits) return false;
    if (*p == '.') {
        ++p;
        const char* fraction = p;
        while (*p >= '0' && *p <= '9') ++p;
        if (p == fraction) return false;
    }
    if (*p) return false;
    char* end;
    result = std::strtod(s, &end);
    return end != s && *end == '\0' && std::isfinite(result);
}
bool integer(const char* s, unsigned& result, unsigned max) {
    if (!s || !*s) return false;
    unsigned value = 0;
    for (const char* p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        const unsigned digit = unsigned(*p - '0');
        if (digit > max || value > (max - digit) / 10) return false;
        value = value * 10 + digit;
    }
    result = value;
    return true;
}
bool coord(const char* s, const char* hemisphere, bool latitude, double& out) {
    double raw;
    const char* dot = s ? std::strchr(s, '.') : nullptr;
    if (!s || (dot ? size_t(dot - s) : std::strlen(s)) != (latitude ? 4u : 5u)) return false;
    if (!number(s, raw) || raw < 0 || raw > (latitude ? 9000 : 18000) || !hemisphere || hemisphere[1]) return false;
    const int degrees = static_cast<int>(raw / 100);
    const double minutes = raw - degrees * 100;
    if (minutes < 0 || minutes >= 60 || degrees > (latitude ? 90 : 180)) return false;
    const char h = hemisphere[0];
    if (latitude ? (h != 'N' && h != 'S') : (h != 'E' && h != 'W')) return false;
    out = degrees + minutes / 60;
    if (out > (latitude ? 90 : 180)) return false;
    if (h == 'S' || h == 'W') out = -out;
    return true;
}
bool leap(unsigned y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }
int64_t epoch(unsigned year, unsigned month, unsigned day, unsigned hour, unsigned minute, unsigned second) {
    static const unsigned days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (year < 2024 || year > 2099 || month < 1 || month > 12 || day < 1 ||
        day > days[month - 1] + unsigned(month == 2 && leap(year)) || hour > 23 || minute > 59 || second > 59) return 0;
    int y = static_cast<int>(year) - (month <= 2);
    const int era = y / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned mp = month > 2 ? month - 3 : month + 9;
    const unsigned doy = (153 * mp + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t(era) * 146097 + doe - 719468) * 86400 + hour * 3600 + minute * 60 + second;
}
int secondOfDay(const char* s) {
    if (!s || std::strlen(s) < 6) return -1;
    for (unsigned i = 0; i < 6; ++i) if (s[i] < '0' || s[i] > '9') return -1;
    if (s[6]) {
        if (s[6] != '.' || !s[7]) return -1;
        for (size_t i = 7; s[i]; ++i) if (s[i] < '0' || s[i] > '9') return -1;
    }
    const int hh = (s[0] - '0') * 10 + s[1] - '0';
    const int mm = (s[2] - '0') * 10 + s[3] - '0';
    const int ss = (s[4] - '0') * 10 + s[5] - '0';
    return hh < 24 && mm < 60 && ss < 60 ? hh * 3600 + mm * 60 + ss : -1;
}
int compareFraction(const char* a, const char* b) {
    // Both inputs are validated hhmmss[.fraction] fields. Preserve all of the
    // fractional precision, but allow receivers to omit trailing zeroes.
    a += 6; b += 6;
    if (*a == '.') ++a;
    if (*b == '.') ++b;
    while (*a || *b) {
        const char av = *a ? *a : '0', bv = *b ? *b : '0';
        if (av != bv) return av < bv ? -1 : 1;
        if (*a) ++a;
        if (*b) ++b;
    }
    return 0;
}
bool sameTime(const char* a, const char* b) {
    return std::strncmp(a, b, 6) == 0 && compareFraction(a, b) == 0;
}
int compareTimeOfDay(const char* time, int seconds, const char* previous) {
    const int delta = (seconds + 86400 - secondOfDay(previous)) % 86400;
    if (delta == 0) return compareFraction(time, previous);
    return delta > 43200 ? -1 : 1;
}
uint16_t fractionMs(const char* time) {
    uint16_t value = 0;
    if (time[6] == '.') {
        const char* p = time + 7;
        for (unsigned place = 100; place; place /= 10) {
            if (!*p) break;
            value = static_cast<uint16_t>(value + unsigned(*p++ - '0') * place);
        }
    }
    return value;
}
uint16_t u16(const uint8_t* p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
int32_t i32(const uint8_t* p) { return static_cast<int32_t>(u32(p)); }
} // namespace

void GnssParser::resetFrame() {
    nmeaLength_ = ubxLength_ = ubxExpected_ = ubxSkipRemaining_ = 0;
    ubxResync_ = false;
}

void GnssParser::resetStream() {
    resetFrame();
    position_ = {}; gga_ = {}; rmc_ = {};
    navPvtSource_ = PositionSource::None;
    fusion_ = {};
    esfReceivedMs_ = lastEsfMessageMs_ = 0;
    esfTow_ = 0;
    esfEpochConfirmed_ = false;
    portConfigPending_ = false;
    nmeaFixTime_.fill(0); ggaTalker_.fill(0);
    utc_ = 0; utcFractionMs_ = 0; utcReceivedMs_ = 0;
    lastByteMs_ = frameStartMs_ = lastUbxPositionMs_ = lastUbxTimeMs_ = ubxEpochReceivedMs_ = 0;
    lastUbxMessageMs_ = lastUtcMessageMs_ = lastNmeaFixMessageMs_ = lastRmcMessageMs_ = 0;
    ubxTow_ = ubxTimeTow_ = 0; haveUbxPosition_ = haveUbxTime_ = haveUbxEpoch_ = false;
}

FusionStatus GnssParser::fusionStatus(uint64_t nowMs) const {
    if (nowMs < esfReceivedMs_ || nowMs - esfReceivedMs_ > kPositionMaxAgeMs) return {};
    return fusion_;
}

PositionSource GnssParser::navPvtSource(uint64_t nowMs) const {
    if (nowMs < lastUbxPositionMs_ || nowMs - lastUbxPositionMs_ > kPositionMaxAgeMs)
        return PositionSource::None;
    return navPvtSource_;
}

bool GnssParser::takePortConfig(std::array<uint8_t, 20>& payload) {
    if (!portConfigPending_) return false;
    payload = portConfig_;
    portConfigPending_ = false;
    return true;
}

bool GnssParser::updateUtc(int64_t value, uint16_t fraction, uint64_t nowMs) {
    // Repeated/reordered receiver epochs cannot rejuvenate or rewind a running
    // clock. A long quiet interval permits a restarted receiver to reacquire.
    const bool continuous = utc_ && nowMs - lastUtcMessageMs_ <= kEpochRestartSilenceMs;
    lastUtcMessageMs_ = nowMs;
    if (value == utc_ && fraction == utcFractionMs_) return true;
    if (continuous && (value < utc_ || (value == utc_ && fraction < utcFractionMs_))) return false;
    utc_ = value; utcFractionMs_ = fraction; utcReceivedMs_ = nowMs;
    return true;
}

bool GnssParser::feed(uint8_t byte, uint64_t nowMs) {
    if (nowMs < lastByteMs_) resetStream();
    const bool active = nmeaLength_ || ubxLength_ || ubxSkipRemaining_ || ubxResync_;
    if (active && (nowMs - lastByteMs_ > 500 || nowMs - frameStartMs_ > 2000)) {
        ++rejectedMessages_;
        resetFrame();
    }
    lastByteMs_ = nowMs;
    if (ubxSkipRemaining_) { --ubxSkipRemaining_; return false; }
    // An impossible length enters bounded binary resynchronization. Do not
    // reinterpret its payload as standalone NMEA, but permit the next UBX sync.
    if (ubxResync_ && !ubxLength_ && byte != 0xb5) return false;
    if (ubxLength_) {
        if (ubxLength_ == 1 && byte != 0x62) {
            ubxLength_ = 0;
            if (byte == 0xb5) { ubx_[0] = byte; ubxLength_ = 1; return false; }
            if (ubxResync_) return false;
        } else {
            if (ubxLength_ == 1) ubxResync_ = false;
            ubx_[ubxLength_++] = byte;
            if (ubxLength_ == 6) {
                ubxExpected_ = u16(ubx_.data() + 4) + 8;
                if (ubxExpected_ > ubx_.size()) {
                    // Unknown long messages are consumed without allocating a
                    // payload buffer. Typical M8 NAV-SAT frames exceed 104 bytes.
                    if (ubxExpected_ <= 1032) ubxSkipRemaining_ = ubxExpected_ - 6;
                    else { ++rejectedMessages_; ubxResync_ = true; }
                    ubxLength_ = ubxExpected_ = 0;
                    return false;
                }
            }
            if (ubxExpected_ && ubxLength_ == ubxExpected_) {
                const bool ok = parseUbx(nowMs);
                ubxLength_ = ubxExpected_ = 0;
                return ok;
            }
            return false;
        }
    }
    if (byte == 0xb5) { nmeaLength_ = 0; frameStartMs_ = nowMs; ubx_[0] = byte; ubxLength_ = 1; return false; }
    if (byte == '$') { frameStartMs_ = nowMs; nmea_[0] = '$'; nmeaLength_ = 1; return false; }
    if (!nmeaLength_) return false;
    if (byte == '\r' || byte == '\n') {
        nmea_[nmeaLength_] = '\0';
        const bool ok = parseNmea(nowMs);
        nmeaLength_ = 0;
        return ok;
    }
    if (byte < 32 || byte > 126 || nmeaLength_ + 1 >= nmea_.size()) {
        ++rejectedMessages_; nmeaLength_ = 0; return false;
    }
    nmea_[nmeaLength_++] = static_cast<char>(byte);
    return false;
}

void GnssParser::mergeRmcMotion(const RmcMotion& motion, uint64_t nowMs) {
    // Receivers can send either sentence first. GGA owns the fix and its age.
    if (!motion.time[0] || nowMs - motion.receivedMs > kPositionMaxAgeMs || !gga_.usable(nowMs) ||
        motion.talker != ggaTalker_ || !sameTime(motion.time.data(), nmeaFixTime_.data()) ||
        std::fabs(motion.latitude - gga_.latitude) >= 1e-7 ||
        std::fabs(motion.longitude - gga_.longitude) >= 1e-7) return;
    position_ = gga_;
    position_.speedMps = motion.speedMps;
    if (motion.deadReckoning) position_.source = PositionSource::DeadReckoning;
}

bool GnssParser::parseNmea(uint64_t nowMs) {
    char* star = std::strchr(nmea_.data(), '*');
    if (!star || std::strlen(star) != 3 || hex(star[1]) < 0 || hex(star[2]) < 0) {
        ++rejectedMessages_; return false;
    }
    uint8_t checksum = 0;
    for (char* p = nmea_.data() + 1; p < star; ++p) checksum ^= static_cast<uint8_t>(*p);
    if (checksum != static_cast<uint8_t>((hex(star[1]) << 4) | hex(star[2]))) {
        ++rejectedMessages_; return false;
    }
    *star = '\0';
    std::array<char*, 24> fields{};
    size_t count = 1;
    fields[0] = nmea_.data() + 1;
    for (char* p = fields[0]; *p; ++p) {
        if (*p == ',') {
            *p = '\0';
            if (count == fields.size()) { ++rejectedMessages_; return false; }
            fields[count++] = p + 1;
        }
    }
    if (std::strlen(fields[0]) != 5 || fields[0][0] < 'A' || fields[0][0] > 'Z' ||
        fields[0][1] < 'A' || fields[0][1] > 'Z') return false;
    const char* kind = fields[0] + 2;
    const bool ubxOwnsPosition = haveUbxPosition_ && nowMs >= lastUbxPositionMs_ &&
                                 nowMs - lastUbxPositionMs_ <= kPositionMaxAgeMs;
    const bool ubxOwnsTime = haveUbxTime_ && nowMs >= lastUbxTimeMs_ &&
                             nowMs - lastUbxTimeMs_ <= kPositionMaxAgeMs;
    const auto loseFix = [&](bool clearMotion) {
        gga_.valid = false;
        if (clearMotion) rmc_.time[0] = '\0';
        if (!ubxOwnsPosition) position_.valid = false;
    };
    const auto rejectFix = [&]() {
        loseFix(true);
        ++rejectedMessages_;
        return false;
    };
    const auto publishFix = [&](Position fix, int seconds) {
        // GGA fixes and explicit GGA/RMC losses share one receiver timeline.
        // Untimed loss still clears the fix and leaves the last timed epoch intact.
        if (seconds >= 0) {
            fix.receivedMs = nowMs;
            const bool continuous = nmeaFixTime_[0] && nowMs - lastNmeaFixMessageMs_ <= kEpochRestartSilenceMs;
            lastNmeaFixMessageMs_ = nowMs;
            if (continuous) {
                const int order = compareTimeOfDay(fields[1], seconds, nmeaFixTime_.data());
                if (order < 0) { ++rejectedMessages_; return false; }
                if (order == 0) fix.receivedMs = gga_.receivedMs;
            }
            gga_ = fix;
            std::strcpy(nmeaFixTime_.data(), fields[1]); // bounded by the NMEA buffer
        }
        if (fix.valid) {
            ggaTalker_ = {fields[0][0], fields[0][1]};
            if (!ubxOwnsPosition) {
                position_ = fix;
                mergeRmcMotion(rmc_, nowMs);
            }
        } else {
            const bool newerMotion = seconds >= 0 && rmc_.time[0] && nowMs - rmc_.receivedMs <= kPositionMaxAgeMs &&
                                     compareTimeOfDay(fields[1], seconds, rmc_.time.data()) < 0;
            loseFix(!newerMotion);
        }
        ++validMessages_; return true;
    };
    if (std::strcmp(kind, "GGA") == 0) {
        if (count < 12) return rejectFix();
        const int seconds = secondOfDay(fields[1]);
        unsigned quality = 0, satellites = 0;
        double hdop = 0, altitude = 0;
        Position p;
        if (!integer(fields[6], quality, 9)) return rejectFix();
        if (quality == 0) return publishFix({}, seconds);
        if (seconds < 0 || (quality != 1 && quality != 2 && quality != 4 && quality != 5 && quality != 6) ||
            !integer(fields[7], satellites, 99) || !number(fields[8], hdop) || hdop <= 0 || hdop > 20 ||
            (quality != 6 && satellites < 3) ||
            !coord(fields[2], fields[3], true, p.latitude) || !coord(fields[4], fields[5], false, p.longitude)) {
            return rejectFix();
        }
        p.source = quality == 6 ? PositionSource::DeadReckoning : PositionSource::Gnss;
        p.accuracyM = static_cast<float>(hdop * 5); // estimate, kept labeled in local evidence
        p.accuracyEstimated = true;
        p.satellites = static_cast<uint8_t>(satellites);
        p.altitudeValid = number(fields[9], altitude, true) && altitude >= -10000 && altitude <= 100000 &&
                          std::strcmp(fields[10], "M") == 0;
        p.altitudeM = p.altitudeValid ? static_cast<float>(altitude) : 0;
        p.valid = true;
        return publishFix(p, seconds);
    }
    if (std::strcmp(kind, "RMC") == 0) {
        if (count < 10) return rejectFix();
        const int seconds = secondOfDay(fields[1]);
        const char* mode = count > 12 ? fields[12] : "";
        const char* navStatus = count > 13 ? fields[13] : "";
        // M8 outputs V here even for a valid fix: it means no navigational
        // status information, unlike the RMC data-validity status at field 2.
        const bool safeStatus = !navStatus[0] || (!navStatus[1] && std::strchr("SCV", navStatus[0]));
        const bool supportedMode = !mode[0] || (!mode[1] && std::strchr("ADEFRP", mode[0]));
        if (std::strcmp(fields[2], "V") == 0 || !supportedMode || !safeStatus)
            return publishFix({}, seconds);
        if (std::strcmp(fields[2], "A") != 0) return rejectFix();
        double latitude = 0, longitude = 0;
        unsigned date = 0;
        if (seconds < 0 || std::strlen(fields[9]) != 6 || !integer(fields[9], date, 311299) ||
            !coord(fields[3], fields[4], true, latitude) || !coord(fields[5], fields[6], false, longitude)) {
            return rejectFix();
        }
        const auto value = epoch(2000 + date % 100, (date / 100) % 100, date / 10000,
                                 unsigned(seconds / 3600), unsigned((seconds / 60) % 60), unsigned(seconds % 60));
        if (!value) return rejectFix();
        if (!ubxOwnsTime) updateUtc(value, fractionMs(fields[1]), nowMs);
        RmcMotion motion;
        std::strcpy(motion.time.data(), fields[1]); // bounded by the NMEA buffer
        motion.talker = {fields[0][0], fields[0][1]};
        motion.latitude = latitude;
        motion.longitude = longitude;
        motion.epoch = value;
        motion.receivedMs = nowMs;
        double knots;
        motion.speedMps = number(fields[7], knots) && knots < 2000 ? static_cast<float>(knots * 0.514444) : 0;
        motion.deadReckoning = mode[0] == 'E';

        const bool continuous = rmc_.time[0] && nowMs - lastRmcMessageMs_ <= kEpochRestartSilenceMs;
        lastRmcMessageMs_ = nowMs;
        const int64_t epochOrder = value == rmc_.epoch ? compareFraction(fields[1], rmc_.time.data()) : value - rmc_.epoch;
        if (rmc_.time[0] && epochOrder == 0) motion.receivedMs = rmc_.receivedMs;
        // A delayed RMC may complete the current GGA while a newer RMC waits for its own GGA.
        if (!continuous || epochOrder >= 0) rmc_ = motion;
        if (!ubxOwnsPosition) mergeRmcMotion(motion, nowMs);
        ++validMessages_;
        return true;
    }
    return false;
}

bool GnssParser::parseEsfStatus(const uint8_t* p, size_t length, uint64_t nowMs) {
    // M8 ESF-STATUS v2, UBX-13003221 section 32.11.5.
    constexpr FusionMode modes[] = {FusionMode::Initializing, FusionMode::Active,
                                    FusionMode::Suspended, FusionMode::Disabled};
    if (length < 16 || p[4] != 2 || p[12] >= 4 || length != 16u + 4u * p[15]) {
        ++rejectedMessages_;
        return false;
    }
    const uint32_t tow = u32(p);
    if (tow >= kGpsWeekMs) { ++rejectedMessages_; return false; }
    const bool continuous = fusion_.mode != FusionMode::Unknown && nowMs - lastEsfMessageMs_ <= kEpochRestartSilenceMs;
    const uint32_t delta = forwardTowDelta(tow, esfTow_);
    lastEsfMessageMs_ = nowMs;
    if (!continuous) esfEpochConfirmed_ = false;
    const bool solvedPvt = haveUbxEpoch_ && haveUbxTime_ && ubxTimeTow_ == ubxTow_ &&
                           nowMs - lastUbxPositionMs_ <= kPositionMaxAgeMs;
    const bool nearPvt = solvedPvt && nearbyEpochs(tow, ubxTow_);
    // ESF can change timebase during startup or a gap in NAV reports.
    // An exact NAV match restores it. Keep the ordering fence if the last
    // confirmed ESF is still near NAV (the next ESF can arrive before NAV).
    const bool reanchor = solvedPvt && tow == ubxTow_ &&
                          (!esfEpochConfirmed_ || !nearbyEpochs(esfTow_, ubxTow_));
    if ((solvedPvt && !nearPvt) || (continuous && delta > kGpsWeekMs / 2 && !reanchor)) {
        ++rejectedMessages_;
        return false;
    }
    if (nearPvt) esfEpochConfirmed_ = true;
    if (!continuous || delta != 0) esfReceivedMs_ = nowMs;
    esfTow_ = tow;
    fusion_.mode = modes[p[12]];

    uint8_t lowest = UINT8_MAX;
    for (size_t offset = 16; offset < length; offset += 4) {
        if (p[offset] & 0x40) { // used in the current solution
            lowest = std::min(lowest, static_cast<uint8_t>(p[offset + 1] & 3));
        }
    }
    switch (lowest) {
        case 0: fusion_.calibration = SensorCalibration::Uncalibrated; break;
        case 1: fusion_.calibration = SensorCalibration::Calibrating; break;
        case 2:
        case 3: fusion_.calibration = SensorCalibration::Calibrated; break;
        default: fusion_.calibration = SensorCalibration::Unknown; break;
    }
    ++esfStatusMessages_;
    ++validMessages_;
    return true;
}

bool GnssParser::parseUbx(uint64_t nowMs) {
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < ubxExpected_ - 2; ++i) { a = static_cast<uint8_t>(a + ubx_[i]); b = static_cast<uint8_t>(b + a); }
    if (a != ubx_[ubxExpected_ - 2] || b != ubx_[ubxExpected_ - 1]) { ++rejectedMessages_; return false; }
    const size_t length = u16(ubx_.data() + 4);
    const auto* p = ubx_.data() + 6;
    if (ubx_[2] == 0x10 && ubx_[3] == 0x10) return parseEsfStatus(p, length, nowMs);
    if (ubx_[2] == 0x06 && ubx_[3] == 0x00 && length == portConfig_.size()) {
        std::copy_n(p, length, portConfig_.begin());
        portConfigPending_ = true;
        ++validMessages_;
        return true;
    }
    if (ubx_[2] != 1 || ubx_[3] != 7 || length != 92) return false;
    const uint32_t tow = u32(p);
    if (tow >= kGpsWeekMs) { ++rejectedMessages_; return false; }
    const bool continuous = haveUbxPosition_ && nowMs - lastUbxMessageMs_ <= kEpochRestartSilenceMs;
    lastUbxMessageMs_ = nowMs;
    // GPS week rollover is forward progress. A backwards epoch during a
    // continuous stream is stale, including when repeatedly retransmitted.
    const uint32_t delta = forwardTowDelta(tow, ubxTow_);
    if (continuous && haveUbxEpoch_ && delta > kGpsWeekMs / 2) { ++rejectedMessages_; return false; }
    if (!continuous) haveUbxEpoch_ = false;
    const bool repeatedEpoch = continuous && tow == ubxTow_;
    if ((p[11] & 7u) == 7u) {
        auto value = epoch(u16(p + 4), p[6], p[7], p[8], p[9], p[10]);
        int64_t nano = i32(p + 16);
        if (value && nano >= -1000000000 && nano <= 1000000000) {
            // Unsolved startup times cannot establish the epoch-order fence.
            if (!haveUbxEpoch_) {
                esfEpochConfirmed_ = fusionStatus(nowMs).mode != FusionMode::Unknown && nearbyEpochs(esfTow_, tow);
                if (!esfEpochConfirmed_) fusion_ = {};
            } else if (esfTow_ == tow && fusionStatus(nowMs).mode != FusionMode::Unknown) {
                // ESF arrived before the matching NAV-PVT.
                esfEpochConfirmed_ = true;
            }
            haveUbxEpoch_ = true;
            if (nano < 0) { --value; nano += 1000000000; }
            else if (nano >= 1000000000) { ++value; nano -= 1000000000; }
            if (repeatedEpoch && haveUbxTime_ && ubxTimeTow_ == tow) {
                lastUtcMessageMs_ = nowMs;
            } else if (updateUtc(value, static_cast<uint16_t>(nano / 1000000), nowMs)) {
                haveUbxTime_ = true; lastUbxTimeMs_ = utcReceivedMs_; ubxTimeTow_ = tow;
            }
        }
    }
    Position fix;
    fix.receivedMs = repeatedEpoch ? ubxEpochReceivedMs_ : nowMs;
    fix.latitude = i32(p + 28) * 1e-7;
    fix.longitude = i32(p + 24) * 1e-7;
    fix.altitudeM = i32(p + 36) * 0.001f; // height above mean sea level
    fix.accuracyM = u32(p + 40) / 1000.0f;
    fix.speedMps = i32(p + 60) * 0.001f;
    if (fix.speedMps < 0 || fix.speedMps >= 2000 * 0.514444f) fix.speedMps = 0;
    fix.satellites = p[23];
    const uint8_t type = p[20];
    fix.source = type == 1 ? PositionSource::DeadReckoning : type == 4 ? PositionSource::Fused :
                 (type == 2 || type == 3) ? PositionSource::Gnss : PositionSource::None;
    fix.altitudeValid = (type == 3 || type == 4) && !(p[78] & 1u) &&
                        fix.altitudeM >= -10000 && fix.altitudeM <= 100000;
    if (!fix.altitudeValid) fix.altitudeM = 0;
    fix.valid = (p[21] & 1u) && !(p[78] & 1u) && fix.source != PositionSource::None &&
                std::abs(fix.latitude) <= 90 && std::abs(fix.longitude) <= 180;
    navPvtSource_ = fix.valid ? fix.source : PositionSource::None;
    fix.valid = fix.usable(nowMs);
    // Expired duplicate UBX traffic cannot overwrite fresh NMEA fallback.
    if (!repeatedEpoch || nowMs - fix.receivedMs <= kPositionMaxAgeMs) position_ = fix;
    haveUbxPosition_ = true;
    lastUbxPositionMs_ = fix.receivedMs;
    ubxEpochReceivedMs_ = fix.receivedMs;
    ubxTow_ = tow;
    ++navPvtMessages_;
    ++validMessages_;
    return true;
}
} // namespace warhog
