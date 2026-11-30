#include "warhog/bearing_fit.hpp"

#include <cassert>
#include <cmath>
#include <initializer_list>
#include <limits>

using namespace warhog::signal;

namespace {
#include "bearing_fit_vectors.inc"

constexpr float Radians = 0.01745329252f;
// The level a turned unit reads: strongest toward the transmitter, weakest away from it.
float level(float yaw, float toward = 137, float mean = -60, float amplitude = 5) {
    return mean + amplitude * std::cos((yaw - toward) * Radians);
}
bool near(float value, float wanted, float within) {
    return std::abs(value - wanted) <= within;
}
bool nearTurn(float deg, float wanted, float within) {
    return std::abs(std::remainder(deg - wanted, 360.0f)) <= within;
}
// One reading every five degrees of a whole turn, a tenth of a second apart, from 1.0 s.
// The last arrives at 8.1 s.
constexpr uint64_t TurnEnd = 1000 + 71 * 100;
template <typename Level>
void turn(BearingFit& fit, Level&& at) {
    for (unsigned i = 0; i < 72; ++i) fit.observe(at(float(i * 5)), 1000 + i * 100, float(i * 5), 20);
}
// A sweep read off a list of levels, one for each five degrees, two tenths of a second apart.
void turn(BearingFit& fit, std::initializer_list<int> levels) {
    unsigned i = 0;
    for (const int db : levels) {
        fit.observe(float(db), 1000 + i * 200, float(i * 5), 20);
        ++i;
    }
    assert(i == 72);
}
} // namespace

int main() {
    static BearingFit fit; // As firmware holds it: off the stack.
    // Nothing read, nothing said.
    Bearing b = fit.report(1000);
    assert(!b.valid && !b.locked && !b.bins && !b.arcDeg && b.sigmaDeg == 180);

    // A whole turn past a transmitter at 137 degrees. Every reading bears on the answer,
    // which is the heading the fitted curve is highest at, with the level expected there.
    turn(fit, [](float yaw) { return level(yaw); });
    b = fit.report(TurnEnd);
    assert(b.valid && b.locked && b.bins == 72 && b.arcDeg == 355);
    assert(nearTurn(b.deg, 137, 0.01f) && near(b.meanDb, -60, 0.01f) && near(b.swingDb, 10, 0.01f));
    assert(near(b.peakDb(), -55, 0.01f) && b.inclineDeg == 20);
    // With nothing to disturb it the spread is the floor: what no sweep can show.
    assert(near(b.sigmaDeg, BearingFit::FloorDeg, 0.01f) && BearingFit::FloorDeg == 10.0f);
    // The readings count in full for fifteen seconds and are gone at thirty. Time alone
    // takes the lock away once too little of the turn is left, and then the fit itself.
    assert(fit.report(TurnEnd + 22000).locked && fit.report(TurnEnd + 22000).bins == 72);
    b = fit.report(1000 + 31000);
    assert(b.locked && b.bins == 61 && b.arcDeg == 300 && nearTurn(b.deg, 137, 0.01f));
    b = fit.report(TurnEnd + 26000);
    assert(b.valid && !b.locked && b.bins == 40 && b.arcDeg == 195);
    b = fit.report(TurnEnd + 38000);
    assert(!b.valid && !b.locked && !b.bins);
    // A reading dated after the look is not yet part of it.
    assert(!fit.report(999).bins && fit.report(1000).bins == 1);
    fit.reset();
    assert(!fit.report(TurnEnd).bins);

    // How much of the circle it takes. Under 90 degrees there is no fit. From there the
    // fit is made and shown to nobody as a bearing until 210 degrees have been turned
    // through: on the side that faces the transmitter the level is nearly flat, and the
    // fall toward the operator's own shadow is what fixes the heading.
    for (const int last : {85, 90, 205, 210}) {
        fit.reset();
        for (int yaw = 0; yaw <= last; yaw += 5) fit.observe(level(float(yaw), 100), 1000 + yaw * 20, float(yaw), 20);
        b = fit.report(1000 + last * 20);
        assert(b.arcDeg == last && b.bins == last / 5 + 1);
        assert(b.valid == (last >= 90) && b.locked == (last >= 210));
        if (b.valid) assert(nearTurn(b.deg, 100, 0.05f));
    }
    static_assert(BearingFit::FitArcDeg == 90 && BearingFit::LockArcDeg == 210);

    // A level that does not move with the heading points nowhere. The top of the fitted
    // curve must stand two dB over its bottom.
    for (const float amplitude : {0.0f, 0.9f, 1.1f}) {
        fit.reset();
        turn(fit, [&](float yaw) { return level(yaw, 137, -60, amplitude); });
        b = fit.report(TurnEnd);
        assert(b.valid && near(b.swingDb, 2 * amplitude, 0.01f) && b.locked == (amplitude > 1));
    }
    // Twelve headings are the fewest that lock.
    for (const bool lessOne : {false, true}) {
        fit.reset();
        for (unsigned i = 0; i < 12; ++i)
            if (!lessOne || i != 4) fit.observe(level(float(i * 30)), 1000 + i * 100, float(i * 30), 20);
        b = fit.report(2100);
        assert(b.valid && b.bins == (lessOne ? 11u : 12u) && b.locked == !lessOne && nearTurn(b.deg, 137, 0.05f));
    }

    // One reading 20 dB under the rest, as the board reported three beacons in 1,861. Left
    // as it is it would turn the bearing six degrees. A bin that lies far under the curve
    // is drawn up to it, and the bearing moves two.
    fit.reset();
    turn(fit, [](float yaw) { return level(yaw) - (yaw == 45 ? 20.0f : 0.0f); });
    b = fit.report(TurnEnd);
    assert(b.locked && nearTurn(b.deg, 139.1f, 0.1f) && near(b.sigmaDeg, 10.24f, 0.05f));
    // Within a heading that has readings already, one that falls far under their mean
    // counts as eight dB under it.
    fit.reset();
    for (unsigned i = 0; i < 72; ++i) {
        fit.observe(level(float(i * 5)), 1000 + i * 100, float(i * 5), 20);
        fit.observe(level(float(i * 5)) - (i == 9 ? 30.0f : 0.0f), 1050 + i * 100, float(i * 5) + 1, 20);
    }
    b = fit.report(TurnEnd + 50);
    assert(b.locked && nearTurn(b.deg, 137, 0.6f) && !nearTurn(b.deg, 137, 0.05f));

    // Readings at one heading share a mean while they keep coming. A heading come back to
    // after ten seconds reads what it reads now.
    fit.reset();
    turn(fit, [](float yaw) { return level(yaw, 137, -60, 3); });
    for (unsigned i = 0; i < 72; ++i)
        fit.observe(level(float(i * 5), 317, -60, 3), TurnEnd + 100 + i * 100, float(i * 5), 20);
    b = fit.report(2 * TurnEnd);
    // Seven seconds apart: every heading holds both passes, which cancel. No bearing.
    assert(b.valid && !b.locked && b.swingDb < 0.01f);
    fit.reset();
    turn(fit, [](float yaw) { return level(yaw, 137); });
    for (unsigned i = 0; i < 72; ++i) fit.observe(level(float(i * 5), 317), 12000 + i * 100, float(i * 5), 20);
    b = fit.report(12000 + 71 * 100);
    // Eleven seconds apart: the second pass stands alone.
    assert(b.locked && nearTurn(b.deg, 317, 0.01f) && near(b.swingDb, 10, 0.01f));
    static_assert(BearingFit::VisitMs == 10000);
    // Exactly ten seconds on is still the same visit.
    fit.reset();
    for (unsigned i = 0; i < 72; ++i) {
        fit.observe(-60, 1000 + i * 10, float(i * 5), 20);
        fit.observe(i < 36 ? -50.0f : -60.0f, 11000 + i * 10, float(i * 5), 20);
    }
    assert(near(fit.report(11710).meanDb, -57.5f, 0.01f));

    // The incline given with a bearing is that of the readings nearest it.
    fit.reset();
    for (unsigned i = 0; i < 72; ++i)
        fit.observe(level(float(i * 5)), 1000 + i * 100, float(i * 5), i * 5 < 180 ? 12.4f : 71.6f);
    assert(fit.report(TurnEnd).inclineDeg == 12);
    fit.reset();
    for (unsigned i = 0; i < 72; ++i)
        fit.observe(level(float(i * 5), 250), 1000 + i * 100, float(i * 5), i * 5 < 180 ? 12.4f : 71.6f);
    assert(fit.report(TurnEnd).inclineDeg == 72);

    // A beacon that was due and not heard. For a network heard far above the level at which
    // beacons stop decoding it was lost to a collision, and says nothing of the heading.
    const auto withMisses = [&](float mean, bool misses) {
        fit.reset();
        for (unsigned i = 0; i < 72; ++i) {
            const float yaw = float(i * 5);
            if (misses && yaw >= 250 && yaw <= 330)
                for (unsigned k = 0; k < 3; ++k) fit.miss(1000 + i * 100 + k, yaw);
            fit.observe(level(yaw, 137, mean, 3), 1005 + i * 100, yaw, 20);
        }
        return fit.report(TurnEnd + 5);
    };
    assert(nearTurn(withMisses(-60, true).deg, 137, 0.01f) && near(withMisses(-60, true).swingDb, 6, 0.01f));
    assert(nearTurn(withMisses(-88, false).deg, 137, 0.01f));
    // For one heard near that level, the headings that lost beacons were weaker than the
    // beacons that did get through there say. The bearing leans away from them.
    b = withMisses(-88, true);
    assert(b.locked && nearTurn(b.deg, 125.2f, 0.1f) && near(b.swingDb, 9.26f, 0.05f) && near(b.meanDb, -89.0f, 0.05f));
    static_assert(BearingFit::MissedDbm == -95.0f && BearingFit::MissedWithinDb == 14.0f);
    // The level a missing beacon is counted at follows the receiver. One that went missing
    // was no stronger than the beacons heard at its heading: counted at -89, these say
    // nothing the beacons heard there at -89 to -91 have not said.
    fit.setMissedLevel(-93);
    b = withMisses(-88, true);
    assert(nearTurn(b.deg, 128.3f, 0.1f) && near(b.swingDb, 7.75f, 0.05f));
    fit.setMissedLevel(-89);
    b = withMisses(-88, true);
    assert(nearTurn(b.deg, 137, 0.01f) && near(b.swingDb, 6, 0.01f) && near(b.meanDb, -88, 0.01f));
    // A network at -80 is within fourteen dB of that level and not of -95. A reset keeps the level.
    assert(nearTurn(withMisses(-80, true).deg, 123.0f, 0.1f));
    fit.setMissedLevel(BearingFit::MissedDbm);
    assert(nearTurn(withMisses(-80, true).deg, 137, 0.01f));
    // A stretch of the turn in which nothing at all was heard still counts as read.
    fit.reset();
    for (unsigned i = 0; i < 72; ++i) {
        const float yaw = float(i * 5);
        if (yaw >= 270 && yaw <= 300) {
            fit.miss(1000 + i * 100, yaw);
            fit.miss(1001 + i * 100, yaw);
        } else fit.observe(level(yaw, 137, -88, 3), 1000 + i * 100, yaw, 20);
    }
    b = fit.report(TurnEnd);
    assert(b.bins == 72 && b.locked && nearTurn(b.deg, 127.0f, 0.1f));
    // Missed beacons alone are no sweep.
    fit.reset();
    for (unsigned i = 0; i < 72; ++i) fit.miss(1000 + i * 100, float(i * 5));
    assert(!fit.report(TurnEnd).valid && !fit.report(TurnEnd).bins);
    // One found missing is dated when it was due. That can lie behind the newest reading
    // of its heading, and does not make the heading any older.
    fit.reset();
    turn(fit, [](float yaw) { return level(yaw); });
    fit.miss(900, 0);
    assert(fit.report(1000 + 29999).bins == 72 && fit.report(1000 + 30000).bins == 71);

    // A lock is given at a spread of seventeen degrees or less, and one that stands is
    // kept to twenty-one and a half: a bearing that hovers about the limit does not flicker.
    fit.reset();
    turn(fit, {-61, -60, -63, -59, -62, -54, -59, -58, -58, -62, -59, -60, -59, -61, -65, -63, -60, -58,
               -57, -61, -60, -62, -58, -59, -58, -57, -57, -55, -59, -58, -53, -55, -52, -55, -60, -57,
               -58, -61, -52, -58, -50, -69, -58, -57, -60, -59, -60, -59, -62, -63, -61, -56, -60, -62,
               -61, -65, -60, -62, -59, -59, -58, -61, -64, -63, -60, -59, -58, -61, -60, -62, -64, -60});
    const uint64_t slowEnd = 1000 + 71 * 200;
    b = fit.fit(slowEnd, false);
    assert(b.valid && !b.locked && near(b.sigmaDeg, 18.97f, 0.05f));
    assert(fit.fit(slowEnd, true).locked);
    static_assert(BearingFit::LockSigmaDeg == 17.0f && BearingFit::HoldSigmaDeg == 21.5f);
    // Only a reading gives a lock. Here the sweep's last reading left the spread over the
    // limit, and eight seconds on, with the early headings fading, the fit alone would
    // pass. Nothing has been heard since, so no bearing is shown.
    fit.reset();
    turn(fit, {-52, -62, -61, -59, -62, -63, -66, -57, -59, -61, -51, -57, -61, -60, -62, -60, -60, -66,
               -58, -57, -58, -59, -55, -59, -51, -54, -62, -62, -59, -65, -53, -56, -54, -58, -62, -59,
               -58, -58, -56, -53, -59, -60, -58, -58, -60, -60, -59, -67, -60, -67, -58, -69, -62, -65,
               -66, -64, -60, -67, -66, -66, -61, -66, -66, -64, -58, -63, -61, -63, -62, -63, -62, -67});
    assert(!fit.report(slowEnd).locked);
    assert(fit.fit(22200, false).locked && !fit.report(22200).locked);
    // The next reading gives it.
    fit.observe(-67, 22200, 355, 20);
    assert(fit.report(22200).locked);
    // The one after leaves the spread at twenty degrees. The lock stands, where the same
    // sweep without one would not be given it.
    fit.observe(-50, 22300, 5, 20);
    b = fit.report(22300);
    assert(b.locked && near(b.sigmaDeg, 19.79f, 0.05f) && !fit.fit(22300, false).locked);
    // Past twenty-one and a half a lock is not kept either.
    fit.reset();
    turn(fit, {-65, -60, -56, -55, -56, -61, -59, -61, -65, -62, -56, -59, -61, -64, -60, -61, -59, -57,
               -68, -59, -64, -62, -63, -54, -55, -56, -61, -64, -60, -57, -58, -55, -60, -51, -56, -50,
               -58, -60, -62, -56, -55, -59, -58, -61, -61, -61, -68, -64, -60, -60, -56, -58, -59, -61,
               -70, -61, -65, -60, -63, -63, -64, -63, -70, -68, -57, -60, -64, -63, -63, -49, -60, -62});
    b = fit.fit(slowEnd, true);
    assert(b.valid && !b.locked && near(b.sigmaDeg, 32.3f, 0.05f) && b.swingDb > BearingFit::LockSwingDb);

    // A heading's count stops at 255 readings, and its mean stands.
    fit.reset();
    turn(fit, [](float yaw) { return level(yaw); });
    for (unsigned k = 0; k < 300; ++k) fit.observe(level(45), TurnEnd + 100 + k, 45, 20);
    b = fit.report(TurnEnd + 400);
    assert(b.bins == 72 && b.locked && nearTurn(b.deg, 137, 0.01f) && near(b.meanDb, -60, 0.01f));
    // Five headings are no fit, however far apart they stand. Six are.
    fit.reset();
    for (unsigned i = 0; i < 5; ++i) fit.observe(level(float(i * 30), 60), 1000 + i * 100, float(i * 30), 20);
    b = fit.report(1400);
    assert(!b.valid && b.bins == 5 && b.arcDeg == 120);
    fit.observe(-58, 1500, 15, 20);
    assert(fit.report(1500).valid && fit.report(1500).bins == 6);
    static_assert(BearingFit::FitBins == 6);

    // A reading is fitted at the next report and not as it arrives: a fit costs the board
    // some four milliseconds. So the lock is settled by the reports. One that follows a
    // reading may give it, and one that follows none can only keep it or lose it.
    fit.reset();
    turn(fit, [](float yaw) { return level(yaw); });
    assert(fit.fit(TurnEnd, false).locked); // The sweep would lock, and nobody has looked yet.
    assert(fit.report(TurnEnd).locked && fit.report(TurnEnd + 1000).locked);
    // Twenty-six seconds on too little arc is left, and the lock goes.
    assert(!fit.report(TurnEnd + 26000).locked);
    // One reading at a heading that is still held does not bring the arc back.
    fit.observe(level(355), TurnEnd + 26100, 355, 20);
    assert(!fit.report(TurnEnd + 26100).locked && fit.report(TurnEnd + 26100).arcDeg == 190);
    // A second turn does, at the first report after its readings.
    for (unsigned i = 0; i < 72; ++i) fit.observe(level(float(i * 5)), TurnEnd + 26200 + i * 100, float(i * 5), 20);
    assert(fit.report(TurnEnd + 26200 + 71 * 100).locked);

    // A lock lost without a reading does not come back without one. Here a faint network
    // locks on the headings that lost beacons. The level a missing beacon counts at is
    // then moved up and back, which changes the fit with nothing heard.
    fit.reset();
    for (unsigned i = 0; i < 72; ++i) {
        const float yaw = float(i * 5);
        if (yaw >= 250 && yaw <= 330)
            for (unsigned k = 0; k < 3; ++k) fit.miss(1000 + i * 100 + k, yaw);
        fit.observe(level(yaw, 137, -88, 0.6f), 1005 + i * 100, yaw, 20);
    }
    assert(fit.report(TurnEnd + 5).locked);
    fit.setMissedLevel(-89);
    assert(!fit.report(TurnEnd + 5).locked && fit.report(TurnEnd + 5).swingDb < BearingFit::LockSwingDb);
    fit.setMissedLevel(BearingFit::MissedDbm);
    assert(fit.fit(TurnEnd + 5, false).locked && !fit.report(TurnEnd + 5).locked);
    fit.observe(level(355, 137, -88, 0.6f), TurnEnd + 105, 355, 20);
    assert(fit.report(TurnEnd + 105).locked);

    // A reading that is no number is not taken.
    fit.reset();
    fit.observe(std::numeric_limits<float>::quiet_NaN(), 1000, 0, 20);
    fit.observe(-60, 1000, std::numeric_limits<float>::infinity(), 20);
    fit.miss(1000, std::numeric_limits<float>::quiet_NaN());
    assert(!fit.report(1000).bins);
    // Headings wrap, and a heading of 357.5 degrees and up belongs with zero.
    fit.observe(-60, 1000, -2.4f, 20);
    fit.observe(-60, 1001, 357.6f, 20);
    fit.observe(-60, 1002, 722.4f, 20);
    assert(fit.report(1002).bins == 1);
    fit.observe(-60, 1003, 357.4f, 20);
    assert(fit.report(1003).bins == 2);
    // The clock's low 32 bits are kept. A sweep across their wrap is one sweep.
    fit.reset();
    const uint64_t wrap = (uint64_t(1) << 32) - 3000;
    for (unsigned i = 0; i < 72; ++i) fit.observe(level(float(i * 5)), wrap + i * 100, float(i * 5), 20);
    b = fit.report(wrap + 7100);
    assert(b.locked && b.bins == 72 && nearTurn(b.deg, 137, 0.01f));

    // The Python reference, reading for reading: three sweeps from the model and what
    // tools/vision_model/bearing.py reports of each, every two seconds.
    unsigned look = 0, locked = 0;
    for (const FitStep& step : fitSteps) {
        if (step.kind == 'R') fit.reset();
        else if (step.kind == 'O') fit.observe(step.level, step.ms, step.yaw, step.incline);
        else if (step.kind == 'M') fit.miss(step.ms, step.yaw);
        else {
            assert(look < sizeof(fitLooks) / sizeof(fitLooks[0]));
            const FitLook& want = fitLooks[look++];
            b = fit.report(step.ms);
            assert(b.valid == want.valid && b.locked == want.locked && b.bins == want.bins && b.arcDeg == want.arc);
            if (!want.valid) continue;
            assert(nearTurn(b.deg, want.deg, 0.05f) && near(b.sigmaDeg, want.sigma, 0.05f));
            assert(near(b.meanDb, want.mean, 0.01f) && near(b.swingDb, want.swing, 0.01f) && b.inclineDeg == want.incline);
            locked += b.locked;
        }
    }
    assert(look == sizeof(fitLooks) / sizeof(fitLooks[0]) && look == 35 && locked == 12);
}
