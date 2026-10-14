#include "warhog/core.hpp"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace warhog;

namespace {
constexpr int64_t Epoch = 1791892800; // 2026-10-13 12:00:00 UTC.
using Frame = std::array<uint8_t, kJournalFrameSize>;
using Packet = std::array<uint8_t, 100>;

void put32(uint8_t* out, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) out[i] = uint8_t(value >> (8 * i));
}

Packet navPvt(unsigned second, unsigned fractionMs = 0, int32_t latitudeE7 = 500614300) {
    Packet packet{};
    packet[0] = 0xb5; packet[1] = 0x62; packet[2] = 1; packet[3] = 7; packet[4] = 92;
    auto* p = packet.data() + 6;
    put32(p, 216018000 + second * 1000 + fractionMs); // Tuesday noon UTC, GPS-UTC = 18 s.
    p[4] = uint8_t(2026); p[5] = uint8_t(2026 >> 8);
    p[6] = 10; p[7] = 13; p[8] = 12; p[10] = uint8_t(second); p[11] = 7;
    put32(p + 16, fractionMs * 1000000);
    p[20] = 4; p[21] = 1; p[23] = 10;
    put32(p + 24, 199365800); put32(p + 28, uint32_t(latitudeE7));
    put32(p + 36, 220000); put32(p + 40, 3000); put32(p + 60, 12000);
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < packet.size() - 2; ++i) {
        a = uint8_t(a + packet[i]); b = uint8_t(b + a);
    }
    packet[98] = a; packet[99] = b;
    return packet;
}

std::string nmea(const char* body) {
    uint8_t checksum = 0;
    for (const char* p = body; *p; ++p) checksum ^= uint8_t(*p);
    char suffix[8];
    std::snprintf(suffix, sizeof(suffix), "*%02X\r\n", checksum);
    return std::string("$") + body + suffix;
}

struct Capture {
    GnssParser parser;
    TrustedClock clock;
    SurveyEngine survey{16};
    std::vector<Frame> frames;
    uint64_t lastUtcReceipt = UINT64_MAX;

    static bool append(const JournalEvent& event, void* context) {
        static_cast<Capture*>(context)->frames.push_back(encodeEvent(event));
        return true;
    }

    template <typename Bytes> void receive(const Bytes& bytes, uint64_t now) {
        for (const auto byte : bytes) parser.feed(uint8_t(byte), now);
        // Match the task's admission seam: repeated navigation epochs must not
        // re-anchor the shared holdover clock to their later delivery time.
        if (parser.utc() && parser.utcReceivedMs() != lastUtcReceipt) {
            lastUtcReceipt = parser.utcReceivedMs();
            assert(clock.sync(parser.utc(), lastUtcReceipt, TimeSource::Gnss,
                              parser.utcFractionMs()));
        }
    }

    void observe(uint8_t key, uint64_t now) {
        ScanObservation scan;
        scan.bssid = {0x02, 0x11, 0x22, 0x33, 0x44, key};
        std::strcpy(scan.ssid.data(), "GPS capture fixture");
        scan.channel = 6; scan.rssi = -57; scan.auth = Auth::Wpa2;
        assert(survey.observe(scan, parser.position(), clock, now, append, this) == ObserveResult::Stored);
    }

    JournalEvent event(size_t index) const {
        JournalEvent event;
        assert(decodeEvent(frames.at(index).data(), kJournalFrameSize, event));
        return event;
    }

    void verifyReplay() const {
        SurveyEngine recovered(16);
        for (size_t i = 0; i < frames.size(); ++i) {
            const auto decoded = event(i);
            assert(recovered.replay(decoded));
            assert(encodeEvent(decoded) == frames[i]);
            assert(wigleRow(recovered.lastRecord()) == wigleRow(decoded.record));
        }
        assert(recovered.progress().totalNetworks == survey.progress().totalNetworks);
        assert(recovered.progress().geoNetworks == survey.progress().geoNetworks);
        assert(recovered.progress().xp == survey.progress().xp);
        assert(recovered.progress().achievements == survey.progress().achievements);
    }
};

void captureTimeExpiryAndFraction() {
    Capture capture;
    capture.receive(navPvt(0, 900), 1000);
    capture.observe(1, 1099);
    capture.observe(2, 1100);
    capture.observe(3, 3500);
    capture.observe(4, 3501);
    assert(capture.event(0).record.utc == Epoch);
    assert(capture.event(1).record.utc == Epoch + 1);
    const auto edge = capture.event(2).record;
    assert(edge.exportable() && edge.position.receivedMs == 1000);
    assert(!edge.position.usable(1000000));
    // Offline export tests freshness at capture, never at export/replay time.
    assert(wigleRow(edge).find("2026-10-13 12:00:03,6,2437,-57,50.0614300,19.9365800,220.0,3.0") != std::string::npos);
    const auto stale = capture.event(3).record;
    assert(stale.utc == Epoch + 3 && !stale.position.valid && wigleRow(stale).empty());
    capture.verifyReplay();
}

void immutableCapturedEvidence() {
    Capture capture;
    capture.observe(1, 500); // Persist an observation before GPS/time is available.
    const auto unlocatedFrame = capture.frames[0];
    capture.receive(navPvt(0), 1000);
    capture.observe(2, 1000);
    const auto locatedFrame = capture.frames[1];
    const auto locatedRow = wigleRow(capture.event(1).record);
    capture.receive(navPvt(1, 0, 510000000), 2000);
    capture.observe(3, 2000);
    assert(capture.frames[0] == unlocatedFrame && capture.frames[1] == locatedFrame);
    assert(wigleRow(capture.event(0).record).empty());
    assert(capture.event(0).record.utc == 0);
    assert(wigleRow(capture.event(1).record) == locatedRow);
    assert(wigleRow(capture.event(2).record).find(",51.0000000,19.9365800,") != std::string::npos);
    capture.verifyReplay();
}

void resetDropsCachedFixAndPartialFrame() {
    Capture capture;
    capture.receive(nmea("GNGGA,120000.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 1000);
    capture.receive(nmea("GNRMC,120000.00,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 1010);
    capture.observe(1, 1100);
    assert(capture.event(0).record.exportable());
    const auto partial = navPvt(1);
    for (size_t i = 0; i < 50; ++i) capture.parser.feed(partial[i], 1200);
    const auto valid = capture.parser.validMessages();
    capture.parser.resetStream();
    assert(!capture.parser.position().usable(1200) && capture.parser.utc() == 0);
    assert(capture.parser.validMessages() == valid);
    for (size_t i = 50; i < partial.size(); ++i) capture.parser.feed(partial[i], 1210);
    assert(!capture.parser.position().usable(1210));
    // RMC alone cannot reuse pre-disconnect GGA quality evidence.
    capture.receive(nmea("GNRMC,120000.00,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 1220);
    capture.observe(2, 1300);
    assert(capture.event(1).record.timeSource == TimeSource::Gnss);
    assert(!capture.event(1).record.position.valid && wigleRow(capture.event(1).record).empty());
    capture.receive(navPvt(2), 3000);
    capture.observe(3, 3000);
    assert(capture.event(2).record.exportable());
    assert(capture.frames[0] == encodeEvent(capture.event(0)));
    capture.verifyReplay();
}

void duplicatedReceiverEpochExpires() {
    Capture capture;
    const auto repeated = navPvt(0, 900);
    capture.receive(repeated, 1000);
    capture.observe(1, 1000);
    capture.receive(repeated, 2000);
    capture.receive(repeated, 3000);
    capture.receive(repeated, 4000);
    assert(capture.parser.position().receivedMs == 1000);
    assert(capture.parser.utcReceivedMs() == 1000);
    assert(!capture.parser.position().usable(4000));
    assert(capture.clock.utc(4000) == Epoch + 3);
    capture.observe(2, 4000);
    assert(!capture.event(1).record.exportable());
    capture.receive(navPvt(4), 4100);
    capture.observe(3, 4100);
    assert(capture.event(2).record.exportable());
    assert(capture.event(2).record.utc == Epoch + 4);
    capture.verifyReplay();
}

void duplicatedNmeaEpochExpires() {
    Capture capture;
    const auto gga = nmea("GNGGA,120000.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,");
    const auto rmc = nmea("GNRMC,120000.00,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A");
    capture.receive(gga, 1000); capture.receive(rmc, 1010);
    capture.observe(1, 1010);
    for (uint64_t now : {2000u, 3000u, 4000u}) {
        capture.receive(gga, now); capture.receive(rmc, now + 10);
    }
    capture.observe(2, 4010);
    assert(capture.parser.position().receivedMs == 1000);
    assert(capture.parser.utcReceivedMs() == 1010);
    assert(capture.event(1).record.utc == Epoch + 3);
    assert(!capture.event(1).record.exportable());
    capture.receive(nmea("GNGGA,120004.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 5000);
    capture.receive(nmea("GNRMC,120004.00,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 5010);
    capture.observe(3, 5010);
    assert(capture.event(2).record.exportable());
    assert(capture.event(2).record.position.accuracyEstimated);
    capture.verifyReplay();
}

void expiredUbxAllowsNmeaFallback() {
    Capture capture;
    const auto repeated = navPvt(0);
    capture.receive(repeated, 1000);
    capture.observe(1, 1000);
    capture.receive(repeated, 2000);
    capture.receive(repeated, 4000);
    capture.receive(nmea("GNGGA,120003.00,5003.68580,N,01956.19480,E,1,10,0.8,220.0,M,39.0,M,,"), 4010);
    capture.receive(nmea("GNRMC,120003.00,A,5003.68580,N,01956.19480,E,10.0,0.0,131026,,,A"), 4020);
    capture.observe(2, 4020);
    assert(capture.event(1).record.exportable());
    assert(capture.event(1).record.position.source == PositionSource::Gnss);
    assert(capture.event(1).record.utc == Epoch + 3);
    capture.receive(repeated, 4100);
    capture.observe(3, 4100);
    assert(capture.event(2).record.exportable());
    assert(capture.event(2).record.position.receivedMs == 4010);
    assert(capture.event(2).record.utc == Epoch + 3);
    capture.verifyReplay();
}

void historicalNegativeSpeedJournalCompatibility() {
    Capture capture;
    capture.receive(navPvt(0), 1000);
    capture.observe(1, 1000);
    const auto expectedRow = wigleRow(capture.event(0).record);
    auto historical = capture.frames[0];
    // The previous parser persisted signed NAV-PVT gSpeed without validation.
    // Speed is not a geolocation criterion or a WiGLE field. A firmware update
    // must not make an otherwise valid existing journal unreplayable.
    const float negativeSpeed = -2.0f;
    uint32_t bits;
    std::memcpy(&bits, &negativeSpeed, sizeof(bits));
    put32(historical.data() + 116, bits);
    put32(historical.data() + 140, crc32(historical.data(), 140));
    JournalEvent decoded;
    assert(decodeEvent(historical.data(), historical.size(), decoded));
    assert(decoded.record.position.speedMps == negativeSpeed);
    SurveyEngine recovered(16);
    assert(recovered.replay(decoded));
    assert(wigleRow(recovered.lastRecord()) == expectedRow);
    assert(encodeEvent(decoded) == historical);
    assert(recovered.progress().geoNetworks == 1);
}
} // namespace

int main() {
    captureTimeExpiryAndFraction();
    immutableCapturedEvidence();
    resetDropsCachedFixAndPartialFrame();
    duplicatedReceiverEpochExpires();
    duplicatedNmeaEpochExpires();
    expiredUbxAllowsNmeaFallback();
    historicalNegativeSpeedJournalCompatibility();
    std::puts("gps capture: parser, clock, capture, durable frames and export passed");
}
