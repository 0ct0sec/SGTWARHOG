#include "screen_input.hpp"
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
    assert(!touch(186040, false, false, true));
    assert(!touch(186080, true, false, true));

    assert(!input.idle(boot + 7ull * 24 * 3600 * 1000, 0));
}
