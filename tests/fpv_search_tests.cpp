/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "carrier.h"
#include "search.hpp"
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <iostream>

using fpv::NoCandidate;
using fpv::searchPenalty;
using fpv::tipOffsetKhz;
using fpv::transmitters;

namespace {
struct Heard { const char* channel; uint32_t samples, folded; int tipKhz, meanKhz; };

// The lowest penalty of a pass, as the viewer keeps it.
const Heard& settle(const Heard* heard, unsigned count) {
    const Heard* best = nullptr;
    uint32_t lowest = NoCandidate;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t penalty = searchPenalty(heard[i].samples, heard[i].folded, heard[i].tipKhz, heard[i].meanKhz);
        if (penalty < lowest) {
            lowest = penalty;
            best = &heard[i];
        }
    }
    assert(best);
    return *best;
}

// Raw samples as the modem captures them: 20 MS/s, ten bits of I and ten of Q in a word,
// Q negated. `khz` gives each sample's frequency from the receiver's own.
struct Capture {
    static constexpr unsigned Words = 8192;
    uint32_t words[Words];
    template <typename Frequency> Capture(Frequency khz, double amplitude) {
        double phase = 0;
        for (unsigned n = 0; n < Words; ++n) {
            const auto rail = [](double v) { return v > 511 ? 511 : v < -512 ? -512 : static_cast<int>(std::lround(v)); };
            const int i = rail(amplitude * std::cos(phase)), q = rail(-amplitude * std::sin(phase));
            words[n] = (static_cast<uint32_t>(i) & 1023) | ((static_cast<uint32_t>(q) & 1023) << 10);
            phase += 2 * 3.14159265358979 * khz(n) / 20000.0;
        }
    }
    // The mean frequency as the reader takes it at a level check: every 31st word with its neighbour.
    int meanKhz() const {
        fpv_turn_t turn{};
        for (unsigned n = 0; n + 1 < Words; n += 31) fpv_turn_add(&turn, words[n], words[n + 1]);
        return fpv_turn_khz(turn);
    }
};

// A line of picture from a transmitter whose sync tip is `tipKhz` from the receiver: 4.7 us
// of tip, blanking 1.3 MHz above it, then a ramp from black to `brightness` of the 3.2 MHz
// up to white, 63.5 us in all.
auto picture(int tipKhz, double brightness) {
    return [=](unsigned n) {
        const unsigned at = n % 1270;
        if (at < 94) return static_cast<double>(tipKhz);
        if (at < 210) return tipKhz + 1300.0;
        return tipKhz + 1300.0 + 3200.0 * brightness * (at - 210) / 1060.0;
    };
}
} // namespace

int main() {
    // The reader's mean frequency, from the phase between each sample and the next. A
    // carrier anywhere in the 20 MHz of a capture reads where it is: strong, against the
    // rails, or a few counts tall.
    for (const int khz : {-9500, -8100, -5000, -1100, 0, 1500, 5000, 9500})
        for (const double amplitude : {700.0, 400.0, 8.0}) {
            const int mean = Capture([=](unsigned) { return static_cast<double>(khz); }, amplitude).meanKhz();
            assert(std::abs(mean - khz) <= (amplitude < 100 ? 150 : 40));
        }
    // No samples read as no offset, and 4,000 pairs of the largest samples fit the sum.
    assert(fpv_turn_khz(fpv_turn_t{0, 0}) == 0);
    {
        fpv_turn_t turn{};
        const uint32_t corner = 511u | (511u << 10);
        for (unsigned pair = 0; pair < 4000; ++pair) fpv_turn_add(&turn, corner, corner);
        assert(turn.re == 4000 * 2 * 511 * 511 && turn.im == 0 && fpv_turn_khz(turn) == 0);
    }

    // The decoder reads a tip good to 10 MHz, and the mean says which of the two places it
    // is in. A picture on the tuned channel, dark or bright, is found where it is. With the
    // receiver 7 MHz above the transmitter the decoder puts the tip 10 MHz from where it
    // is, on the receiver's own frequency, and the mean puts it back.
    constexpr int Own = fpv::OwnTipKhz, OwnMean = Own + fpv::TipUnderMeanKhz;
    for (const double brightness : {0.1, 0.5, 1.0}) {
        const int here = Capture(picture(Own, brightness), 400).meanKhz();
        assert(here > Own && here < Own + 4500 && tipOffsetKhz(Own, here) == 0);
        const int above = Capture(picture(Own - 7000, brightness), 400).meanKhz();
        assert(above < -5500 && tipOffsetKhz(Own - 7000 + 10000, above) == -7000);
        // A megahertz or two off the channel is told for what it is, either way.
        for (const int off : {-2000, -1000, 1000, 2000})
            assert(tipOffsetKhz(Own + off, Capture(picture(Own + off, brightness), 400).meanKhz()) == off);
    }
    // The mean need only fall on the tip's side: anywhere within 5 MHz of where the tip puts it.
    for (int mean = OwnMean - 4999; mean <= OwnMean + 4999; mean += 250) {
        assert(tipOffsetKhz(Own, mean) == 0);
        assert(tipOffsetKhz(Own + 400, mean + 400) == 400);
    }
    for (int mean = OwnMean + 5400; mean <= OwnMean + 14600; mean += 250) assert(tipOffsetKhz(Own, mean) == -10000);
    // A picture's mean is never under its tip, and an all-white picture has it 4.5 MHz
    // above. The tip's side is set round the board's readings, 1.6 MHz above the tip:
    // from 3.4 MHz under a tip to 2.1 MHz over white.
    assert(tipOffsetKhz(Own, Own - 3400) == 0 && tipOffsetKhz(Own, Own + 6599) == 0);
    assert(tipOffsetKhz(Own, Own - 3401) == -10000 && tipOffsetKhz(Own, Own + 6600) == -10000);

    // A whoop on R1, 5658 MHz, a metre from the unit on 2026-12-08, as the board heard it in
    // a pass. E4 is 13 MHz below it and E3 7 MHz above, and all three locked. On
    // its own channel the tip stood 2.5 to 3.5 MHz under the receiver and the mean of the
    // raw samples within 2 MHz of it. On the other two the decoder put the tip on the
    // receiver's frequency and the mean stood 7 to 10 MHz under it.
    const Heard pass1[] = {{"E4", 59168, 2823, -263, -9267}, {"R1", 75680, 455, -2777, -1221}, {"E3", 63392, 491, 246, -8577}};
    assert(settle(pass1, 3).channel[0] == 'R');
    // The decoder's tip alone took E3 for the whoop's channel in every pass before that:
    // it stands nearer the receiver's frequency there than on R1, and E3 was kept.
    for (const Heard* pass : {pass1}) {
        const Heard &below = pass[0], &own = pass[1], &above = pass[2];
        assert(std::abs(above.tipKhz) < std::abs(own.tipKhz));
        assert(std::abs(tipOffsetKhz(own.tipKhz, own.meanKhz)) <= 600);
        assert(tipOffsetKhz(above.tipKhz, above.meanKhz) <= -6000 && tipOffsetKhz(above.tipKhz, above.meanKhz) >= -8000);
        // The neighbour that placed the most samples, or folded the fewest, is not the nearest.
        const uint32_t ownPenalty = searchPenalty(own.samples, own.folded, own.tipKhz, own.meanKhz);
        assert(searchPenalty(above.samples, above.folded, above.tipKhz, above.meanKhz) > ownPenalty + 5000);
        assert(searchPenalty(below.samples, below.folded, below.tipKhz, below.meanKhz) > ownPenalty + 5000);
        assert(searchPenalty(above.samples, 0, above.tipKhz, above.meanKhz) > searchPenalty(own.samples, own.samples / 50, own.tipKhz, own.meanKhz));
    }
    // The same tips as the passes of 2026-12-07 and of the night after read them, when no
    // mean was taken. Raw blocks kept from the board on E3 had theirs 7.1 to 9.2 MHz under
    // the receiver, and turned 7 MHz, as R1 would hear them, 0.1 to 2.2 MHz under it.
    for (const int mean : {-2212, -1135, -128})
        for (const int tip : {-2517, -2593, -3135, -2585, -2895}) assert(std::abs(tipOffsetKhz(tip, mean)) <= 500);
    for (const int mean : {-9212, -8135, -7128})
        for (const int tip : {472, 402, -129, 350, 78}) assert(tipOffsetKhz(tip, mean) <= -6600 && tipOffsetKhz(tip, mean) >= -7400);

    // A megahertz of offset counts as a hundredth of the samples folded, either side of
    // where the tip belongs.
    assert(searchPenalty(10000, 0, Own + 1000, OwnMean + 1000) == 1000);
    assert(searchPenalty(10000, 0, Own - 1000, OwnMean - 1000) == 1000);
    assert(searchPenalty(10000, 100, Own, OwnMean) == 1000 && searchPenalty(10000, 100, Own + 500, OwnMean + 500) == 1500);
    assert(searchPenalty(100000, 0, Own, OwnMean) == 0);
    // Too few lines to judge is no candidate, however clean they were.
    assert(searchPenalty(fpv::MinSamples - 1, 0, Own, OwnMean) == NoCandidate && searchPenalty(0, 0, Own, OwnMean) == NoCandidate);
    assert(searchPenalty(fpv::MinSamples, 0, Own, OwnMean) == 0);
    // Every sample folded and the far side of the capture still rank below no candidate,
    // and no reading takes the offset past the 10 MHz either way that a capture holds.
    assert(searchPenalty(fpv::MinSamples, fpv::MinSamples, Own + 5000, OwnMean + 5000) == 105000);
    assert(searchPenalty(fpv::MinSamples, fpv::MinSamples, Own, OwnMean + 10000) == 110000);
    for (const int tip : {INT32_MIN, -20001, -5000, 0, 4999, 123456789, INT32_MAX})
        for (const int mean : {INT32_MIN, -10000, -1, 9999, INT32_MAX}) {
            assert(tipOffsetKhz(tip, mean) >= -10000 && tipOffsetKhz(tip, mean) < 10000);
            assert(searchPenalty(4000000000u, 4000000000u, tip, mean) <= 110000);
        }

    // What a pass heard, as the table marks it: one whoop, heard on its own channel, 7 MHz
    // above it and 13 MHz below, and once 37 MHz above. One mark, on its own.
    const uint16_t plan[] = {5645, 5658, 5665, 5685, 5695, 5732, 5740, 5880, 5880, 5917};
    const auto bits = [](std::initializer_list<unsigned> channels) {
        uint64_t mask = 0;
        for (const unsigned channel : channels) mask |= uint64_t{1} << channel;
        return mask;
    };
    uint32_t heard[10];
    const auto clear = [&] { for (auto& penalty : heard) penalty = NoCandidate; };
    clear();
    assert(transmitters(heard, plan, 10) == 0);
    heard[0] = searchPenalty(pass1[0].samples, pass1[0].folded, pass1[0].tipKhz, pass1[0].meanKhz);
    heard[1] = searchPenalty(pass1[1].samples, pass1[1].folded, pass1[1].tipKhz, pass1[1].meanKhz);
    heard[2] = searchPenalty(pass1[2].samples, pass1[2].folded, pass1[2].tipKhz, pass1[2].meanKhz);
    assert(transmitters(heard, plan, 10) == bits({1}));
    // Partway round, before the pass reaches the whoop's own channel, the nearest so far
    // has the mark, and the whoop's own takes it as soon as it is heard.
    const uint32_t own = heard[1], above = heard[2];
    heard[1] = heard[2] = NoCandidate;
    assert(transmitters(heard, plan, 10) == bits({0}));
    heard[1] = own;
    assert(transmitters(heard, plan, 10) == bits({1}));
    heard[2] = above;
    // A second transmitter a RaceBand step away, 37 MHz, is a mark of its own, and so is
    // one alone at the far end. One 27 MHz away is not told from the first.
    heard[4] = 900;
    heard[9] = 40000;
    assert(transmitters(heard, plan, 10) == bits({1, 4, 9}));
    heard[3] = 100;
    assert(transmitters(heard, plan, 10) == bits({3, 9}));
    heard[3] = NoCandidate;
    // Three on neighbouring RaceBand channels are three marks, whichever is nearest.
    const uint16_t race[] = {5658, 5695, 5732};
    const uint32_t nearer[] = {300, 200, 100}, farther[] = {100, 200, 300}, middle[] = {200, 100, 300};
    assert(transmitters(nearer, race, 3) == bits({0, 1, 2}) && transmitters(farther, race, 3) == bits({0, 1, 2}));
    assert(transmitters(middle, race, 3) == bits({0, 1, 2}));
    // The reach is counted both ways and ends where it says.
    const uint16_t edge[] = {5700, 5700 + fpv::ReachMhz, 5700 + 2 * fpv::ReachMhz + 1};
    const uint32_t rising[] = {300, 200, 100}, falling[] = {100, 200, 300};
    assert(transmitters(rising, edge, 3) == bits({1, 2}) && transmitters(falling, edge, 3) == bits({0, 2}));
    // Two bands share 5880 MHz. One listen hears both and both are marked.
    clear();
    heard[7] = heard[8] = 500;
    assert(transmitters(heard, plan, 10) == bits({7, 8}));
    // Two frequencies heard exactly alike: the first keeps the mark.
    clear();
    heard[1] = heard[2] = 700;
    assert(transmitters(heard, plan, 10) == bits({1}));
    // Only the channels counted are read or marked.
    clear();
    heard[9] = 1;
    assert(transmitters(heard, plan, 9) == 0 && transmitters(heard, plan, 0) == 0);
    std::cout << "fpv search tests passed\n";
}
