#include "warhog/walking_bearing.hpp"

#include <cassert>
#include <cmath>
#include <limits>

using warhog::signal::WalkingBearingFit;

namespace {
constexpr float Degrees = 57.2957795f;
bool near(float actual, float want) { return std::abs(actual - want) < 0.02f; }

// Two level passes at each height, handset held in the same orientation.
uint64_t volume(WalkingBearingFit& fit, float verticalGradient) {
    uint64_t ms = 1000;
    for (float z : {-1.0f, 1.0f})
        for (float r : {-2.0f, 0.0f, 2.0f})
            for (float f : {-3.0f, -1.0f, 1.0f, 3.0f}) {
                ms += 100;
                fit.observe(-65 + f * 2 - r + z * verticalGradient, ms, f, r, z, 90, 35);
            }
    return ms;
}
} // namespace

int main() {
    WalkingBearingFit fit;
    // Both signs of elevation, a horizontal azimuth crossing zero, and no turn.
    for (float vertical : {-3.0f, 0.0f, 3.0f}) {
        fit.reset();
        const auto ms = volume(fit, vertical);
        const auto bearing = fit.report(ms, 3, 2, 1);
        assert(bearing.walking && bearing.locked && bearing.hasElevation);
        assert(near(bearing.deg, 360 + std::atan2(-1.0f, 2.0f) * Degrees));
        assert(near(bearing.inclineDeg, std::atan2(vertical, std::sqrt(5.0f)) * Degrees));
        assert(near(bearing.peakDb(), -65 + 6 + 2 + std::abs(vertical)));
        assert(fit.lastReadingMs() == ms);
        assert(fit.report(ms + 500, 3, 2, 1).locked && !fit.report(ms + 30000, 3, 2, 1).valid);
    }

    // While walking a corner, the second handset heading reads a fixed 15 dB
    // higher. Each leg contributes its spatial slope independent of that offset.
    fit.reset();
    uint64_t ms = 100;
    for (int i = 0; i <= 6; ++i) {
        fit.observe(-75 + 2 * i, ++ms, i, 0, 0, 0, 20);
        assert(!fit.report(ms, i, 0, 0).locked);
    }
    for (int j = 0; j <= 6; ++j)
        fit.observe(-48 + j, ++ms, 6, j, 0, 90, 45);
    auto b = fit.report(ms, 6, 6, 0);
    assert(b.walking && b.locked && !b.hasElevation);
    assert(near(b.deg, std::atan2(1.0f, 2.0f) * Degrees));
    const uint64_t lastSupport = ms;
    // A lone observation at a new attitude tells us nothing about the path there.
    fit.observe(-30, ++ms, 6, 6, 0, 15, 75);
    assert(fit.report(ms, 6, 6, 0).locked && fit.lastReadingMs() == lastSupport);
    fit.observe(-5, ms - 1, 0, 0, 0, 0, 20); // An out-of-order burst.
    fit.observe(-5, ++ms, std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, 0);
    assert(near(fit.report(ms, 6, 6, 0).deg, b.deg));
    assert(!fit.report(ms + 1000, 6, 6, 3).valid); // Moved on without receiving new evidence.

    // A straight track, an inclined plane, and a turn in place do not determine
    // the horizontal gradient of a three-dimensional field.
    fit.reset();
    for (int i = 0; i < 16; ++i)
        fit.observe(-70 + i, ++ms, 0.5f * i, 0.5f * i, 0.1f * i, 0, 0);
    assert(!fit.report(ms, 7.5f, 7.5f, 1.5f).valid);
    fit.reset();
    for (int i = 0; i <= 4; ++i)
        for (int j = 0; j <= 4; ++j)
            fit.observe(-65 + 2 * j, ++ms, i, j, 0.75f * j, 5, 0);
    assert(!fit.report(ms, 4, 4, 3).valid);
    fit.reset();
    for (int i = 0; i < 360; i += 5)
        fit.observe(-65 + 5 * std::cos(i / Degrees), ++ms, 0, 0, 0, i, 0);
    assert(!fit.report(ms, 0, 0, 0).valid);

    // A change seen only at a change of heading has no walking bearing.
    fit.reset();
    for (int i = 0; i <= 6; ++i) fit.observe(-65, ++ms, i, 0, 0, 0, 0);
    for (int i = 0; i <= 6; ++i) fit.observe(-45, ++ms, 6, i, 0, 90, 0);
    assert(!fit.report(ms, 6, 6, 0).locked);

    // Small uncorrelated changes in level also fail to give a walking lock.
    fit.reset();
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 5; ++j)
            fit.observe(-60 + ((i + j) % 2 ? 3 : -3), ++ms, i, j, 0, 0, 0);
    assert(!fit.report(ms, 5, 4, 0).locked);
    // One deep fade after a gap in reception cannot establish a gradient on
    // an otherwise flat patch, even when it is far enough away to dominate least squares.
    fit.reset();
    for (float f : {-0.75f, 0.0f, 0.75f})
        for (int r = -2; r <= 2; ++r)
            fit.observe(-65, ++ms, f, r, 0, 0, 0);
    ms += 5000;
    fit.observe(-85, ms, 8, 0, 0, 0, 0);
    assert(!fit.report(ms, 8, 0, 0).locked);
    // At a later visit all of these positions now read the same level. Renewing
    // the places cannot carry the earlier walk's gradient past its time window.
    fit.reset();
    ms = volume(fit, 0);
    assert(fit.report(ms, 3, 2, 1).locked);
    ms += 24000;
    for (float z : {-1.0f, 1.0f})
        for (float r : {-2.0f, 0.0f, 2.0f})
            for (float f : {-3.0f, -1.0f, 1.0f, 3.0f})
                fit.observe(-65, ++ms, f, r, z, 90, 35);
    assert(!fit.report(ms + 6000, 3, 2, 1).locked);
    // Leaving the fitted area loses the lock. A return measured at a previously
    // untested attitude must wait for new within-attitude spatial evidence.
    fit.reset();
    ms = volume(fit, 0);
    assert(fit.report(ms, 3, 2, 1).locked);
    fit.observe(-40, ms += 6000, 20, 2, 1, 0, 0);
    assert(!fit.report(ms, 20, 2, 1).locked);
    fit.observe(-40, ms += 6000, 3, 2, 1, 15, 70);
    assert(!fit.report(ms, 3, 2, 1).locked);
    fit.observe(-61, ++ms, 3, 2, 1, 90, 35);
    assert(fit.report(ms, 3, 2, 1).locked);
    // Strong evidence for rising signal, vanishingly little for forward.
    // The broad right baseline constrains sideways error; the narrow forward
    // baseline still leaves the horizontal slope indistinguishable from zero.
    fit.reset();
    for (float z : {-1.0f, 1.0f})
        for (float r : {-4.0f, 0.0f, 4.0f})
            for (float f : {-0.9f, -0.3f, 0.3f, 0.9f})
                fit.observe(-65 + f * 0.4f + z * 5, ++ms, f, r, z, 0, 0);
    assert(!fit.report(ms, 0.9f, 4, 1).locked);
    fit.reset();
    assert(!fit.report(ms, 0, 0, 0).valid && fit.lastReadingMs() == 0);
}
