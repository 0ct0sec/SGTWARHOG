/* SPDX-License-Identifier: GPL-3.0-or-later */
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

// The page's two readings, each of the channel the receiver is on now. A tune puts both
// away, because what was in hand was read on another channel. The level comes back once
// the receiver's first level checks there have settled its gain, and the share when the
// receiver has listened there for the time a share is taken over.
class Readings {
public:
    static constexpr uint32_t ReadingMs = 1000, SettleMs = 200;
    // Each turn of the page: the channel tuned, whether a search is on, the decoder's two
    // line totals, and the gain and largest sample of the receiver's last level check.
    void update(uint32_t nowMs, unsigned channel, bool searching, uint32_t synced, uint32_t flown,
                unsigned gain, unsigned peak) {
        if (!started_ || channel != channel_) {
            started_ = true;
            channel_ = channel;
            sync_ = -1;
            level_ = false;
            // The decoder counts from each tune, so the new channel's totals start at 0.
            since_ = nowMs;
            synced_ = flown_ = 0;
            return;
        }
        const uint32_t age = nowMs - since_;
        if (age < (level_ ? ReadingMs : SettleMs)) return;
        dbfs_ = levelDbfs(peak);
        gain_ = gain;
        level_ = true;
        if (age < ReadingMs) return;
        // A total that fell means both started again: the receiver tuned to this channel
        // a second time. A search retunes several times a second and has no share worth
        // reading.
        const bool again = synced < synced_ || flown < flown_;
        sync_ = searching ? -1 : syncShare(again ? synced : synced - synced_, again ? flown : flown - flown_);
        since_ = nowMs;
        synced_ = synced;
        flown_ = flown;
    }
    int sync() const { return sync_; } // -1 for none.
    bool level() const { return level_; }
    int dbfs() const { return dbfs_; }
    unsigned gain() const { return gain_; }

private:
    bool started_ = false, level_ = false;
    unsigned channel_ = 0, gain_ = 0;
    int sync_ = -1, dbfs_ = 0;
    uint32_t since_ = 0, synced_ = 0, flown_ = 0;
};
} // namespace fpv
