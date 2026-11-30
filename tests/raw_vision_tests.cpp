#include "warhog/raw_vision.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

using namespace warhog;

namespace {
constexpr unsigned Rate = 20000000;
uint32_t pack(int i, int q, uint8_t gain) {
    return (unsigned(i) & 1023u) | ((unsigned(q) & 1023u) << 10) | (uint32_t(gain) << 20);
}
signal::Pose pose(uint64_t ms, float yaw = 0, float incline = 10, unsigned epoch = 1) {
    return {true, epoch, yaw, incline, ms};
}
spectrum::Frame tone(spectrum::Processor& dsp, int amplitude, uint8_t gain = 3) {
    // A quarter-rate complex sinusoid plus a fixed ADC offset. The angle
    // cycles in exact integer quadrature, so mean AC power is amplitude².
    const int i[] = {amplitude, 0, -amplitude, 0};
    const int q[] = {0, amplitude, 0, -amplitude};
    std::array<uint32_t, 512> words;
    for (unsigned n = 0; n < words.size(); ++n)
        words[n] = pack(32 + i[n % 4], -50 + q[n % 4], gain);
    spectrum::Frame out{};
    assert(dsp.process(words.data(), words.size(), Rate, out));
    if (amplitude) assert(std::abs(out.acDbfs - 20 * std::log10(amplitude / 512.0)) < 0.001);
    else assert(out.acDbfs == spectrum::FloorDbfs);
    return out;
}
} // namespace

int main() {
    spectrum::Processor dsp;
    const auto loud = tone(dsp, 256);
    const auto weak = tone(dsp, 32);
    const auto silent = tone(dsp, 0);
    signal::RawTracker raw;
    assert(!raw.ingest(loud, 1, pose(1)));
    raw.reset(5180, 20);
    assert(!raw.snapshot(1, {}).hasBurst && !raw.ingest({}, 1, {}));
    assert(raw.ingest(loud, 100, pose(100)));
    assert(!raw.ingest(weak, 100, pose(100)) && !raw.ingest(weak, 99, pose(99)));
    auto s = raw.snapshot(100, pose(100));
    assert(s.fresh && s.centerMHz == 5180 && s.rateMHz == 20 && s.gainIndex == 3);
    assert(s.trendCount == 1 && s.trend[0] == -6 && s.sampleCount == 1 && s.cellCount == 1);
    assert(s.fft[48] == -6 && s.fft[16] == spectrum::FloorDbfs); // Positive quarter-rate, not mirrored.
    // Every burst enters the scalar history and the field. The sector ring takes one in 120 ms.
    assert(raw.ingest(weak, 110, pose(110, 0, 60)));
    assert(raw.snapshot(110, pose(110)).sampleCount == 1 && raw.snapshot(110, {}).trendCount == 2);
    assert(raw.snapshot(110, pose(110)).cellCount == 2);
    assert(raw.ingest(weak, 219, pose(219, 0, 60)) && raw.snapshot(219, pose(219)).sampleCount == 1);
    assert(raw.ingest(weak, 220, pose(220, 0, 60)) && raw.snapshot(220, pose(220)).sampleCount == 2);
    assert(raw.ingest(weak, 400, pose(400, 359.5f, 59)));
    assert(raw.ingest(weak, 700, pose(700, 1, 59)));
    s = raw.snapshot(750, pose(750, 90));
    assert(s.sectors[0].peakDb == -6 && s.sectors[0].yawDeg == 0 && s.sectors[0].ageMs == 650);
    assert(s.sectors[0].latestDb == -24 && s.sectors[0].latestYawDeg == 1 && s.sectors[0].latestAgeMs == 50);
    assert(s.sectors[1].latestAgeMs == UINT32_MAX);
    // Three 5-degree cells dead ahead, in order of incline: 10, 59 and 60 degrees.
    assert(s.cellCount == 3 && s.cells[0].inclineDegX10 == 100 && s.cells[0].peakDb == -6 && s.cells[0].ageDs == 6);
    assert(s.cells[1].inclineDegX10 == 590 && s.cells[1].count == 2 && s.cells[1].ageDs == 0);
    assert(s.cells[1].yawDegX10 == 10); // Newest equal reading, same cell across 359/0.
    assert(s.cells[2].inclineDegX10 == 600 && s.cells[2].count == 3 && s.cells[2].ageDs == 5);
    static signal::RawSnapshot turned; // As firmware holds it: off the stack and filled in place.
    raw.snapshot(750, pose(750, 140, 70), turned);
    assert(turned.cells[1].yawDegX10 == s.cells[1].yawDegX10 && turned.pose.yawDeg == 140);
    raw.snapshot(750, pose(750), turned);
    assert(turned.cellCount == 3 && turned.cells[1].count == 2); // In-place firmware output starts a new projection.
    assert(!raw.snapshot(750, pose(750, 0, 10, 2)).cellCount);
    assert(raw.snapshot(1750, pose(750)).poseFresh && !raw.snapshot(1751, pose(750)).poseFresh);
    assert(!raw.snapshot(1800, pose(1800)).fresh);
    s = raw.snapshot(30701, pose(30701));
    assert(s.cellCount == 3 && !s.sampleCount && s.sectors[0].latestAgeMs == UINT32_MAX);
    assert(raw.snapshot(120700, pose(120700)).cellCount == 1 && !raw.snapshot(120701, pose(120701)).cellCount);
    assert(raw.ingest(silent, 32000, pose(32000)));
    s = raw.snapshot(32000, pose(32000));
    assert(s.fresh && s.trend[s.trendCount - 1] == -120 && !s.sampleCount);

    auto clipped = loud;
    clipped.clipped = true;
    raw.ingest(clipped, 32500, pose(32500, 80));
    assert(raw.snapshot(32500, pose(32500)).clipped);
    assert(raw.snapshot(32500, {}).trendCount == s.trendCount);
    // The gain twitches for one burst while a frame arrives. A burst that mixes gains is
    // shown as a reading and set aside, and so is a lone clean burst at another gain. The
    // field and the history they would have wiped stand as they were.
    raw.ingest(weak, 32600, pose(32600, 80));
    const auto before = raw.snapshot(32600, pose(32600));
    assert(before.cellCount == 4 && before.sampleCount == 1 && before.trendCount == s.trendCount + 1);
    auto changing = loud;
    changing.gainChanged = true;
    raw.ingest(changing, 33000, pose(33000, 80));
    s = raw.snapshot(33000, pose(33000));
    assert(s.hasBurst && s.gainChanged && s.cellCount == 4 && s.trendCount == before.trendCount);
    assert(s.gainOddBursts == 1 && !s.gainRestarts);
    const auto louderGain = tone(dsp, 256, 4);
    raw.ingest(louderGain, 33200, pose(33200, 91));
    s = raw.snapshot(33200, pose(33200));
    assert(s.gainIndex == 4 && !s.gainChanged && s.cellCount == 4 && s.sampleCount == 1);
    assert(s.trendCount == before.trendCount && s.gainOddBursts == 2 && !s.gainRestarts);
    raw.ingest(weak, 33500, pose(33500, 100));
    s = raw.snapshot(33500, pose(33500));
    assert(s.gainIndex == 3 && s.cellCount == 5 && s.sampleCount == 2 && s.trendCount == before.trendCount + 1);
    // A second lone burst is judged afresh: the one before it was at the field's gain.
    raw.ingest(louderGain, 33700, pose(33700, 91));
    assert(raw.snapshot(33700, pose(33700)).cellCount == 5);
    raw.ingest(weak, 33800, pose(33800, 100));
    // Two clean bursts running at the new gain are a real change. The field starts again
    // from the second of them, since levels at two gains cannot be compared.
    raw.ingest(louderGain, 33900, pose(33900, 91));
    s = raw.snapshot(33900, pose(33900));
    assert(s.cellCount == 5 && s.gainOddBursts == 4 && !s.gainRestarts);
    raw.ingest(louderGain, 34000, pose(34000, 91));
    s = raw.snapshot(34000, pose(34000));
    assert(s.gainIndex == 4 && s.trendCount == 1 && s.sampleCount == 1 && s.sectors[3].count == 1);
    assert(s.cellCount == 1 && s.gainRestarts == 1 && s.gainOddBursts == 4);
    raw.ingest(louderGain, 34000 + 200, pose(34200, 91));
    assert(raw.snapshot(34200, pose(34200)).trendCount == 2);
    raw.resetDirection();
    assert(!raw.snapshot(34201, pose(34201)).cellCount && raw.snapshot(34201, {}).hasBurst);
    raw.reset(2412, 10);
    raw.snapshot(34202, pose(34202), s);
    assert(!s.hasBurst && !s.cellCount && !s.trendCount && s.centerMHz == 2412 && s.rateMHz == 10);
    assert(!s.gainOddBursts && !s.gainRestarts);
    // A reset forgets the field's gain too: the next burst sets it, whatever it is.
    assert(raw.ingest(louderGain, 34300, pose(34300)) && raw.snapshot(34300, pose(34300)).cellCount == 1);
    assert(!raw.snapshot(34300, pose(34300)).gainOddBursts);
    raw.reset(2412, 10);

    // One LSB of alternating I on a large fixed DC offset, with constant Q.
    std::array<uint32_t, 1024> words;
    for (unsigned i = 0; i < words.size(); ++i) words[i] = pack(500 - int(i % 2), 501, 2);
    spectrum::Frame faint{};
    assert(dsp.process(words.data(), words.size(), Rate, faint));
    assert(std::abs(faint.acDbfs - 20 * std::log10(0.5 / 512.0)) < 0.001);

    // Clipping is observable independently of AC power and a mid-burst gain change.
    words.fill(pack(-512, -512, 1));
    for (unsigned i = 0; i < words.size(); i += 2) words[i] = pack(511, 511, 2);
    assert(dsp.process(words.data(), words.size(), Rate, faint));
    assert(faint.clipped && faint.gainChanged && faint.acDbfs > 3 && faint.acDbfs < 3.02f);
    faint.acDbfs = std::numeric_limits<float>::quiet_NaN();
    assert(!raw.ingest(faint, 34500, pose(34500)) && !raw.snapshot(34500, {}).hasBurst);

    // A turn past an emitter that is loud within sixty degrees of heading zero. The
    // bearing is fitted to every burst of the turn, as the other sweeps fit theirs.
    raw.reset(2412, 20);
    for (unsigned i = 0; i < 36; ++i) {
        const uint64_t ms = 40000 + i * 400;
        raw.ingest(i <= 6 || i >= 30 ? loud : weak, ms, pose(ms, float(i * 10)));
    }
    s = raw.snapshot(54000, pose(54000));
    assert(s.locked && s.bearing.locked && s.sampleCount == 36 && s.coverageDeg == 350);
    assert(std::abs(std::remainder(s.bearing.deg, 360.0f)) < 1 && s.bearing.swingDb > 15);
    assert(s.sectors[0].peakDb == -6 && !raw.snapshot(80000, pose(80000)).locked);
    // A matched burst remains scalar only when the caller has no bracketed pose.
    raw.ingest(loud, 85000, {});
    assert(raw.snapshot(85000, pose(85000)).fresh && !raw.snapshot(85000, pose(85000)).sampleCount);

    // Under hardware AGC the gain moves with every frame that arrives. A field opened with
    // a run of eight takes a new gain as its own only after eight clean bursts running at
    // it. Seven are set aside, and the field and the history stand.
    raw.reset(2412, 20, 8);
    uint64_t at = 90000;
    assert(raw.ingest(weak, at, pose(at)));
    for (unsigned i = 1; i <= 7; ++i) {
        at += 100;
        assert(raw.ingest(louderGain, at, pose(at, 30)));
    }
    s = raw.snapshot(at, pose(at));
    assert(s.cellCount == 1 && s.gainOddBursts == 7 && !s.gainRestarts && s.trendCount == 1 && s.gainIndex == 4);
    // A burst at the field's gain starts the count again, and so does one at a third gain.
    at += 100;
    assert(raw.ingest(weak, at, pose(at, 60)));
    const auto thirdGain = tone(dsp, 256, 5);
    for (unsigned i = 1; i <= 7; ++i) {
        at += 100;
        assert(raw.ingest(i == 4 ? thirdGain : louderGain, at, pose(at, 30)));
    }
    s = raw.snapshot(at, pose(at));
    assert(s.cellCount == 2 && s.gainOddBursts == 14 && !s.gainRestarts && s.trendCount == 2);
    // Three stand since the third gain. Four more make seven, and the eighth starts the field again.
    for (unsigned i = 1; i <= 4; ++i) {
        at += 100;
        assert(raw.ingest(louderGain, at, pose(at, 30)));
    }
    s = raw.snapshot(at, pose(at));
    assert(s.cellCount == 2 && s.gainOddBursts == 18 && !s.gainRestarts);
    at += 100;
    assert(raw.ingest(louderGain, at, pose(at, 30)));
    s = raw.snapshot(at, pose(at));
    assert(s.cellCount == 1 && s.gainOddBursts == 18 && s.gainRestarts == 1 && s.trendCount == 1);
    // A plain reset goes back to a run of two.
    raw.reset(2412, 20);
    at += 100;
    assert(raw.ingest(weak, at, pose(at)));
    raw.ingest(louderGain, at + 100, pose(at + 100, 30));
    raw.ingest(louderGain, at + 200, pose(at + 200, 30));
    assert(raw.snapshot(at + 200, pose(at + 200)).gainRestarts == 1);

    // Given the top of the gain table, the field takes the table's whole top stage as one
    // gain. A burst from anywhere in it enters at the level it would have read at the top,
    // one dB more for each index below. The reading keeps what was measured.
    const auto top = tone(dsp, 32, 79), oneBelow = tone(dsp, 32, 78), nineBelow = tone(dsp, 32, 70);
    const auto lastOfStage = tone(dsp, 32, 61), belowStage = tone(dsp, 32, 60), aboveTop = tone(dsp, 32, 80);
    raw.reset(2442, 20, 8, 79);
    at += 1000;
    assert(raw.ingest(top, at, pose(at)));
    assert(raw.ingest(nineBelow, at + 200, pose(at + 200, 30)));
    assert(raw.ingest(lastOfStage, at + 400, pose(at + 400, 60)));
    assert(raw.ingest(oneBelow, at + 600, pose(at + 600, 90)));
    s = raw.snapshot(at + 600, pose(at + 600));
    assert(s.cellCount == 4 && s.sampleCount == 4 && s.trendCount == 4 && !s.gainOddBursts && !s.gainRestarts);
    assert(s.trend[0] == -24 && s.trend[1] == -15 && s.trend[2] == -6 && s.trend[3] == -23);
    assert(s.sectors[1].peakDb == -15 && s.sectors[2].peakDb == -6 && s.sectors[3].peakDb == -23);
    assert(s.gainIndex == 78 && std::abs(s.acDbfs - top.acDbfs) < 0.001f);
    // Only a burst from two or more indices down counts as referred: AGC rests within one.
    assert(s.gainReferred == 2);
    // One index past the stage, and one above the top, are other gains: set aside as before.
    at += 1000;
    assert(raw.ingest(belowStage, at, pose(at, 120)));
    assert(raw.ingest(aboveTop, at + 100, pose(at + 100, 120)));
    s = raw.snapshot(at + 100, pose(at + 100));
    assert(s.cellCount == 4 && s.trendCount == 4 && s.gainOddBursts == 2 && s.gainReferred == 2);
    // Eight running below the stage start the field again at that gain, as measured there.
    for (unsigned i = 1; i <= 8; ++i) {
        at += 200;
        assert(raw.ingest(belowStage, at, pose(at, 120)));
    }
    s = raw.snapshot(at, pose(at));
    assert(s.gainRestarts == 1 && s.gainOddBursts == 9 && s.cellCount == 1 && s.trendCount == 1 && s.trend[0] == -24);
    // Back in the stage, bursts at different indices run as one gain: eight of them, at two
    // indices turn about, take the field back. It starts from the eighth.
    for (unsigned i = 1; i <= 8; ++i) {
        at += 200;
        assert(raw.ingest(i % 2 ? nineBelow : top, at, pose(at, 150)));
        assert(raw.snapshot(at, pose(at)).gainRestarts == (i < 8 ? 1u : 2u));
    }
    s = raw.snapshot(at, pose(at));
    assert(s.trendCount == 1 && s.trend[0] == -24 && s.cellCount == 1 && s.gainOddBursts == 16);
    assert(s.gainReferred == 2); // A burst that was set aside was not referred.
    at += 200;
    assert(raw.ingest(nineBelow, at, pose(at, 150)));
    assert(raw.snapshot(at, {}).trend[1] == -15 && raw.snapshot(at, {}).gainReferred == 3);
    // With no top given every index is its own gain, in the stage or not.
    raw.reset(2442, 20, 8);
    at += 1000;
    assert(raw.ingest(top, at, pose(at)) && raw.ingest(nineBelow, at + 200, pose(at + 200, 30)));
    s = raw.snapshot(at + 200, pose(at + 200));
    assert(s.cellCount == 1 && s.trendCount == 1 && s.gainOddBursts == 1 && !s.gainReferred);
}
