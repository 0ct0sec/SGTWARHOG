/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "readings.hpp"
#include <cassert>
#include <iostream>

using fpv::levelDbfs;
using fpv::syncShare;

int main() {
    // The share of captured lines the receiver placed by their own sync pulse. A locked
    // picture gives some 8,800 lines a second, and under 400 is too few to say.
    assert(syncShare(0, 0) == -1 && syncShare(fpv::MinLines - 1, 0) == -1 && syncShare(0, fpv::MinLines - 1) == -1);
    assert(syncShare(fpv::MinLines, 0) == 100 && syncShare(0, fpv::MinLines) == 0);
    assert(syncShare(200, 200) == 50 && syncShare(300, 100) == 75);
    // Rounded down: 100 is a second with no line placed by count.
    assert(syncShare(8776, 0) == 100 && syncShare(8775, 1) == 99 && syncShare(8690, 86) == 99);
    assert(syncShare(1, 8775) == 0 && syncShare(88, 8688) == 1);
    // Totals of a long session do not overflow the share.
    assert(syncShare(4000000000u, 4000000000u) == 50 && syncShare(4294967295u, 0) == 100);

    // A level check's largest |I| + |Q| as a carrier's level under the converter's full
    // scale. Each rail is 511, so a carrier at full scale reads 723 where I and Q are equal.
    assert(levelDbfs(723) == 0 && levelDbfs(1022) == 3 && levelDbfs(511) == -3);
    assert(levelDbfs(72) == -20 && levelDbfs(229) == -10 && levelDbfs(7) == -40 && levelDbfs(1) == -57);
    // Nothing at all has a floor, and a larger sample never reads lower.
    assert(levelDbfs(0) == -60);
    for (unsigned peak = 1; peak <= 1022; ++peak) {
        assert(levelDbfs(peak) >= levelDbfs(peak - 1) && levelDbfs(peak) - levelDbfs(peak - 1) <= 7);
        assert(levelDbfs(peak) >= -57 && levelDbfs(peak) <= 3);
    }

    // The page's readings, turn by turn. Before the receiver has listened there is neither.
    using fpv::Readings;
    constexpr unsigned E3 = 34, F4 = 11;
    // The share is of a second. The receiver checks its level every 0.15 s once it no
    // longer clips, so 0.2 s after a tune the last check was made at the settled gain.
    static_assert(Readings::ReadingMs == 1000 && Readings::SettleMs == 200);
    {
        Readings r;
        assert(r.sync() == -1 && !r.level());
        // A picture on E3: 8,500 lines a second by their own pulse and 300 by count, the
        // level 3 dB under full scale at gain 30. The page turns every 20 ms.
        uint32_t now = 5000, synced = 0, flown = 0;
        const auto turn = [&](unsigned channel, bool searching, unsigned gain, unsigned peak, bool lines) {
            now += 20;
            if (lines) {
                synced += 170;
                flown += 6;
            }
            r.update(now, channel, searching, synced, flown, gain, peak);
        };
        r.update(now, E3, false, 0, 0, 50, 1022);
        assert(r.sync() == -1 && !r.level());
        // The level waits for the gain to settle: the first checks on a channel are taken
        // at the starting gain, against the rails.
        for (unsigned ms = 20; ms < Readings::SettleMs; ms += 20) {
            turn(E3, false, ms < 60 ? 50 : 30, ms < 60 ? 1022 : 511, true);
            assert(!r.level() && r.sync() == -1);
        }
        turn(E3, false, 30, 511, true);
        assert(r.level() && r.dbfs() == -3 && r.gain() == 30 && r.sync() == -1);
        // It holds until the share is due, whatever the checks between read.
        for (unsigned ms = Readings::SettleMs + 20; ms < Readings::ReadingMs; ms += 20) {
            turn(E3, false, 28, 400, true);
            assert(r.dbfs() == -3 && r.gain() == 30 && r.sync() == -1);
        }
        // The share is of the second since the tune, and the level is read with it.
        turn(E3, false, 28, 400, true);
        assert(r.sync() == 96 && r.dbfs() == -5 && r.gain() == 28);
        // After that both are read once a second, from that second's lines alone.
        for (unsigned ms = 20; ms < Readings::ReadingMs; ms += 20) {
            now += 20;
            synced += 100;
            flown += 100;
            r.update(now, E3, false, synced, flown, 26, 229);
            assert(r.sync() == 96 && r.dbfs() == -5 && r.gain() == 28);
        }
        now += 20;
        synced += 100;
        flown += 100;
        r.update(now, E3, false, synced, flown, 26, 229);
        assert(r.sync() == 50 && r.dbfs() == -10 && r.gain() == 26);

        // A tune puts both away at once: they were E3's. The page can see the new channel
        // a turn before the receiver starts its counts again, and takes nothing from them.
        turn(F4, false, 26, 229, true);
        assert(r.sync() == -1 && !r.level());
        // Nothing on F4. The decoder's totals started again at the tune.
        synced = flown = 0;
        for (unsigned ms = 20; ms < Readings::SettleMs; ms += 20) {
            turn(F4, false, 50, 8, false);
            assert(!r.level() && r.sync() == -1);
        }
        turn(F4, false, 50, 8, false);
        assert(r.level() && r.dbfs() == -39 && r.gain() == 50 && r.sync() == -1);
        for (unsigned ms = Readings::SettleMs + 20; ms <= Readings::ReadingMs; ms += 20) turn(F4, false, 50, 7, false);
        assert(r.sync() == -1 && r.dbfs() == -40);

        // Back on E3 the share is of E3's lines since this tune: the totals are below
        // the ones the page last saw there, and F4's zeros are not taken from them.
        turn(E3, false, 50, 1022, true);
        synced = flown = 0;
        for (unsigned ms = 20; ms <= Readings::ReadingMs; ms += 20) {
            assert(r.sync() == -1);
            turn(E3, false, 30, 511, true);
        }
        assert(r.sync() == 96 && r.level() && r.dbfs() == -3);
        // The receiver tunes to the channel it is on a second time after a capture it
        // missed. Its totals fall, and the share is of what it has counted since.
        synced = 4000;
        flown = 4000;
        for (unsigned ms = 20; ms <= Readings::ReadingMs; ms += 20) {
            now += 20;
            r.update(now, E3, false, synced, flown, 30, 511);
        }
        assert(r.sync() == 50);
    }
    {
        // Two transmitters. E3's picture has been up a second and a half when the page is
        // tuned to F4, whose picture is as good. F4's share is of F4's lines since the
        // tune. Nothing is taken from them: not E3's totals at its last reading and not
        // the totals the page saw in the turn of the tune, both of which F4's pass within
        // its second.
        Readings r;
        uint32_t now = 0;
        r.update(now, E3, false, 0, 0, 50, 1022);
        for (now = 20; now <= 1500; now += 20) r.update(now, E3, false, now * 4, now / 8, 30, 511);
        assert(r.sync() == 96);
        r.update(now, F4, false, now * 4, now / 8, 30, 511);
        assert(r.sync() == -1 && !r.level());
        for (uint32_t ms = 20; ms <= Readings::ReadingMs; ms += 20) r.update(now + ms, F4, false, ms * 9, ms / 2, 30, 511);
        assert(r.sync() == 94 && r.level());
    }
    {
        // A search stays on a channel that locked for 0.7 s: long enough for a level and
        // too short for a share. Stopped there, the share comes when its second is up,
        // and while the search runs there is none whatever it stays on.
        Readings r;
        uint32_t now = 0;
        r.update(now, E3, true, 0, 0, 50, 1022);
        for (now = 20; now <= 700; now += 20) r.update(now, E3, true, now * 9, 0, 34, 600);
        assert(r.level() && r.dbfs() == -2 && r.gain() == 34 && r.sync() == -1);
        Readings stopped = r;
        for (uint32_t at = now; at <= 1000; at += 20) stopped.update(at, E3, false, at * 9, 0, 34, 600);
        assert(stopped.sync() == 100);
        for (; now <= 1000; now += 20) r.update(now, E3, true, now * 9, 0, 34, 600);
        assert(r.sync() == -1 && r.level());
        // Each frequency it moves to starts both again.
        r.update(now, F4, true, 0, 0, 50, 8);
        assert(!r.level() && r.sync() == -1);
    }
    {
        // The millisecond clock wraps after 49 days. A reading that spans the wrap is taken.
        Readings r;
        uint32_t now = 0xFFFFFE00u;
        r.update(now, E3, false, 0, 0, 50, 8);
        for (unsigned ms = 20; ms <= Readings::ReadingMs; ms += 20) r.update(now + ms, E3, false, ms * 9, ms, 40, 72);
        assert(r.level() && r.dbfs() == -20 && r.sync() == 90);
    }
    std::cout << "fpv readings tests passed\n";
}
