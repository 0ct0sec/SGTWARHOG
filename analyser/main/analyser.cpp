#include "analyser_boot.hpp"
#include "c5_receiver.h"
#include "screen_input.hpp"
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
    loadConfig(preferences, "/sdcard/warhog.json", error);
    ui::Canvas canvas(pixels);
    canvas.setDaylight(preferences.daylight);
    screen.setStatus(returnArmed ? "STARTING RECEIVER" : "CHECK RECON IMAGE");
    screen.render(canvas);
    bool lit = warhog_board_present(pixels) == ESP_OK &&
               warhog_board_set_brightness(preferences.brightness) == ESP_OK;

    const bool receiverReady = returnArmed && c5_receiver_init();
    if (returnArmed && !receiverReady)
        screen.setStatus("RECEIVER INIT FAILED");
    bool configure = receiverReady, tuned = false;
    ScreenInput input(esp_timer_get_time() / 1000);
    int64_t nextCapture = 0;
    unsigned bursts = 0, misses = 0;
    int64_t observedFrom = 0;
    while (true) {
        const int64_t now = esp_timer_get_time() / 1000;
        warhog_touch_t contact{};
        const bool valid = warhog_board_touch_read(&contact) == ESP_OK;
        if (input.sample(now, valid, contact.pressed, contact.x, contact.y, lit)) {
            const auto action = screen.touch(input.x(), input.y());
            if (action == ui::SpectrumAction::Exit) {
                if (returnArmed || armReturnToRecon()) esp_restart();
                screen.setStatus("RECON BOOT FAILED");
            } else if (action == ui::SpectrumAction::Reconfigure && receiverReady) {
                configure = true;
            }
        }
        if (input.idle(now, preferences.screenTimeoutSeconds)) {
            if (lit && warhog_board_set_brightness(0) == ESP_OK) {
                screen.markGap();
                lit = false;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const auto& settings = screen.settings();
        if (configure) {
            configure = false;
            tuned = c5_receiver_tune(settings.centerMHz, settings.rateMHz,
                                     settings.autoGain ? -1 : settings.gainIndex, settings.filterMHz);
            if (tuned) {
                screen.setGainMax(c5_receiver_gain_max());
                screen.setStatus(nullptr);
                nextCapture = now;
                bursts = misses = 0;
                observedFrom = now;
                ESP_LOGI("spectrum", "RX center=%d MHz rate=%d MS/s filter=%d MHz fft=%d gain=%d",
                         settings.centerMHz, settings.rateMHz, settings.filterMHz, settings.fftSize,
                         settings.autoGain ? -1 : settings.gainIndex);
            } else screen.setStatus("TUNE FAILED / CHANGE SETUP");
        }
        if (tuned && !screen.frozen() && now >= nextCapture) {
            const auto count = static_cast<unsigned>(settings.fftSize);
            if (count <= sizeof(instrument.samples) / sizeof(instrument.samples[0]) &&
                c5_receiver_capture(instrument.samples, count) &&
                instrument.processor.process(instrument.samples, count, settings.rateMHz * 1000000U, instrument.frame)) {
                screen.ingest(instrument.frame);
                ++bursts;
                nextCapture = now + 80;
            } else {
                screen.setStatus("MISSED CAPTURE / RETRYING");
                ++misses;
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
        screen.render(canvas);
        if (warhog_board_present(pixels) == ESP_OK && !lit)
            lit = warhog_board_set_brightness(preferences.brightness) == ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
