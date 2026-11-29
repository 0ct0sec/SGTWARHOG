#include "warhog/signal_plot.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::signal {
namespace {
constexpr uint64_t CatalogAgeMs = 120000;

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
unsigned sectorDistance(unsigned a, unsigned b) {
    unsigned diff = a > b ? a - b : b - a;
    return std::min(diff, SectorCount - diff);
}
} // namespace

const ScanObservation* Tracker::selected() const {
    return selected_ < 0 ? nullptr : &entries_[selected_].ap;
}

void Tracker::resetDirection() {
    epoch_ = 0;
    nextSample_ = sampleSize_ = 0;
    qualifiedSector_ = -1;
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

    unsigned slot = count_;
    if (count_ == MaxTargets) {
        // Keep the selected identity pinned. Favor strong results when a
        // single completed survey supplies more APs than the catalog holds.
        slot = selected_ == 0 ? 1u : 0u;
        for (unsigned i = 0; i < count_; ++i) {
            if (static_cast<int>(i) == selected_) continue;
            if (entries_[i].lastMs < entries_[slot].lastMs ||
                (entries_[i].lastMs == entries_[slot].lastMs && entries_[i].ap.rssi < entries_[slot].ap.rssi))
                slot = i;
        }
        if (ms < entries_[slot].lastMs || (ms == entries_[slot].lastMs && ap.rssi <= entries_[slot].ap.rssi))
            return;
    } else {
        ++count_;
    }
    entries_[slot] = {ap, ms};
    if (selected_ < 0) {
        selected_ = static_cast<int>(slot);
        pushTrend(ap.rssi);
    }
}

bool Tracker::listed(unsigned i, uint64_t nowMs) const {
    return nowMs >= entries_[i].lastMs &&
           (static_cast<int>(i) == selected_ || recent(nowMs, entries_[i].lastMs, CatalogAgeMs));
}

TargetList Tracker::targets(uint64_t nowMs) const {
    TargetList out;
    for (unsigned i = 0; i < count_; ++i) {
        if (!listed(i, nowMs)) continue;
        out.rows[out.count] = entries_[i].ap;
        out.agesMs[out.count++] = nowMs - entries_[i].lastMs;
    }
    return out;
}

bool Tracker::select(const Bssid& bssid, uint64_t nowMs) {
    for (unsigned i = 0; i < count_; ++i) {
        if (entries_[i].ap.bssid != bssid || !listed(i, nowMs)) continue;
        if (selected_ != static_cast<int>(i)) {
            selected_ = static_cast<int>(i);
            resetTarget();
            pushTrend(entries_[i].ap.rssi);
        }
        return true;
    }
    return false;
}

void Tracker::focus(const ScanObservation& ap, uint64_t ms, const Pose& pose) {
    if (!ap.valid() || !selected() || selected()->bssid != ap.bssid || selected()->channel != ap.channel ||
        ms < entries_[selected_].lastMs || (haveFocus_ && ms <= lastFocusMs_)) return;
    observe(ap, ms);
    lastFocusMs_ = ms;
    haveFocus_ = true;
    // A dwell midpoint can lie on either side of an interpolated pose read.
    uint64_t skew = pose.ms > ms ? pose.ms - ms : ms - pose.ms;
    if (!usablePose(pose) || skew > PoseFreshMs) return;
    if (epoch_ != pose.epoch) {
        resetDirection();
        epoch_ = pose.epoch;
    }
    samples_[nextSample_] = {ms, wrappedYaw(pose.yawDeg), pose.pitchDeg, static_cast<int8_t>(ap.rssi)};
    nextSample_ = (nextSample_ + 1) % SampleCapacity;
    sampleSize_ = std::min(sampleSize_ + 1, SampleCapacity);
    Snapshot evidence;
    qualifiedSector_ = summarizeSweep(ms, evidence);
    if (qualifiedSector_ >= 0) qualifiedPeakMs_ = ms - evidence.sectors[qualifiedSector_].ageMs;
}

int Tracker::summarizeSweep(uint64_t nowMs, Snapshot& out) const {
    std::array<float, SampleCapacity> headings;
    std::array<int, SectorCount> sums{};
    for (unsigned i = 0; i < sampleSize_; ++i) {
        const Sample& sample = samples_[i];
        if (!recent(nowMs, sample.ms, SweepWindowMs)) continue;
        headings[out.sampleCount++] = sample.yaw;
        unsigned index = sectorIndex(sample.yaw);
        Sector& sector = out.sectors[index];
        uint32_t age = static_cast<uint32_t>(nowMs - sample.ms);
        sums[index] += sample.dbm;
        if (!sector.count) ++out.occupiedSectors;
        if (!sector.count || sample.dbm > sector.peakRssi || (sample.dbm == sector.peakRssi && age < sector.ageMs)) {
            sector.peakRssi = sample.dbm;
            sector.yawDeg = sample.yaw;
            sector.pitchDeg = sample.pitch;
            sector.ageMs = age;
        }
        ++sector.count;
    }
    if (out.sampleCount < 2) return -1;
    std::sort(headings.begin(), headings.begin() + out.sampleCount);
    float widestGap = (360.0f - headings[out.sampleCount - 1]) + headings[0];
    for (unsigned i = 1; i < out.sampleCount; ++i)
        widestGap = std::max(widestGap, headings[i] - headings[i - 1]);
    out.coverageDeg = static_cast<unsigned>(std::clamp(360.0f - widestGap, 0.0f, 360.0f));
    if (out.sampleCount < 6 || out.occupiedSectors < 4 || out.coverageDeg < 90) return -1;

    int best = -1;
    for (unsigned i = 0; i < SectorCount; ++i) {
        const Sector& s = out.sectors[i];
        if (!s.count) continue;
        if (best < 0 || s.peakRssi > out.sectors[best].peakRssi ||
            (s.peakRssi == out.sectors[best].peakRssi &&
             sums[i] * static_cast<int>(out.sectors[best].count) > sums[best] * static_cast<int>(s.count)))
            best = static_cast<int>(i);
    }
    const int peak = out.sectors[best].peakRssi;
    unsigned supported = 0;
    for (unsigned i = 0; i < sampleSize_; ++i) {
        const Sample& sample = samples_[i];
        if (!recent(nowMs, sample.ms, SweepWindowMs) || sample.dbm < peak - 3) continue;
        unsigned distance = sectorDistance(static_cast<unsigned>(best), sectorIndex(sample.yaw));
        if (distance <= 1) {
            ++supported;
        } else if (sample.dbm > peak - 3 || distance == SectorCount / 2) {
            return -1;
        }
    }
    return supported >= 2 ? best : -1;
}

Snapshot Tracker::snapshot(uint64_t nowMs, const Pose& live) const {
    Snapshot out;
    out.poseFresh = usablePose(live) && recent(nowMs, live.ms, PoseFreshMs);
    if (out.poseFresh) {
        out.pose = live;
        out.pose.yawDeg = wrappedYaw(live.yawDeg);
    }
    if (selected_ < 0 || nowMs < entries_[selected_].lastMs) return out;
    out.hasTarget = true;
    out.target = entries_[selected_].ap;
    out.targetAgeMs = nowMs - entries_[selected_].lastMs;
    for (unsigned age = trendSize_; age > 0; --age)
        out.trend[out.trendCount++] = trend_[(nextTrend_ + TrendSize - age) % TrendSize];
    if (!out.poseFresh || live.epoch != epoch_) return out;
    int sector = summarizeSweep(nowMs, out);
    // Only a newly received, qualified observation may establish a lobe.
    // Elapsed time can withdraw the lock even while the radio is silent.
    if (sector >= 0 && sector == qualifiedSector_ && nowMs - out.sectors[sector].ageMs == qualifiedPeakMs_) {
        out.locked = true;
        out.bestSector = sector;
    }
    return out;
}
} // namespace warhog::signal
