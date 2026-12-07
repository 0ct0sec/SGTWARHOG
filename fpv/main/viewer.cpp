#include "video.h"
#include "vendor/fpv_pixels.h"
#include "warhog/canvas.hpp"
#include "warhog/device/boot_image.hpp"
#include "warhog/device/config_store.hpp"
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
#include <cstdio>
#include <cstring>

namespace {
using warhog::ui::Canvas;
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
enum class Action { Back, Band, Previous, Next, Find };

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
uint16_t gray[256];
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

void button(Canvas& canvas, int x, int y, int width, int height, const char* label) {
    const auto& p = canvas.palette();
    canvas.fillRect(x, y, width, height, p.panel);
    canvas.drawRect(x, y, width, height, p.edge);
    canvas.text(x + (width - static_cast<int>(std::strlen(label)) * 6) / 2,
                y + (height - 8) / 2, label, p.text);
}

void paintField(uint32_t now, unsigned standard) {
    const unsigned height = standard == 2 ? 240 : 288;
    uint8_t row[fpv_width];
    for (unsigned y = 0; y < Height; ++y) {
        const unsigned source = y * height / Height;
        portENTER_CRITICAL(&guard);
        const uint32_t updated = field->updated[source];
        std::memcpy(row, field->rows[source], sizeof(row));
        portEXIT_CRITICAL(&guard);
        uint16_t* dest = pixels + y * Width;
        // Never show a row from an old field as live after a prolonged gap.
        if (!updated || now - updated > 300) {
            std::memset(dest, 0, Width * sizeof(*dest));
        } else {
            for (unsigned x = 0; x < fpv_width; x += 2) {
                const uint16_t a = gray[row[x]], b = gray[row[x + 1]];
                *dest++ = a; *dest++ = a; *dest++ = a;
                *dest++ = b; *dest++ = b;
            }
        }
    }
}

void render(Canvas& canvas, const Status& status, bool controls) {
    if (status.standard) paintField(nowMs(), status.standard);
    else {
        canvas.clear();
        const char* message = status.fault ? status.fault :
                              status.scanning ? "Searching for analog video" : "Waiting for video sync";
        canvas.text((Width - static_cast<int>(std::strlen(message)) * 6) / 2, 111, message);
    }
    if (!controls && status.standard) return;
    const auto& p = canvas.palette();
    canvas.fillRect(0, 0, Width, 30, p.panel);
    char title[40];
    std::snprintf(title, sizeof(title), "FPV  %c%u  %u MHz", Bands[status.band],
                  status.channel + 1, Frequencies[status.band][status.channel]);
    canvas.text(8, 11, title, p.text);
    if (status.standard) canvas.text(185, 11, status.standard == 2 ? "NTSC" : "PAL", p.accent);
    button(canvas, 255, 0, 65, 30, "BACK");
    if (status.fault) return;
    button(canvas, 0, 208, 80, 32, "BAND");
    button(canvas, 80, 208, 80, 32, "CH -");
    button(canvas, 160, 208, 80, 32, "CH +");
    button(canvas, 240, 208, 80, 32, status.scanning ? "STOP" : "FIND");
}

void displayTask(void*) {
    Canvas canvas(pixels);
    canvas.setDaylight(daylight);
    bool held = false, controls = true, lit = false;
    uint32_t lastDraw = 0, lastReport = nowMs(), presents = 0, previousBlocks = 0;
    unsigned failedPresents = 0;
    for (;;) {
        Status status;
        portENTER_CRITICAL(&guard);
        status = published;
        portEXIT_CRITICAL(&guard);
        if (!status.standard) controls = true;
        warhog_touch_t touch{};
        bool redraw = false;
        if (warhog_board_touch_read(&touch) == ESP_OK) {
            if (!held && touch.contacts == 1) {
                Action action;
                bool send = false;
                if (controls && touch.y < 30 && touch.x >= 255) {
                    action = Action::Back;
                    send = true;
                } else if (controls && touch.y >= 208 && !status.fault) {
                    constexpr Action choices[] = {Action::Band, Action::Previous, Action::Next, Action::Find};
                    action = choices[touch.x / 80];
                    send = true;
                } else if (status.standard) {
                    controls = !controls;
                    redraw = true;
                }
                if (send) xQueueSend(actions, &action, 0);
            }
            held = touch.contacts != 0;
        }
        const uint32_t now = nowMs();
        if (redraw || !lit || now - lastDraw >= 80) {
            render(canvas, status, controls);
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
            ESP_LOGI("fpv", "%c%u %u MHz sync=%s blocks=%u lcd_presents=%u interval_ms=%u fresh_rows=%u internal_heap=%u state=%s",
                     Bands[status.band], status.channel + 1, Frequencies[status.band][status.channel],
                     status.standard == 1 ? "PAL" : status.standard == 2 ? "NTSC" : "none",
                     (unsigned)(blocks - previousBlocks), (unsigned)presents,
                     (unsigned)(now - lastReport), fresh,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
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
    if (!armed) status.fault = "Return image unavailable";
    else if (!fpv_video_init()) status.fault = "Radio initialization failed";
    if (warhog_board_init() != ESP_OK) returnWithoutDisplay(armed);
    if (!status.fault && !fpv_video_reserve()) status.fault = "Decoder memory unavailable";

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
    for (unsigned i = 0; i < 256; ++i) {
        const uint8_t y = fpv_luma(i);
        gray[i] = ((y >> 3) << 11) | ((y >> 2) << 5) | (y >> 3);
    }
    publish(status);
    if (xTaskCreate(displayTask, "fpv_screen", 4096, nullptr, 2, nullptr) != pdPASS)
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
            } else status.fault = "Radio capture timed out";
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
