#include "warhog/navigation.hpp"

#include <cmath>

namespace warhog {

namespace {

constexpr uint64_t kClockHoldMs = 86400000;

} // namespace

bool Position::usable(uint64_t nowMs) const {
    return valid && source != PositionSource::None &&
           static_cast<unsigned>(source) <= static_cast<unsigned>(PositionSource::DeadReckoning) &&
           nowMs >= receivedMs && nowMs - receivedMs <= kPositionMaxAgeMs &&
           std::isfinite(latitude) && std::isfinite(longitude) &&
           latitude >= -90 && latitude <= 90 && longitude >= -180 && longitude <= 180 &&
           std::isfinite(accuracyM) && accuracyM > 0 && accuracyM <= 100 &&
           (!altitudeValid || std::isfinite(altitudeM));
}

bool TrustedClock::sync(int64_t value, uint64_t nowMs, TimeSource source, uint16_t fractionMs) {
    if (!validUtcEpoch(value) || source == TimeSource::None ||
        static_cast<unsigned>(source) > static_cast<unsigned>(TimeSource::Gnss) || fractionMs >= 1000) return false;
    // Synchronization may finish after a newer sample arrived on another
    // task. Use receipt order, not completion order, to retain that sample.
    if (source_ != TimeSource::None && nowMs < syncMs_) return false;
    if (source == TimeSource::Ntp && source_ == TimeSource::Gnss &&
        nowMs >= syncMs_ && nowMs - syncMs_ < 120000) return false;
    epoch_ = value;
    syncMs_ = nowMs;
    fractionMs_ = fractionMs;
    source_ = source;
    return true;
}
int64_t TrustedClock::utc(uint64_t nowMs) const {
    if (!epoch_ || nowMs < syncMs_ || nowMs - syncMs_ > kClockHoldMs) return 0;
    const int64_t value = epoch_ + static_cast<int64_t>((nowMs - syncMs_ + fractionMs_) / 1000);
    return validUtcEpoch(value) ? value : 0;
}
TimeSource TrustedClock::source(uint64_t nowMs) const { return utc(nowMs) ? source_ : TimeSource::None; }

const char* positionSourceText(PositionSource source) {
    switch (source) {
        case PositionSource::Gnss: return "GNSS";
        case PositionSource::Fused: return "FUSED";
        case PositionSource::DeadReckoning: return "DR";
        default: return "NO FIX";
    }
}

} // namespace warhog
