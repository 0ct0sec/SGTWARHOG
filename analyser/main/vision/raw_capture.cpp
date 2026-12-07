#include "vision/raw_capture.hpp"
#include "spectrum/acquisition.hpp"
#include "warhog/device/pose_sampler.hpp"
#include "warhog/device/burst_pose.hpp"
#include "warhog/spectrum_ui.hpp"
#include "esp_log.h"
#include "esp_timer.h"

#include <cmath>
#include <cstdio>

namespace warhog::analyser {

namespace {

uint64_t clockMs() { return uint64_t(esp_timer_get_time() / 1000); }

// With a computer on the USB port, Vision prints every reading it takes: one short line
// each, with the pose it was placed at. tools/vision_model/replay.py reads a capture of
// them back into the model, so a sweep made with the unit can be scored there.
//   b, p  a beacon or a probe response: ms, dBm, heading x10, incline
//   m     a beacon due and not heard: ms, 0, heading x10, incline
//   r     a raw burst: ms, dBFS x10, heading x10, incline, gain index, 1 clipped + 2 mixed gain
// A reading without a pose has -1 for its heading and incline.
void traceReading(char kind, uint64_t ms, int level, const signal::Pose& pose, int gain = -1, int flags = 0) {
    const int yaw = pose.valid ? int(std::lround(pose.yawDeg * 10)) : -1;
    const int incline = pose.valid ? int(std::lround(pose.pitchDeg)) : -1;
    if (gain < 0) ESP_LOGI("trace", "%c %u %d %d %d", kind, unsigned(ms), level, yaw, incline);
    else ESP_LOGI("trace", "%c %u %d %d %d %d %d", kind, unsigned(ms), level, yaw, incline, gain, flags);
}
void traceFrame(BeaconFeed::Kind kind, uint64_t ms, int rssiDbm, const signal::Pose& pose) {
    char tag = 'm';
    if (kind == BeaconFeed::Kind::Beacon) tag = 'b';
    else if (kind == BeaconFeed::Kind::Response) tag = 'p';
    traceReading(tag, ms, rssiDbm, pose);
}

void reportBearing(const char* source, const signal::DirectionPlot& plot, const char* units) {
    const auto& fit = plot.bearing;
    char elevation[16] = "--";
    if (fit.hasElevation)
        std::snprintf(elevation, sizeof(elevation), "%+d", int(std::lround(fit.inclineDeg)));
    ESP_LOGI("spectrum", "Vision %s bearing fit=%d lock=%d deg=%d spread=%d arc=%u bins=%u"
             " source=%s elev=%s swing=%.1f dB mean=%.1f %s",
             source, int(fit.valid), int(plot.locked), int(std::lround(fit.deg)) % 360,
             int(std::lround(fit.sigmaDeg)), unsigned(fit.arcDeg), unsigned(fit.bins),
             fit.walking ? "walk" : "turn", elevation, double(fit.swingDb), double(fit.meanDb), units);
}

} // namespace

// Held at the gain the idle receiver chooses, the MAC on this board decoded nothing
// stronger than about -71 dBm: a network would fall silent as the handset closed on
// it. So with a network watched the gain stays on hardware AGC. That moves it with
// every frame, and the raw field takes a new gain as its own only after eight clean
// bursts running at it. Raw I/Q alone keeps its held gain and its run of two.
// On this board the resting level fell one dB for each index below the top of the
// table, over its top stage. So under AGC a burst taken anywhere in that stage enters
// the field at the level it would have read at the top, and only a burst from below
// the stage is set aside.
void RawCapture::resetField(const ui::SpectrumSettings& settings) {
    tracker.reset(settings.centerMHz, settings.rateMHz, agc() ? 8 : 2, agc() ? gainTop : 0);
}
void RawCapture::reset(const ui::SpectrumSettings& settings) {
    resetField(settings);
    beacons.reset();
    quiet();
    pending = false;
    missed = 0;
    noiseFloor = 0;
    pose = {};
}
// The receiver's queue was let go, so what waited here goes too, and the schedule
// starts again at the next beacon: nothing was listened for in between.
void RawCapture::quiet() {
    feed.clear();
    schedule.reset();
}
// The network is watched only while the receiver sits on its channel's center, which
// is where its beacons are sent. Tuned anywhere else the page is raw I/Q alone.
void RawCapture::open(const ui::SpectrumSettings& settings, const ScanObservation* picked) {
    const bool onChannel = picked && settings.centerMHz == channelFrequency(picked->channel);
    beacons.watch(onChannel ? *picked : ScanObservation{});
    gainTop = 0;
    reset(settings);
    views.openRaw();
    error = nullptr;
}
// The receiver knows the top of its gain table once it is tuned: after open(), and
// before the first burst of this tuning.
void RawCapture::tuned(const ui::SpectrumSettings& settings, unsigned top) {
    gainTop = top;
    resetField(settings);
    primeGain = settings.autoGain && !agc();
    error = nullptr;
}
void RawCapture::submit(const spectrum::Frame& frame, const signal::Pose& at) {
    const uint64_t ms = start + (end - start) / 2;
    tracker.ingest(frame, ms, at);
    if (traceReadings) {
        traceReading('r', ms, int(std::lround(frame.acDbfs * 10)), at, frame.gainIndex,
                     (frame.clipped ? 1 : 0) | (frame.gainChanged ? 2 : 0));
    }
    pending = false;
}
// A burst is placed between the sampler's readings on either side of it, however much
// later this loop comes round. It waits up to 100 ms for the one that follows it.
void RawCapture::settle(const PoseSampler& sampler, uint64_t now, const spectrum::Frame& frame) {
    const auto reading = sampler.latest();
    if (pose.valid && (!reading.valid || reading.epoch != pose.epoch)) {
        tracker.resetDirection();
        beacons.resetDirection();
    }
    pose = reading;
    if (!pending) return;
    signal::Pose before, after;
    if (sampler.span(start, end, before, after)) submit(frame, burstPose(before, after, start, end));
    else if (!pose.valid || now - end > 100) submit(frame, {});
}
// Take what the receiver queued, as far as there is room, and place each frame
// between the IMU readings around it. Call after settle(), which refreshes the pose.
void RawCapture::hear(const PoseSampler& sampler) {
    const unsigned room = feed.room();
    const unsigned count = c5_receiver_beacons(taken, room);
    for (unsigned i = 0; i < count; ++i) {
        const c5_beacon_t& frame = taken[i];
        const bool beacon = frame.kind == c5_frame_beacon;
        feed.push(uint64_t(frame.us / 1000), frame.rssi, beacon ? BeaconFeed::Kind::Beacon : BeaconFeed::Kind::Response);
        if (!beacon) continue;
        schedule.heard(uint64_t(frame.us), frame.slot, frame.period_us, frame.late_us);
        noiseFloor = frame.noise;
        beacons.setNoiseFloor(frame.noise);
    }
    // With the queue emptied, everything handed over before now has been seen, and a
    // beacon due before now that is not among it was not heard. A queue that had more
    // than there was room for may still hold it.
    const auto nowUs = uint64_t(esp_timer_get_time());
    uint64_t dueUs;
    while (count < room && feed.room() && schedule.missed(nowUs, dueUs)) {
        feed.pushMissed(dueUs / 1000);
        ++missed;
    }
    feed.trace = traceReadings ? traceFrame : nullptr;
    feed.settle(clockMs(), pose.valid, [&](uint64_t from, uint64_t to, signal::Pose& before, signal::Pose& after) {
        return sampler.span(from, to, before, after);
    }, beacons);
}

void RawCapture::updateWatch(bool active) {
    const bool wanted = active && agc();
    if (listening == wanted) return;
    listening = wanted;
    c5_receiver_watch(wanted ? beacons.target()->bssid.data() : nullptr);
    quiet();
}

void RawCapture::poll(const PoseSampler& sampler, const spectrum::Frame& frame, bool usbHost) {
    traceReadings = usbHost;
    settle(sampler, clockMs(), frame);
    if (listening) hear(sampler);
}

BurstResult RawCapture::capture(SpectrumAcquisition& acquisition, const ui::SpectrumSettings& settings) {
    // The next burst reuses the frame. Submit any burst still waiting for its pose first.
    if (pending) submit(acquisition.frame(), {});
    start = clockMs();
    if (acquisition.capture(settings.fftSize, settings.rateMHz, &end) == BurstResult::Missed) {
        error = "MISSED BURST / RETRYING";
        return BurstResult::Missed;
    }
    const auto& frame = acquisition.frame();
    if (primeGain && (frame.clipped || frame.gainChanged)) {
        submit(frame, {});
        error = frame.clipped ? "GAIN SETTLING / CLIPPED BURST" : "GAIN SETTLING / MIXED BURST";
    } else if (primeGain) {
        // Freeze the receiver's chosen gain for this field and discard the settling burst.
        const bool locked = c5_receiver_tune(settings.centerMHz, settings.rateMHz, frame.gainIndex, settings.filterMHz);
        primeGain = false;
        error = locked ? nullptr : "GAIN LOCK FAILED / CHECK SPECTRUM";
        if (!locked) return BurstResult::GainLockFailed;
    } else {
        error = nullptr;
        pending = true;
        if (!pose.valid) submit(frame, {});
    }
    return BurstResult::Captured;
}

void RawCapture::render(ui::Canvas& canvas, bool reducedMotion) {
    const auto shownAt = clockMs();
    tracker.snapshot(shownAt, pose, displayed);
    beacons.snapshot(shownAt, pose, network);
    views.setReducedMotion(reducedMotion);
    views.renderRaw(canvas, displayed, error, &network);
}

void RawCapture::report(bool rawMode, int centerMHz, const PoseSampler& sampler) {
    if (rawMode && displayed.hasBurst) {
        // The reference number counts yaw zeros. It should stand still through a sweep.
        ESP_LOGI("spectrum", "Vision IQ center=%d MHz AC=%.1f dBFS gain=%u pose=%d reference=%u"
                 " samples=%u sectors=%u cells=%u gain_odd=%u gain_restarts=%u gain_referred=%u"
                 " gain_top=%u pose_stack_min_bytes=%u",
                 centerMHz, double(displayed.acDbfs), unsigned(displayed.gainIndex),
                 int(displayed.poseFresh), unsigned(pose.epoch), displayed.sampleCount,
                 displayed.occupiedSectors, displayed.cellCount, displayed.gainOddBursts,
                 displayed.gainRestarts, displayed.gainReferred,
                 agc() ? gainTop : 0u,
                 sampler.stackFree());
        // The bearing fitted to the raw sweep, as of the page's last frame.
        reportBearing("IQ", displayed, "dBFS");
    }
    c5_heard_t heard;
    c5_receiver_heard(&heard);
    ESP_LOGI("spectrum", "Heard frames=%u %s=%u rssi=%d..%d dBm", unsigned(heard.frames),
             listening ? "network_beacons" : "beacons", unsigned(heard.matches),
             heard.matches ? int(heard.weakest) : 0, heard.matches ? int(heard.strongest) : 0);
    if (listening) {
        // What else the sweep was given of this network: its probe responses, and
        // the beacons that were due and did not come, with the floor they count against.
        ESP_LOGI("spectrum", "Heard network_responses=%u network_missed=%u noise_floor=%d dBm",
                 unsigned(heard.responses), missed, noiseFloor);
        missed = 0;

        // What the page made of those beacons, as of its last frame.
        ESP_LOGI("spectrum", "Vision network ch=%u heard=%d level=%d dBm per_s=%u dropped=%u"
                 " samples=%u sectors=%u cells=%u lock=%d",
                 unsigned(network.network.channel), int(network.heard), network.levelDbm,
                 network.perSecond, unsigned(heard.dropped), network.sampleCount,
                 network.occupiedSectors, network.cellCount, int(network.locked));
        reportBearing("network", network, "dBm");
    }
}

} // namespace warhog::analyser
