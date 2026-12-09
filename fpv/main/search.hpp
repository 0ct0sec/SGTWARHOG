/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <cstdint>

// How a search tells a transmitter's own channel from the ones beside it. A transmitter
// in reach locks on several channels. The decoder takes frequency from every second
// sample, so a picture 10 MHz away from where it listens looks the same to it as one
// that is there: with the receiver 7 MHz above a transmitter, or 13 MHz below, the
// picture decodes as if its sync tip stood on the receiver's own frequency.
namespace fpv {
constexpr uint32_t NoCandidate = UINT32_MAX;
// Picture samples a channel must place while it is listened to, a hundred lines' worth.
constexpr uint32_t MinSamples = 1600;

// Where the sync tip of a transmitter on the tuned channel stands, from the receiver's
// frequency, and how far a tip stands under the mean frequency of its picture. The
// receiver listens 1 MHz above the channel it is tuned to. On the bench a whoop on R1,
// 5658 MHz, put its tip 2.5 to 3.1 MHz under the receiver in fourteen readings, and the
// mean of its raw samples 1.0 to 2.3 MHz above the tip in the nine that took one.
constexpr int OwnTipKhz = -2800, TipUnderMeanKhz = 1600;

// A frequency difference as the 20 MHz of a capture holds it: -10000 up to 10000 kHz.
constexpr int withinCapture(int64_t khz) {
    return static_cast<int>(((khz + 10000) % 20000 + 20000) % 20000 - 10000);
}

// How far the sync tip is from where a transmitter on this channel puts it, in kHz. The
// decoder's tip is good to 10 MHz. The mean frequency of the raw samples, taken from the
// phase between each sample and the next, is good to 20 and says which of the two places
// the tip is in: the one that lies under the mean.
constexpr int tipOffsetKhz(int tipKhz, int meanKhz) {
    const int apart = withinCapture(static_cast<int64_t>(meanKhz) - TipUnderMeanKhz - tipKhz);
    const bool other = apart >= 5000 || apart < -5000;
    return withinCapture(static_cast<int64_t>(tipKhz) - (other ? 10000 : 0) - OwnTipKhz);
}

// Lower is nearer. On its own channel the sync tip is where OwnTipKhz says. On another it
// is off by the difference, and samples far below black or above white are a folded
// picture. A megahertz of offset and a hundredth of the samples folded count the same.
constexpr uint32_t searchPenalty(uint32_t samples, uint32_t folded, int tipKhz, int meanKhz) {
    if (samples < MinSamples) return NoCandidate;
    const int off = tipOffsetKhz(tipKhz, meanKhz);
    return static_cast<uint32_t>(off < 0 ? -off : off) +
           static_cast<uint32_t>(static_cast<uint64_t>(folded) * 100000 / samples);
}

// The channels a search heard are not each a transmitter. On the bench a whoop on 5658 MHz
// also locked 7 MHz above it, 13 MHz below and once 37 MHz above. A channel is taken for a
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
