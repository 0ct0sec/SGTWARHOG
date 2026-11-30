#include "analyser_boot.hpp"
#include "vision_handoff.hpp"
#include "beacon_clock.hpp"
#include "beacon_feed.hpp"
#include "burst_pose.hpp"
#include "battery_monitor.hpp"
#include "c5_receiver.h"
#include "pose_sampler.hpp"
#include "screen_input.hpp"
#include "warhog/boot_screen.hpp"
#include "warhog/config.hpp"
#include "warhog/spectrum_ui.hpp"
#include "warhog/signal_views.hpp"
#include "warhog/raw_vision.hpp"
#include "warhog_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cmath>
#include <new>

using namespace warhog;
namespace {
uint64_t clockMs() { return uint64_t(esp_timer_get_time() / 1000); }

// With a computer on the USB port, Vision prints every reading it takes: one short line
// each, with the pose it was placed at. tools/vision_model/replay.py reads a capture of
// them back into the model, so a sweep made with the unit can be scored there.
//   b, p  a beacon or a probe response: ms, dBm, heading x10, incline
//   m     a beacon due and not heard: ms, 0, heading x10, incline
//   r     a raw burst: ms, dBFS x10, heading x10, incline, gain index, 1 clipped + 2 mixed gain
// A reading without a pose has -1 for its heading and incline.
bool traceReadings = false;
void traceReading(char kind, uint64_t ms, int level, const signal::Pose& pose, int gain = -1, int flags = 0) {
    if (!traceReadings) return;
    const int yaw = pose.valid ? int(std::lround(pose.yawDeg * 10)) : -1;
    const int incline = pose.valid ? int(std::lround(pose.pitchDeg)) : -1;
    if (gain < 0) ESP_LOGI("trace", "%c %u %d %d %d", kind, unsigned(ms), level, yaw, incline);
    else ESP_LOGI("trace", "%c %u %d %d %d %d %d", kind, unsigned(ms), level, yaw, incline, gain, flags);
}
void traceFrame(BeaconFeed::Kind kind, uint64_t ms, int rssiDbm, const signal::Pose& pose) {
    traceReading(kind == BeaconFeed::Kind::Beacon ? 'b' : kind == BeaconFeed::Kind::Response ? 'p' : 'm', ms, rssiDbm, pose);
}

// Keep the uncommitted burst in Instrument::frame until the next fresh IMU
// read brackets it. Missing pose still permits scalar and FFT measurements.
// With a network picked in Recon and the receiver on its channel, the same sweep also
// takes that network's beacons and probe responses, which the MAC goes on decoding around
// the bursts, and counts the beacons that were due and did not come.
struct RawCapture {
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

    // Held at the gain the idle receiver chooses, the MAC on this board decoded nothing
    // stronger than about -71 dBm: a network would fall silent as the handset closed on
    // it. So with a network watched the gain stays on hardware AGC. That moves it with
    // every frame, and the raw field takes a new gain as its own only after eight clean
    // bursts running at it. Raw I/Q alone keeps its held gain and its run of two.
    // On this board the resting level fell one dB for each index below the top of the
    // table, over its top stage. So under AGC a burst taken anywhere in that stage enters
    // the field at the level it would have read at the top, and only a burst from below
    // the stage is set aside.
    bool agc() const { return beacons.watching(); }
    void resetField(const ui::SpectrumSettings& settings) {
        tracker.reset(settings.centerMHz, settings.rateMHz, agc() ? 8 : 2, agc() ? gainTop : 0);
    }
    void reset(const ui::SpectrumSettings& settings) {
        resetField(settings);
        beacons.reset();
        quiet();
        pending = false;
        pose = {};
    }
    // The receiver's queue was let go, so what waited here goes too, and the schedule
    // starts again at the next beacon: nothing was listened for in between.
    void quiet() {
        feed.clear();
        schedule.reset();
    }
    // The network is watched only while the receiver sits on its channel's center, which
    // is where its beacons are sent. Tuned anywhere else the page is raw I/Q alone.
    void open(const ui::SpectrumSettings& settings, const ScanObservation* picked) {
        const bool onChannel = picked && settings.centerMHz == channelFrequency(picked->channel);
        beacons.watch(onChannel ? *picked : ScanObservation{});
        gainTop = 0;
        reset(settings);
        views.openRaw();
        primeGain = settings.autoGain && !agc();
        error = nullptr;
    }
    // The receiver knows the top of its gain table once it is tuned: after open(), and
    // before the first burst of this tuning.
    void tuned(const ui::SpectrumSettings& settings, unsigned top) {
        gainTop = top;
        resetField(settings);
        error = nullptr;
    }
    void submit(const spectrum::Frame& frame, const signal::Pose& at) {
        const uint64_t ms = start + (end - start) / 2;
        tracker.ingest(frame, ms, at);
        traceReading('r', ms, int(std::lround(frame.acDbfs * 10)), at, frame.gainIndex,
                     (frame.clipped ? 1 : 0) | (frame.gainChanged ? 2 : 0));
        pending = false;
    }
    // A burst is placed between the sampler's readings on either side of it, however much
    // later this loop comes round. It waits up to 100 ms for the one that follows it.
    void settle(const PoseSampler& sampler, uint64_t now, const spectrum::Frame& frame) {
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
    void hear(const PoseSampler& sampler) {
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
        feed.trace = traceFrame;
        feed.settle(clockMs(), pose.valid, [&](uint64_t from, uint64_t to, signal::Pose& before, signal::Pose& after) {
            return sampler.span(from, to, before, after);
        }, beacons);
    }
};

struct Instrument {
    ui::SpectrumUi screen;
    spectrum::Processor processor;
    spectrum::Frame frame{};
    spectrum::Sweep::Dwell dwell{};
    uint32_t samples[1024]{};
    RawCapture raw;

    bool capture(unsigned count, unsigned rateMHz, uint64_t *finished = nullptr) {
        if (count > sizeof(samples) / sizeof(samples[0]) || !c5_receiver_capture(samples, count)) return false;
        if (finished) *finished = clockMs();
        return processor.process(samples, count, rateMHz * 1000000U, frame);
    }
};

struct SweepAcquisition {
    static constexpr int64_t SettleUs = 20000;
    bool tuned = false;
    int64_t captureAtUs = 0, passStartedUs = 0;

    void tune(const ui::SpectrumUi& screen) {
        using spectrum::Sweep;
        const auto& sweep = screen.sweep();
        if (sweep.dwellIndex() == 0) passStartedUs = esp_timer_get_time();
        const auto& settings = screen.settings();
        tuned = c5_receiver_tune(sweep.centerMHz(), Sweep::RateMHz, settings.autoGain ? -1 : settings.gainIndex,
                                 Sweep::FilterMHz);
        captureAtUs = esp_timer_get_time() + SettleUs;
    }

    // Returns true whenever the panorama available for tap-to-tune changes.
    bool step(Instrument& instrument) {
        using spectrum::Sweep;
        auto& screen = instrument.screen;
        if (!captureAtUs) tune(screen);
        if (esp_timer_get_time() < captureAtUs) return false;
        const auto& sweep = screen.sweep();
        const int center = sweep.centerMHz();
        const bool captured = tuned && c5_receiver_capture(instrument.samples, Sweep::FftSize) &&
                              instrument.processor.processSweep(instrument.samples, Sweep::FftSize, instrument.dwell);
        if (!captured)
            screen.setStatus(tuned ? "SWEEP CAPTURE MISSED" : "SWEEP TUNE FAILED");
        const auto finishedUs = esp_timer_get_time();
        const auto elapsedMs = (finishedUs - passStartedUs) / 1000;
        ESP_LOGD("spectrum", "Sweep dwell center=%d MHz at_ms=%lld captured=%d",
                 center, static_cast<long long>(finishedUs / 1000), int(captured));
        screen.finishSweepDwell(captured ? &instrument.dwell : nullptr, elapsedMs);
        if (sweep.dwellIndex() == 0) {
            const unsigned misses = unsigned(sweep.missedDwells());
            const unsigned bursts = unsigned(sweep.dwellCount()) - misses;
            ESP_LOGI("spectrum", "Sweep band=%s GHz pass=%u bursts=%u missed=%u span_ms=%lld sampled_us=%.1f",
                     center < 3000 ? "2.4" : "5", sweep.passes(), bursts, misses,
                     static_cast<long long>(elapsedMs), double(bursts) * Sweep::FftSize / Sweep::RateMHz);
        }
        const bool panoramaChanged = !sweep.passes() || sweep.dwellIndex() == 0;
        tune(screen); // The next dwell settles during paint, input polling and the task delay.
        return panoramaChanged;
    }

    TickType_t waitTicks() const {
        const auto leftUs = captureAtUs - esp_timer_get_time();
        // Always yield, even if painting took the whole settling interval.
        return leftUs > 0 ? 1 + pdMS_TO_TICKS(leftUs / 1000) : 1;
    }
};

bool armReturnToRecon() {
    const auto* factory = installedImage(BootApp::Recon);
    return factory && esp_ota_set_boot_partition(factory) == ESP_OK;
}
}

extern "C" void app_main() {
    // Set the next boot before touching the PHY. A reset or watchdog during
    // an instrument session should bring the board back to its survey image.
    ScanObservation entryTarget;
    const bool fromVision = iqhandoff::take(BootApp::Analyser, entryTarget);
    // A request for the survey image's list is that image's to take. One left over here
    // must not ride a later restart.
    iqhandoff::takeListRequest();
    const bool returnArmed = armReturnToRecon();
    if (warhog_board_init() != ESP_OK) {
        ESP_LOGE("spectrum", "Board initialization failed");
        if (returnArmed) esp_restart();
        return;
    }
    auto* memory = heap_caps_malloc(sizeof(Instrument), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    auto* pixels = static_cast<uint16_t*>(heap_caps_malloc(ui::Width * ui::Height * sizeof(uint16_t),
                                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!memory || !pixels) {
        ESP_LOGE("spectrum", "Instrument PSRAM unavailable");
        if (returnArmed) esp_restart();
        return;
    }
    auto& instrument = *new(memory) Instrument{};
    auto& screen = instrument.screen;
    auto& raw = instrument.raw;
    const ScanObservation* picked = fromVision ? &entryTarget : nullptr;
    bool rawMode = fromVision && screen.setInitialCenter(channelFrequency(entryTarget.channel));
    if (rawMode) raw.open(screen.settings(), picked);
    // Recon may have measured the gyro's resting offset moments ago.
    static PoseSampler poseSampler;
    float gyroBias[3];
    if (iqhandoff::takeGyroBias(gyroBias)) {
        warhog_board_set_pose_bias(gyroBias);
        poseSampler.seedBias(gyroBias);
    }
    if (!poseSampler.begin()) ESP_LOGE("spectrum", "Pose task allocation failed");
    Config preferences;
    std::string error;
    const bool configValid = !warhog_board_sd_ready() || loadConfig(preferences, "/sdcard/warhog.json", error);
    if (!configValid) ESP_LOGW("spectrum", "Using display defaults: %s", error.c_str());
    ui::Canvas canvas(pixels);
    canvas.setDaylight(preferences.daylight);
    ui::BootScreen boot(ui::BootMode::Spectrum);
    ui::BootStatus bootStatus{"starting receiver", 25};
    bool booting = true, lit = false, firstPlotShown = false;
    ScreenInput input(esp_timer_get_time() / 1000);
    HandsetMotion rawMotion;
    auto present = [&] {
        if (warhog_board_present(pixels) != ESP_OK) return false;
        if (!lit) lit = warhog_board_set_brightness(preferences.brightness) == ESP_OK;
        return lit;
    };
    auto drawBoot = [&] {
        boot.render(canvas, bootStatus, uint32_t(esp_timer_get_time() / 1000), preferences.reducedMotion);
        if (!present()) return;
        if (boot.presented(uint32_t(esp_timer_get_time() / 1000)))
            booting = false;
    };
    if (!returnArmed) {
        bootStatus = {"check recon image", 25, ui::BootResult::Failed};
        screen.setStatus("CHECK RECON IMAGE");
    }
    drawBoot();

    const bool receiverReady = returnArmed && c5_receiver_init();
    if (!receiverReady) raw.error = "RECEIVER UNAVAILABLE";
    // The receiver queues the picked network's beacons while a plot of them is on screen.
    // The rest of the time it counts every beacon on the channel for the console.
    bool listening = false;
    auto listen = [&](bool wanted) {
        if (wanted == listening) return;
        listening = wanted;
        c5_receiver_watch(wanted ? entryTarget.bssid.data() : nullptr);
        raw.quiet();
    };
    if (receiverReady) {
        bootStatus = {"tuning receiver", 50};
        drawBoot();
    } else if (returnArmed) {
        bootStatus = {"receiver init failed", 25, ui::BootResult::Failed};
        screen.setStatus("RECEIVER INIT FAILED");
    }
    bool configure = receiverReady, tuned = false;
    SweepAcquisition sweepRx;
    bool controlsVisible = false, blanked = false;
    static BatteryMonitor battery;
    battery.start(BatteryMode::Spectrum);
    // Recon takes over the IMU. Hand it the gyro offset this session measured.
    auto restartIntoRecon = [&] {
        float bias[3];
        if (poseSampler.bias(bias)) iqhandoff::keepGyroBias(bias);
        battery.beforeRestart();
        esp_restart();
    };
    ui::BatteryPage batteryPage;
    int64_t nextCapture = 0;
    int64_t nextSweepPaintMs = 0;
    int64_t nextRawPaintMs = 0;
    unsigned bursts = 0, misses = 0;
    int64_t observedFrom = 0;
    while (true) {
        const int64_t now = esp_timer_get_time() / 1000;
        const bool batteryUpdated = battery.poll(now);
        if (batteryUpdated)
            screen.setBattery(battery.status, battery.usbHost);
        warhog_touch_t contact{};
        const bool valid = firstPlotShown && warhog_board_touch_read(&contact) == ESP_OK;
        const bool tapped = input.sample(now, valid, contact.pressed, contact.x, contact.y, controlsVisible);
        const auto batteryHeader = screen.sweeping() ? ui::BatteryPage::Header::Sweep : ui::BatteryPage::Header::Spectrum;
        if (tapped && batteryPage.active()) {
            const uint32_t run = batteryPage.touch(input.x(), input.y(), battery.details);
            if (run) battery.confirm(run);
        } else if (tapped && rawMode) {
            const auto action = raw.views.touchRaw(input.x(), input.y());
            if (action == ui::RawAction::Recon || action == ui::RawAction::Targets) {
                // WARDRIVE on the mode sheet restarts into the survey's pages. TARGETS in
                // the rail restarts into its list. A ticket names the network plotted here
                // so the list can mark it. Without one the list opens unmarked.
                if (returnArmed || armReturnToRecon()) {
                    if (action == ui::RawAction::Targets &&
                        !(fromVision && iqhandoff::selectBoot(BootApp::Recon, entryTarget)))
                        iqhandoff::keepListRequest();
                    restartIntoRecon();
                } else raw.error = "WARDRIVE BOOT FAILED";
            } else if (action == ui::RawAction::Spectrum) {
                rawMode = false;
                raw.pending = false;
                configure = receiverReady;
                screen.markGap();
            }
        } else if (tapped && !screen.choosingMode() &&
                   ui::BatteryPage::hitHeader(batteryHeader, input.x(), input.y())) {
            // The mode sheet takes every tap, the header above it included.
            batteryPage.open();
        } else if (tapped) {
            const auto action = screen.touch(input.x(), input.y());
            if (action == ui::SpectrumAction::OpenRaw) {
                rawMode = true;
                raw.open(screen.settings(), picked);
                if (!receiverReady) raw.error = "RECEIVER UNAVAILABLE";
                configure = receiverReady;
                nextRawPaintMs = 0;
            } else if (action == ui::SpectrumAction::Exit) {
                if (returnArmed || armReturnToRecon()) restartIntoRecon();
                screen.setStatus("WARDRIVE BOOT FAILED");
            } else if (action == ui::SpectrumAction::Reconfigure && receiverReady) {
                sweepRx = {};
                configure = !screen.sweeping();
            }
        }
        const bool sleeping = firstPlotShown && input.idle(now, preferences.screenTimeoutSeconds);
        // The IMU runs for a Vision plot that is on screen and for nothing else.
        poseSampler.run(rawMode && !sleeping);
        listen(receiverReady && rawMode && !sleeping && raw.beacons.watching());
        if (sleeping) {
            if (!blanked) {
                if (rawMode) raw.reset(screen.settings());
                if (!screen.triggerArmed()) screen.markGap();
                controlsVisible = false;
                // SLPIN can fail after the backlight has already gone dark.
                lit = false;
                blanked = warhog_board_set_brightness(0) == ESP_OK;
            }
            // An armed one-shot keeps sampling with the panel off.
            if (rawMode || !screen.triggerArmed()) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
        } else {
            blanked = false;
        }
        if (rawMode) {
            // The trace is for a computer that is listening. On the pack alone it is not written.
            traceReadings = battery.usbHost;
            raw.settle(poseSampler, clockMs(), instrument.frame);
            if (listening) raw.hear(poseSampler);
            // Turning the handset is how the field is swept. Without this the screen would
            // sleep on its timer in the middle of a sweep and take the sweep with it.
            if (rawMotion.moved(raw.pose.valid, raw.pose.epoch, raw.pose.yawDeg, raw.pose.pitchDeg, raw.pose.ms))
                input.keepAwake(now);
        }
        const auto& settings = screen.settings();
        bool acquiringSweep = false, panoramaChanged = false, traceUpdated = false;
        if (screen.sweeping()) {
            // A tap is delivered on release. Keep the pressed panorama stable
            // so its selected bin belongs to the trace the operator touched.
            acquiringSweep = receiverReady && !screen.frozen() && (batteryPage.active() || !(valid && contact.pressed));
            if (acquiringSweep) panoramaChanged = sweepRx.step(instrument);
        } else if (configure) {
            traceUpdated = true;
            configure = false;
            // A fixed gain set in Spectrum gives way to AGC while a network is watched.
            const int gain = settings.autoGain || (rawMode && raw.agc()) ? -1 : settings.gainIndex;
            tuned = c5_receiver_tune(settings.centerMHz, settings.rateMHz, gain, settings.filterMHz);
            if (tuned) {
                if (rawMode) raw.tuned(settings, c5_receiver_gain_max());
                if (booting) bootStatus = {"awaiting first frame", 75};
                screen.setGainMax(c5_receiver_gain_max());
                screen.setStatus(nullptr);
                nextCapture = now + (rawMode ? 20 : 0);
                bursts = misses = 0;
                observedFrom = now;
                ESP_LOGI("spectrum", "RX center=%d MHz rate=%d MS/s filter=%d MHz fft=%d gain=%d",
                         settings.centerMHz, settings.rateMHz, settings.filterMHz, settings.fftSize, gain);
            } else {
                if (rawMode) raw.error = "TUNE FAILED / CHECK SPECTRUM";
                if (booting) bootStatus = {"tune failed", 50, ui::BootResult::Failed};
                screen.setStatus("TUNE FAILED / CHANGE SETUP");
            }
        } else if (tuned && (rawMode || !screen.frozen()) && now >= nextCapture) {
            traceUpdated = true;
            const auto count = static_cast<unsigned>(settings.fftSize);
            if (rawMode) {
                if (raw.pending) raw.submit(instrument.frame, {});
                raw.start = clockMs();
            }
            if (instrument.capture(count, settings.rateMHz, rawMode ? &raw.end : nullptr)) {
                const bool armed = screen.triggerArmed();
                if (!rawMode) screen.ingest(instrument.frame);
                else if (raw.primeGain && (instrument.frame.clipped || instrument.frame.gainChanged)) {
                    raw.submit(instrument.frame, {});
                    raw.error = instrument.frame.clipped ? "GAIN SETTLING / CLIPPED BURST" : "GAIN SETTLING / MIXED BURST";
                }
                else if (raw.primeGain) {
                    // Freeze the receiver's chosen gain for this field, then discard the settling burst.
                    tuned = c5_receiver_tune(settings.centerMHz, settings.rateMHz,
                                             instrument.frame.gainIndex, settings.filterMHz);
                    raw.primeGain = false;
                    raw.error = tuned ? nullptr : "GAIN LOCK FAILED / CHECK SPECTRUM";
                    if (!tuned && booting) bootStatus = {"gain lock failed", 75, ui::BootResult::Failed};
                } else {
                    raw.error = nullptr;
                    raw.pending = true;
                    if (!raw.pose.valid) raw.submit(instrument.frame, {});
                }
                if (!rawMode && armed && screen.frozen()) {
                    // A held DISARM or FREEZE contact now sits over ARM or RESUME.
                    if (!batteryPage.active()) input.cancelPendingTap();
                    ESP_LOGI("spectrum", "Single shot center=%d MHz threshold=%d dBFS peak=%.1f dBFS",
                             settings.centerMHz, screen.triggerDbfs(), double(instrument.frame.peakDbfs));
                }
                if (booting && tuned)
                    bootStatus = configValid ? ui::BootStatus{"first frame captured", 100, ui::BootResult::Ready}
                                             : ui::BootStatus{"using defaults", 100, ui::BootResult::Limited};
                ++bursts;
                nextCapture = now + 80;
            } else {
                if (rawMode) raw.error = "MISSED BURST / RETRYING";
                screen.setStatus("MISSED CAPTURE / RETRYING");
                ++misses;
                if (booting && misses >= 3 && bootStatus.result == ui::BootResult::Working)
                    bootStatus = {"retrying capture", 75, ui::BootResult::Limited};
                nextCapture = now + 250;
            }
            if (now - observedFrom >= 10000) {
                // The stack figure is the least this task has had free, of its 8 KB, whatever it drew.
                ESP_LOGI("spectrum", "RX bursts=%u missed=%u span_ms=%lld sampled_us=%.1f free_internal=%u"
                         " stack_min_bytes=%u",
                         bursts, misses, static_cast<long long>(now - observedFrom),
                         double(bursts) * count / settings.rateMHz,
                         unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                         unsigned(uxTaskGetStackHighWaterMark(nullptr)));
                if (rawMode && raw.displayed.hasBurst) {
                    // The reference number counts yaw zeros. It should stand still through a sweep.
                    ESP_LOGI("spectrum", "Vision IQ center=%d MHz AC=%.1f dBFS gain=%u pose=%d reference=%u"
                             " samples=%u sectors=%u cells=%u gain_odd=%u gain_restarts=%u gain_referred=%u"
                             " gain_top=%u pose_stack_min_bytes=%u",
                             settings.centerMHz, double(raw.displayed.acDbfs), unsigned(raw.displayed.gainIndex),
                             int(raw.displayed.poseFresh), unsigned(raw.pose.epoch), raw.displayed.sampleCount,
                             raw.displayed.occupiedSectors, raw.displayed.cellCount, raw.displayed.gainOddBursts,
                             raw.displayed.gainRestarts, raw.displayed.gainReferred,
                             raw.agc() ? raw.gainTop : 0u,
                             poseSampler.stackFree());
                    // The bearing fitted to the raw sweep, as of the page's last frame.
                    const auto& fit = raw.displayed.bearing;
                    ESP_LOGI("spectrum", "Vision IQ bearing fit=%d lock=%d deg=%d spread=%d arc=%u bins=%u"
                             " swing=%.1f dB mean=%.1f dBFS",
                             int(fit.valid), int(raw.displayed.locked), int(fit.deg + 0.5f), int(fit.sigmaDeg + 0.5f),
                             unsigned(fit.arcDeg), unsigned(fit.bins), double(fit.swingDb), double(fit.meanDb));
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
                             unsigned(heard.responses), raw.missed, raw.noiseFloor);
                    raw.missed = 0;
                }
                if (listening) {
                    // What the page made of those beacons, as of its last frame.
                    const auto& fit = raw.network.bearing;
                    ESP_LOGI("spectrum", "Vision network ch=%u heard=%d level=%d dBm per_s=%u dropped=%u"
                             " samples=%u sectors=%u cells=%u lock=%d",
                             unsigned(raw.network.network.channel), int(raw.network.heard), raw.network.levelDbm,
                             raw.network.perSecond, unsigned(heard.dropped), raw.network.sampleCount,
                             raw.network.occupiedSectors, raw.network.cellCount, int(raw.network.locked));
                    ESP_LOGI("spectrum", "Vision network bearing fit=%d lock=%d deg=%d spread=%d arc=%u bins=%u"
                             " swing=%.1f dB mean=%.1f dBm",
                             int(fit.valid), int(raw.network.locked), int(fit.deg + 0.5f), int(fit.sigmaDeg + 0.5f),
                             unsigned(fit.arcDeg), unsigned(fit.bins), double(fit.swingDb), double(fit.meanDb));
                }
                observedFrom = now;
                bursts = misses = 0;
            }
        }
        if (booting) drawBoot();
        // Publish every visible first-pass update and bank swap before polling touch again.
        // While a later pass fills the hidden bank, only the progress readout needs refreshing.
        const bool sweepProgress = acquiringSweep && now >= nextSweepPaintMs;
        const bool instrumentUpdated = !batteryPage.active() && (traceUpdated || panoramaChanged || sweepProgress);
        if (!booting && !sleeping && (batteryUpdated || instrumentUpdated || tapped || !controlsVisible ||
                                      (rawMode && now >= nextRawPaintMs))) {
            if (batteryPage.active()) batteryPage.render(canvas, battery.details, true, battery.status, battery.usbHost);
            else if (rawMode) {
                const auto shownAt = clockMs();
                raw.tracker.snapshot(shownAt, raw.pose, raw.displayed);
                raw.beacons.snapshot(shownAt, raw.pose, raw.network);
                raw.views.setReducedMotion(preferences.reducedMotion);
                raw.views.renderRaw(canvas, raw.displayed, raw.error, &raw.network);
                nextRawPaintMs = now + 80;
            }
            else screen.render(canvas);
            controlsVisible = present();
            if (screen.sweeping()) nextSweepPaintMs = esp_timer_get_time() / 1000 + 100;
            if (controlsVisible && !firstPlotShown) {
                firstPlotShown = true;
                input = ScreenInput(esp_timer_get_time() / 1000);
                ESP_LOGI("spectrum", "Boot: %s", bootStatus.line);
            }
        }
        vTaskDelay(acquiringSweep ? sweepRx.waitTicks() : pdMS_TO_TICKS(20));
    }
}
