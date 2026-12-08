#pragma once
#include <cmath>
#include <cstdint>

// What the page reads out between the console's reports.
namespace fpv {
// Lines the receiver must capture over a reading for a share of them to mean anything.
// A locked picture gives some 8,800 a second.
constexpr uint32_t MinLines = 400;

// Of the lines captured, the share placed by their own sync pulse, in percent. The rest
// were placed by the count from the lines before. Rounded down, so 100 is a reading with
// none of those. -1 for too few lines to say.
constexpr int syncShare(uint32_t synced, uint32_t flown) {
    const uint64_t lines = uint64_t{synced} + flown;
    return lines < MinLines ? -1 : static_cast<int>(uint64_t{synced} * 100 / lines);
}

// A level check's largest |I| + |Q| as a carrier's level, in dB under the converter's
// full scale. A carrier that swings each of I and Q to its rail of 511 has 723 where the
// two are equal, and reads 0. One over the rails reads up to +3. Nothing at all reads -60.
inline int levelDbfs(unsigned peak) {
    if (!peak) return -60;
    return static_cast<int>(std::lround(20.0f * std::log10(static_cast<float>(peak) / 723.0f)));
}
} // namespace fpv
