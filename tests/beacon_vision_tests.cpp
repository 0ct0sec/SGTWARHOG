#include "warhog/beacon_vision.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace warhog;

namespace {
signal::Pose pose(uint64_t ms, float yaw = 0, float incline = 10, unsigned epoch = 1) {
    return {true, epoch, yaw, incline, ms};
}
ScanObservation network(uint8_t id, uint16_t channel) {
    ScanObservation ap;
    ap.bssid = {0x02, 0x01, 0x02, 0x03, 0x04, id};
    std::snprintf(ap.ssid.data(), ap.ssid.size(), "NET %u", unsigned(id));
    ap.channel = channel;
    ap.rssi = -70;
    ap.auth = Auth::Wpa2;
    return ap;
}
} // namespace

int main() {
    static signal::BeaconTracker beacons;
    static signal::BeaconSnapshot s; // As firmware holds it: off the stack and filled in place.

    // Nothing is taken until a network is watched, and an observation that is not valid
    // watches nothing.
    assert(!beacons.ingest(-60, 100, pose(100)));
    beacons.snapshot(100, pose(100), s);
    assert(!s.watching && !s.heard && !s.cellCount);
    beacons.watch({});
    assert(!beacons.ingest(-60, 100, pose(100)));
    beacons.snapshot(100, pose(100), s);
    assert(!s.watching);

    // A watched network has not been heard here until its first beacon arrives. The level
    // it was picked at belongs to the survey and is not shown as a reading.
    const auto ap = network(7, 44);
    beacons.watch(ap);
    beacons.snapshot(1000, pose(1000), s);
    assert(s.watching && !s.heard && !s.fresh && s.network.bssid == ap.bssid && s.network.channel == 44);
    assert(s.levelDbm == -127 && !s.perSecond && !s.sampleCount);

    assert(beacons.ingest(-60, 1000, pose(1000)));
    beacons.snapshot(1000, pose(1000), s);
    assert(s.heard && s.fresh && s.levelDbm == -60 && s.ageMs == 0 && s.perSecond == 1);
    assert(s.sampleCount == 1 && s.cellCount == 1 && s.cells[0].peakDb == -60);
    // Each beacon once: the same time again, or an earlier one, is turned away.
    assert(!beacons.ingest(-40, 1000, pose(1000)) && !beacons.ingest(-40, 999, pose(999)));
    // The bounds of a survey observation. A level above zero is not a reading.
    assert(!beacons.ingest(1, 1050, pose(1050)) && !beacons.ingest(-128, 1050, pose(1050)));
    beacons.snapshot(1050, pose(1050), s);
    assert(s.levelDbm == -60 && s.sampleCount == 1);
    // A beacon dated after the frame being drawn is not shown in it.
    beacons.snapshot(999, pose(999), s);
    assert(s.watching && !s.heard);

    // Beacons 102 ms apart. Every one enters the field, and the level is their mean over
    // the last second. The sector ring takes one in 120 ms, so every other one.
    for (unsigned i = 1; i <= 9; ++i) {
        const uint64_t ms = 1000 + i * 102;
        assert(beacons.ingest(i % 2 ? -64 : -60, ms, pose(ms, 0, 10 + 5 * i)));
    }
    beacons.snapshot(1918, pose(1918), s);
    assert(s.cellCount == 10 && s.sampleCount == 5);
    assert(s.levelDbm == -62 && s.perSecond == 5 && s.fresh && s.ageMs == 0);
    // The rate is counted over two seconds, so it stands still between beacons.
    for (unsigned i = 10; i <= 29; ++i) {
        const uint64_t ms = 1000 + i * 102;
        assert(beacons.ingest(-70, ms, pose(ms, 40)));
    }
    beacons.snapshot(3958, pose(3958), s);
    assert(s.perSecond == 10 && s.levelDbm == -70);
    beacons.snapshot(4050, pose(4050), s);
    assert(s.perSecond == 10 && s.fresh && s.ageMs == 92);

    // The newest beacon holds its level once the last second is empty. The rate still
    // counts the ten of the last two seconds, and is nothing a second after that.
    assert(beacons.ingest(-55, 4060, pose(4060, 40)));
    beacons.snapshot(5060, pose(5060), s);
    assert(s.fresh && s.levelDbm == -55 && s.perSecond == 5);
    beacons.snapshot(5061, pose(5061), s);
    assert(s.heard && !s.fresh && s.levelDbm == -55 && s.ageMs == 1001 && s.perSecond == 5);
    beacons.snapshot(6061, pose(6061), s);
    assert(s.heard && !s.fresh && s.levelDbm == -55 && !s.perSecond);

    // A beacon with no bracketed pose keeps the level and the rate live and adds no direction.
    const auto cells = s.cellCount;
    assert(beacons.ingest(-58, 7000, {}));
    beacons.snapshot(7000, pose(7000, 40), s);
    assert(s.fresh && s.levelDbm == -58 && s.perSecond == 1 && s.cellCount == cells);
    // Without a live pose the field cannot be read back. The level stands.
    beacons.snapshot(7000, {}, s);
    assert(!s.poseFresh && !s.cellCount && s.fresh && s.levelDbm == -58);

    // After sleep the readings go and the watch stays.
    beacons.reset();
    beacons.snapshot(7100, pose(7100), s);
    assert(s.watching && !s.heard && !s.cellCount && s.network.bssid == ap.bssid);
    // The same clock value is a new beacon after a reset.
    assert(beacons.ingest(-61, 7000, pose(7000)));

    // A turn past the network gives its bearing, fitted to every beacon of the turn as
    // the other sweeps fit theirs. Here it lies toward 300 degrees.
    beacons.reset();
    for (unsigned i = 0; i < 36; ++i) {
        const uint64_t ms = 40000 + i * 400;
        const float yaw = float(i * 10);
        assert(beacons.ingest(int(std::lround(-66 + 9 * std::cos((yaw - 300) * 0.01745329252f))), ms, pose(ms, yaw)));
    }
    beacons.snapshot(54000, pose(54000), s);
    assert(s.locked && s.bearing.locked && s.sampleCount == 36 && s.coverageDeg == 350);
    assert(std::abs(std::remainder(s.bearing.deg - 300, 360.0f)) < 1 && std::abs(s.bearing.peakDb() + 57) < 0.5f);
    assert(s.sectors[10].peakDb == -57 && s.bearingAgeMs == 0);
    beacons.snapshot(80000, pose(80000), s);
    assert(!s.locked && s.cellCount == 36); // The field outlives the fit and the 30-second ring.
    // A probe response is one more reading of the sweep and no beacon: the level, the rate
    // and the silence stay the beacons' own. One taken with nothing watched is not kept.
    beacons.reset();
    for (unsigned i = 0; i < 72; ++i) {
        const uint64_t ms = 90000 + i * 100;
        const float yaw = float(i * 5);
        assert(beacons.ingest(int(std::lround(-66 + 9 * std::cos((yaw - 300) * 0.01745329252f))), ms, pose(ms, yaw)));
        if (yaw < 180)
            assert(beacons.ingest(int(std::lround(-66 + 9 * std::cos((yaw + 2 - 300) * 0.01745329252f))), ms + 50,
                                  pose(ms + 50, yaw + 2), false));
    }
    beacons.snapshot(97150, pose(97150), s);
    assert(s.locked && std::abs(std::remainder(s.bearing.deg - 300, 360.0f)) < 1 && s.bearing.bins == 72);
    assert(s.cells[0].count == 2 && s.cells[40].count == 1); // A response stands in the field beside the beacon.
    assert(s.ageMs == 50 && s.perSecond == 10 && s.levelDbm == -59);
    assert(!beacons.ingest(1, 97200, pose(97200), false) && !beacons.ingest(-128, 97200, pose(97200), false));
    // It may share a beacon's time, and comes in no order of its own.
    assert(beacons.ingest(-70, 97100, pose(97100), false) && !beacons.ingest(-70, 97100, pose(97100)));

    // A beacon that was due and not heard. For a network near the level at which beacons
    // stop decoding, the headings that lost them were weaker than the beacons that did
    // get through there say, and the bearing leans away from them. Here it lies toward 137.
    const auto faint = [&](bool misses) {
        beacons.reset();
        for (unsigned i = 0; i < 72; ++i) {
            const uint64_t ms = 140000 + i * 100;
            const float yaw = float(i * 5);
            if (misses && yaw >= 250 && yaw <= 330)
                for (unsigned k = 0; k < 3; ++k) beacons.miss(ms, pose(ms, yaw));
            assert(beacons.ingest(int(std::lround(-88 + 3 * std::cos((yaw - 137) * 0.01745329252f))), ms, pose(ms, yaw)));
        }
        beacons.snapshot(147100, pose(147100), s);
        return s.bearing.deg;
    };
    assert(std::abs(faint(false) - 137.5f) < 0.1f && s.locked && s.sampleCount == 36 && s.cellCount == 72);
    assert(std::abs(faint(true) - 125.7f) < 0.1f && s.locked && s.bearing.swingDb > 9);
    assert(s.sampleCount == 36 && s.cellCount == 72 && s.perSecond == 11); // A missing beacon is no reading of anything else.
    // It is counted two dB over the receiver's noise floor, which the MAC gives with each
    // frame: -97 dBm on the board at 2.4 GHz and -91 at 5 GHz. At -89 these missing beacons
    // are no weaker than the ones heard at their headings, and say nothing more.
    beacons.setNoiseFloor(-91);
    assert(std::abs(faint(true) - 137.61f) < 0.05f);
    static_assert(signal::BeaconTracker::NoiseToMissedDb == 2);
    // A floor that is none is not taken: the last one stands.
    beacons.setNoiseFloor(0);
    beacons.setNoiseFloor(-79);
    beacons.setNoiseFloor(-106);
    assert(std::abs(faint(true) - 137.61f) < 0.05f);
    beacons.setNoiseFloor(-97);
    assert(std::abs(faint(true) - 125.7f) < 0.1f);
    // A new IMU reference cannot be compared with the old one.
    beacons.resetDirection();
    beacons.snapshot(147100, pose(147100), s);
    assert(!s.cellCount && s.heard);

    // Another network starts from nothing.
    const auto other = network(9, 1);
    beacons.watch(other);
    beacons.snapshot(147200, pose(147200), s);
    assert(s.watching && !s.heard && s.network.bssid == other.bssid && s.network.channel == 1);
    // Nothing watched, nothing counted missing.
    beacons.watch({});
    beacons.miss(147300, pose(147300));
    beacons.snapshot(147300, pose(147300), s);
    assert(!s.watching && !s.bearing.bins);
}
