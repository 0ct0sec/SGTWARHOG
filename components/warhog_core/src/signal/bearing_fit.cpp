#include "warhog/bearing_fit.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::signal {
namespace {
constexpr float Degrees = 57.29577951308232f;

// The cosine of every fifth degree from 0 to 90. The rest of the circle follows from it,
// so the table lives in flash and nothing is worked out at start.
constexpr float Quarter[] = {1.0f,         0.996194698f, 0.984807753f, 0.965925826f, 0.939692621f,
                             0.906307787f, 0.866025404f, 0.819152044f, 0.766044443f, 0.707106781f,
                             0.642787610f, 0.573576436f, 0.5f,         0.422618262f, 0.342020143f,
                             0.258819045f, 0.173648178f, 0.0871557427f, 0.0f};
static_assert(BearingFit::Bins == 72 && sizeof(Quarter) / sizeof(Quarter[0]) == 19);
constexpr float cosine(unsigned bin) {
    bin %= 72;
    if (bin > 36) bin = 72 - bin;
    return bin <= 18 ? Quarter[bin] : -Quarter[36 - bin];
}
constexpr float sine(unsigned bin) { return cosine(bin + 54); }
static_assert(cosine(0) == 1 && cosine(18) == 0 && cosine(36) == -1 && cosine(54) == 0 && cosine(71) == Quarter[1]);
static_assert(sine(0) == 0 && sine(18) == 1 && sine(36) == 0 && sine(54) == -1 && sine(6) == 0.5f);

float wrapped(float deg) {
    float yaw = std::fmod(deg, 360.0f);
    if (yaw < 0) yaw += 360.0f;
    return yaw < 360.0f ? yaw : 0.0f;
}
// Bin zero is centered on zero, as the field's cells are.
unsigned binOf(float yawDeg) {
    return static_cast<unsigned>((wrapped(yawDeg) + BearingFit::BinDeg * 0.5f) / BearingFit::BinDeg) % BearingFit::Bins;
}
float headingOf(const float beta[3]) {
    return wrapped(std::atan2(beta[2], beta[1]) * Degrees);
}
} // namespace

void BearingFit::reset() {
    bins_.fill({});
    held_ = fresh_ = false;
}

BearingFit::Bin& BearingFit::visit(uint64_t ms, float yawDeg) {
    Bin& bin = bins_[binOf(yawDeg)];
    bool occupied = bin.count || bin.missed;
    const auto age = static_cast<int32_t>(static_cast<uint32_t>(ms) - bin.ms);
    if (occupied && age > VisitMs) {
        bin.total = 0;
        bin.count = bin.missed = 0;
        occupied = false;
    }
    // A beacon found missing is dated when it was due, which can lie behind the bin's newest reading.
    if (!occupied || age > 0) bin.ms = static_cast<uint32_t>(ms);
    return bin;
}

void BearingFit::observe(float levelDb, uint64_t ms, float yawDeg, float inclineDeg) {
    if (!std::isfinite(levelDb) || !std::isfinite(yawDeg)) return;
    Bin& bin = visit(ms, yawDeg);
    if (bin.count) levelDb = std::max(levelDb, bin.total / bin.count - ReadingClipDb);
    if (bin.count < UINT8_MAX) {
        bin.total += levelDb;
        ++bin.count;
    }
    bin.incline = static_cast<int8_t>(std::lround(std::clamp(inclineDeg, -90.0f, 90.0f)));
    fresh_ = true;
}

void BearingFit::miss(uint64_t ms, float yawDeg) {
    if (!std::isfinite(yawDeg)) return;
    Bin& bin = visit(ms, yawDeg);
    if (bin.missed < UINT8_MAX) ++bin.missed;
}

Bearing BearingFit::report(uint64_t nowMs) const {
    Bearing out = fit(nowMs, held_);
    // Without a reading since the last report, a lock can only be lost.
    if (!fresh_) out.locked = out.locked && held_;
    held_ = out.locked;
    fresh_ = false;
    return out;
}

void BearingFit::sum() const {
    for (unsigned s = 0; s < Sectors; ++s) {
        Sums& sums = sectors_[s];
        sums = {};
        for (unsigned i = s * SectorBins; i < (s + 1) * SectorBins; ++i) {
            const float w = weights_[i];
            if (w <= 0) continue;
            const float c = cosine(i), d = sine(i), y = values_[i];
            sums.m[0] += w;
            sums.m[1] += w * c;
            sums.m[2] += w * d;
            sums.m[3] += w * c * c;
            sums.m[4] += w * c * d;
            sums.m[5] += w * d * d;
            sums.v[0] += w * y;
            sums.v[1] += w * y * c;
            sums.v[2] += w * y * d;
        }
    }
}

// Solve the summed equations, leaving one sector out if asked. False where the readings do
// not span enough of the circle to tell the mean, the cosine and the sine apart.
bool BearingFit::solve(int without, float beta[3]) const {
    float m[6]{}, v[3]{};
    for (unsigned s = 0; s < Sectors; ++s) {
        if (static_cast<int>(s) == without) continue;
        for (unsigned k = 0; k < 6; ++k) m[k] += sectors_[s].m[k];
        for (unsigned k = 0; k < 3; ++k) v[k] += sectors_[s].v[k];
    }
    const float c00 = m[3] * m[5] - m[4] * m[4];
    const float c01 = m[2] * m[4] - m[1] * m[5];
    const float c02 = m[1] * m[4] - m[2] * m[3];
    const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
    if (!(det > 1.0e-6f * m[0] * m[0] * m[0])) return false;
    const float c11 = m[0] * m[5] - m[2] * m[2];
    const float c12 = m[1] * m[2] - m[0] * m[4];
    const float c22 = m[0] * m[3] - m[1] * m[1];
    beta[0] = (c00 * v[0] + c01 * v[1] + c02 * v[2]) / det;
    beta[1] = (c01 * v[0] + c11 * v[1] + c12 * v[2]) / det;
    beta[2] = (c02 * v[0] + c12 * v[1] + c22 * v[2]) / det;
    return true;
}

Bearing BearingFit::fit(uint64_t nowMs, bool held) const {
    Bearing out;
    const auto now = static_cast<uint32_t>(nowMs);
    // A bin dated after nowMs is not yet shown.
    const auto ageOf = [&](const Bin& bin) { return static_cast<int32_t>(now - bin.ms); };
    const auto live = [&](const Bin& bin) {
        return (bin.count || bin.missed) && ageOf(bin) >= 0 && ageOf(bin) < GoneMs;
    };
    float total = 0;
    unsigned heard = 0;
    for (const Bin& bin : bins_) {
        if (!live(bin)) continue;
        total += bin.total;
        heard += bin.count;
    }
    if (!heard) return out;
    // Levels are taken about the plain mean of what was heard, which keeps the sums small.
    const float center = total / heard;
    const bool useMissed = center - missedDbm_ <= MissedWithinDb;
    int first = -1, last = -1, widest = 0;
    unsigned occupied = 0;
    for (unsigned i = 0; i < Bins; ++i) {
        const Bin& bin = bins_[i];
        weights_[i] = values_[i] = 0;
        if (!live(bin)) continue;
        const unsigned lost = useMissed ? bin.missed : 0u;
        const unsigned readings = bin.count + lost;
        if (!readings) continue;
        const int32_t age = ageOf(bin);
        const float fade = age <= FullMs ? 1.0f : float(GoneMs - age) / float(GoneMs - FullMs);
        // A beacon that went missing was no stronger than the ones heard at its heading.
        const float level = bin.count ? std::min(missedDbm_, bin.total / bin.count) : missedDbm_;
        values_[i] = (bin.total + lost * level) / readings - center;
        weights_[i] = float(std::min(readings, Saturate)) / Saturate * fade;
        ++occupied;
        if (first < 0) first = static_cast<int>(i);
        else widest = std::max(widest, static_cast<int>(i) - last);
        last = static_cast<int>(i);
    }
    out.bins = static_cast<uint8_t>(occupied);
    if (occupied >= 2) {
        widest = std::max(widest, first + static_cast<int>(Bins) - last);
        out.arcDeg = static_cast<uint16_t>(360 - widest * static_cast<int>(BinDeg));
    }
    if (occupied < FitBins || out.arcDeg < FitArcDeg) return out;
    float beta[3];
    sum();
    if (!solve(-1, beta)) return out;
    // Once more, with the bins that lie far under the curve drawn up to it.
    const auto residual = [&](unsigned i) {
        return values_[i] - (beta[0] + beta[1] * cosine(i) + beta[2] * sine(i));
    };
    float weight = 0, spread = 0;
    for (unsigned i = 0; i < Bins; ++i) {
        if (weights_[i] <= 0) continue;
        const float r = residual(i);
        weight += weights_[i];
        spread += weights_[i] * r * r;
    }
    const float limit = BinClipSpreads * std::sqrt(spread / weight);
    bool clipped = false;
    for (unsigned i = 0; i < Bins; ++i) {
        if (weights_[i] <= 0) continue;
        const float r = residual(i);
        if (r < -limit) {
            values_[i] -= r + limit;
            clipped = true;
        }
    }
    if (clipped) {
        float again[3];
        sum();
        if (solve(-1, again)) std::copy(again, again + 3, beta);
    }
    out.valid = true;
    out.meanDb = center + beta[0];
    out.swingDb = 2 * std::hypot(beta[1], beta[2]);
    out.deg = headingOf(beta);
    // The incline of the readings nearest the bearing.
    const unsigned at = binOf(out.deg);
    for (unsigned step = 0; step <= Bins / 2; ++step) {
        const unsigned right = (at + step) % Bins, left = (at + Bins - step) % Bins;
        if (weights_[right] > 0) { out.inclineDeg = bins_[right].incline; break; }
        if (weights_[left] > 0) { out.inclineDeg = bins_[left].incline; break; }
    }
    // Leave each occupied sector out in turn.
    float turns[Sectors];
    unsigned count = 0;
    bool whole = true;
    for (unsigned s = 0; s < Sectors && whole; ++s) {
        if (sectors_[s].m[0] <= 0) continue;
        float without[3];
        whole = solve(static_cast<int>(s), without);
        if (whole) turns[count++] = std::remainder(headingOf(without) - out.deg, 360.0f);
    }
    if (whole && count >= 3) {
        float mean = 0, squares = 0;
        for (unsigned i = 0; i < count; ++i) mean += turns[i];
        mean /= count;
        for (unsigned i = 0; i < count; ++i) squares += (turns[i] - mean) * (turns[i] - mean);
        const float jack = std::sqrt(float(count - 1) / count * squares);
        out.sigmaDeg = std::min(180.0f, std::hypot(jack, FloorDeg));
    }
    out.locked = out.arcDeg >= LockArcDeg && occupied >= LockBins && out.swingDb >= LockSwingDb &&
                 out.sigmaDeg <= (held ? HoldSigmaDeg : LockSigmaDeg);
    return out;
}

} // namespace warhog::signal
