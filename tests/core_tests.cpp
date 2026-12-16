#include "warhog/core.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace warhog;
namespace {
unsigned checks = 0;
void require(bool ok, const char* what, int line) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL line %d: %s\n", line, what); std::exit(1); }
}
#define CHECK(x) require(bool(x), #x, __LINE__)
struct Journal {
    std::vector<JournalEvent> events;
    bool fail = false;
    static bool write(const JournalEvent& e, void* context) {
        auto& self = *static_cast<Journal*>(context);
        if (self.fail) return false;
        self.events.push_back(e);
        return true;
    }
};
ScanObservation scan(unsigned key, uint16_t channel = 6) {
    ScanObservation s;
    s.bssid = {0x02, 0x11, uint8_t(key >> 24), uint8_t(key >> 16), uint8_t(key >> 8), uint8_t(key)};
    std::strcpy(s.ssid.data(), "Hog Test");
    s.channel = channel; s.rssi = -57; s.auth = Auth::Wpa2;
    return s;
}
Position fix(uint64_t now) {
    Position p;
    p.valid = true; p.latitude = 50.061430; p.longitude = 19.936580;
    p.receivedMs = now; p.accuracyM = 3.5f; p.satellites = 10;
    p.source = PositionSource::Gnss;
    return p;
}
std::string nmea(const std::string& body) {
    uint8_t sum = 0;
    for (auto c : body) sum ^= uint8_t(c);
    char suffix[8]; std::snprintf(suffix, sizeof(suffix), "*%02X\r\n", sum);
    return "$" + body + suffix;
}
void feed(GnssParser& parser, const std::string& bytes, uint64_t now) {
    for (auto c : bytes) parser.feed(uint8_t(c), now);
}
void set32(std::vector<uint8_t>& b, size_t offset, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) b[offset + i] = uint8_t(value >> (8 * i));
}
std::vector<uint8_t> navPvt(uint8_t type, bool valid = true, uint32_t accuracyMm = 3000) {
    static uint32_t nextTow = 172800000;
    std::vector<uint8_t> packet(100, 0);
    packet[0] = 0xb5; packet[1] = 0x62; packet[2] = 1; packet[3] = 7; packet[4] = 92;
    const size_t p = 6;
    set32(packet, p, nextTow);
    nextTow += 100;
    packet[p + 4] = uint8_t(2026); packet[p + 5] = uint8_t(2026 >> 8);
    packet[p + 6] = 10; packet[p + 7] = 13; packet[p + 8] = 12; packet[p + 11] = 7;
    packet[p + 20] = type; packet[p + 21] = valid ? 1 : 0; packet[p + 23] = type == 1 ? 0 : 10;
    set32(packet, p + 24, 199365800); set32(packet, p + 28, 500614300);
    set32(packet, p + 36, 220000); set32(packet, p + 40, accuracyMm);
    set32(packet, p + 60, 12000);
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < packet.size() - 2; ++i) { a = uint8_t(a + packet[i]); b = uint8_t(b + a); }
    packet[98] = a; packet[99] = b;
    return packet;
}
void feed(GnssParser& parser, const std::vector<uint8_t>& bytes, uint64_t now) {
    for (auto byte : bytes) parser.feed(byte, now);
}

void clockAndCoordinates() {
    TrustedClock clock;
    CHECK(clock.utc(0) == 0);
    CHECK(!clock.sync(42, 0, TimeSource::Gnss));
    CHECK(clock.sync(1791892800, 0, TimeSource::Ntp)); // 2026-10-13 12:00:00Z
    CHECK(clock.utc(1500) == 1791892801);
    CHECK(clock.sync(1791892802, 2000, TimeSource::Gnss));
    CHECK(!clock.sync(1791899999, 1000, TimeSource::Ntp));
    CHECK(clock.source(2000) == TimeSource::Gnss);
    CHECK(clock.utc(2000) == 1791892802);
    CHECK(!clock.sync(1791899999, 1000, TimeSource::Gnss));
    CHECK(clock.utc(2000) == 1791892802);
    CHECK(!clock.sync(1791899999, 3000, TimeSource::Ntp));
    CHECK(clock.source(3000) == TimeSource::Gnss);
    CHECK(clock.utc(1999) == 0);
    CHECK(clock.sync(1791892922, 122000, TimeSource::Ntp));
    CHECK(clock.utc(122000 + 86400001) == 0);
    auto p = fix(1000);
    CHECK(p.usable(3500)); CHECK(!p.usable(3501)); CHECK(!p.usable(999));
    p.latitude = 0; p.longitude = 0; CHECK(p.usable(1000)); // genuine Null Island is valid
    p.latitude = 91; CHECK(!p.usable(1000));
    p = fix(1000); p.accuracyM = 101; CHECK(!p.usable(1000));
    CHECK(channelFrequency(1) == 2412); CHECK(channelFrequency(14) == 2484);
    CHECK(channelFrequency(36) == 5180); CHECK(channelFrequency(165) == 5825);
    CHECK(channelFrequency(35) == 0); CHECK(channelFrequency(0) == 0);
}

void nmeaPolicy() {
    GnssParser parser;
    feed(parser, nmea("GNGGA,120000.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 1000);
    CHECK(parser.position().usable(1000));
    CHECK(std::fabs(parser.position().latitude - 50.06143) < 1e-7);
    CHECK(parser.position().accuracyM == 4);
    CHECK(parser.position().accuracyEstimated);
    CHECK(parser.utc() == 0);
    feed(parser, nmea("GNRMC,120000.00,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 1010);
    CHECK(parser.utc() == 1791892800);
    CHECK(parser.position().speedMps > 5.1f && parser.position().speedMps < 5.2f);
    CHECK(!parser.position().usable(3511));
    const auto previous = parser.validMessages();
    feed(parser, "$GNGGA,120001,,,,,0,0,,,M,,M,,*00\r\n", 2000);
    CHECK(parser.validMessages() == previous);
    CHECK(parser.rejectedMessages() > 0);
    feed(parser, nmea("GNRMC,120001.00,V,5003.68580,N,01956.19480,E,0,0,131026,,,N"), 2000);
    CHECK(!parser.position().usable(2000));
    feed(parser, nmea("GNGGA,120002.00,5003.68580,N,01956.19480,E,6,00,2.0,220.0,M,39.0,M,,"), 3000);
    CHECK(parser.position().usable(3000));
    CHECK(parser.position().source == PositionSource::DeadReckoning);
    feed(parser, nmea("GNGGA,120003.00,5099.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 4000);
    CHECK(!parser.position().usable(4000));
    feed(parser, nmea("GNGGA,120003.00,1e100,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 4000);
    CHECK(!parser.position().usable(4000));
    feed(parser, "$" + std::string(300, 'a') + "\n", 5000);
    feed(parser, nmea("GNGGA,120005.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 5010);
    CHECK(parser.position().usable(5010));
    const auto time = parser.utc();
    feed(parser, nmea("GNRMC,120005.00,A,5003.68580,N,01956.19480,E,0,0,310226,,,A"), 5020);
    CHECK(parser.utc() == time); // impossible date is never adopted
    uint64_t now = 6000;
    for (const char mode : std::string("NMS")) {
        feed(parser, nmea("GNGGA,120006.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), now);
        CHECK(parser.position().usable(now));
        feed(parser, nmea(std::string("GNRMC,120006.00,A,5003.68580,N,01956.19480,E,0,0,131026,,,") + mode), now + 10);
        CHECK(!parser.position().usable(now + 10));
        CHECK(parser.utc() == time);
        now += 100;
    }
}

void nmeaEvidenceMatching() {
    GnssParser parser;
    feed(parser, nmea("GNGGA,120000.10,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 1000);
    CHECK(parser.position().usable(1000));
    // A second navigation epoch in the same whole second cannot borrow the
    // first epoch's GGA accuracy, altitude, or fix quality.
    feed(parser, nmea("GNRMC,120000.20,A,5004.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 1010);
    CHECK(std::fabs(parser.position().latitude - 50.06143) < 1e-7);
    CHECK(parser.position().receivedMs == 1000);
    CHECK(parser.position().speedMps == 0);
    CHECK(parser.utc() == 1791892800);
    // Equivalent fractional formats identify the same epoch. RMC contributes
    // velocity but does not extend the lifetime of GGA's quality evidence.
    feed(parser, nmea("GNRMC,120000.1000,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 1100);
    CHECK(parser.position().speedMps > 5.1f && parser.position().speedMps < 5.2f);
    CHECK(parser.position().receivedMs == 1000);
    feed(parser, nmea("GNRMC,120000.1,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 3500);
    CHECK(parser.position().usable(3500));
    CHECK(!parser.position().usable(3501));
    feed(parser, nmea("GNGGA,120001,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 4000);
    feed(parser, nmea("GNRMC,120001.000,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 4010);
    CHECK(parser.position().speedMps > 5.1f && parser.position().receivedMs == 4000);
}

void ubxPolicy() {
    GnssParser parser;
    feed(parser, navPvt(4), 1000);
    CHECK(parser.position().usable(1000));
    CHECK(parser.position().source == PositionSource::Fused);
    CHECK(parser.position().altitudeValid);
    CHECK(parser.position().altitudeM > 219.9f && parser.position().altitudeM < 220.1f);
    CHECK(parser.utc() == 1791892800);
    // Mixed NMEA output cannot erase a fresh UBX fused provenance.
    feed(parser, nmea("GNGGA,120000.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 1010);
    CHECK(parser.position().source == PositionSource::Fused);
    CHECK(parser.position().receivedMs == 1000);
    feed(parser, navPvt(1), 2000);
    CHECK(parser.position().usable(2000));
    CHECK(parser.position().source == PositionSource::DeadReckoning);
    CHECK(!parser.position().altitudeValid);
    feed(parser, navPvt(1, true, 100001), 2100); CHECK(!parser.position().usable(2100));
    feed(parser, navPvt(4, false), 2200); CHECK(!parser.position().usable(2200));
    auto bad = navPvt(4); bad[30] ^= 1;
    feed(parser, bad, 2300); CHECK(!parser.position().usable(2300));
    feed(parser, std::vector<uint8_t>{0xb5, 0x62, 1, 7, 255, 255}, 2400);
    feed(parser, navPvt(3), 2500); CHECK(parser.position().usable(2500));
}

void journalAndRewards() {
    SurveyEngine engine(4);
    TrustedClock clock;
    Journal journal;
    auto s = scan(1);
    ObservationUpdate update = ObservationUpdate::RadioChanged;
    journal.fail = true;
    CHECK(engine.observe(s, {}, clock, 1000, Journal::write, &journal, &update) == ObserveResult::StorageError);
    CHECK(update == ObservationUpdate::None);
    CHECK(engine.progress().xp == 0 && engine.sequence() == 0 && engine.identityCount() == 0);
    journal.fail = false;
    CHECK(engine.observe(s, {}, clock, 1000, Journal::write, &journal, &update) == ObserveResult::Stored);
    CHECK(update == ObservationUpdate::None); // A newly credited identity uses the discovery event.
    CHECK(engine.progress().xp == 10 && engine.progress().totalNetworks == 1);
    CHECK(!journal.events.back().record.exportable());
    s.rssi = -42; // A variation in strength alone does not write another record.
    CHECK(engine.observe(s, fix(2000), clock, 2000, Journal::write, &journal, &update) == ObserveResult::Duplicate);
    CHECK(update == ObservationUpdate::None); // A position without UTC cannot map this identity yet.
    CHECK(clock.sync(1791892800, 2000, TimeSource::Ntp));
    CHECK(engine.observe(s, fix(2000), clock, 2000, Journal::write, &journal, &update) == ObserveResult::Stored);
    CHECK(update == ObservationUpdate::FirstMapped);
    CHECK(engine.progress().xp == 10 && engine.progress().geoNetworks == 1);
    CHECK(journal.events.back().record.exportable());
    const auto intact = encodeEvent(journal.events.back());
    for (size_t length = 0; length < intact.size(); ++length) {
        JournalEvent decoded;
        CHECK(!decodeEvent(intact.data(), length, decoded));
    }
    for (size_t i = 0; i < intact.size(); ++i) {
        auto corrupt = intact;
        corrupt[i] ^= 0x80;
        JournalEvent decoded;
        CHECK(!decodeEvent(corrupt.data(), corrupt.size(), decoded));
    }
    CHECK(!journal.events.front().record.exportable());
    auto moved = fix(3000); moved.latitude += 0.001;
    CHECK(engine.observe(s, moved, clock, 3000, Journal::write, &journal, &update) == ObserveResult::Stored);
    CHECK(update == ObservationUpdate::ReceiverMoved);
    CHECK(engine.progress().xp == 10 && engine.progress().geoNetworks == 1);
    CHECK(engine.observe(s, moved, clock, 3000, Journal::write, &journal, &update) == ObserveResult::Duplicate);
    CHECK(update == ObservationUpdate::None);
    s.channel = 11;
    CHECK(engine.observe(s, moved, clock, 3000, Journal::write, &journal, &update) == ObserveResult::Stored);
    CHECK(update == ObservationUpdate::RadioChanged);
    auto high = scan(2, 36); high.auth = Auth::Wpa3;
    CHECK(engine.observe(high, fix(3000), clock, 3000, Journal::write, &journal) == ObserveResult::Stored);
    CHECK(engine.progress().xp == 28);
    CHECK((engine.progress().achievements & BothBands) != 0);
    CHECK(!engine.selectCosmetic(7, Journal::write, &journal));
    CHECK(!engine.reincarnate(Journal::write, &journal));
    SurveyEngine restored(4);
    for (const auto& e : journal.events) {
        auto bytes = encodeEvent(e);
        JournalEvent decoded;
        CHECK(decodeEvent(bytes.data(), bytes.size(), decoded));
        CHECK(restored.replay(decoded));
        bytes[100] ^= 1;
        CHECK(!decodeEvent(bytes.data(), bytes.size(), decoded));
        CHECK(!decodeEvent(bytes.data(), bytes.size() - 1, decoded));
    }
    CHECK(restored.progress().xp == engine.progress().xp);
    CHECK(!restored.replay(journal.events.back()));
    // Both the receiver position and channel changed since the last saved record, including after replay.
    CHECK(restored.observe(scan(1), fix(4000), clock, 4000, Journal::write, &journal, &update) == ObserveResult::Stored);
    CHECK(update == ObservationUpdate::ReceiverMoved);
    CHECK(restored.progress().xp == 28);
    CHECK(restored.observe(scan(3), {}, clock, 4000, Journal::write, &journal) == ObserveResult::Stored);
    CHECK(restored.observe(scan(4), {}, clock, 4000, Journal::write, &journal) == ObserveResult::Stored);
    CHECK(restored.ledgerFull());
    const auto xp = restored.progress().xp;
    CHECK(restored.observe(scan(5), fix(5000), clock, 5000, Journal::write, &journal, &update) == ObserveResult::Stored);
    CHECK(update == ObservationUpdate::Untracked);
    CHECK(!journal.events.back().rewardEligible);
    CHECK(restored.progress().xp == xp && restored.identityCount() == 4);
    CHECK(restored.observationCount() == restored.sequence());
    CHECK(journal.events.back().record.exportable());
    // Ledger overflow records replay without retroactive XP, even if capacity grows.
    SurveyEngine larger(20);
    for (const auto& e : journal.events) CHECK(larger.replay(e));
    CHECK(larger.progress().xp == xp && larger.identityCount() == 4);
    s.bssid[0] |= 1;
    CHECK(restored.observe(s, {}, clock, 6000, Journal::write, &journal, &update) == ObserveResult::Invalid);
    CHECK(update == ObservationUpdate::None);
}

void movementAcrossDateLine() {
    TrustedClock clock;
    CHECK(clock.sync(1791892800, 1000, TimeSource::Gnss));
    const auto radio = scan(1);
    for (int direction : {-1, 1}) {
        SurveyEngine engine(1);
        Journal journal;
        auto position = fix(1000);
        position.latitude = 0.0;
        position.longitude = direction * 179.99995;
        CHECK(engine.observe(radio, position, clock, 1000, Journal::write, &journal) == ObserveResult::Stored);

        SurveyEngine restored(1);
        CHECK(restored.replay(journal.events.front()));
        ObservationUpdate update;
        position.longitude = direction * -179.99995; // About 11 m across the date line.
        CHECK(restored.observe(radio, position, clock, 1100, Journal::write, &journal, &update) ==
              ObserveResult::Duplicate);
        CHECK(update == ObservationUpdate::None && journal.events.size() == 1);
        position.longitude = direction * -179.99970; // About 39 m from the saved fix.
        CHECK(restored.observe(radio, position, clock, 1200, Journal::write, &journal, &update) ==
              ObserveResult::Stored);
        CHECK(update == ObservationUpdate::ReceiverMoved && journal.events.size() == 2);
        CHECK(restored.progress().totalNetworks == 1 && restored.progress().geoNetworks == 1);
    }
}

void exportPolicy() {
    Record r;
    r.radio = scan(1, 36); r.frequencyMhz = 5180; r.capturedMs = 1000;
    r.utc = 1791892800; r.timeSource = TimeSource::Gnss; r.position = fix(1000);
    std::strcpy(r.radio.ssid.data(), "comma,\"quote\"\r\n");
    auto row = wigleRow(r);
    CHECK(row.find("[WPA2-PSK][ESS]") != std::string::npos);
    CHECK(row.find("CCMP") == std::string::npos && row.find("TKIP") == std::string::npos);
    CHECK(row.find("\"comma,\"\"quote\"\"  \"") != std::string::npos);
    CHECK(row.find("2026-10-13 12:00:00,36,5180,-57,50.0614300,19.9365800,,3.5,,,WIFI") != std::string::npos);
    CHECK(wigleHeader().find("model=ESP32-C5-Touch-LCD-2.8") != std::string::npos);
    CHECK(wigleHeader().find(",device=warhog,") != std::string::npos);
    CHECK(wigleHeader() == wigleHeader(0) && wigleHeader(kWigleHeaders) == wigleHeader());
    // Cards hold files with these bytes, each with a receipt for them.
    CHECK(wigleHeader(1) ==
          "WigleWifi-1.6,appRelease=SGT-WARHOG-0.1,model=ESP32-C5-Touch-LCD-2.8,release=0.1,"
          "device=SGT-WARHOG,display=240x320,board=ESP32-C5,brand=Waveshare,star=Sol,body=3,"
          "subBody=0\r\nMAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,"
          "CurrentLongitude,AltitudeMeters,AccuracyMeters,RCOIs,MfgrId,Type\r\n");
    CHECK(wigleHeader(2).find("model=ESP32-C5-Touch-LCD-3.5") != std::string::npos);
    for (size_t age = 0; age < kWigleHeaders; ++age) {
        const auto header = wigleHeader(age);
        // WiGLE reads the first line as comma-separated fields and the second as columns.
        CHECK(header.compare(0, 14, "WigleWifi-1.6,") == 0);
        CHECK(std::count(header.begin(), header.end(), '\n') == 2 && header.back() == '\n');
        CHECK(std::count(header.begin(), header.begin() + header.find('\n'), ',') == 10);
    }
    r.position.valid = false; CHECK(wigleRow(r).empty());
    const auto diagnostics = diagnosticCsvRow(r);
    CHECK(diagnostics.find(",2026-10-13 12:00:00,,,,,0,2,1000,0\r\n") != std::string::npos);
    r.position = fix(1000); r.utc = 0; CHECK(wigleRow(r).empty());
    r.utc = 1791892800; r.capturedMs = 3501; CHECK(wigleRow(r).empty());
}

void fusedAchievementAdmission() {
    SurveyEngine engine(4);
    TrustedClock clock;
    Journal journal;
    CHECK(clock.sync(1791892800, 1000, TimeSource::Gnss));
    CHECK(engine.observe(scan(1), fix(1000), clock, 1000, Journal::write, &journal) == ObserveResult::Stored);
    auto fused = fix(1100);
    fused.source = PositionSource::Fused;
    ObservationUpdate update = ObservationUpdate::FirstMapped;
    journal.fail = true;
    CHECK(engine.observe(scan(1), fused, clock, 1100, Journal::write, &journal, &update) == ObserveResult::StorageError);
    CHECK(update == ObservationUpdate::None);
    CHECK(!(engine.progress().achievements & FusedTrail));
    CHECK(engine.sequence() == 1 && engine.progress().xp == 10);
    journal.fail = false;
    CHECK(engine.observe(scan(1), fused, clock, 1100, Journal::write, &journal, &update) == ObserveResult::Stored);
    CHECK(update == ObservationUpdate::FirstFused);
    CHECK(engine.progress().achievements & FusedTrail);
    CHECK(engine.progress().xp == 10 && engine.progress().geoNetworks == 1);
    CHECK(engine.observe(scan(1), fused, clock, 1100, Journal::write, &journal, &update) == ObserveResult::Duplicate);
    CHECK(update == ObservationUpdate::None);
    SurveyEngine restored(4);
    for (const auto& event : journal.events) CHECK(restored.replay(event));
    CHECK(restored.progress().achievements == engine.progress().achievements);
    CHECK(restored.progress().xp == 10 && restored.progress().geoNetworks == 1);
}

void progressionAndRebirth() {
    Progress p;
    CHECK(p.level() == 1 && p.levelPercent() == 0);
    p.xp = 49; CHECK(p.level() == 1 && p.levelPercent() == 98);
    p.xp = 50; CHECK(p.level() == 2 && p.levelPercent() == 0);
    for (unsigned level = 2; level <= 100; ++level) {
        p.xp = Progress::xpForLevel(level) - 1;
        CHECK(p.level() == level - 1);
        ++p.xp;
        CHECK(p.level() == level);
        CHECK(p.levelPercent() == (level == 100 ? 100 : 0));
    }
    p.xp = UINT64_MAX;
    CHECK(p.level() == 100 && p.levelPercent() == 100);
    SurveyEngine engine(26000);
    TrustedClock clock;
    Journal journal;
    for (unsigned i = 0; i < 24750; ++i) {
        CHECK(engine.observe(scan(i), {}, clock, i, Journal::write, &journal) == ObserveResult::Stored);
        const auto& progress = engine.progress();
        const auto level = progress.level();
        CHECK(bool(progress.cosmetics & (1u << 1)) == (level >= 10));
        CHECK(bool(progress.cosmetics & (1u << 2)) == (level >= 25));
        CHECK(bool(progress.cosmetics & (1u << 3)) == (level >= 50));
        CHECK(bool(progress.achievements & LevelHundred) == (level == 100));
    }
    CHECK(engine.progress().level() == 100);
    const auto lifetime = engine.progress().lifetimeXp;
    journal.fail = true;
    CHECK(!engine.reincarnate(Journal::write, &journal));
    CHECK(engine.progress().level() == 100);
    journal.fail = false;
    CHECK(engine.reincarnate(Journal::write, &journal));
    CHECK(engine.progress().level() == 1 && engine.progress().xp == 0);
    CHECK(engine.progress().lifetimeXp == lifetime);
    CHECK(engine.progress().selectedCosmetic == 4);
    CHECK(engine.observationCount() == 24750 && engine.sequence() == 24751);
    CHECK(engine.progress().cosmetics & (1u << 4));
    CHECK(engine.observe(scan(0), {}, clock, 99999, Journal::write, &journal) == ObserveResult::Duplicate);
    CHECK(engine.progress().xp == 0);
    SurveyEngine restored(26000);
    for (const auto& e : journal.events) CHECK(restored.replay(e));
    CHECK(restored.progress().reincarnations == 1);
    CHECK(restored.progress().cosmetics == engine.progress().cosmetics);
    CHECK(restored.progress().achievements == engine.progress().achievements);
    CHECK(restored.progress().selectedCosmetic == 4);
    CHECK(restored.selectCosmetic(0, Journal::write, &journal));
    CHECK(restored.progress().selectedCosmetic == 0);
    CHECK(restored.observationCount() == 24750 && restored.sequence() == 24752);
    const auto sequence = restored.sequence();
    CHECK(restored.selectCosmetic(0, Journal::write, &journal));
    CHECK(restored.sequence() == sequence);
}
void checksums() {
    const uint8_t digits[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(crc32(digits, sizeof(digits)) == 0xcbf43926u); // The published CRC-32 check value.
    CHECK(crc32(digits, 0) == 0);
    // A checksum continued across any split equals the checksum of the whole.
    uint8_t bytes[300];
    for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = uint8_t(i * 151 + 7);
    const auto whole = crc32(bytes, sizeof(bytes));
    for (const size_t split : {size_t(0), size_t(1), size_t(140), size_t(299), sizeof(bytes)})
        CHECK(crc32(bytes + split, sizeof(bytes) - split, crc32(bytes, split)) == whole);
}
void ledgerIndex() {
    // The ledger takes addresses that share a vendor prefix and count up or
    // down, fills to its limit, and finds every one of them again.
    constexpr unsigned capacity = 5000;
    const auto key = [](unsigned i) { return i % 2 ? i : 0x40000000u - i; };
    SurveyEngine engine(capacity);
    TrustedClock clock;
    Journal journal;
    for (unsigned i = 0; i < capacity; ++i)
        CHECK(engine.observe(scan(key(i)), {}, clock, i, Journal::write, &journal) == ObserveResult::Stored);
    CHECK(engine.identityCount() == capacity && engine.ledgerFull());
    CHECK(engine.progress().totalNetworks == capacity);
    for (unsigned i = 0; i < capacity; ++i)
        CHECK(engine.observe(scan(key(i)), {}, clock, capacity + i, Journal::write, &journal) ==
              ObserveResult::Duplicate);
    // A known identity that changes channel is recorded again without a second reward.
    CHECK(engine.observe(scan(key(1), 11), {}, clock, 20000, Journal::write, &journal) == ObserveResult::Stored);
    CHECK(engine.progress().totalNetworks == capacity);
    // Past the limit an unknown identity is recorded, but earns nothing and takes no entry.
    for (unsigned repeat = 0; repeat < 2; ++repeat) {
        CHECK(engine.observe(scan(0x50000000u), {}, clock, 20001 + repeat, Journal::write, &journal) ==
              ObserveResult::Stored);
        CHECK(!journal.events.back().rewardEligible);
    }
    CHECK(engine.identityCount() == capacity && engine.progress().totalNetworks == capacity);
    SurveyEngine restored(capacity);
    for (const auto& e : journal.events) CHECK(restored.replay(e));
    CHECK(restored.sequence() == engine.sequence() && restored.identityCount() == capacity);
    CHECK(restored.progress().xp == engine.progress().xp);
    CHECK(restored.observationCount() == engine.observationCount());
    CHECK(restored.observe(scan(key(capacity - 1)), {}, clock, 30000, Journal::write, &journal) ==
          ObserveResult::Duplicate);
    // A smaller ledger refuses the first reward it has no room for.
    SurveyEngine small(capacity - 1);
    unsigned replayed = 0;
    while (replayed < journal.events.size() && small.replay(journal.events[replayed])) ++replayed;
    CHECK(replayed == capacity - 1 && small.identityCount() == capacity - 1);
}
} // namespace
int main() {
    clockAndCoordinates(); nmeaPolicy(); nmeaEvidenceMatching(); ubxPolicy(); journalAndRewards(); exportPolicy();
    movementAcrossDateLine(); fusedAchievementAdmission(); progressionAndRebirth(); checksums(); ledgerIndex();
    std::printf("warhog core: %u checks passed\n", checks);
}
