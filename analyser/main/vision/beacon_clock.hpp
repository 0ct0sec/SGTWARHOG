#pragma once

#include <cstdint>

namespace warhog {
// The schedule an access point keeps its beacons to, read off the beacons that are heard,
// so that one which was due and did not arrive can be counted where it was due.
//
// Every beacon carries the access point's own clock and the interval between beacons, so
// each has a place in a numbered row of slots and says how far into its slot it was
// stamped. The time it was handed over, less that lateness, is when a beacon sent on the
// dot would have been handed over, and the slots after it stand one interval apart from
// there. On the board that mark held within a tenth of a millisecond from one beacon to
// the next.
//
// A missing beacon says the level fell under what the receiver can decode, or that the
// frame collided. Which of the two is for the fit to weigh: see BearingFit. Times are on
// the clock the beacons were handed over on, in microseconds.
// tools/vision_model/schedule.py is this class in Python, where the rule was tried first.
class BeaconClock {
public:
    // An access point holds a beacon back while the channel is busy: on the board by up
    // to 7.5 ms, and by 4 ms at the 99th beacon in a hundred. One is not missing until
    // this long after its slot.
    static constexpr uint64_t GuardUs = 15000;
    // After this long with none heard the network has gone quiet, which is no reading of
    // any heading. No more are counted missing until one is heard again.
    static constexpr uint64_t QuietUs = 5000000;
    // A beacon found missing only when a later one arrives can still be placed if it was
    // due within the pose history of half a second: no more than this many slots back.
    static constexpr uint32_t Backlog = 4;
    // A jump of more slots than this is a new schedule, not a run of missing beacons.
    static constexpr uint32_t Resync = 600;
    // Missing beacons are kept until they are asked for, the newest this many of them.
    static constexpr unsigned Waiting = 8;

    void reset() {
        have_ = false;
        waiting_ = 0;
    }

    // A beacon handed over at us, in slot index of a schedule of periodUs, stamped lateUs
    // into its slot. One that carries no schedule has a period of zero and is not taken.
    // Any number may be given before missed() is asked. While the unit was turned the
    // instrument's loop took longer than the 102.4 ms between beacons and took two in a
    // pass, and a rule that kept only the next slot to judge counted the first of the
    // two missing when the second was heard.
    void heard(uint64_t us, uint32_t index, uint32_t periodUs, uint32_t lateUs) {
        if (!periodUs || lateUs >= periodUs) return;
        const uint64_t slotUs = us > lateUs ? us - lateUs : 0;
        // The same slot heard twice is the same schedule: what was counted stays counted.
        const bool follows = have_ && periodUs == period_ && index >= index_ && index - index_ <= Resync;
        if (!follows) {
            // A schedule starts here, and nothing is known to be missing from it.
            waiting_ = 0;
            next_ = index + 1;
        } else if (next_ < index) {
            // The slots from the next one to judge up to this one were not heard, and will
            // not come now. The oldest of them are past placing.
            for (uint32_t missing = index - next_ > Backlog ? index - Backlog : next_; missing < index; ++missing) {
                if (waiting_ == Waiting) {
                    for (unsigned i = 1; i < Waiting; ++i) dueUs_[i - 1] = dueUs_[i];
                    --waiting_;
                }
                const uint64_t back = uint64_t(index - missing) * periodUs;
                dueUs_[waiting_++] = slotUs > back ? slotUs - back : 0;
            }
        }
        // Whatever was judged, this slot was heard, and the next to judge lies after it.
        if (next_ <= index) next_ = index + 1;
        have_ = true;
        period_ = periodUs;
        index_ = index;
        slotUs_ = slotUs;
        heardUs_ = us;
    }

    // The next beacon that was due and not heard, oldest first: when it was due. False
    // when there is none yet. Call until it says so, and only once everything handed over
    // before nowUs has been given to heard().
    bool missed(uint64_t nowUs, uint64_t& dueUs) {
        if (waiting_) {
            // Between two beacons that were heard: these will not come.
            dueUs = dueUs_[0];
            for (unsigned i = 1; i < waiting_; ++i) dueUs_[i - 1] = dueUs_[i];
            --waiting_;
            return true;
        }
        if (!have_) return false;
        const uint64_t due = slotUs_ + uint64_t(next_ - index_) * period_;
        if (due > heardUs_ + QuietUs || nowUs < due + GuardUs) return false;
        dueUs = due;
        ++next_;
        return true;
    }

private:
    bool have_ = false;
    uint32_t period_ = 0, index_ = 0, next_ = 0; // The last slot heard, and the next one to judge: always after it.
    uint64_t slotUs_ = 0, heardUs_ = 0;          // When slot index_ began, and when its beacon was handed over.
    uint64_t dueUs_[Waiting]{};                  // Slots found missing between two beacons heard, oldest first.
    unsigned waiting_ = 0;
};
} // namespace warhog
