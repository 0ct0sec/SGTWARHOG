#include "vision/beacon_clock.hpp"

#include <cassert>
#include <initializer_list>

using namespace warhog;

int main() {
    constexpr uint32_t Period = 102400; // 100 units of 1,024 microseconds, as nearly every network keeps.
    BeaconClock clock;
    uint64_t due = 7;
    // Nothing is due of a schedule nobody has heard.
    assert(!clock.missed(1000000, due) && due == 7);

    // A beacon handed over at 5.000785 s that was stamped 785 us into slot 1000: by this
    // clock a beacon sent on the dot of that slot would have been handed over at 5.000000 s.
    constexpr uint64_t Slot = 5000000;
    clock.heard(Slot + 785, 1000, Period, 785);
    // The next is due one interval on, and is not missing until 15 ms after that: an
    // access point holds a beacon back while the channel is busy.
    assert(!clock.missed(Slot + Period, due) && !clock.missed(Slot + Period + 14999, due));
    assert(clock.missed(Slot + Period + 15000, due) && due == Slot + Period);
    assert(!clock.missed(Slot + Period + 15000, due)); // Once.
    static_assert(BeaconClock::GuardUs == 15000);
    // Two more go by unheard. Each is counted in its turn, oldest first, where it was due.
    assert(clock.missed(Slot + 3 * Period + 15000, due) && due == Slot + 2 * Period);
    assert(clock.missed(Slot + 3 * Period + 15000, due) && due == Slot + 3 * Period);
    assert(!clock.missed(Slot + 3 * Period + 15000, due));
    // The next one heard moves the schedule to its own mark. The access point's clock has
    // run 40 us against this one since, and this beacon was stamped 300 us into its slot.
    constexpr uint64_t Moved = Slot + 40;
    clock.heard(Moved + 4 * Period + 300, 1004, Period, 300);
    assert(!clock.missed(Moved + 5 * Period + 14999, due));
    assert(clock.missed(Moved + 5 * Period + 15000, due) && due == Moved + 5 * Period);

    // A beacon heard with slots before it that were never judged: those will not come now,
    // and are counted at once, whatever the time.
    clock.heard(Moved + 8 * Period + 500, 1008, Period, 500);
    assert(clock.missed(0, due) && due == Moved + 6 * Period);
    assert(clock.missed(0, due) && due == Moved + 7 * Period);
    assert(!clock.missed(Moved + 8 * Period + 500, due));
    // Only four slots back can still be placed against the pose. The rest are let go.
    clock.heard(Moved + 30 * Period + 400, 1030, Period, 400);
    for (unsigned slot = 26; slot < 30; ++slot) assert(clock.missed(0, due) && due == Moved + slot * Period);
    assert(!clock.missed(Moved + 30 * Period + 400, due));
    static_assert(BeaconClock::Backlog == 4);
    // Exactly four are all kept.
    clock.heard(Moved + 35 * Period + 400, 1035, Period, 400);
    for (unsigned slot = 31; slot < 35; ++slot) assert(clock.missed(0, due) && due == Moved + slot * Period);
    assert(!clock.missed(Moved + 35 * Period + 400, due));

    // One that is counted missing and arrives after all is not counted again. Its count
    // cannot be taken back: the guard is twice the longest delay the board has seen.
    assert(clock.missed(Moved + 36 * Period + 15000, due) && due == Moved + 36 * Period);
    clock.heard(Moved + 36 * Period + 20000, 1036, Period, 20000);
    assert(!clock.missed(Moved + 36 * Period + 20000, due));
    assert(!clock.missed(Moved + 37 * Period + 14999, due));
    assert(clock.missed(Moved + 37 * Period + 15000, due) && due == Moved + 37 * Period);
    // Nor does hearing a slot a second time count again what came after it.
    clock.heard(Moved + 36 * Period + 20000, 1036, Period, 20000);
    assert(!clock.missed(Moved + 37 * Period + 15000, due));

    // Five seconds after the last beacon was handed over, the network has gone quiet,
    // which is no reading of any heading. That beacon came 20 ms into slot 36, so the
    // slots due within five seconds of it are 38 to 85: the last by 2.4 ms.
    unsigned counted = 0;
    for (uint64_t now = Moved + 38 * Period; now < Moved + 300 * Period; now += 20000)
        while (clock.missed(now, due)) {
            assert(due == Moved + (38 + counted) * Period);
            ++counted;
        }
    assert(counted == 48 && Moved + 85 * Period <= Moved + 36 * Period + 20000 + BeaconClock::QuietUs);
    assert(Moved + 85 * Period > Moved + 36 * Period + BeaconClock::QuietUs);
    // Heard again, it is on the same schedule. The four slots before this beacon were
    // missing too and can be placed. The hundred before them are past it.
    clock.heard(Moved + 200 * Period + 600, 1200, Period, 600);
    for (unsigned slot = 196; slot < 200; ++slot) assert(clock.missed(0, due) && due == Moved + slot * Period);
    assert(!clock.missed(Moved + 200 * Period + 600, due));

    // A beacon that does not follow the last starts a schedule and counts nothing missing:
    // an earlier slot, a jump of more than 600 slots, another interval.
    clock.heard(9000000000ull + 100, 50, Period, 100);
    assert(!clock.missed(9000000000ull + 200, due));
    assert(clock.missed(9000000000ull + Period + 15000, due) && due == 9000000000ull + Period);
    clock.heard(9100000000ull + 100, 50 + 601, Period, 100);
    assert(!clock.missed(9100000000ull + 200, due));
    clock.heard(9100000000ull + 5 * Period + 100, 50 + 601 + 600, Period, 100); // 600 follows.
    assert(clock.missed(0, due) && due == 9100000000ull + 5 * Period - 4 * uint64_t(Period));
    static_assert(BeaconClock::Resync == 600);
    clock.heard(9200000000ull + 100, 50 + 601 + 600 + 3, 2 * Period, 100); // Three slots on, at twice the interval.
    assert(!clock.missed(9200000000ull + 200, due));
    assert(clock.missed(9200000000ull + 2 * Period + 15000, due) && due == 9200000000ull + 2 * Period);

    // Two beacons taken in one pass of the instrument's loop, as happens every second or
    // so once the loop takes longer than the interval. Both were heard. Neither is missing.
    clock.reset();
    clock.heard(1000000 + 60, 700, Period, 60);
    assert(!clock.missed(1000000 + 200, due));
    clock.heard(1000000 + Period + 60, 701, Period, 60);
    clock.heard(1000000 + 2 * Period + 60, 702, Period, 60);
    assert(!clock.missed(1000000 + 2 * Period + 20000, due));
    // Three in one pass, the middle one a slot late: the slot between was not heard.
    clock.heard(1000000 + 3 * Period + 60, 703, Period, 60);
    clock.heard(1000000 + 5 * Period + 60, 705, Period, 60);
    clock.heard(1000000 + 6 * Period + 60, 706, Period, 60);
    assert(clock.missed(1000000 + 6 * Period + 20000, due) && due == 1000000 + 4 * Period);
    assert(!clock.missed(1000000 + 6 * Period + 20000, due));
    // And the one after the last of them is judged when its own time comes.
    assert(clock.missed(1000000 + 7 * Period + 15000, due) && due == 1000000 + 7 * Period);
    // Gaps found in one pass are all kept, each where it was due, up to eight of them.
    clock.heard(1000000 + 10 * Period + 60, 710, Period, 60); // 708 and 709 were missing.
    clock.heard(1000000 + 12 * Period + 60, 712, Period, 60); // And 711.
    for (const unsigned slot : {8u, 9u, 11u}) assert(clock.missed(0, due) && due == 1000000 + slot * uint64_t(Period));
    assert(!clock.missed(1000000 + 12 * Period + 100, due));
    clock.heard(1000000 + 17 * Period + 60, 717, Period, 60); // 713 to 716.
    clock.heard(1000000 + 22 * Period + 60, 722, Period, 60); // 718 to 721.
    clock.heard(1000000 + 27 * Period + 60, 727, Period, 60); // 723 to 726: twelve in all, and the oldest four go.
    for (unsigned slot = 18; slot < 27; ++slot) {
        if (slot == 22) continue;
        assert(clock.missed(0, due) && due == 1000000 + slot * uint64_t(Period));
    }
    assert(!clock.missed(1000000 + 27 * Period + 100, due));
    static_assert(BeaconClock::Waiting == 8);
    // A new schedule lets go of what the old one still had waiting.
    clock.heard(1000000 + 30 * Period + 60, 730, Period, 60); // 728 and 729 wait.
    clock.heard(7000000000ull, 5, Period, 60);
    assert(!clock.missed(7000000000ull + 100, due));
    // So does a reset.
    clock.heard(7000000000ull + 3 * uint64_t(Period), 8, Period, 60);
    clock.reset();
    assert(!clock.missed(8000000000ull, due));

    // A beacon that carries no schedule is not taken, nor one stamped past its own slot.
    clock.reset();
    clock.heard(1000000, 10, 0, 0);
    clock.heard(1000000, 10, Period, Period);
    assert(!clock.missed(5000000, due));
    // After a reset nothing is due until a beacon is heard.
    clock.heard(1000000 + 50, 10, Period, 50);
    assert(clock.missed(1000000 + Period + 15000, due));
    clock.reset();
    assert(!clock.missed(1000000 + 9 * Period, due));
    // A beacon handed over sooner on this clock than it says it was late is placed at zero.
    clock.heard(300, 10, Period, 500);
    assert(clock.missed(Period + 15000, due) && due == Period);
}
