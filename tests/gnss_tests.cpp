#include "warhog/gnss.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using namespace warhog;
namespace {
constexpr int64_t utcNoon = 1791892800; // 2026-10-13 12:00:00Z
using Bytes = std::vector<uint8_t>;

std::string nmea(const std::string& body) {
    uint8_t sum = 0;
    for (unsigned char c : body) sum ^= c;
    char suffix[8];
    std::snprintf(suffix, sizeof(suffix), "*%02X\r\n", sum);
    return "$" + body + suffix;
}
std::string gga(const std::string& time = "120000.00", const std::string& lat = "5003.68580",
                const std::string& quality = "1", const std::string& satellites = "10",
                const std::string& hdop = "0.8", const std::string& altitude = "220.0",
                const std::string& talker = "GN") {
    return nmea(talker + "GGA," + time + "," + lat + ",N,01956.19480,E," + quality + "," +
                satellites + "," + hdop + "," + altitude + ",M,39.0,M,,");
}
std::string rmc(const std::string& time = "120000.00", const std::string& date = "131026",
                const std::string& lat = "5003.68580", const std::string& talker = "GN") {
    return nmea(talker + "RMC," + time + ",A," + lat + ",N,01956.19480,E,10.0,0.0," + date + ",,,A");
}
template <typename T> void feed(GnssParser& p, const T& bytes, uint64_t now) {
    for (auto byte : bytes) p.feed(static_cast<uint8_t>(byte), now);
}
void set32(Bytes& bytes, size_t offset, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) bytes[offset + i] = uint8_t(value >> (8 * i));
}
void checksum(Bytes& bytes) {
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < bytes.size() - 2; ++i) { a += bytes[i]; b += a; }
    bytes[bytes.size() - 2] = a; bytes.back() = b;
}
Bytes pvt(uint32_t tow = 172800000, int32_t nano = 0) {
    Bytes bytes(100);
    bytes[0] = 0xb5; bytes[1] = 0x62; bytes[2] = 1; bytes[3] = 7; bytes[4] = 92;
    const size_t p = 6;
    set32(bytes, p, tow);
    bytes[p + 4] = uint8_t(2026); bytes[p + 5] = uint8_t(2026 >> 8);
    bytes[p + 6] = 10; bytes[p + 7] = 13; bytes[p + 8] = 12; bytes[p + 11] = 7;
    set32(bytes, p + 16, static_cast<uint32_t>(nano));
    bytes[p + 20] = 4; bytes[p + 21] = 1; bytes[p + 23] = 10;
    set32(bytes, p + 24, 199365800); set32(bytes, p + 28, 500614300);
    set32(bytes, p + 36, 220000); set32(bytes, p + 40, 3000); set32(bytes, p + 60, 12000);
    checksum(bytes);
    return bytes;
}

Bytes packet(uint8_t cls, uint8_t id, const Bytes& payload) {
    Bytes bytes{0xb5, 0x62, cls, id, uint8_t(payload.size()), uint8_t(payload.size() >> 8)};
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    bytes.resize(bytes.size() + 2);
    checksum(bytes);
    return bytes;
}

Bytes esfStatus(uint32_t tow, uint8_t mode, const Bytes& sensors) {
    Bytes payload(16);
    set32(payload, 0, tow);
    payload[4] = 2;
    payload[12] = mode;
    payload[15] = uint8_t(sensors.size() / 4);
    payload.insert(payload.end(), sensors.begin(), sensors.end());
    return packet(0x10, 0x10, payload);
}

void fusionCalibration() {
    GnssParser parser;
    assert(parser.fusionStatus(0).mode == FusionMode::Unknown);
    const Bytes sensors{0x4e, 0x0e, 10, 0, 0x50, 0x0f, 10, 0, 0x91, 0x00, 0, 0};
    auto calibrated = esfStatus(604799000, 1, sensors);
    feed(parser, calibrated, 0);
    assert(parser.fusionStatus(0).mode == FusionMode::Active);
    // Both calibrated encodings count. A ready-but-unused sensor is irrelevant.
    assert(parser.fusionStatus(0).calibration == SensorCalibration::Calibrated);
    assert(!parser.position().valid && parser.utc() == 0);
    feed(parser, calibrated, 2000);
    assert(parser.fusionStatus(2500).mode == FusionMode::Active);
    assert(parser.fusionStatus(2501).mode == FusionMode::Unknown);
    feed(parser, esfStatus(0, 1, {0x4e, 2, 10, 0, 0x50, 1, 10, 0}), 3000); // week rollover
    assert(parser.fusionStatus(3000).calibration == SensorCalibration::Calibrating);
    feed(parser, calibrated, 3010); // delayed status from the previous week
    assert(parser.fusionStatus(3010).calibration == SensorCalibration::Calibrating);
    feed(parser, esfStatus(1000, 1, {0x4e, 3, 10, 0, 0x50, 0, 10, 0}), 4000);
    assert(parser.fusionStatus(4000).calibration == SensorCalibration::Uncalibrated);
    feed(parser, esfStatus(2000, 2, {0x90, 2, 10, 0}), 5000);
    assert(parser.fusionStatus(5000).mode == FusionMode::Suspended);
    assert(parser.fusionStatus(5000).calibration == SensorCalibration::Unknown);
    feed(parser, esfStatus(3000, 3, {}), 6000);
    assert(parser.fusionStatus(6000).mode == FusionMode::Disabled);
    feed(parser, esfStatus(4000, 0, {}), 7000);
    assert(parser.fusionStatus(7000).mode == FusionMode::Initializing);
    parser.resetStream();
    assert(parser.fusionStatus(7000).mode == FusionMode::Unknown);

    // Startup iTOW can change once GNSS time is solved.
    feed(parser, esfStatus(123456, 0, {}), 8000);
    auto noFix = pvt(10);
    noFix[6 + 20] = 0; noFix[6 + 21] = 0; checksum(noFix);
    feed(parser, noFix, 8100);
    feed(parser, esfStatus(10, 1, sensors), 8100);
    assert(parser.fusionStatus(8100).calibration == SensorCalibration::Calibrated);
    assert(!parser.position().valid && parser.navPvtMessages() == 1);
    feed(parser, pvt(1010), 9100);
    // Fresh NAV-PVT must not extend status freshness.
    assert(parser.position().usable(10601) && parser.fusionStatus(10601).mode == FusionMode::Unknown);
}

void fusionEpochAcquisition() {
    const Bytes sensors{0x4e, 3, 10, 0};
    GnssParser gps;
    feed(gps, pvt(10), 1000);
    feed(gps, esfStatus(123456, 0, {}), 1001); // queued provisional epoch
    assert(gps.fusionStatus(1001).mode == FusionMode::Unknown);
    feed(gps, pvt(1010), 2000);
    feed(gps, esfStatus(1010, 1, sensors), 2001);
    assert(gps.fusionStatus(2001).calibration == SensorCalibration::Calibrated);
    feed(gps, esfStatus(124456, 0, {}), 2100);
    assert(gps.esfStatusMessages() == 1 && gps.fusionStatus(2100).calibration == SensorCalibration::Calibrated);
    feed(gps, pvt(2010), 3000);
    feed(gps, esfStatus(2010, 1, sensors), 3001);
    assert(gps.esfStatusMessages() == 2 && gps.fusionStatus(3001).calibration == SensorCalibration::Calibrated);

    // ESF for the next epoch can arrive before PVT. A delayed status matching
    // the older PVT must not rewind the already established status timeline.
    feed(gps, esfStatus(3010, 2, {}), 4000);
    feed(gps, esfStatus(2010, 1, sensors), 4001);
    assert(gps.fusionStatus(4001).mode == FusionMode::Suspended);
    feed(gps, esfStatus(3010, 2, {}), 6000);
    assert(gps.fusionStatus(6501).mode == FusionMode::Unknown);

    // A provisional ESF can arrive during an interruption in PVT. A fresh
    // matching solved PVT can re-anchor it; a different epoch cannot.
    gps.resetStream();
    feed(gps, pvt(10), 1000);
    feed(gps, esfStatus(123456, 0, {}), 4000);
    feed(gps, pvt(4010), 5000);
    feed(gps, esfStatus(3010, 1, sensors), 5001);
    assert(gps.fusionStatus(5001).mode == FusionMode::Initializing);
    feed(gps, esfStatus(4010, 1, sensors), 5002);
    assert(gps.fusionStatus(5002).calibration == SensorCalibration::Calibrated);
    feed(gps, esfStatus(4010, 1, sensors), 7500);
    assert(gps.fusionStatus(7503).mode == FusionMode::Unknown);

    // ESF can jump to a different timebase after a previously solved PVT
    // stream goes quiet. Recover as soon as both reports agree again.
    gps.resetStream();
    feed(gps, pvt(1000), 1000);
    feed(gps, esfStatus(1000, 1, sensors), 1001);
    feed(gps, esfStatus(123456, 0, {}), 4000);
    feed(gps, pvt(5000), 5000);
    feed(gps, esfStatus(5000, 1, sensors), 5001);
    assert(gps.fusionStatus(5001).calibration == SensorCalibration::Calibrated);
}

void statusFraming() {
    GnssParser parser;
    const auto status = esfStatus(1000, 1, {0x4e, 3, 10, 0});
    for (const size_t field : {4, 12, 15}) { // version, mode, sensor count
        auto invalid = status;
        invalid[6 + field] = 0xff;
        checksum(invalid);
        feed(parser, invalid, 1000);
    }
    auto badChecksum = status;
    badChecksum.back() ^= 1;
    feed(parser, badChecksum, 1000);
    feed(parser, packet(0x10, 0x10, Bytes(15)), 1001);
    feed(parser, esfStatus(604800000, 1, {}), 1002);
    assert(parser.fusionStatus(1002).mode == FusionMode::Unknown);
    assert(parser.esfStatusMessages() == 0 && parser.rejectedMessages() == 6);

    std::array<uint8_t, 20> port{};
    Bytes payload(20);
    payload[0] = 1; payload[8] = 0x80; payload[9] = 0x25; payload[14] = 2;
    auto valid = packet(6, 0, payload);
    auto damaged = valid; damaged.back() ^= 1;
    feed(parser, damaged, 1003);
    feed(parser, packet(6, 0, Bytes(19)), 1004);
    assert(!parser.takePortConfig(port));
    feed(parser, valid, 1005);
    assert(parser.takePortConfig(port) && std::equal(payload.begin(), payload.end(), port.begin()));
    assert(!parser.takePortConfig(port));
    feed(parser, valid, 1006);
    parser.resetStream();
    assert(!parser.takePortConfig(port));
}

void receiverSourceOutsideSurveyLimits() {
    GnssParser parser;
    auto packet = pvt(1000);
    packet[6 + 20] = 1; // receiver reports DR-only
    set32(packet, 6 + 40, 125000); // 125 m horizontal accuracy
    checksum(packet);
    feed(parser, packet, 1000);
    assert(!parser.position().usable(1000) && std::fabs(parser.position().accuracyM - 125) < .001);
    assert(parser.navPvtSource(1000) == PositionSource::DeadReckoning);
    feed(parser, packet, 3000);
    assert(parser.navPvtSource(3500) == PositionSource::DeadReckoning);
    assert(parser.navPvtSource(3501) == PositionSource::None);
    feed(parser, gga(), 3501);
    assert(parser.position().usable(3501) && parser.navPvtSource(3501) == PositionSource::None);

    packet = pvt(2000); // fused receiver fix
    feed(parser, packet, 4000);
    assert(parser.navPvtSource(4000) == PositionSource::Fused);
    packet[6 + 21] = 0;
    checksum(packet);
    feed(parser, packet, 4050);
    assert(parser.navPvtSource(4050) == PositionSource::None);
    feed(parser, pvt(3000), 4100);
    parser.resetStream();
    assert(parser.navPvtSource(4100) == PositionSource::None);
}

void receiverCoordinateAndAccuracyBounds() {
    GnssParser parser;
    for (uint32_t mm : {99999u, 100000u, 100001u}) {
        auto fix = pvt(mm);
        set32(fix, 6 + 40, mm);
        checksum(fix);
        feed(parser, fix, mm);
        assert(parser.position().usable(mm) == (mm <= 100000));
        assert(parser.navPvtSource(mm) == PositionSource::Fused);
    }

    struct Coordinate { int32_t latitude, longitude; bool valid; };
    const Coordinate coordinates[] = {
        {-900000000, -1800000000, true}, {900000000, 1800000000, true},
        {-900000001, 0, false}, {900000001, 0, false},
        {0, -1800000001, false}, {0, 1800000001, false},
    };
    uint32_t tow = 101000;
    for (const auto& pair : coordinates) {
        auto fix = pvt(tow);
        set32(fix, 6 + 28, static_cast<uint32_t>(pair.latitude));
        set32(fix, 6 + 24, static_cast<uint32_t>(pair.longitude));
        checksum(fix);
        feed(parser, fix, tow);
        assert(parser.position().usable(tow) == pair.valid);
        assert(parser.navPvtSource(tow) == (pair.valid ? PositionSource::Fused : PositionSource::None));
        tow += 1000;
    }
}

void strictNmea() {
    const std::vector<std::string> invalid = {
        gga("120000", "5.0036858e3"), gga("120000", "0x138bp0"),
        gga("120000", "+5003.68580"), gga("120000", " 5003.68580"),
        gga("120000", "503.68580"), gga("120000", "5003.68580", "1e0"),
        gga("120000", "5003.68580", "1", "1e1"),
        gga("120000", "5003.68580", "1", "10", "8e-1"),
        gga("240000"), gga("126000"), gga("120060"), gga("120000."),
        gga("120000", "9000.00001"), gga("120000", "5060.00000")
    };
    for (const auto& bytes : invalid) {
        GnssParser parser;
        feed(parser, bytes, 1000);
        assert(!parser.position().usable(1000));
        assert(parser.rejectedMessages() > 0);
        feed(parser, gga("120001"), 1010);
        assert(parser.position().usable(1010));
    }
    for (const auto& date : {"310226", "290225", "000026", "131000", "13e003", "+11026"}) {
        GnssParser parser;
        feed(parser, gga(), 1000);
        feed(parser, rmc("120000.00", date), 1010);
        assert(parser.utc() == 0);
        assert(!parser.position().usable(1010));
        // A later valid RMC cannot revive quality evidence rejected above.
        feed(parser, rmc(), 1020);
        assert(!parser.position().usable(1020));
    }
    GnssParser altitude;
    feed(altitude, gga("120000", "5003.68580", "1", "10", "0.8", "1e100"), 1000);
    assert(!altitude.position().altitudeValid);
    assert(std::isfinite(altitude.position().altitudeM));
}

void matchingAndFractions() {
    GnssParser parser;
    feed(parser, gga("120000.875"), 1000);
    feed(parser, rmc("120000.8750"), 1010);
    assert(parser.position().receivedMs == 1000);
    assert(parser.position().speedMps > 5);
    assert(parser.utc() == utcNoon && parser.utcFractionMs() == 875);
    TrustedClock clock;
    assert(clock.sync(parser.utc(), parser.utcReceivedMs(), TimeSource::Gnss, parser.utcFractionMs()));
    assert(clock.utc(1134) == utcNoon);
    assert(clock.utc(1135) == utcNoon + 1);
    assert(!clock.sync(utcNoon, 1200, TimeSource::Gnss, 1000));
    assert(clock.utc(1135) == utcNoon + 1);

    GnssParser mismatch;
    feed(mismatch, gga(), 1000);
    feed(mismatch, rmc("120000.00", "131026", "5103.68580"), 1010);
    assert(std::fabs(mismatch.position().latitude - 50.06143) < 1e-7);
    assert(mismatch.position().speedMps == 0);
    feed(mismatch, rmc("120000.00", "131026", "5003.68580", "GP"), 1020);
    assert(mismatch.position().speedMps == 0);
}

void rmcBeforeGga() {
    const auto motion = nmea("GNRMC,120000.1250,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,E");
    GnssParser parser;
    feed(parser, motion, 1000);
    assert(!parser.position().valid && parser.utc() == utcNoon);
    feed(parser, gga("120000.125"), 1010);
    assert(parser.position().source == PositionSource::DeadReckoning && parser.position().speedMps > 5);
    assert(parser.position().receivedMs == 1010 && !parser.position().usable(3511));

    for (const auto& unmatched : {gga("120000.1251"), gga("120000.125", "5103.68580"),
                                  gga("120000.125", "5003.68580", "1", "10", "0.8", "220.0", "GP")}) {
        GnssParser mismatch;
        feed(mismatch, motion, 1000);
        feed(mismatch, unmatched, 1010);
        assert(mismatch.position().source == PositionSource::Gnss && mismatch.position().speedMps == 0);
    }

    GnssParser stale;
    feed(stale, motion, 1000);
    feed(stale, motion, 2000);
    feed(stale, motion, 3000);
    feed(stale, gga("120000.125"), 3501);
    assert(stale.position().source == PositionSource::Gnss && stale.position().speedMps == 0);

    // Both RMC epochs arrive while UBX owns UTC and differ by less than a millisecond.
    GnssParser reordered;
    feed(reordered, pvt(), 100);
    feed(reordered, rmc("120000.1251"), 1000);
    feed(reordered, motion, 1010);
    assert(reordered.utcFractionMs() == 0 && reordered.utcReceivedMs() == 100);
    feed(reordered, gga("120000.1251"), 2601);
    assert(reordered.position().source == PositionSource::Gnss && reordered.position().speedMps > 5);
    GnssParser lost;
    feed(lost, motion, 1000);
    feed(lost, gga("120000.125", "5003.68580", "0"), 1010);
    feed(lost, gga("120000.125"), 1020);
    assert(lost.position().source == PositionSource::Gnss && lost.position().speedMps == 0);
}

void ubxValidityAndTime() {
    for (int32_t nano : {-900000000, -1, 0, 123456789, 999999999}) {
        GnssParser parser;
        feed(parser, pvt(172800000, nano), 1000);
        assert(parser.position().usable(1000));
        assert(parser.utc() == utcNoon - (nano < 0));
        const auto ms = nano < 0 ? (int64_t(nano) + 1000000000) / 1000000 : nano / 1000000;
        assert(parser.utcFractionMs() == ms);
    }
    GnssParser boundary;
    auto midnight = pvt(172800000, -200000000);
    midnight[6 + 6] = 1; midnight[6 + 7] = 1; midnight[6 + 8] = 0;
    checksum(midnight); feed(boundary, midnight, 1000);
    assert(boundary.utc() == 1767225599 && boundary.utcFractionMs() == 800);
    for (int32_t nano : {std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()}) {
        GnssParser parser;
        feed(parser, pvt(172800000, nano), 1000);
        assert(parser.utc() == 0);
    }
    GnssParser invalidLlh;
    auto packet = pvt(); packet[6 + 78] = 1; checksum(packet);
    feed(invalidLlh, packet, 1000);
    assert(!invalidLlh.position().usable(1000));
    GnssParser altitude;
    packet = pvt(); set32(packet, 6 + 36, uint32_t(std::numeric_limits<int32_t>::max())); checksum(packet);
    feed(altitude, packet, 1000);
    assert(altitude.position().usable(1000));
    assert(!altitude.position().altitudeValid && altitude.position().altitudeM == 0);
    for (int32_t speed : {-1, std::numeric_limits<int32_t>::max()}) {
        GnssParser parser;
        packet = pvt(); set32(packet, 6 + 60, static_cast<uint32_t>(speed)); checksum(packet);
        feed(parser, packet, 1000);
        assert(parser.position().usable(1000));
        assert(parser.position().speedMps == 0);
    }
    GnssParser ownership;
    feed(ownership, pvt(172800000, 750000000), 1000);
    feed(ownership, rmc("115959.00"), 1010);
    assert(ownership.utc() == utcNoon && ownership.utcFractionMs() == 750);
    assert(ownership.utcReceivedMs() == 1000);
    assert(ownership.position().source == PositionSource::Fused);
}

void duplicateEvidence() {
    GnssParser nmeaParser;
    feed(nmeaParser, gga(), 1000); feed(nmeaParser, rmc(), 1010);
    feed(nmeaParser, gga(), 2000); feed(nmeaParser, rmc(), 2010);
    assert(nmeaParser.position().receivedMs == 1000);
    assert(nmeaParser.utcReceivedMs() == 1010);
    assert(!nmeaParser.position().usable(3501));
    feed(nmeaParser, gga("120001"), 4000);
    assert(nmeaParser.position().usable(4000));

    GnssParser ubxParser;
    feed(ubxParser, pvt(), 1000); feed(ubxParser, pvt(), 2000);
    assert(ubxParser.position().receivedMs == 1000 && ubxParser.utcReceivedMs() == 1000);
    assert(!ubxParser.position().usable(3501));
    feed(ubxParser, pvt(172801000), 4000);
    assert(ubxParser.position().usable(4000));
    // Receiver navigation week rollover must recover normally.
    GnssParser week;
    feed(week, pvt(604799000), 1000); feed(week, pvt(0), 2000);
    assert(week.position().receivedMs == 2000);
}

void ggaFixLossOrdering() {
    GnssParser parser;
    feed(parser, gga("235959.900"), 1000);
    feed(parser, gga("000000.100", "", "0"), 1200);
    assert(!parser.position().usable(1200));
    feed(parser, gga("000000.099"), 1210);
    assert(!parser.position().usable(1210));
    feed(parser, gga("000000.200"), 1300);
    assert(parser.position().usable(1300));
    feed(parser, gga("235959.999", "", "0"), 1310);
    assert(parser.position().usable(1310) && parser.position().receivedMs == 1300);

    // A receiver without UTC can still report a lost fix during acquisition.
    feed(parser, gga("", "", "0"), 1320);
    assert(!parser.position().usable(1320));
    feed(parser, gga("000000.150"), 1330);
    assert(!parser.position().usable(1330));
    feed(parser, gga("000001"), 2000);
    assert(parser.position().usable(2000));
}

void rmcFixLossOrdering() {
    const auto loss = [](const std::string& time) { return nmea("GNRMC," + time + ",V,,,,,,,131026,,,N"); };
    GnssParser parser;
    feed(parser, gga("120005.001"), 1000);
    feed(parser, loss("120005.000"), 1010);
    assert(parser.position().usable(1010) && parser.position().receivedMs == 1000);
    feed(parser, loss("120006"), 2000);
    feed(parser, gga("120005.500"), 2010);
    assert(!parser.position().usable(2010));
    feed(parser, rmc("120005.500"), 2020);
    assert(parser.utc() == utcNoon + 5 && !parser.position().usable(2020));

    // A loss between a newer RMC and its matching GGA must preserve that motion.
    feed(parser, rmc("120007"), 3000);
    feed(parser, loss("120006.500"), 3010);
    feed(parser, gga("120007"), 3020);
    assert(parser.position().usable(3020) && parser.position().speedMps > 5);
    feed(parser, loss(""), 3030);
    assert(!parser.position().usable(3030));

    feed(parser, pvt(), 3040);
    feed(parser, loss("120008"), 3050);
    assert(parser.position().usable(3050) && parser.position().source == PositionSource::Fused);
}

void epochOrderingAndFallback() {
    GnssParser fallback;
    feed(fallback, pvt(), 1000);
    feed(fallback, pvt(172800000, 500000000), 2000);
    assert(fallback.utc() == utcNoon && fallback.utcFractionMs() == 0);
    assert(fallback.utcReceivedMs() == 1000);
    feed(fallback, pvt(), 4000);
    feed(fallback, gga("120004"), 4010);
    feed(fallback, rmc("120004"), 4020);
    assert(fallback.position().usable(4020));
    assert(fallback.position().source == PositionSource::Gnss);
    assert(fallback.position().receivedMs == 4010 && fallback.utc() == utcNoon + 4);
    // Further expired UBX duplicates cannot clobber the fresh fallback.
    feed(fallback, pvt(), 4100);
    assert(fallback.position().source == PositionSource::Gnss);
    assert(fallback.position().receivedMs == 4010 && fallback.utc() == utcNoon + 4);

    auto newer = pvt(172804000);
    newer[6 + 10] = 4; checksum(newer);
    auto older = pvt(172803000);
    older[6 + 10] = 3;
    set32(older, 6 + 28, 510614300); checksum(older);
    GnssParser ubx;
    feed(ubx, newer, 1000);
    for (uint64_t now = 2000; now <= 15000; now += 1000) feed(ubx, older, now);
    assert(ubx.position().receivedMs == 1000);
    assert(std::fabs(ubx.position().latitude - 50.06143) < 1e-7);
    assert(ubx.utc() == utcNoon + 4 && ubx.utcReceivedMs() == 1000);
    // A receiver can reacquire after ten seconds without valid NAV traffic.
    feed(ubx, older, 25001);
    assert(ubx.position().usable(25001) && ubx.position().receivedMs == 25001);
    assert(ubx.utc() == utcNoon + 3 && ubx.utcReceivedMs() == 25001);

    GnssParser startup;
    auto unsolved = pvt(300000000);
    unsolved[6 + 11] = 0; unsolved[6 + 21] = 0; checksum(unsolved);
    feed(startup, unsolved, 1000);
    feed(startup, newer, 2000);
    assert(startup.position().usable(2000) && startup.utc() == utcNoon + 4);

    GnssParser nmeaParser;
    feed(nmeaParser, gga("120004.250"), 1000);
    feed(nmeaParser, rmc("120004.250"), 1010);
    for (uint64_t now = 2000; now <= 15000; now += 1000) {
        feed(nmeaParser, gga("120004.249", "5103.68580"), now);
        feed(nmeaParser, rmc("120003.999", "131026", "5103.68580"), now + 10);
    }
    assert(nmeaParser.position().receivedMs == 1000);
    assert(std::fabs(nmeaParser.position().latitude - 50.06143) < 1e-7);
    assert(nmeaParser.utc() == utcNoon + 4 && nmeaParser.utcFractionMs() == 250);
    assert(nmeaParser.utcReceivedMs() == 1010);
    feed(nmeaParser, gga("120003.999"), 25011);
    feed(nmeaParser, rmc("120003.999"), 25021);
    assert(nmeaParser.position().usable(25021));
    assert(nmeaParser.utc() == utcNoon + 3 && nmeaParser.utcFractionMs() == 999);

    GnssParser midnight;
    feed(midnight, gga("235959.900"), 1000);
    feed(midnight, gga("000000.100"), 2000);
    assert(midnight.position().receivedMs == 2000);
    for (const char status : std::string("SCVU?")) {
        GnssParser parser;
        feed(parser, gga(), 1000);
        feed(parser, nmea(std::string("GNRMC,120000.00,A,5003.68580,N,01956.19480,E,10,0,131026,,,A,") + status), 1010);
        const bool usable = status == 'S' || status == 'C' || status == 'V';
        assert(parser.position().usable(1010) == usable);
        assert((parser.utc() == utcNoon) == usable);
    }
}

void framingAndRecovery() {
    const auto good = gga();
    for (size_t split = 1; split < good.size() - 2; ++split) {
        GnssParser parser;
        feed(parser, good.substr(0, split), 1000);
        feed(parser, good.substr(split), 1601); // incomplete packet expires
        assert(!parser.position().valid);
        feed(parser, good, 1700);
        assert(parser.position().usable(1700));
    }
    GnssParser interrupted;
    feed(interrupted, good.substr(0, 40), 1000);
    interrupted.resetStream();
    feed(interrupted, good.substr(40), 1010);
    assert(!interrupted.position().valid);
    feed(interrupted, good, 1020); feed(interrupted, rmc(), 1030);
    const auto valid = interrupted.validMessages();
    interrupted.resetStream();
    assert(!interrupted.position().valid && interrupted.utc() == 0);
    assert(interrupted.validMessages() == valid);
    feed(interrupted, rmc(), 1040);
    assert(!interrupted.position().valid);

    // A valid long, unsupported UBX message can contain arbitrary payload;
    // embedded framing-looking bytes are not a second navigation packet.
    Bytes opaque(308, 0);
    opaque[0] = 0xb5; opaque[1] = 0x62; opaque[2] = 1; opaque[3] = 0x35;
    opaque[4] = 44; opaque[5] = 1;
    std::copy(good.begin(), good.end(), opaque.begin() + 10);
    const auto nested = pvt();
    std::copy(nested.begin(), nested.end(), opaque.begin() + 120);
    checksum(opaque);
    GnssParser unsupported;
    feed(unsupported, opaque, 1000);
    assert(unsupported.utc() == 0 && !unsupported.position().valid);
    feed(unsupported, good, 1010);
    assert(unsupported.position().usable(1010));

    // Frequent individual bytes cannot keep a single partial frame alive.
    GnssParser slow;
    uint64_t now = 1000;
    for (uint8_t c : good) { slow.feed(c, now); now += 100; }
    assert(!slow.position().valid);
    feed(slow, good, now + 600);
    assert(slow.position().usable(now + 600));
}

void deterministicNoise() {
    uint32_t rng = 0x70a15eed;
    GnssParser parser;
    uint64_t now = 1000;
    for (unsigned round = 0; round < 2000; ++round) {
        for (unsigned i = 0; i < 128; ++i) {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            parser.feed(static_cast<uint8_t>(rng), now++);
        }
        now += 2501;
        feed(parser, pvt(round * 1000), now);
        assert(parser.position().usable(now));
        assert(std::isfinite(parser.position().latitude));
        assert(parser.position().source == PositionSource::Fused);
    }
}
} // namespace

int main() {
    receiverCoordinateAndAccuracyBounds(); fusionEpochAcquisition();
    strictNmea(); matchingAndFractions(); rmcBeforeGga(); ubxValidityAndTime(); duplicateEvidence(); epochOrderingAndFallback();
    ggaFixLossOrdering(); rmcFixLossOrdering(); framingAndRecovery(); deterministicNoise();
    fusionCalibration(); statusFraming(); receiverSourceOutsideSurveyLimits();
    std::puts("GPS stability regressions and deterministic stream stress passed");
}
