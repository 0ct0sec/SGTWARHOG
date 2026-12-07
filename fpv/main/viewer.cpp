#include "video.h"
#include "vendor/fpv_pixels.h"
#include "warhog/device/boot_image.hpp"
#include "warhog/device/config_store.hpp"
#include "warhog/device/screen_input.hpp"
#include "warhog/fpv_ui.hpp"
#include "warhog_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <atomic>
#include <cstring>

namespace {
using warhog::ui::Canvas;
using Action = warhog::ui::FpvAction;
constexpr unsigned BandCount = 5, ChannelsPerBand = 8;
constexpr char Bands[] = "RFABE";
constexpr unsigned Frequencies[BandCount][ChannelsPerBand] = {
    {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917},
    {5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880},
    {5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725},
    {5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866},
    {5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945},
};
constexpr unsigned Width = WARHOG_SCREEN_WIDTH, Height = WARHOG_SCREEN_HEIGHT;

struct Status {
    unsigned band = 1, channel = 3, standard = 0;
    bool scanning = false;
    const char* fault = nullptr;
};

struct Field {
    uint8_t rows[fpv_max_rows][fpv_width];
    uint32_t updated[fpv_max_rows];
};
Field* field;
portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
QueueHandle_t actions;
uint16_t* pixels;
uint8_t brightnessOf[256]; // Decoder sample to picture brightness.
Status published;
std::atomic<uint32_t> completedBlocks{0};
bool daylight;
unsigned brightness = 75;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void publish(const Status& status) {
    portENTER_CRITICAL(&guard);
    published = status;
    portEXIT_CRITICAL(&guard);
}

void clearField() {
    portENTER_CRITICAL(&guard);
    std::memset(field->updated, 0, sizeof(field->updated));
    portEXIT_CRITICAL(&guard);
}

void tune(Status& status) {
    status.standard = 0;
    clearField();
    publish(status);
    fpv_video_tune(Frequencies[status.band][status.channel]);
}

warhog::ui::FpvStatus shown(const Status& status) {
    warhog::ui::FpvStatus page;
    page.band = Bands[status.band];
    page.channel = static_cast<uint8_t>(status.channel + 1);
    page.mhz = static_cast<uint16_t>(Frequencies[status.band][status.channel]);
    page.standard = static_cast<uint8_t>(status.standard);
    page.searching = status.scanning;
    page.fault = status.fault;
    return page;
}

void paintField(Canvas& canvas, uint32_t now, unsigned standard) {
    const unsigned height = standard == 2 ? 240 : 288;
    uint8_t row[fpv_width];
    for (unsigned y = 0; y < Height; ++y) {
        const unsigned source = y * height / Height;
        portENTER_CRITICAL(&guard);
        const uint32_t updated = field->updated[source];
        std::memcpy(row, field->rows[source], sizeof(row));
        portEXIT_CRITICAL(&guard);
        // Never show a row from an old field as live after a prolonged gap.
        const bool live = updated && now - updated <= 300;
        if (live)
            for (auto& sample : row) sample = brightnessOf[sample];
        warhog::ui::FpvUi::drawRow(canvas, static_cast<int>(y), live ? row : nullptr);
    }
}

void displayTask(void*) {
    Canvas canvas(pixels);
    canvas.setDaylight(daylight);
    warhog::ui::FpvUi page;
    warhog::ScreenInput input(nowMs());
    bool lit = false;
    uint32_t lastDraw = 0, lastReport = nowMs(), presents = 0, previousBlocks = 0;
    unsigned failedPresents = 0;
    for (;;) {
        Status status;
        portENTER_CRITICAL(&guard);
        status = published;
        portEXIT_CRITICAL(&guard);
        const uint32_t now = nowMs();
        // A tap is taken on release, where the finger went down, as on every other page.
        warhog_touch_t touch{};
        const bool sampled = warhog_board_touch_read(&touch) == ESP_OK;
        bool redraw = false;
        if (input.sample(now, sampled, touch.contacts, touch.x, touch.y, lit)) {
            const Action action = page.touch(input.x(), input.y(), shown(status));
            if (action != Action::None) xQueueSend(actions, &action, 0);
            redraw = true;
        }
        if (redraw || !lit || now - lastDraw >= 80) {
            if (status.standard) paintField(canvas, now, status.standard);
            page.render(canvas, shown(status));
            const bool presented = warhog_board_present(pixels) == ESP_OK;
            if (presented) {
                ++presents;
                if (!lit && warhog_board_set_brightness(brightness) == ESP_OK) {
                    lit = true;
                    ESP_LOGI("fpv", "Viewer ready: %c%u %u MHz, %s", Bands[status.band],
                             status.channel + 1, Frequencies[status.band][status.channel],
                             status.fault ? status.fault : "receiving");
                }
            }
            if (presented && lit) {
                failedPresents = 0;
            } else if (++failedPresents == 8) {
                ESP_LOGE("fpv", "Panel presentation failed; returning to launcher");
                const Action back = Action::Back;
                xQueueSend(actions, &back, 0);
                failedPresents = 0;
            }
            lastDraw = now;
        }
        if (now - lastReport >= 2000) {
            unsigned fresh = 0;
            portENTER_CRITICAL(&guard);
            for (auto updated : field->updated)
                if (updated && now - updated <= 300) ++fresh;
            portEXIT_CRITICAL(&guard);
            const uint32_t blocks = completedBlocks.load(std::memory_order_relaxed);
            ESP_LOGI("fpv", "%c%u %u MHz sync=%s blocks=%u lcd_presents=%u interval_ms=%u fresh_rows=%u internal_heap=%u screen_stack_min=%u state=%s",
                     Bands[status.band], status.channel + 1, Frequencies[status.band][status.channel],
                     status.standard == 1 ? "PAL" : status.standard == 2 ? "NTSC" : "none",
                     (unsigned)(blocks - previousBlocks), (unsigned)presents,
                     (unsigned)(now - lastReport), fresh,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)uxTaskGetStackHighWaterMark(nullptr),
                     status.fault ? status.fault : status.scanning ? "search" : "tuned");
            previousBlocks = blocks;
            presents = 0;
            lastReport = now;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void returnWithoutDisplay(bool armed) {
    ESP_LOGE("fpv", "Viewer could not initialize; returning to launcher");
    while (!armed) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        armed = warhog::prepareFpvReturn();
    }
    esp_restart();
}
} // namespace

extern "C" void app_main() {
    (void)nvs_flash_init();
    const bool armed = warhog::prepareFpvReturn();
    Status status;
    if (!armed) status.fault = "RETURN IMAGE UNAVAILABLE";
    else if (!fpv_video_init()) status.fault = "RECEIVER INIT FAILED";
    if (warhog_board_init() != ESP_OK) returnWithoutDisplay(armed);
    if (!status.fault && !fpv_video_reserve()) status.fault = "DECODER MEMORY UNAVAILABLE";

    field = static_cast<Field*>(heap_caps_calloc(1, sizeof(Field), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    pixels = static_cast<uint16_t*>(heap_caps_malloc(Width * Height * sizeof(uint16_t),
                                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    actions = xQueueCreate(4, sizeof(Action));
    if (!field || !pixels || !actions) returnWithoutDisplay(armed);
    if (warhog_board_sd_ready()) {
        warhog::Config settings;
        std::string error;
        if (warhog::loadConfig(settings, warhog::ConfigPath, error)) {
            daylight = settings.daylight;
            brightness = settings.brightness;
        }
    }
    for (unsigned i = 0; i < 256; ++i) brightnessOf[i] = fpv_luma(static_cast<uint8_t>(i));
    publish(status);
    if (xTaskCreate(displayTask, "fpv_screen", 8192, nullptr, 2, nullptr) != pdPASS)
        returnWithoutDisplay(armed);
    if (!status.fault) tune(status);
    uint32_t tunedAt = nowMs(), signalSince = 0, lastActive = 0, lastYield = tunedAt;
    unsigned missed = 0, scanPixels = 0, foldedPixels = 0;
    uint32_t blocks = 0;
    for (;;) {
        Action action;
        bool retune = false;
        if (xQueueReceive(actions, &action, 0) == pdTRUE) {
            if (action == Action::Back) {
                fpv_video_stop();
                if (armed || warhog::prepareFpvReturn()) esp_restart();
            } else if (!status.fault) {
                switch (action) {
                case Action::Band: status.band = (status.band + 1) % BandCount; break;
                case Action::Previous: status.channel = (status.channel + ChannelsPerBand - 1) % ChannelsPerBand; break;
                case Action::Next: status.channel = (status.channel + 1) % ChannelsPerBand; break;
                default: break;
                }
                status.scanning = action == Action::Find && !status.scanning;
                retune = action != Action::Find || status.scanning;
                publish(status);
            }
        }
        if (status.fault) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const uint32_t now = nowMs();
        if (!retune && status.scanning && now - tunedAt >= 500) {
            if (++status.channel == ChannelsPerBand) {
                status.channel = 0;
                status.band = (status.band + 1) % BandCount;
            }
            retune = true;
        }
        if (retune) {
            tune(status);
            tunedAt = now; signalSince = lastActive = 0;
            scanPixels = foldedPixels = 0;
        }
        fpv_block_t block{};
        if (!fpv_video_read(&block)) {
            status.standard = 0;
            if (++missed < 3) {
                tune(status);
                tunedAt = now; signalSince = lastActive = 0;
                scanPixels = foldedPixels = 0;
            } else status.fault = "RADIO CAPTURE TIMED OUT";
            publish(status);
            continue;
        }
        missed = 0;
        completedBlocks.store(++blocks, std::memory_order_relaxed);
        if (block.standard && status.standard && status.standard != block.standard)
            clearField();
        if (block.standard) {
            for (unsigned i = 0; i < block.lines; ++i) {
                const uint8_t* line = block.records + i * (8 + fpv_width);
                const int row = fpv_row(line[0] | (line[1] << 8), line[2]);
                if (row < 0) continue;
                if (status.scanning) {
                    for (unsigned x = 4; x < fpv_width; x += 8) {
                        const uint8_t level = line[8 + x];
                        ++scanPixels;
                        if (level < 48 || level >= 250) ++foldedPixels;
                    }
                }
                portENTER_CRITICAL(&guard);
                std::memcpy(field->rows[row], line + 8, fpv_width);
                field->updated[row] = now;
                portEXIT_CRITICAL(&guard);
                lastActive = now;
            }
        }
        const unsigned standard = lastActive && now - lastActive < 150 ? block.standard : 0;
        if (!standard) signalSince = 0;
        else if (!signalSince) signalSince = now;
        // A strong transmitter can synchronize several MHz off channel while
        // bright levels wrap around. Skip candidates with frequent folded pixels.
        const bool found = status.scanning && signalSince && now - signalSince >= 120 &&
                           scanPixels >= 400 && foldedPixels * 10 < scanPixels;
        if (status.standard != standard || found) {
            status.standard = standard;
            if (found) status.scanning = false;
            publish(status);
        }
        // Leave the idle task a tick to service the watchdog between blocks.
        if (now - lastYield >= 40) {
            vTaskDelay(1);
            lastYield = now;
        }
    }
}
