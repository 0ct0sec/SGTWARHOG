#include "search.hpp"
#include <cassert>
#include <iostream>

using fpv::NoCandidate;
using fpv::searchPenalty;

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
    std::cout << "fpv search tests passed\n";
}
