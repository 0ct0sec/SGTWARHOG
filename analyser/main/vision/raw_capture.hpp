#pragma once

#include "vision/beacon_clock.hpp"
#include "vision/beacon_feed.hpp"
#include "warhog/signal_views.hpp"
#include "c5_receiver.h"

namespace warhog { class PoseSampler; }
namespace warhog::ui { struct SpectrumSettings; }

namespace warhog::analyser {

class SpectrumAcquisition;
enum class BurstResult;

class RawCapture {
public:
    void open(const ui::SpectrumSettings& settings, const ScanObservation* picked);
    void tuned(const ui::SpectrumSettings& settings, unsigned top);
    void reset(const ui::SpectrumSettings& settings);
    void updateWatch(bool active);
    void poll(const PoseSampler& sampler, const spectrum::Frame& frame, bool usbHost);
    BurstResult capture(SpectrumAcquisition& acquisition, const ui::SpectrumSettings& settings);
    void render(ui::Canvas& canvas, bool reducedMotion);
    void report(bool rawMode, int centerMHz, const PoseSampler& sampler);

    const signal::Pose& currentPose() const { return pose; }
    bool agc() const { return beacons.watching(); }
    void cancelBurst() { pending = false; }
    void setError(const char* message) { error = message; }
    ui::RawAction touch(int x, int y, ScanObservation& picked) { return views.touchRaw(x, y, &picked); }
    bool wantsTargets() const { return views.wantsTargets(); }
    void setFpvInstalled(bool installed) { views.setFpvInstalled(installed); }
    void rejectPick(signal::TargetPick reason) { views.selectionResult(reason); }
    void renderTargets(ui::Canvas& canvas, const signal::TargetList& list, const char* notice) {
        views.renderRawTargets(canvas, list, beacons.target(), notice ? notice : error);
    }

private:
    void resetField(const ui::SpectrumSettings& settings);
    void quiet();
    void submit(const spectrum::Frame& frame, const signal::Pose& at);
    void settle(const PoseSampler& sampler, uint64_t now, const spectrum::Frame& frame);
    void hear(const PoseSampler& sampler);

    signal::RawTracker tracker;
    signal::RawSnapshot displayed;
    signal::BeaconTracker beacons;
    signal::BeaconSnapshot network;
    BeaconFeed feed;
    BeaconClock schedule;
    c5_beacon_t taken[BeaconFeed::Capacity];
    unsigned missed = 0; // Beacons counted missing since the console last said, and the floor they are counted against.
    int noiseFloor = 0;
    ui::SignalViews views;
    signal::Pose pose{};
    uint64_t start = 0, end = 0;
    bool pending = false, primeGain = false;
    unsigned gainTop = 0; // Top index of the gain table at this tuning. Zero until tuned.
    const char *error = nullptr;
    bool listening = false, traceReadings = false;
};

} // namespace warhog::analyser
