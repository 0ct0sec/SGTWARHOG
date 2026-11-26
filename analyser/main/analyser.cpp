#include "analyser_boot.hpp"
#include "c5_receiver.h"
#include "screen_input.hpp"
#include "warhog/boot_screen.hpp"
#include "warhog/config.hpp"
#include "warhog/spectrum_ui.hpp"
#include "warhog_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <new>

using namespace warhog;
namespace {
struct Instrument {
    ui::SpectrumUi screen;
    spectrum::Processor processor;
    spectrum::Frame frame{};
    uint32_t samples[1024]{};
};

bool armReturnToRecon() {
    const auto* factory = installedImage(BootApp::Recon);
    return factory && esp_ota_set_boot_partition(factory) == ESP_OK;
}
}

extern "C" void app_main() {
    // Set the next boot before touching the PHY. A reset or watchdog during
    // an instrument session should bring the board back to its survey image.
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
    if (receiverReady) {
        bootStatus = {"tuning receiver", 50};
        drawBoot();
    } else if (returnArmed) {
        bootStatus = {"receiver init failed", 25, ui::BootResult::Failed};
        screen.setStatus("RECEIVER INIT FAILED");
    }
    bool configure = receiverReady, tuned = false;
    bool controlsVisible = false, blanked = false;
    int64_t nextCapture = 0;
    unsigned bursts = 0, misses = 0;
    int64_t observedFrom = 0;
    while (true) {
        const int64_t now = esp_timer_get_time() / 1000;
        warhog_touch_t contact{};
        const bool valid = firstPlotShown && warhog_board_touch_read(&contact) == ESP_OK;
        if (input.sample(now, valid, contact.pressed, contact.x, contact.y, controlsVisible)) {
            const auto action = screen.touch(input.x(), input.y());
            if (action == ui::SpectrumAction::Exit) {
                if (returnArmed || armReturnToRecon()) esp_restart();
                screen.setStatus("RECON BOOT FAILED");
            } else if (action == ui::SpectrumAction::Reconfigure && receiverReady) {
                configure = true;
            }
        }
        const bool sleeping = firstPlotShown && input.idle(now, preferences.screenTimeoutSeconds);
        if (sleeping) {
            if (!blanked) {
                if (!screen.triggerArmed()) screen.markGap();
                controlsVisible = false;
                // SLPIN can fail after the backlight has already gone dark.
                lit = false;
                blanked = warhog_board_set_brightness(0) == ESP_OK;
            }
            // An armed one-shot keeps sampling with the panel off.
            if (!screen.triggerArmed()) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
        } else {
            blanked = false;
        }
        const auto& settings = screen.settings();
        if (configure) {
            configure = false;
            tuned = c5_receiver_tune(settings.centerMHz, settings.rateMHz,
                                     settings.autoGain ? -1 : settings.gainIndex, settings.filterMHz);
            if (tuned) {
                if (booting) bootStatus = {"awaiting first frame", 75};
                screen.setGainMax(c5_receiver_gain_max());
                screen.setStatus(nullptr);
                nextCapture = now;
                bursts = misses = 0;
                observedFrom = now;
                ESP_LOGI("spectrum", "RX center=%d MHz rate=%d MS/s filter=%d MHz fft=%d gain=%d",
                         settings.centerMHz, settings.rateMHz, settings.filterMHz, settings.fftSize,
                         settings.autoGain ? -1 : settings.gainIndex);
            } else {
                if (booting) bootStatus = {"tune failed", 50, ui::BootResult::Failed};
                screen.setStatus("TUNE FAILED / CHANGE SETUP");
            }
        } else if (tuned && !screen.frozen() && now >= nextCapture) {
            const auto count = static_cast<unsigned>(settings.fftSize);
            if (count <= sizeof(instrument.samples) / sizeof(instrument.samples[0]) &&
                c5_receiver_capture(instrument.samples, count) &&
                instrument.processor.process(instrument.samples, count, settings.rateMHz * 1000000U, instrument.frame)) {
                const bool armed = screen.triggerArmed();
                screen.ingest(instrument.frame);
                if (armed && screen.frozen()) {
                    // A held DISARM or FREEZE contact now sits over ARM or RESUME.
                    input.cancelPendingTap();
                    ESP_LOGI("spectrum", "Single shot center=%d MHz threshold=%d dBFS peak=%.1f dBFS",
                             settings.centerMHz, screen.triggerDbfs(), double(instrument.frame.peakDbfs));
                }
                if (booting)
                    bootStatus = configValid ? ui::BootStatus{"first frame captured", 100, ui::BootResult::Ready}
                                             : ui::BootStatus{"using defaults", 100, ui::BootResult::Limited};
                ++bursts;
                nextCapture = now + 80;
            } else {
                screen.setStatus("MISSED CAPTURE / RETRYING");
                ++misses;
                if (booting && misses >= 3 && bootStatus.result == ui::BootResult::Working)
                    bootStatus = {"retrying capture", 75, ui::BootResult::Limited};
                nextCapture = now + 250;
            }
            if (now - observedFrom >= 10000) {
                ESP_LOGI("spectrum", "RX bursts=%u missed=%u span_ms=%lld sampled_us=%.1f free_internal=%u",
                         bursts, misses, static_cast<long long>(now - observedFrom),
                         double(bursts) * count / settings.rateMHz,
                         unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
                observedFrom = now;
                bursts = misses = 0;
            }
        }
        if (booting) drawBoot();
        if (!booting && !sleeping) {
            screen.render(canvas);
            controlsVisible = present();
            if (controlsVisible && !firstPlotShown) {
                firstPlotShown = true;
                input = ScreenInput(esp_timer_get_time() / 1000);
                ESP_LOGI("spectrum", "Boot: %s", bootStatus.line);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
