#include "warhog/beacon_vision.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::signal {

void BeaconTracker::watch(const ScanObservation& network) {
    watching_ = network.valid();
    network_ = watching_ ? network : ScanObservation{};
    reset();
}

void BeaconTracker::reset() {
    arrivalCount_ = nextArrival_ = 0;
    lastMs_ = 0;
    direction_.reset();
}

bool BeaconTracker::ingest(int rssiDbm, uint64_t ms, const Pose& arrivalPose, bool beacon) {
    // The bounds a survey observation is held to.
    if (!watching_ || rssiDbm < -127 || rssiDbm > 0) return false;
    if (!beacon) {
        direction_.observe(static_cast<int8_t>(rssiDbm), ms, arrivalPose, 120);
        return true;
    }
    if (arrivalCount_ && ms <= lastMs_) return false;
    arrivals_[nextArrival_] = {static_cast<uint32_t>(ms), static_cast<int8_t>(rssiDbm)};
    nextArrival_ = (nextArrival_ + 1) % Arrivals;
    arrivalCount_ = std::min(arrivalCount_ + 1, Arrivals);
    lastMs_ = ms;
    direction_.observe(static_cast<int8_t>(rssiDbm), ms, arrivalPose, 120);
    return true;
}

void BeaconTracker::miss(uint64_t ms, const Pose& duePose) {
    if (watching_) direction_.miss(ms, duePose);
}

void BeaconTracker::setNoiseFloor(int dbm) {
    // A receiver's floor in 20 MHz lies about here. Anything else is a field left unset.
    if (dbm < -105 || dbm > -80) return;
    direction_.setMissedLevel(static_cast<float>(dbm + NoiseToMissedDb));
}

void BeaconTracker::snapshot(uint64_t nowMs, const Pose& live, BeaconSnapshot& out) const {
    direction_.project(nowMs, live, out);
    out.watching = watching_;
    out.network = network_;
    out.heard = out.fresh = false;
    out.levelDbm = -127;
    out.ageMs = 0;
    out.perSecond = 0;
    // A beacon dated after nowMs is not yet shown.
    if (!arrivalCount_ || nowMs < lastMs_) return;
    out.heard = true;
    out.ageMs = nowMs - lastMs_;
    out.fresh = out.ageMs <= BeaconFreshMs;
    const auto now = static_cast<uint32_t>(nowMs);
    int sum = 0;
    unsigned inSecond = 0, inRate = 0;
    for (unsigned i = 0; i < arrivalCount_; ++i) {
        const uint32_t age = now - arrivals_[i].ms;
        if (age <= BeaconRateMs) ++inRate;
        if (age > BeaconFreshMs) continue;
        sum += arrivals_[i].rssi;
        ++inSecond;
    }
    out.levelDbm = inSecond ? static_cast<int>(std::lround(static_cast<float>(sum) / inSecond))
                            : arrivals_[(nextArrival_ + Arrivals - 1) % Arrivals].rssi;
    out.perSecond = static_cast<unsigned>((inRate * 1000 + BeaconRateMs - 1) / BeaconRateMs);
}

} // namespace warhog::signal
