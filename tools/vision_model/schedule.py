"""Which beacons were due and not heard: the firmware's BeaconClock (analyser/main/vision/beacon_clock.hpp)
in Python, where its rule was tried on the model's sweeps first.

Every beacon carries the access point's own clock and the interval between beacons, so
each has a place in a numbered row of slots and says how far into its slot it was stamped.
The time it was handed over, less that lateness, is when a beacon sent on the dot would
have been handed over, and the slots after it stand one interval apart from there.

BOARD (output/precision-1130/probe-ch7.log, probe-ch36.log): that mark held within 0.1 ms
from one beacon to the next. An access point held a beacon back by up to 7.5 ms on a busy
2.4 GHz channel, 4 ms at the 99th in a hundred, and 0.3 ms on a quiet 5 GHz one.

BOARD (output/precision-1130/turn-1.log): the instrument's loop took about 112 ms a pass
while the unit was turned, longer than the 102.4 ms between beacons, so every second or so
two beacons were taken in one pass. The first version of this rule kept only the next slot
to judge, and counted the first of such a pair missing when the second was heard: 27 of
28 it counted in that capture had been heard. The slots between two beacons heard are now
worked out as each is heard.
"""
from __future__ import annotations

GUARD_US = 15000        # A beacon is not missing until this long after its slot.
QUIET_US = 5000000      # With none heard for this long, the network has gone quiet.
BACKLOG = 4             # Slots back that can still be placed against the pose history.
RESYNC = 600            # A jump of more slots than this is a new schedule.
WAITING = 8             # Missing beacons kept until they are asked for.


class BeaconClock:
    def __init__(self):
        self.reset()

    def reset(self) -> None:
        self.have = False
        self.period = self.index = self.next = 0
        self.slot_us = self.heard_us = 0
        self.waiting = []       # Slots found missing between two beacons heard: when each was due.

    def heard(self, us: int, index: int, period_us: int, late_us: int) -> None:
        """A beacon handed over at us, in slot index, stamped late_us into its slot."""
        if not period_us or late_us >= period_us:
            return
        slot_us = max(0, us - late_us)
        # The same slot heard twice is the same schedule: what was counted stays counted.
        follows = self.have and period_us == self.period and self.index <= index <= self.index + RESYNC
        if not follows:
            # A schedule starts here, and nothing is known to be missing from it.
            self.waiting.clear()
            self.next = index + 1
        elif self.next < index:
            # The slots from the next one to judge up to this one were not heard, and will
            # not come now. The oldest of them are past placing.
            for missing in range(max(self.next, index - BACKLOG), index):
                if len(self.waiting) == WAITING:
                    self.waiting.pop(0)
                self.waiting.append(max(0, slot_us - (index - missing) * period_us))
        # Whatever was judged, this slot was heard, and the next to judge lies after it.
        self.next = max(self.next, index + 1)
        self.have = True
        self.period = period_us
        self.index = index
        self.slot_us = slot_us
        self.heard_us = us

    def missed(self, now_us: int):
        """When the next beacon that was due and not heard was due, oldest first. None when
        there is none yet. Call until it says so."""
        if self.waiting:
            return self.waiting.pop(0)
        if not self.have:
            return None
        due = self.slot_us + (self.next - self.index) * self.period
        if due > self.heard_us + QUIET_US or now_us < due + GUARD_US:
            return None
        self.next += 1
        return due
