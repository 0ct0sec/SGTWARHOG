#include "warhog/walking_bearing.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::signal {
namespace {
constexpr float Degrees = 57.2957795f;
constexpr uint64_t WindowMs = 30000, VisitMs = 10000;
constexpr float PlaceRadiusM = 0.4f, LocalRadiusM = 12.0f;
using Vector = std::array<float, 3>;

float distanceSquared(const Vector& a, const Vector& b) {
    float sum = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const float delta = a[i] - b[i];
        sum += delta * delta;
    }
    return sum;
}

uint16_t attitudeBin(float yaw, float incline) {
    yaw = std::fmod(yaw, 360.0f);
    if (yaw < 0) yaw += 360.0f;
    const unsigned heading = static_cast<unsigned>((yaw + 7.5f) / 15.0f) % 24;
    const unsigned tilt = static_cast<unsigned>((incline + 97.5f) / 15.0f);
    return static_cast<uint16_t>(tilt * 24 + heading);
}
} // namespace

void WalkingBearingFit::reset() {
    size_ = 0;
    newestMs_ = supportMs_ = reportedThroughMs_ = 0;
    held_ = false;
}

void WalkingBearingFit::observe(float levelDb, uint64_t ms, float forwardM, float rightM,
                                float upM, float yawDeg, float inclineDeg) {
    if ((size_ && ms <= newestMs_) || !std::isfinite(levelDb) || !std::isfinite(forwardM) ||
        !std::isfinite(rightM) || !std::isfinite(upM) || !std::isfinite(yawDeg) ||
        !std::isfinite(inclineDeg) || std::abs(inclineDeg) > 90) return;
    const Vector pos{forwardM, rightM, upM};
    const uint16_t attitude = attitudeBin(yawDeg, inclineDeg);
    newestMs_ = ms;
    unsigned oldest = 0;
    for (unsigned i = 0; i < size_; ++i) {
        auto& p = places_[i];
        if (p.ms < places_[oldest].ms) oldest = i;
        if (p.attitude != attitude || ms - p.ms >= WindowMs ||
            distanceSquared(pos, p.pos) > PlaceRadiusM * PlaceRadiusM) continue;
        // A hundred bursts at rest still give only one spatial observation.
        // Keep the first position as the anchor so small steps accumulate.
        const uint64_t span = ms - p.ms + p.spanMs;
        if (span >= VisitMs) {
            p = {pos, levelDb, ms, attitude, 0, 1};
            return;
        }
        p.readings = std::min(p.readings + 1, 8u);
        p.db += (levelDb - p.db) / p.readings;
        p.spanMs = static_cast<uint16_t>(span);
        p.ms = ms;
        return;
    }
    const unsigned at = size_ < Capacity ? size_++ : oldest;
    places_[at] = {pos, levelDb, ms, attitude, 0, 1};
}

Bearing WalkingBearingFit::fit(uint64_t nowMs, const Vector& live, uint64_t& support) const {
    Bearing out;
    if (!size_ || nowMs < newestMs_ || nowMs - newestMs_ >= WindowMs) return out;

    // Restrict the linear approximation to the neighbourhood of the latest reading.
    unsigned newest = 0;
    for (unsigned i = 1; i < size_; ++i)
        if (places_[i].ms > places_[newest].ms) newest = i;
    std::array<uint8_t, Capacity> order{};
    unsigned count = 0;
    for (unsigned i = 0; i < size_; ++i) {
        if (nowMs - places_[i].ms + places_[i].spanMs < WindowMs &&
            distanceSquared(places_[i].pos, places_[newest].pos) <= LocalRadiusM * LocalRadiusM)
            order[count++] = static_cast<uint8_t>(i);
    }
    if (count < 8) return out;
    std::sort(order.begin(), order.begin() + count, [&](uint8_t a, uint8_t b) {
        return places_[a].attitude < places_[b].attitude;
    });

    // Fit dB per metre with a separate intercept for each yaw/incline bin.
    // Only differences measured while facing the same way inform the slope.
    // Pooled within-group scatter of forward, right, up and level.
    float scatter[4][4]{};
    unsigned contrasts = 0, newestSupport = 0;
    for (unsigned first = 0; first < count;) {
        unsigned end = first + 1;
        while (end < count && places_[order[end]].attitude == places_[order[first]].attitude) ++end;
        if (end > first + 1) {
            contrasts += end - first - 1;
            float mean[4]{};
            for (unsigned j = first; j < end; ++j) {
                const auto& p = places_[order[j]];
                if (p.ms >= support) {
                    support = p.ms;
                    newestSupport = order[j];
                }
                float delta[] = {p.pos[0] - mean[0], p.pos[1] - mean[1], p.pos[2] - mean[2], p.db - mean[3]};
                const float weight = 1.0f / float(j - first + 1);
                for (unsigned a = 0; a < 4; ++a) {
                    mean[a] += delta[a] * weight;
                    for (unsigned b = a; b < 4; ++b)
                        scatter[a][b] += (1.0f - weight) * delta[a] * delta[b];
                }
            }
        }
        first = end;
    }
    // The operator may have left the fitted neighbourhood while the radio was silent.
    if (contrasts < 7 || !(distanceSquared(live, places_[newestSupport].pos) <= 4.0f)) return out;

    const float ff = scatter[0][0], fr = scatter[0][1], rr = scatter[1][1];
    const float determinant = ff * rr - fr * fr;
    // det / trace bounds the spread along the weakest horizontal direction.
    // A long straight path can tell the along-track change but cannot give azimuth.
    if (!(determinant > 0.25f * contrasts * (ff + rr))) return out;
    const float invFF = rr / determinant, invFR = -fr / determinant, invRR = ff / determinant;
    const float fDb = scatter[0][3], rDb = scatter[1][3], uDb = scatter[2][3];
    float forward = invFF * fDb + invFR * rDb;
    float right = invFR * fDb + invRR * rDb;
    const float upFromF = invFF * scatter[0][2] + invFR * scatter[1][2];
    const float upFromR = invFR * scatter[0][2] + invRR * scatter[1][2];
    const float independentUp = scatter[2][2] - upFromF * scatter[0][2] - upFromR * scatter[1][2];
    const bool heightVaries = scatter[2][2] > 0.09f * contrasts;
    float up = 0;
    if (heightVaries) {
        // Walking in a tilted plane confounds its horizontal and vertical slopes.
        if (independentUp < 0.04f * contrasts || independentUp < 0.08f * scatter[2][2]) return out;
        up = (uDb - upFromF * fDb - upFromR * rDb) / independentUp;
        forward -= upFromF * up;
        right -= upFromR * up;
    }
    const float horizontal = std::hypot(forward, right);
    const float explained = forward * fDb + right * rDb + up * uDb;
    if (!(horizontal > 0.01f && explained > 0)) return out;
    const float residual = std::max(0.0f, scatter[3][3] - explained);
    const float noise = std::max(1.5f, std::sqrt(residual / (contrasts - (heightVaries ? 3 : 2))));
    // The inverse scatter gives gradient uncertainty in any requested direction.
    const auto variance = [&](float f, float r, float u) {
        float v = f * f * invFF + 2 * f * r * invFR + r * r * invRR;
        if (heightVaries) {
            const float independent = u - f * upFromF - r * upFromR;
            v += independent * independent / independentUp;
        }
        return std::max(0.0f, v);
    };
    const float f = forward / horizontal, r = right / horizontal;
    const float azError = noise * std::sqrt(variance(-r, f, 0)) / horizontal;
    out.valid = out.walking = true;
    out.deg = std::atan2(right, forward) * Degrees;
    if (out.deg < 0) out.deg += 360;
    if (out.deg >= 360) out.deg = 0;
    // The floor covers multipath and uncertainty in relative foot positions.
    out.sigmaDeg = std::min(180.0f, std::hypot(12.0f, azError * Degrees));
    // RAD also uses peakDb() to place the mark by level. Predict at the
    // positions actually sampled, including each attitude's fitted offset.
    float low = INFINITY, high = -INFINITY, maxLeverage = 0;
    for (unsigned first = 0; first < count;) {
        const auto& base = places_[order[first]];
        unsigned end = first;
        float offset = 0, least = 0, most = 0;
        Vector sum{};
        do {
            const auto& p = places_[order[end++]];
            for (unsigned i = 0; i < 3; ++i) sum[i] += p.pos[i] - base.pos[i];
            const float gradientDb = forward * (p.pos[0] - base.pos[0]) +
                                     right * (p.pos[1] - base.pos[1]) + up * (p.pos[2] - base.pos[2]);
            offset += p.db - gradientDb;
            least = std::min(least, gradientDb);
            most = std::max(most, gradientDb);
        } while (end < count && places_[order[end]].attitude == base.attitude);
        if (end > first + 1) {
            const float n = float(end - first);
            offset /= n;
            low = std::min(low, offset + least);
            high = std::max(high, offset + most);
            for (float& coord : sum) coord /= n;
            // Removing one position from an n-place orientation group subtracts
            // n/(n-1) times its centred outer product from the spatial scatter.
            // Its leverage is the largest fraction of information this removes
            // along any gradient direction. An isolated fade can have a tiny
            // fitted residual precisely because that point determines the slope.
            for (unsigned j = first; j < end; ++j) {
                const auto& p = places_[order[j]].pos;
                const float v = variance(p[0] - base.pos[0] - sum[0], p[1] - base.pos[1] - sum[1],
                                         p[2] - base.pos[2] - sum[2]);
                maxLeverage = std::max(maxLeverage, v * n / (n - 1));
            }
        }
        first = end;
    }
    out.meanDb = (low + high) * 0.5f;
    out.swingDb = high - low;
    // A strong vertical slope alone says nothing about azimuth. Its horizontal
    // component must clear its own noise along the fitted direction as well.
    const float horizontalError = noise * std::sqrt(variance(f, r, 0));
    out.locked = maxLeverage <= 0.75f && out.sigmaDeg <= 24.0f && horizontal >= 2.5f * horizontalError &&
                 explained >= 2.25f * contrasts && explained >= residual;
    if (heightVaries) {
        const float elevationError = noise * std::sqrt(variance(-up * f, -up * r, horizontal)) /
                                     (horizontal * horizontal + up * up);
        out.hasElevation = elevationError * Degrees <= 20.0f;
        if (out.hasElevation) out.inclineDeg = std::atan2(up, horizontal) * Degrees;
    }
    return out;
}

Bearing WalkingBearingFit::report(uint64_t nowMs, float forwardM, float rightM, float upM) const {
    if (nowMs < newestMs_) return {};
    uint64_t support = 0;
    Bearing out = fit(nowMs, {forwardM, rightM, upM}, support);
    // As with the turn fit, losing old observations cannot establish a lock.
    out.locked = out.locked && (held_ || support > reportedThroughMs_);
    held_ = out.locked;
    reportedThroughMs_ = newestMs_;
    supportMs_ = support;
    return out;
}

} // namespace warhog::signal
