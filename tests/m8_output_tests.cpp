#include "recon/m8_output.hpp"

#include <cassert>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;
std::vector<Bytes> writes;
int writeResult = 0;
int writeFrame(const uint8_t *frame, size_t size) {
    writes.emplace_back(frame, frame + size);
    return writeResult;
}
Bytes packet(uint8_t cls, uint8_t id, const Bytes &payload) {
    Bytes bytes{0xb5, 0x62, cls, id, static_cast<uint8_t>(payload.size()), 0};
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    uint8_t ckA = 0, ckB = 0;
    for (size_t i = 2; i < bytes.size(); ++i) {
        ckA += bytes[i];
        ckB += ckA;
    }
    bytes.push_back(ckA);
    bytes.push_back(ckB);
    return bytes;
}
void receive(warhog::GnssParser &gps, const Bytes &bytes, uint64_t now) {
    for (uint8_t b : bytes) gps.feed(b, now);
}
const Bytes navRate = packet(6, 1, {1, 7, 1});
const Bytes esfRate = packet(6, 1, {16, 16, 1});

void checkPort(bool ddc) {
    const uint8_t portId = ddc ? 0 : 1;
    warhog::GnssParser gps;
    warhog::recon::M8OutputSetup setup(ddc, writeFrame);
    writes.clear();
    assert(setup.update(gps, 0));
    const Bytes poll = packet(6, 0, {portId});
    assert(writes == (std::vector<Bytes>{poll, navRate, esfRate}));

    // A reply from another receiver port must never cause a configuration write.
    Bytes port{static_cast<uint8_t>(1 - portId), 0, 0x40, 0, 0x84, 0, 0, 0,
               0, 0x96, 0, 0, 0x27, 0, 0x02, 0, 2, 0, 0, 0};
    receive(gps, packet(6, 0, port), 10);
    writes.clear();
    assert(setup.update(gps, 10) && writes.empty());
    port[0] = portId;
    receive(gps, packet(6, 0, port), 20);
    port[14] |= 1;
    assert(setup.update(gps, 20) && writes == std::vector<Bytes>{packet(6, 0, port)});

    // NAV-PVT arriving with no position still proves that the message is enabled.
    const Bytes pvt = packet(1, 7, Bytes(92));
    receive(gps, pvt, 3000);
    writes.clear();
    assert(setup.update(gps, 3000) && writes == (std::vector<Bytes>{poll, esfRate}));
    Bytes status(16);
    status[4] = 2;
    receive(gps, packet(16, 16, status), 3010);
    receive(gps, packet(6, 0, port), 3010);
    writes.clear();
    assert(setup.update(gps, 3010) && writes.empty());
    assert(setup.update(gps, 7000) && writes.empty());

    // A running receiver stopped sending ESF. Keep its NAV stream undisturbed.
    receive(gps, pvt, 14000);
    assert(setup.update(gps, 14000) && writes == (std::vector<Bytes>{poll, esfRate}));

    // Reconnect and failed writes both restart from actual received message counts.
    gps.resetStream();
    setup.restart(gps);
    writeResult = -1;
    writes.clear();
    assert(!setup.update(gps, 14100));
    assert(writes == (std::vector<Bytes>{poll, navRate, esfRate}));
    writeResult = 0;
    assert(setup.update(gps, 17100));
    assert(setup.update(gps, 20100));
    assert(writes.size() == 9);
    assert(setup.update(gps, 80099) && writes.size() == 9);
    assert(setup.update(gps, 80100) && writes.size() == 12);
}

void checkLatePower() {
    warhog::GnssParser gps;
    warhog::recon::M8OutputSetup setup(false, writeFrame);
    writes.clear();
    for (uint64_t time : {0, 3000, 6000}) assert(setup.update(gps, time));
    assert(writes.size() == 9);

    // Power arrives after the startup burst, before the runtime's 10 s
    // silence threshold. NMEA continues while periodic UBX is still off.
    const char* gga = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n";
    for (uint64_t now = 8000; now < 66000; now += 1000) {
        for (const char* ch = gga; *ch; ++ch) gps.feed(*ch, now);
        assert(setup.update(gps, now) && writes.size() == 9);
    }
    assert(gps.validMessages() > 0);
    const Bytes poll = packet(6, 0, {1});
    writes.clear();
    assert(setup.update(gps, 66000) && writes == (std::vector<Bytes>{poll, navRate, esfRate}));

    // With only NAV-PVT arriving, retry just ESF at the reduced rate.
    writes.clear();
    const Bytes pvt = packet(1, 7, Bytes(92));
    for (uint64_t now = 67000; now < 126000; now += 1000) {
        receive(gps, pvt, now);
        assert(setup.update(gps, now) && writes.empty());
    }
    assert(setup.update(gps, 126000) && writes == (std::vector<Bytes>{poll, esfRate}));
}
} // namespace

int main() {
    checkPort(true);
    checkPort(false);
    checkLatePower();
}
