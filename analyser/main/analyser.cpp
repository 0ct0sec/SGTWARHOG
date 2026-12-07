#include "spectrum/acquisition.hpp"
#include "vision/raw_capture.hpp"
#include "vision/target_discovery.hpp"
#include "warhog/device/boot_image.hpp"
#include "warhog/device/vision_handoff.hpp"
#include "warhog/device/battery_monitor.hpp"
#include "warhog/device/pose_sampler.hpp"
#include "warhog/device/screen_input.hpp"
#include "warhog/battery_page.hpp"
#include "warhog/boot_screen.hpp"
#include "warhog/device/config_store.hpp"
#include "warhog/spectrum_ui.hpp"
#include "warhog_board.h"
#include "c5_receiver.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <new>
#include <string>

using namespace warhog;
using namespace warhog::analyser;

namespace {

struct Instrument {
    ui::SpectrumUi screen;
    SpectrumAcquisition acquisition;
    RawCapture raw;
    TargetDiscovery discovery;
    signal::TargetList targets;
    uint64_t listAt = 0;

    // A row belongs to the list on the glass. Prefer the latest observation of that
    // BSSID, or recover the row with its original timestamp if discovery evicted it.
    signal::TargetPick selectShown(const ScanObservation& row, uint64_t now) {
        for (unsigned i = 0; i < targets.count; ++i) {
            if (targets.rows[i].bssid == row.bssid)
                return discovery.catalog.selectDisplayed(row, listAt - targets.agesMs[i], now,
                                                         ui::SpectrumUi::supportsCenter);
        }
        return signal::TargetPick::Expired;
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
    ScanObservation picked;
    const bool fromVision = iqhandoff::take(BootApp::Analyser, picked);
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
    auto& acquisition = instrument.acquisition;
    auto& raw = instrument.raw;
    auto& discovery = instrument.discovery;
    bool rawMode = fromVision && screen.setInitialCenter(channelFrequency(picked.channel));
    if (rawMode) {
        const auto now = esp_timer_get_time() / 1000;
        discovery.catalog.observe(picked, now);
        discovery.catalog.select(picked.bssid, now);
        raw.open(screen.settings(), &picked);
    }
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
    const bool configValid = !warhog_board_sd_ready() || loadConfig(preferences, ConfigPath, error);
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
        screen.setStatus("CHECK RECON IMAGE", ui::SpectrumReceiver::Unavailable);
    }
    drawBoot();

    const bool receiverReady = returnArmed && c5_receiver_init();
    if (!receiverReady) raw.setError("RECEIVER UNAVAILABLE");
    if (receiverReady) {
        bootStatus = {"tuning receiver", 50};
        drawBoot();
    } else if (returnArmed) {
        bootStatus = {"receiver init failed", 25, ui::BootResult::Failed};
        screen.setStatus("RECEIVER INIT FAILED", ui::SpectrumReceiver::Unavailable);
    }
    bool configure = receiverReady, tuned = false;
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
        const bool tapped = input.sample(now, valid, contact.contacts, contact.x, contact.y, controlsVisible);
        const auto batteryHeader = screen.sweeping() ? ui::BatteryPage::Header::Sweep : ui::BatteryPage::Header::Spectrum;
        if (tapped && batteryPage.active()) {
            const uint32_t run = batteryPage.touch(input.x(), input.y(), battery.details);
            if (run) battery.confirm(run);
        } else if (tapped && rawMode) {
            ScanObservation row;
            const auto action = raw.touch(input.x(), input.y(), row);
            if (action == ui::RawAction::Recon) {
                if (returnArmed || armReturnToRecon()) restartIntoRecon();
                raw.setError("WARDRIVE BOOT FAILED");
            } else if (action == ui::RawAction::Targets) {
                raw.cancelBurst();
                raw.setError(nullptr);
                tuned = false;
                ESP_LOGI("spectrum", "Vision target list opened");
            } else if (action == ui::RawAction::Select && receiverReady) {
                const auto result = instrument.selectShown(row, now);
                if (result == signal::TargetPick::Selected) {
                    picked = *discovery.catalog.selected();
                    screen.setInitialCenter(channelFrequency(picked.channel));
                    raw.open(screen.settings(), &picked);
                    configure = receiverReady;
                    ESP_LOGI("spectrum", "Vision target selected: channel=%u listed=%u",
                             unsigned(picked.channel), instrument.targets.count);
                } else raw.rejectPick(result);
            } else if (action == ui::RawAction::Plot) {
                raw.reset(screen.settings());
                if (!receiverReady) raw.setError("RECEIVER UNAVAILABLE");
                configure = receiverReady;
            } else if (action == ui::RawAction::Spectrum) {
                rawMode = false;
                raw.cancelBurst();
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
                raw.open(screen.settings(), &picked);
                if (!receiverReady) raw.setError("RECEIVER UNAVAILABLE");
                configure = receiverReady;
                nextRawPaintMs = 0;
            } else if (action == ui::SpectrumAction::Exit) {
                if (returnArmed || armReturnToRecon()) restartIntoRecon();
                screen.setNotice("WARDRIVE BOOT FAILED");
            } else if (action == ui::SpectrumAction::Reconfigure && receiverReady) {
                acquisition.resetSweep();
                configure = !screen.sweeping();
            }
        }
        const bool sleeping = firstPlotShown && input.idle(now, preferences.screenTimeoutSeconds);
        const bool picking = rawMode && raw.wantsTargets();
        const bool plotting = rawMode && !picking;
        // The IMU runs for a Vision plot that is on screen and for nothing else.
        poseSampler.run(plotting && !sleeping);
        raw.updateWatch(plotting && !sleeping && tuned && !configure);
        if (!picking || sleeping) discovery.stop();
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
        if (picking) {
            const char* scanNotice = nullptr;
            if (!receiverReady) scanNotice = "RECEIVER UNAVAILABLE";
            else if (!discovery.poll(now, preferences.country.c_str())) scanNotice = "SCAN FAILED / RETRYING";
            if (tapped || !controlsVisible || now >= nextRawPaintMs) {
                // Hold both the rendered rows and their timestamps through a press.
                if (valid && !contact.contacts) {
                    instrument.listAt = now;
                    discovery.catalog.targets(now, instrument.targets);
                }
                raw.renderTargets(canvas, instrument.targets, scanNotice);
                controlsVisible = present();
                nextRawPaintMs = now + 100;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (plotting) {
            raw.poll(poseSampler, acquisition.frame(), battery.usbHost);
            const auto& pose = raw.currentPose();
            // Turning the handset is how the field is swept. Without this the screen would
            // sleep on its timer in the middle of a sweep and take the sweep with it.
            if (rawMotion.moved(pose.valid, pose.epoch, pose.yawDeg, pose.pitchDeg, pose.ms))
                input.keepAwake(now);
        }
        const auto& settings = screen.settings();
        bool acquiringSweep = false, panoramaChanged = false, traceUpdated = false;
        if (screen.sweeping()) {
            // A tap is delivered on release. Keep the pressed panorama stable
            // so its selected bin belongs to the trace the operator touched.
            acquiringSweep = receiverReady && !screen.frozen() && (batteryPage.active() || !(valid && contact.contacts));
            if (acquiringSweep) panoramaChanged = acquisition.stepSweep(screen);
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
                if (rawMode) raw.setError("TUNE FAILED / CHECK SPECTRUM");
                if (booting) bootStatus = {"tune failed", 50, ui::BootResult::Failed};
                screen.setTuneFailed();
            }
        } else if (tuned && (rawMode || !screen.frozen()) && now >= nextCapture) {
            traceUpdated = true;
            const auto count = static_cast<unsigned>(settings.fftSize);
            const auto result = rawMode ? raw.capture(acquisition, settings)
                                        : acquisition.capture(count, settings.rateMHz);
            if (result != BurstResult::Missed) {
                const bool armed = screen.triggerArmed();
                if (!rawMode) screen.ingest(acquisition.frame());
                if (result == BurstResult::GainLockFailed) {
                    tuned = false;
                    if (booting) bootStatus = {"gain lock failed", 75, ui::BootResult::Failed};
                }
                if (!rawMode && armed && screen.frozen()) {
                    // A held DISARM or FREEZE contact now sits over ARM or RESUME.
                    if (!batteryPage.active()) input.cancelPendingTap();
                    ESP_LOGI("spectrum", "Single shot center=%d MHz threshold=%d dBFS peak=%.1f dBFS",
                             settings.centerMHz, screen.triggerDbfs(), double(acquisition.frame().peakDbfs));
                }
                if (booting && tuned)
                    bootStatus = configValid ? ui::BootStatus{"first frame captured", 100, ui::BootResult::Ready}
                                             : ui::BootStatus{"using defaults", 100, ui::BootResult::Limited};
                ++bursts;
                nextCapture = now + 80;
            } else {
                screen.setStatus("MISSED CAPTURE / RETRYING", ui::SpectrumReceiver::Retrying);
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
                raw.report(rawMode, settings.centerMHz, poseSampler);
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
                raw.render(canvas, preferences.reducedMotion);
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
        vTaskDelay(acquiringSweep ? acquisition.waitTicks() : pdMS_TO_TICKS(20));
    }
}
