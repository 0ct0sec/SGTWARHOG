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
} // namespace fpv
