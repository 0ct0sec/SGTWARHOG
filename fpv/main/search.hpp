#pragma once
#include <cstdint>

// How a search tells a transmitter's own channel from the ones beside it. A transmitter
// in reach locks on several channels: its picture is some 7 MHz wide either way, and
// what falls outside the receiver's 10 MHz comes back folded into it.
namespace fpv {
constexpr uint32_t NoCandidate = UINT32_MAX;
// Picture samples a channel must place while it is listened to, a hundred lines' worth.
constexpr uint32_t MinSamples = 1600;

// Lower is nearer. On its own channel the sync tip sits at the tuned frequency. On
// another it is offset by the difference, wrapped into the receiver's passband, and
// samples far below black or above white are a folded picture. A megahertz of offset
// and a hundredth of the samples folded count the same.
constexpr uint32_t searchPenalty(uint32_t samples, uint32_t folded, int tipKhz) {
    if (samples < MinSamples) return NoCandidate;
    const uint32_t offset = static_cast<uint32_t>(tipKhz < 0 ? -static_cast<int64_t>(tipKhz) : tipKhz);
    return offset + static_cast<uint32_t>(static_cast<uint64_t>(folded) * 100000 / samples);
}

// The channels a search heard are not each a transmitter. On the bench a whoop on 5665 MHz
// also locked 7 and 20 MHz below it and once 30 MHz above. A channel is taken for a
// transmitter's own when none within this of it was nearer.
constexpr int ReachMhz = 32;
// A bit for each of `count` channels that is a transmitter's own, from the penalty each
// was heard with, NoCandidate where nothing was heard. Channels on one frequency are heard
// in one listen and are marked together. Two transmitters closer than the reach show as
// the nearer one.
constexpr uint64_t transmitters(const uint32_t* penalty, const uint16_t* mhz, unsigned count) {
    uint64_t own = 0;
    for (unsigned i = 0; i < count && i < 64; ++i) {
        if (penalty[i] == NoCandidate) continue;
        bool nearest = true;
        for (unsigned j = 0; j < count && nearest; ++j) {
            const int apart = static_cast<int>(mhz[j]) - static_cast<int>(mhz[i]);
            if (j == i || apart > ReachMhz || apart < -ReachMhz) continue;
            // An unheard channel's NoCandidate is above every penalty. Of two frequencies
            // heard alike, the first keeps the mark.
            nearest = penalty[j] > penalty[i] || (penalty[j] == penalty[i] && (apart == 0 || j > i));
        }
        if (nearest) own |= uint64_t{1} << i;
    }
    return own;
}
} // namespace fpv
