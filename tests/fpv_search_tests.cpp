#include "search.hpp"
#include <cassert>
#include <initializer_list>
#include <iostream>

using fpv::NoCandidate;
using fpv::searchPenalty;
using fpv::transmitters;

namespace {
struct Heard { const char* channel; uint32_t samples, folded; int tipKhz; };

// The lowest penalty of a pass, as the viewer keeps it.
const Heard& settle(const Heard* heard, unsigned count) {
    const Heard* best = nullptr;
    uint32_t lowest = NoCandidate;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t penalty = searchPenalty(heard[i].samples, heard[i].folded, heard[i].tipKhz);
        if (penalty < lowest) {
            lowest = penalty;
            best = &heard[i];
        }
    }
    assert(best);
    return *best;
}
} // namespace

int main() {
    // Three passes over a whoop on E3, 5665 MHz, as the board heard it from two metres on
    // 2026-12-07. E4 is 20 MHz below it and R1 7 MHz below, and all three locked.
    const Heard first[] = {{"E4", 92448, 3134, 375}, {"R1", 94496, 223, -2517}, {"E3", 95904, 723, 472},
                           {"R2", 42176, 1937, -1967}};
    const Heard second[] = {{"E4", 98688, 3207, 373}, {"R1", 97552, 187, -2593}, {"E3", 97456, 790, 402}};
    const Heard third[] = {{"E4", 35728, 6487, 45}, {"R1", 95216, 203, -3135}, {"E3", 98640, 421, -129}};
    assert(settle(first, 4).channel[1] == '3' && settle(second, 3).channel[1] == '3' && settle(third, 3).channel[1] == '3');
    // The neighbour that placed the most samples, or folded the fewest, is not the nearest.
    assert(searchPenalty(94496, 223, -2517) > searchPenalty(95904, 723, 472));
    assert(searchPenalty(98688, 3207, 373) > searchPenalty(97456, 790, 402));

    // A megahertz of offset counts as a hundredth of the samples folded, either side of the tip.
    assert(searchPenalty(10000, 0, 1000) == 1000 && searchPenalty(10000, 0, -1000) == 1000);
    assert(searchPenalty(10000, 100, 0) == 1000 && searchPenalty(10000, 100, 500) == 1500);
    assert(searchPenalty(100000, 0, 0) == 0);
    // Too few lines to judge is no candidate, however clean they were.
    assert(searchPenalty(fpv::MinSamples - 1, 0, 0) == NoCandidate && searchPenalty(0, 0, 0) == NoCandidate);
    assert(searchPenalty(fpv::MinSamples, 0, 0) == 0);
    // Every sample folded and the far end of the offset still rank below no candidate.
    assert(searchPenalty(fpv::MinSamples, fpv::MinSamples, 5000) == 105000);
    assert(searchPenalty(4000000000u, 4000000000u, INT32_MIN) < NoCandidate);

    // What a pass heard, as the table marks it. The first pass above: one whoop, heard on
    // four channels from 20 MHz below its own to 30 MHz above. One mark, on its own.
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
    heard[0] = searchPenalty(92448, 3134, 375);
    heard[1] = searchPenalty(94496, 223, -2517);
    heard[2] = searchPenalty(95904, 723, 472);
    heard[4] = searchPenalty(42176, 1937, -1967);
    assert(transmitters(heard, plan, 10) == bits({2}));
    // Partway round, before the pass reaches the whoop's own channel, the nearest so far has it.
    const uint32_t own = heard[2], above = heard[4];
    heard[2] = heard[4] = NoCandidate;
    assert(transmitters(heard, plan, 10) == bits({1}));
    heard[2] = own;
    heard[4] = above;
    // A second transmitter a RaceBand step away, 37 MHz, is a mark of its own, and so is
    // one alone at the far end. One 20 MHz away is not told from the first.
    heard[5] = 900;
    heard[9] = 40000;
    assert(transmitters(heard, plan, 10) == bits({2, 5, 9}));
    heard[3] = 100;
    assert(transmitters(heard, plan, 10) == bits({3, 5, 9}));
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
