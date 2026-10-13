#include "warhog/core.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace warhog {
namespace {
int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
bool number(const char* s, double& result) {
    if (!s || !*s) return false;
    char* end;
    result = std::strtod(s, &end);
    return end != s && *end == '\0' && std::isfinite(result);
}
bool integer(const char* s, unsigned& result, unsigned max) {
    double value;
    if (!number(s, value) || value < 0 || value > max || std::floor(value) != value) return false;
    result = static_cast<unsigned>(value);
    return true;
}
bool coord(const char* s, const char* hemisphere, bool latitude, double& out) {
    double raw;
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
bool sameTime(const char* a, const char* b) {
    // Both inputs are validated hhmmss[.fraction] fields. Preserve all of the
    // fractional precision, but allow receivers to omit trailing zeroes.
    if (std::strncmp(a, b, 6) != 0) return false;
    a += 6; b += 6;
    if (*a == '.') ++a;
    if (*b == '.') ++b;
    while (*a || *b) {
        if ((*a ? *a : '0') != (*b ? *b : '0')) return false;
        if (*a) ++a;
        if (*b) ++b;
    }
    return true;
}
uint16_t u16(const uint8_t* p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
int32_t i32(const uint8_t* p) { return static_cast<int32_t>(u32(p)); }
} // namespace

bool GnssParser::feed(uint8_t byte, uint64_t nowMs) {
    if (nowMs < lastByteMs_ || nowMs - lastByteMs_ > 500) {
        nmeaLength_ = ubxLength_ = ubxExpected_ = 0;
    }
    lastByteMs_ = nowMs;
    if (ubxLength_) {
        if (ubxLength_ == 1 && byte != 0x62) {
            ubxLength_ = 0;
            if (byte == 0xb5) { ubx_[0] = byte; ubxLength_ = 1; return false; }
        } else {
            ubx_[ubxLength_++] = byte;
            if (ubxLength_ == 6) {
                ubxExpected_ = u16(ubx_.data() + 4) + 8;
                if (ubxExpected_ > ubx_.size()) {
                    ++rejectedMessages_; ubxLength_ = ubxExpected_ = 0;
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
    if (byte == 0xb5) { nmeaLength_ = 0; ubx_[0] = byte; ubxLength_ = 1; return false; }
    if (byte == '$') { nmea_[0] = '$'; nmeaLength_ = 1; return false; }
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
    if (std::strlen(fields[0]) != 5) return false;
    const char* kind = fields[0] + 2;
    const bool ubxOwnsPosition = haveUbxPosition_ && nowMs >= lastUbxPositionMs_ &&
                                 nowMs - lastUbxPositionMs_ <= kPositionMaxAgeMs;
    if (std::strcmp(kind, "GGA") == 0 && count >= 12) {
        const int seconds = secondOfDay(fields[1]);
        unsigned quality = 0, satellites = 0;
        double hdop = 0, altitude = 0;
        Position p;
        p.receivedMs = nowMs;
        if (!integer(fields[6], quality, 9)) {
            ++rejectedMessages_; if (!ubxOwnsPosition) position_.valid = false;
            gga_.valid = false; return false;
        }
        if (quality == 0) {
            gga_ = p; if (!ubxOwnsPosition) position_.valid = false;
            ++validMessages_; return true;
        }
        if (seconds < 0 || (quality != 1 && quality != 2 && quality != 4 && quality != 5 && quality != 6) ||
            !integer(fields[7], satellites, 99) || !number(fields[8], hdop) || hdop <= 0 || hdop > 20 ||
            (quality != 6 && satellites < 3) ||
            !coord(fields[2], fields[3], true, p.latitude) || !coord(fields[4], fields[5], false, p.longitude)) {
            ++rejectedMessages_; if (!ubxOwnsPosition) position_.valid = false;
            gga_.valid = false; return false;
        }
        p.source = quality == 6 ? PositionSource::DeadReckoning : PositionSource::Gnss;
        p.accuracyM = static_cast<float>(hdop * 5); // estimate, kept labeled in local evidence
        p.accuracyEstimated = true;
        p.satellites = static_cast<uint8_t>(satellites);
        p.altitudeValid = number(fields[9], altitude) && std::strcmp(fields[10], "M") == 0;
        p.altitudeM = p.altitudeValid ? static_cast<float>(altitude) : 0;
        p.valid = true;
        gga_ = p;
        if (!ubxOwnsPosition) position_ = p;
        std::strcpy(ggaTime_.data(), fields[1]); // bounded by the NMEA buffer
        ++validMessages_;
        return true;
    }
    if (std::strcmp(kind, "RMC") == 0 && count >= 10) {
        const int seconds = secondOfDay(fields[1]);
        const char* mode = count > 12 ? fields[12] : "";
        const bool supportedMode = !mode[0] || (!mode[1] && std::strchr("ADEFRP", mode[0]));
        if (std::strcmp(fields[2], "A") != 0 || !supportedMode) {
            if (!ubxOwnsPosition) position_.valid = false;
            gga_.valid = false; ++validMessages_; return true;
        }
        double latitude = 0, longitude = 0;
        unsigned date = 0;
        if (seconds < 0 || std::strlen(fields[9]) != 6 || !integer(fields[9], date, 311299) ||
            !coord(fields[3], fields[4], true, latitude) || !coord(fields[5], fields[6], false, longitude)) {
            ++rejectedMessages_; if (!ubxOwnsPosition) position_.valid = false; return false;
        }
        const auto value = epoch(2000 + date % 100, (date / 100) % 100, date / 10000,
                                 unsigned(seconds / 3600), unsigned((seconds / 60) % 60), unsigned(seconds % 60));
        if (value) { utc_ = value; utcReceivedMs_ = nowMs; }
        if (!ubxOwnsPosition && gga_.usable(nowMs) && sameTime(fields[1], ggaTime_.data())) {
            position_ = gga_;
            position_.latitude = latitude; position_.longitude = longitude;
            double knots;
            if (number(fields[7], knots) && knots >= 0 && knots < 2000) position_.speedMps = static_cast<float>(knots * 0.514444);
            if (count > 12 && fields[12][0] == 'E') position_.source = PositionSource::DeadReckoning;
        }
        ++validMessages_;
        return true;
    }
    return false;
}

bool GnssParser::parseUbx(uint64_t nowMs) {
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < ubxExpected_ - 2; ++i) { a = static_cast<uint8_t>(a + ubx_[i]); b = static_cast<uint8_t>(b + a); }
    if (a != ubx_[ubxExpected_ - 2] || b != ubx_[ubxExpected_ - 1]) { ++rejectedMessages_; return false; }
    if (ubx_[2] != 1 || ubx_[3] != 7 || u16(ubx_.data() + 4) != 92) return false;
    const auto* p = ubx_.data() + 6;
    if ((p[11] & 7u) == 7u) {
        const auto value = epoch(u16(p + 4), p[6], p[7], p[8], p[9], p[10]);
        if (value) { utc_ = value; utcReceivedMs_ = nowMs; }
    }
    Position fix;
    fix.receivedMs = nowMs;
    fix.latitude = i32(p + 28) * 1e-7;
    fix.longitude = i32(p + 24) * 1e-7;
    fix.altitudeM = i32(p + 36) * 0.001f; // height above mean sea level
    fix.accuracyM = u32(p + 40) * 0.001f;
    fix.speedMps = i32(p + 60) * 0.001f;
    fix.satellites = p[23];
    const uint8_t type = p[20];
    fix.source = type == 1 ? PositionSource::DeadReckoning : type == 4 ? PositionSource::Fused :
                 (type == 2 || type == 3) ? PositionSource::Gnss : PositionSource::None;
    fix.altitudeValid = type == 3 || type == 4;
    fix.valid = (p[21] & 1u) && fix.source != PositionSource::None;
    fix.valid = fix.usable(nowMs);
    position_ = fix;
    haveUbxPosition_ = true;
    lastUbxPositionMs_ = nowMs;
    ++validMessages_;
    return true;
}
} // namespace warhog
