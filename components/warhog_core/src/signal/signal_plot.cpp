#include "warhog/signal_plot.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::signal {
namespace {
constexpr uint64_t CatalogAgeMs = 120000;
// A network new to a full catalog must be heard this far above the weakest to take its
// place. One network's beacons read across 7 dB on the board with the unit at rest, and
// with no margin the weakest places change hands on every pass in a room of more than 48.
constexpr int ReplaceMarginDb = 8;

bool recent(uint64_t now, uint64_t then, uint64_t limit) {
    return now >= then && now - then <= limit;
}
bool usablePose(const Pose& pose) {
    return pose.valid && pose.epoch && std::isfinite(pose.yawDeg) && std::isfinite(pose.pitchDeg) &&
           std::abs(pose.pitchDeg) <= 90.0f;
}
float wrappedYaw(float deg) {
    float yaw = std::fmod(deg, 360.0f);
    if (yaw < 0) yaw += 360.0f;
    // A tiny negative angle can round to exactly 360 after adding one turn.
    return yaw < 360.0f ? yaw : 0.0f;
}
unsigned sectorIndex(float yaw) {
    return static_cast<unsigned>(yaw / 30.0f);
}

// Beyond a metre, a change in level may be due to the walk itself. Start a new
// angular sweep there so that different listening sites cannot imitate an antenna lobe.
bool sameTurnSite(const WalkPosition& a, const WalkPosition& b) {
    if (!b.usable()) return !a.epoch;
    return a.epoch == b.epoch && a.distanceSquared(b) <= 1.0f;
}
} // namespace

const ScanObservation* Tracker::selected() const {
    return selected_ < 0 ? nullptr : &entries_[selected_].ap;
}

void DirectionSweep::reset() {
    epoch_ = 0;
    nextSample_ = sampleSize_ = 0;
    if (fieldUsed_) field_.fill({});
    fit_.reset();
    walkFit_.reset();
    turnOrigin_ = {};
    walkEpoch_ = 0;
    turnSinceMs_ = latestPoseMs_ = 0;
    fieldUsed_ = false;
}

void Tracker::resetTarget() {
    resetDirection();
    nextTrend_ = trendSize_ = 0;
    haveFocus_ = false;
}

void Tracker::pushTrend(int16_t rssi) {
    trend_[nextTrend_] = static_cast<int8_t>(rssi);
    nextTrend_ = (nextTrend_ + 1) % TrendSize;
    trendSize_ = std::min(trendSize_ + 1, TrendSize);
}

void Tracker::observe(const ScanObservation& ap, uint64_t ms) {
    if (!ap.valid()) return;
    for (unsigned i = 0; i < count_; ++i) {
        Entry& entry = entries_[i];
        if (entry.ap.bssid != ap.bssid) continue;
        if (ms <= entry.lastMs) return;
        if (static_cast<int>(i) == selected_) {
            if (ap.channel != entry.ap.channel) resetTarget();
            pushTrend(ap.rssi);
        }
        entry = {ap, ms};
        return;
    }

    bool stale = false;
    const unsigned slot = replacementSlot(true, ms, stale);
    if (count_ == MaxTargets) {
        // A full catalog keeps its strongest. One that has gone unheard gives way to anything.
        if (!stale && ap.rssi < entries_[slot].ap.rssi + ReplaceMarginDb) return;
    } else {
        ++count_;
    }
    entries_[slot] = {ap, ms};
}

// The slot a network new to the catalog takes: a free one, else one whose network has gone
// unheard past the catalog's age and is no longer listed, else the weakest, and of equally
// weak ones the one heard longest ago. stale says the second of these was found.
unsigned Tracker::replacementSlot(bool keepSelected, uint64_t nowMs, bool& stale) const {
    stale = false;
    if (count_ < MaxTargets) return count_;
    int gone = -1, weakest = -1;
    for (unsigned i = 0; i < count_; ++i) {
        if (keepSelected && static_cast<int>(i) == selected_) continue;
        const Entry& entry = entries_[i];
        if (gone < 0 && nowMs > entry.lastMs && nowMs - entry.lastMs > CatalogAgeMs) gone = static_cast<int>(i);
        if (weakest < 0 || entry.ap.rssi < entries_[weakest].ap.rssi ||
            (entry.ap.rssi == entries_[weakest].ap.rssi && entry.lastMs < entries_[weakest].lastMs))
            weakest = static_cast<int>(i);
    }
    stale = gone >= 0;
    return static_cast<unsigned>(stale ? gone : weakest);
}

bool Tracker::listed(unsigned i, uint64_t nowMs) const {
    return nowMs >= entries_[i].lastMs &&
           (static_cast<int>(i) == selected_ || recent(nowMs, entries_[i].lastMs, CatalogAgeMs));
}

TargetList Tracker::targets(uint64_t nowMs) const {
    TargetList out;
    targets(nowMs, out);
    return out;
}

void Tracker::targets(uint64_t nowMs, TargetList& out) const {
    out.count = 0;
    for (unsigned i = 0; i < count_; ++i) {
        if (!listed(i, nowMs)) continue;
        out.rows[out.count] = entries_[i].ap;
        out.agesMs[out.count++] = nowMs - entries_[i].lastMs;
    }
}

unsigned Tracker::listedIndex(const Bssid& bssid, uint64_t nowMs) const {
    for (unsigned i = 0; i < count_; ++i) {
        if (entries_[i].ap.bssid == bssid && listed(i, nowMs)) return i;
    }
    return count_;
}

void Tracker::selectEntry(unsigned i) {
    selected_ = static_cast<int>(i);
    resetTarget();
    pushTrend(entries_[i].ap.rssi);
}

bool Tracker::select(const Bssid& bssid, uint64_t nowMs) {
    const unsigned i = listedIndex(bssid, nowMs);
    if (i == count_) return false;
    if (selected_ != static_cast<int>(i)) selectEntry(i);
    return true;
}

bool Tracker::selectDisplayed(const ScanObservation& shown, uint64_t originalMs, uint64_t nowMs) {
    return selectDisplayed(shown, originalMs, nowMs, nullptr) == TargetPick::Selected;
}

TargetPick Tracker::selectDisplayed(const ScanObservation& shown, uint64_t originalMs, uint64_t nowMs,
                                    bool (*supportsCenter)(int mhz)) {
    const unsigned live = listedIndex(shown.bssid, nowMs);
    const bool listedNow = live < count_;
    if (!listedNow && (!shown.valid() || !recent(nowMs, originalMs, CatalogAgeMs))) return TargetPick::Expired;
    const auto& ap = listedNow ? entries_[live].ap : shown;
    if (supportsCenter && !supportsCenter(channelFrequency(ap.channel))) return TargetPick::Unavailable;
    if (listedNow) {
        if (selected_ != static_cast<int>(live)) selectEntry(live);
        return TargetPick::Selected;
    }

    bool stale = false;
    unsigned slot = replacementSlot(false, nowMs, stale);
    for (unsigned i = 0; i < count_; ++i) {
        if (entries_[i].ap.bssid != shown.bssid) continue;
        if (originalMs < entries_[i].lastMs) return TargetPick::Expired;
        slot = i;
        break;
    }
    if (slot == count_) ++count_;
    entries_[slot] = {shown, originalMs};
    selectEntry(slot);
    return TargetPick::Selected;
}

void Tracker::focus(const ScanObservation& ap, uint64_t ms, const Pose& pose) {
    if (!ap.valid() || !selected() || selected()->bssid != ap.bssid || selected()->channel != ap.channel ||
        ms < entries_[selected_].lastMs || (haveFocus_ && ms <= lastFocusMs_)) return;
    observe(ap, ms);
    lastFocusMs_ = ms;
    haveFocus_ = true;
    direction_.observe(static_cast<int8_t>(ap.rssi), ms, pose);
}

bool DirectionSweep::placePose(uint64_t ms, const Pose& pose) {
    const uint64_t skew = pose.ms > ms ? pose.ms - ms : ms - pose.ms;
    if (skew > PoseFreshMs || !usablePose(pose)) return false;
    const bool newFrame = epoch_ != pose.epoch;
    const bool newSite = newFrame || !sameTurnSite(turnOrigin_, pose.position);
    // A missed beacon may be reported after a newer reception. It can still vote
    // on the present visit, but neither a miss nor a packet may rewind the site.
    if (ms < turnSinceMs_ || (newSite && epoch_ && ms <= latestPoseMs_)) return false;
    if (newFrame) {
        reset();
        epoch_ = pose.epoch;
    } else if (newSite) {
        fit_.reset();
    }
    if (newSite) {
        turnSinceMs_ = ms;
        turnOrigin_ = pose.position.usable() ? pose.position : WalkPosition{};
    }
    latestPoseMs_ = std::max(latestPoseMs_, ms);
    return true;
}

void DirectionSweep::observe(int8_t levelDb, uint64_t ms, const Pose& pose, uint32_t minSpacingMs) {
    if ((fieldUsed_ && ms <= lastFieldMs_) || !placePose(ms, pose)) return;
    const float yaw = wrappedYaw(pose.yawDeg);
    const auto& p = pose.position;
    if (p.usable()) {
        if (walkEpoch_ != p.epoch) {
            walkFit_.reset();
            walkEpoch_ = p.epoch;
        }
        walkFit_.observe(levelDb, ms, p.forwardM, p.rightM, p.upM, yaw, pose.pitchDeg);
    }
    fit_.observe(levelDb, ms, yaw, pose.pitchDeg);
    notePatch(levelDb, ms, yaw, pose.pitchDeg);
    if (sampleSize_) {
        const auto previous = samples_[(nextSample_ + SampleCapacity - 1) % SampleCapacity].ms;
        if (ms <= previous || ms - previous < minSpacingMs) return;
    }
    samples_[nextSample_] = {ms, yaw, pose.pitchDeg, levelDb};
    nextSample_ = (nextSample_ + 1) % SampleCapacity;
    sampleSize_ = std::min(sampleSize_ + 1, SampleCapacity);
}

void DirectionSweep::miss(uint64_t ms, const Pose& pose) {
    if (!placePose(ms, pose)) return;
    fit_.miss(ms, wrappedYaw(pose.yawDeg));
}

void DirectionSweep::notePatch(int8_t levelDb, uint64_t ms, float yaw, float pitch) {
    // Center yaw bin zero on forward, so ±1 degree naturally share a cell.
    const auto yawBin = static_cast<unsigned>((yaw + FieldCellDeg * 0.5f) / FieldCellDeg) % FieldYawBins;
    const auto inclineBin = std::min(FieldInclineBins - 1, static_cast<unsigned>((pitch + 90) / FieldCellDeg));
    Patch& patch = field_[yawBin * FieldInclineBins + inclineBin];
    const auto now = static_cast<uint32_t>(ms);
    const uint32_t age = now - patch.ms;
    const bool standing = patch.count && age <= FieldWindowMs;
    if (standing && patch.count < UINT8_MAX) ++patch.count;
    // The strongest reading stands for its direction, and the newest of equals. Once it
    // is ten seconds old it has had its say: the direction now reads what it reads today.
    if (!standing || levelDb >= patch.peakDb || age > FieldRefreshMs) {
        patch.ms = now;
        patch.yawDegX10 = static_cast<int16_t>(std::lround(yaw * 10) % 3600);
        patch.inclineDegX10 = static_cast<int16_t>(std::lround(pitch * 10));
        patch.peakDb = levelDb;
        if (!standing) patch.count = 1;
    }
    lastFieldMs_ = ms;
    fieldUsed_ = true;
}

void DirectionSweep::summarizeSweep(uint64_t nowMs, SweepStats& out) const {
    auto& headings = headings_;
    for (unsigned i = 0; i < sampleSize_; ++i) {
        const Sample& sample = samples_[i];
        if (!recent(nowMs, sample.ms, SweepWindowMs)) continue;
        headings[out.sampleCount++] = sample.yaw;
        unsigned index = sectorIndex(sample.yaw);
        Sector& sector = out.sectors[index];
        uint32_t age = static_cast<uint32_t>(nowMs - sample.ms);
        if (age < sector.latestAgeMs) {
            sector.latestDb = sample.levelDb;
            sector.latestYawDeg = sample.yaw;
            sector.latestAgeMs = age;
        }
        if (!sector.count) ++out.occupiedSectors;
        if (!sector.count || sample.levelDb > sector.peakDb || (sample.levelDb == sector.peakDb && age < sector.ageMs)) {
            sector.peakDb = sample.levelDb;
            sector.yawDeg = sample.yaw;
            sector.pitchDeg = sample.pitch;
            sector.ageMs = age;
        }
        ++sector.count;
    }
    if (out.sampleCount < 2) return;
    std::sort(headings.begin(), headings.begin() + out.sampleCount);
    float widestGap = (360.0f - headings[out.sampleCount - 1]) + headings[0];
    for (unsigned i = 1; i < out.sampleCount; ++i)
        widestGap = std::max(widestGap, headings[i] - headings[i - 1]);
    out.coverageDeg = static_cast<unsigned>(std::clamp(360.0f - widestGap, 0.0f, 360.0f));
}

void DirectionSweep::projectField(uint64_t nowMs, DirectionPlot& out) const {
    if (!fieldUsed_) return;
    const auto now = static_cast<uint32_t>(nowMs);
    // In order of yaw, then incline. A reading dated after nowMs is not yet shown.
    for (const Patch& patch : field_) {
        const uint32_t age = now - patch.ms;
        if (!patch.count || age > FieldWindowMs) continue;
        out.cells[out.cellCount++] = {patch.yawDegX10, patch.inclineDegX10, patch.peakDb, patch.count,
                                      static_cast<uint16_t>(age / 100)};
    }
}

void DirectionSweep::project(uint64_t nowMs, const Pose& live, DirectionPlot& out) const {
    static_cast<SweepStats&>(out) = {};
    out.cellCount = 0;
    out.locked = false;
    out.bearing = {};
    out.bearingAgeMs = 0;
    out.pose = {};
    out.poseFresh = usablePose(live) && recent(nowMs, live.ms, PoseHeldMs);
    if (out.poseFresh) {
        out.pose = live;
        out.pose.yawDeg = wrappedYaw(live.yawDeg);
    }
    if (!out.poseFresh || live.epoch != epoch_) return;
    summarizeSweep(nowMs, out);
    projectField(nowMs, out);
    if (!fieldUsed_ || nowMs < lastFieldMs_) return;
    // Only a newly received reading may establish a bearing. Elapsed time can withdraw
    // the lock even while the radio is silent.
    uint64_t lastReadingMs = lastFieldMs_;
    const WalkPosition& p = live.position;
    if (sameTurnSite(turnOrigin_, p))
        out.bearing = fit_.report(nowMs);
    if (p.usable() && walkEpoch_ == p.epoch) {
        const Bearing walking = walkFit_.report(nowMs, p.forwardM, p.rightM, p.upM);
        if (walking.locked) {
            out.bearing = walking;
            lastReadingMs = walkFit_.lastReadingMs();
        }
    }
    out.locked = out.bearing.locked;
    out.bearingAgeMs = static_cast<uint32_t>(std::min<uint64_t>(nowMs - lastReadingMs, UINT32_MAX));
}

Snapshot Tracker::snapshot(uint64_t nowMs, const Pose& live) const {
    Snapshot out;
    snapshot(nowMs, live, out);
    return out;
}

void Tracker::snapshot(uint64_t nowMs, const Pose& live, Snapshot& out) const {
    direction_.project(nowMs, live, out);
    out.trendCount = 0;
    if (selected_ < 0 || nowMs < entries_[selected_].lastMs) {
        out.hasTarget = false;
        out.target = {};
        out.targetAgeMs = 0;
        return;
    }
    out.hasTarget = true;
    out.target = entries_[selected_].ap;
    out.targetAgeMs = nowMs - entries_[selected_].lastMs;
    for (unsigned age = trendSize_; age > 0; --age)
        out.trend[out.trendCount++] = trend_[(nextTrend_ + TrendSize - age) % TrendSize];
}
} // namespace warhog::signal
