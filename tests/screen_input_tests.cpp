#include "warhog/device/screen_input.hpp"
#include <cassert>

using warhog::ScreenInput;

int main() {
    constexpr uint64_t boot = 9000000000ull;
    {
        ScreenInput handoff(boot);
        auto sample = [&](unsigned elapsed, bool valid, bool down, bool controlsVisible) {
            return handoff.sample(boot + elapsed, valid, down, 10, 20, controlsVisible);
        };
        // An already-held finger can be the first sample on the app screen.
        assert(!sample(0, true, true, true));
        assert(!sample(20, true, false, true));
        // A failed app frame can leave the boot terminal on the lit panel.
        assert(!sample(40, true, false, false));
        assert(!sample(60, false, false, false));
        assert(!sample(70, true, true, true));
        assert(!sample(80, true, false, true));
        assert(!sample(100, true, true, true));
        assert(sample(120, true, false, true));

        // A failed submission during a press invalidates that tap too.
        assert(!sample(140, true, true, true));
        assert(!sample(160, true, true, false));
        assert(!sample(180, true, false, true));

        // Missing an idle sample leaves the next fresh tap available.
        assert(!sample(200, false, false, true));
        assert(!sample(220, true, true, true));
        assert(sample(240, true, false, true));

        // The analyser can trigger during a press and replace the button under it.
        assert(!sample(260, true, true, true));
        handoff.cancelPendingTap();
        assert(!sample(280, true, true, true));
        assert(!sample(300, true, false, true));
        handoff.cancelPendingTap(); // No active contact to cancel.
        assert(!sample(320, true, true, true));
        assert(sample(340, true, false, true));
    }
    ScreenInput input(boot);
    auto touch = [&](uint64_t elapsed, bool valid, bool down, bool lit, int x = 10, int y = 20) {
        return input.sample(boot + elapsed, valid, down, x, y, lit);
    };
    assert(!input.idle(boot + 59999, 60));
    assert(!touch(60000, false, false, true));
    assert(input.idle(boot + 60000, 60));
    assert(!touch(60020, true, false, false));
    assert(input.idle(boot + 60020, 60));

    // Wake from a button, hold through a read error and release on that button.
    assert(!touch(61000, true, true, false));
    assert(!input.idle(boot + 61000, 60));
    assert(!touch(61040, false, false, true));
    assert(!touch(61080, true, true, true));
    assert(!touch(61120, true, false, true));
    assert(!touch(61200, true, true, true));
    assert(touch(61280, true, false, true));
    assert(input.x() == 10 && input.y() == 20);
    assert(!input.idle(boot + 121279, 60));
    assert(input.idle(boot + 121280, 60));
    assert(!input.idle(boot + 121280, 300));
    assert(input.idle(boot + 121280, 30));

    // Holding or dragging keeps the screen on. Neither creates a tap.
    assert(!touch(122000, true, true, false));
    assert(!touch(182000, true, true, true));
    assert(!input.idle(boot + 182000, 60));
    assert(!touch(182040, true, false, true));
    assert(!touch(183000, true, true, true));
    assert(!touch(183040, true, true, true, 10, 45));
    assert(!touch(183080, true, false, true));
    assert(!touch(184000, true, true, true));
    assert(!touch(185500, true, false, true));
    assert(!touch(186000, true, true, true));
    // An invalid report between two readings of the same finger cancels the
    // whole gesture. Its eventual release arms the next fresh tap.
    assert(!touch(186040, false, false, true));
    assert(!touch(186060, true, true, true));
    assert(!touch(186080, true, false, true));
    assert(!touch(186100, true, true, true));
    assert(touch(186120, true, false, true));

    // Lifting one of two fingers must not turn the remaining contact into a tap.
    for (unsigned initialContacts = 1; initialContacts <= 2; ++initialContacts) {
        ScreenInput gesture(boot);
        assert(!gesture.sample(boot, true, 0, 10, 20, true));
        assert(!gesture.sample(boot + 20, true, initialContacts, 10, 20, true));
        assert(!gesture.sample(boot + 40, true, 2, 10, 20, true));
        assert(!gesture.sample(boot + 60, true, 1, 10, 20, true));
        assert(!gesture.sample(boot + 80, true, 0, 10, 20, true));
        assert(!gesture.sample(boot + 100, true, 1, 10, 20, true));
        assert(gesture.sample(boot + 120, true, 0, 10, 20, true));
    }

    assert(!input.idle(boot + 7ull * 24 * 3600 * 1000, 0));

    // A Vision plot is worked by turning the handset. That keeps the display awake as a
    // touch does, and a resting gyro's drift does not.
    ScreenInput plot(boot);
    warhog::HandsetMotion motion;
    uint64_t at = boot;
    // Two minutes at rest, drifting half a degree a second in yaw and a tenth in incline.
    for (unsigned ms = 0; ms <= 120000; ms += 40, at += 40)
        assert(!motion.moved({true, 1, ms * 0.0005f, 30.f + ms * 0.0001f, at}));
    assert(plot.idle(boot + 60000, 60));
    // Then a turn of thirty degrees a second, seen within a quarter of a second.
    bool turned = false;
    for (unsigned ms = 0; ms <= 240 && !turned; ms += 40, at += 40)
        turned = motion.moved({true, 1, 60.f + ms * 0.03f, 42.f, at});
    assert(turned);
    plot.keepAwake(at);
    assert(!plot.idle(at + 59999, 60) && plot.idle(at + 60000, 60));
    // A tilt counts on its own, and each report starts the next measure from where it ended.
    assert(!motion.moved({true, 1, 67.f, 42.f, at + 40}));
    assert(motion.moved({true, 1, 67.f, 49.f, at + 600}));
    assert(!motion.moved({true, 1, 67.f, 53.f, at + 640}));
    // Yaw is compared the short way round.
    assert(!motion.moved({true, 1, 358.f, 53.f, at + 3000})); // the window lapsed: a new start
    assert(!motion.moved({true, 1, 2.f, 53.f, at + 3040}));
    assert(motion.moved({true, 1, 5.f, 53.f, at + 3080}));
    // A lost pose or a new IMU reference is a new start, however far the numbers jumped.
    assert(!motion.moved({false, 1, 95.f, 53.f, at + 3120}));
    assert(!motion.moved({true, 1, 95.f, 53.f, at + 3160}));
    assert(!motion.moved({true, 2, 0.f, 0.f, at + 3200}));
    assert(motion.moved({true, 2, 0.f, 8.f, at + 3240}));
    // At fixed yaw and tilt, translation counts only within one walking reference.
    assert(!motion.moved({true, 2, 0, 8, at + 3280, {3, 5, 0, 1}}));
    assert(!motion.moved({true, 2, 0, 8, at + 3320, {3, 5, 0, 1.4f}}));
    assert(motion.moved({true, 2, 0, 8, at + 3360, {3, 5, 0, 1.6f}}));
    assert(!motion.moved({true, 2, 0, 8, at + 3400, {4, 0, 0, 0}}));
}
