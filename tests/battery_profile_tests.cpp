#include "warhog/battery_profile.hpp"

#include <cassert>
#include <cstdint>
#include <cstdio>

using warhog::BatteryProfile;
using warhog::BatteryProfileBuilder;

namespace {

// A nonlinear synthetic 100-minute run. The pack dwells at 3790 mV for ten
// minutes, then falls rapidly through its last 200 mV. Starting at 4.08 V
// exercises ADC offset/under-load full voltages below nominal float voltage.
int trace(unsigned t)
{
    if (t <= 2400) return 4080 - 290 * static_cast<int>(t) / 2400;
    if (t <= 3000) return 3790;
    if (t <= 5400) return 3790 - 150 * static_cast<int>(t - 3000) / 2400;
    return 3640 - 240 * static_cast<int>(t - 5400) / 600;
}

BatteryProfile trained(bool noisy)
{
    BatteryProfileBuilder builder;
    for (unsigned t = 0; t <= 6000; t += 10) {
        int mv = trace(t);
        if (noisy) {
            mv += (t / 10) % 2 ? -3 : 3;
            if (t == 1200 || t == 2750 || t == 4600) mv -= 80;
        }
        assert(builder.add(100000 + t, static_cast<uint16_t>(mv)));
    }
    BatteryProfile profile;
    assert(builder.finish(profile));
    assert(profile.valid() && profile.durationSeconds == 6000);
    assert(profile.remainingMinutes(profile.fullMv) == 100);
    assert(profile.remainingMinutes(profile.endMv) == 0);
    assert(profile.remainingMinutes(profile.endMv + 1) == 1);
    assert(profile.remainingMinutes(profile.fullMv + 1) == -1);
    assert(profile.remainingMinutes(profile.endMv - 1) == -1);
    // Midpoint of the 40..50 minute plateau = approximately 55 min remaining.
    assert(profile.remainingMinutes(3790) >= 54 && profile.remainingMinutes(3790) <= 56);
    assert(profile.remainingMinutes(3640) >= 8 && profile.remainingMinutes(3640) <= 12);
    assert(profile.remainingMinutes(3520) >= 4 && profile.remainingMinutes(3520) <= 6);
    int previous = 0;
    for (unsigned mv = profile.endMv; mv <= profile.fullMv; ++mv) {
        int remaining = profile.remainingMinutes(static_cast<uint16_t>(mv));
        assert(remaining >= previous && remaining <= 100);
        previous = remaining;
    }
    return profile;
}

void rejection(const BatteryProfile &good)
{
    BatteryProfile kept = good;
    BatteryProfileBuilder partial;
    for (unsigned t = 0; t <= 5400; t += 10) assert(partial.add(t, trace(t)));
    assert(!partial.finish(kept) && kept.endMv == good.endMv);
    BatteryProfileBuilder spike = partial;
    assert(spike.add(5410, 3400) && !spike.finish(kept)); // One low outlier at stop.
    BatteryProfileBuilder incompleteStart;
    assert(incompleteStart.add(0, 4090));
    assert(incompleteStart.add(10, 3960));
    assert(!incompleteStart.add(20, 3955));

    BatteryProfileBuilder recharge;
    bool goodSample = true;
    for (unsigned t = 0; t <= 3000; t += 10) assert(recharge.add(t, trace(t)));
    for (unsigned t = 3010; t <= 3300 && goodSample; t += 10)
        goodSample = recharge.add(t, 3790 + (t - 3000) / 3);
    assert(!goodSample && !recharge.add(3310, 3700) && !recharge.finish(kept));

    BatteryProfileBuilder sparse;
    for (unsigned t = 0; t <= 6000; t += 30) assert(sparse.add(t, trace(t)));
    assert(!sparse.finish(kept));
    BatteryProfileBuilder tooFast;
    for (unsigned t = 0; t <= 300; t += 10) assert(tooFast.add(t, trace(t * 20)));
    assert(!tooFast.finish(kept));
    BatteryProfileBuilder step;
    for (unsigned t = 0; t <= 6000; t += 10) assert(step.add(t, t < 4500 ? 4080 : 3400));
    assert(!step.finish(kept));

    BatteryProfileBuilder missing = partial;
    assert(!missing.add(5446, 3600) && !missing.finish(kept));
    BatteryProfileBuilder repeated = partial;
    assert(!repeated.add(5400, 3640) && !repeated.finish(kept));
    BatteryProfileBuilder reversed = partial;
    assert(!reversed.add(4000, 3640) && !reversed.finish(kept));
    BatteryProfileBuilder invalid = partial;
    assert(!invalid.add(5410, 7000) && !invalid.finish(kept));
    BatteryProfileBuilder overflow;
    assert(overflow.add(UINT32_MAX - 1, 4120));
    assert(!overflow.add(0, 4100));
}

void briefLoadSag()
{
    // The same three low readings can fall inside a minute or across its boundary.
    for (unsigned start = 2710; start <= 2760; start += 10) {
        BatteryProfileBuilder builder;
        for (unsigned t = 0; t <= 6000; t += 10) {
            int mv = trace(t);
            if (t >= start && t < start + 30) mv -= 120;
            assert(builder.add(t, static_cast<uint16_t>(mv)));
        }
        BatteryProfile p;
        assert(builder.finish(p) && p.durationSeconds == 6000);
        assert(p.remainingMinutes(3790) >= 54 && p.remainingMinutes(3790) <= 56);
    }
}

void malformedProfiles(const BatteryProfile &good)
{
    BatteryProfile p;
    assert(!p.valid() && p.remainingMinutes(3790) == -1);
    p = good; p.durationSeconds = UINT32_MAX;
    assert(!p.valid());
    p = good; p.endMv = 3800;
    assert(!p.valid());
    p = good; p.fullMv = 3900;
    assert(!p.valid());
    p = good; p.crossingSeconds[5] = p.crossingSeconds[4];
    assert(!p.valid());
    p = good; p.crossingSeconds[6] = UINT32_MAX;
    assert(!p.valid() && p.remainingMinutes(3790) == -1);
    p = good; p.crossingSeconds[BatteryProfile::KnotCount - 1] = p.durationSeconds;
    assert(!p.valid());
}

void measuredCutoffs()
{
    // Exercise the whole supported end-voltage range, including its last
    // grid slot, with a prolonged low-voltage segment ending at each cutoff.
    constexpr uint16_t cutoffs[] = {2500, 3000, 3300, 3500, 3550};
    for (uint16_t end : cutoffs) {
        BatteryProfileBuilder builder;
        for (unsigned t = 0; t <= 7200; t += 10) {
            unsigned mv = t <= 3600 ? 4080 - (440 * t) / 3600
                                    : 3640 - ((3640 - end) * (t - 3600)) / 3600;
            if (t > 7160) mv = end;
            assert(builder.add(t, static_cast<uint16_t>(mv)));
        }
        BatteryProfile p;
        assert(builder.finish(p) && p.endMv == end);
        assert(p.remainingMinutes(end) == 0);
        assert(p.remainingMinutes(3640) >= 59 && p.remainingMinutes(3640) <= 61);
        int half = p.remainingMinutes((3640 + end) / 2);
        assert(half >= 29 && half <= 31);
    }
}

} // namespace

int main()
{
    const BatteryProfile p = trained(false);
    trained(true);
    briefLoadSag();
    rejection(p);
    malformedProfiles(p);
    measuredCutoffs();
    std::puts("Discharge profile contracts passed");
}
