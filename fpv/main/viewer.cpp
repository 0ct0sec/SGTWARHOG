#include "search.hpp"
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
#include <algorithm>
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
constexpr unsigned ChannelCount = BandCount * ChannelsPerBand;
// A search listens this long for line sync before it calls a channel empty, and this long
// to a channel that has it.
constexpr uint32_t EmptyMs = 120, ScoreMs = 700;
// The receiver runs above the page. The page draws while the receiver waits for the modem
// to fill a block, and in the turns the receiver gives it between blocks: a page that
// drew first left the receiver blind for 28 ms a frame, longer than the decoder can hold
// line sync.
constexpr UBaseType_t ScreenPriority = 2, ReceiverPriority = 5;
// A picture goes to the panel this often, start to start: about as often as the receiver
// places each of its rows again.
constexpr uint32_t FrameMs = 33, ReportMs = 5000;
static_assert(fpv_width == warhog::ui::FpvUi::PictureColumns);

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
const warhog::ui::FpvPanelRows panelRows(fpv_luma); // Decoder samples to the panel's pixels.
Status published;
std::atomic<uint32_t> completedBlocks{0}, unlockedBlocks{0};
bool daylight;
unsigned brightness = 75;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

unsigned frequencyOf(unsigned index) { return Frequencies[index / ChannelsPerBand][index % ChannelsPerBand]; }

// Every channel in rising frequency. A transmitter in reach also decodes on the channels
// beside its own, so a search hears them one after another and keeps the best.
uint8_t searchOrder[ChannelCount];
void orderChannels() {
    for (unsigned i = 0; i < ChannelCount; ++i) searchOrder[i] = static_cast<uint8_t>(i);
    std::sort(searchOrder, searchOrder + ChannelCount, [](uint8_t a, uint8_t b) {
        return frequencyOf(a) != frequencyOf(b) ? frequencyOf(a) < frequencyOf(b) : a < b;
    });
}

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

// One frame of a picture, as the panel driver asks for its rows.
struct LiveFrame {
    warhog::ui::FpvUi::Rows picture; // The rows the picture shows in. The rest are the page's.
    unsigned height;                 // Rows in a field of this standard.
    uint32_t began;                  // When the frame was begun, to tell a stale row by.
};

// The receiver goes on placing rows while a frame is sent, so a row can be newer than
// the frame it goes out in. Its age is signed.
bool fresh(uint32_t updated, uint32_t now) { return updated && static_cast<int32_t>(now - updated) <= 300; }

void liveRow(void* context, unsigned y, uint16_t* out) {
    const auto& frame = *static_cast<const LiveFrame*>(context);
    if (static_cast<int>(y) < frame.picture.first || static_cast<int>(y) >= frame.picture.end) {
        // The header and rail are in the page's frame.
        const uint16_t* drawn = pixels + y * Width;
        for (unsigned x = 0; x < Width; ++x) out[x] = static_cast<uint16_t>((drawn[x] << 8) | (drawn[x] >> 8));
        return;
    }
    const unsigned source = y * frame.height / Height;
    uint8_t samples[fpv_width];
    portENTER_CRITICAL(&guard);
    const uint32_t updated = field->updated[source];
    std::memcpy(samples, field->rows[source], sizeof(samples));
    portEXIT_CRITICAL(&guard);
    // Never show a row from an old field as live after a prolonged gap.
    panelRows.spread(out, fresh(updated, frame.began) ? samples : nullptr);
}

void displayTask(void*) {
    Canvas canvas(pixels);
    canvas.setDaylight(daylight);
    warhog::ui::FpvUi page;
    warhog::ScreenInput input(nowMs());
    bool lit = false;
    uint32_t lastReport = nowMs(), presents = 0, previousBlocks = 0, previousUnlocked = 0;
    unsigned failedPresents = 0;
    fpv_stats_t before{};
    uint32_t paintUs = 0, presentUs = 0;
    warhog::ui::FpvStatus drawn;
    bool drawnControls = true;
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
        // A picture is sent every time round. A page without one only when it changes.
        const auto view = shown(status);
        const bool changed = redraw || !lit || view.band != drawn.band || view.channel != drawn.channel ||
                             view.standard != drawn.standard || view.searching != drawn.searching ||
                             view.fault != drawn.fault || page.controlsVisible(view) != drawnControls;
        if (status.standard || changed) {
            const int64_t paintStart = esp_timer_get_time();
            // The header and rail go into the page's frame when they change, and to the panel
            // with that frame's picture. After that only the picture's rows are sent, from
            // the field straight to the panel in the order they lie in.
            if (!status.standard || changed) page.render(canvas, view);
            const int64_t presentStart = esp_timer_get_time();
            bool presented;
            if (status.standard) {
                LiveFrame frame{page.pictureRows(view), status.standard == 2 ? 240u : 288u, nowMs()};
                presented = warhog_board_present_live(liveRow, &frame, changed ? 0 : frame.picture.first,
                                                      changed ? Height : frame.picture.end) == ESP_OK;
            } else {
                presented = warhog_board_present(pixels) == ESP_OK;
            }
            paintUs += static_cast<uint32_t>(presentStart - paintStart);
            presentUs += static_cast<uint32_t>(esp_timer_get_time() - presentStart);
            if (presented) {
                // A frame the panel did not take is drawn again.
                drawn = view;
                drawnControls = page.controlsVisible(view);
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
        }
        if (now - lastReport >= ReportMs) {
            unsigned freshRows = 0;
            portENTER_CRITICAL(&guard);
            for (auto updated : field->updated)
                if (fresh(updated, now)) ++freshRows;
            portEXIT_CRITICAL(&guard);
            const uint32_t blocks = completedBlocks.load(std::memory_order_relaxed);
            ESP_LOGI("fpv", "%c%u %u MHz sync=%s blocks=%u lcd_presents=%u interval_ms=%u fresh_rows=%u internal_heap=%u screen_stack_min=%u state=%s",
                     Bands[status.band], status.channel + 1, Frequencies[status.band][status.channel],
                     status.standard == 1 ? "PAL" : status.standard == 2 ? "NTSC" : "none",
                     (unsigned)(blocks - previousBlocks), (unsigned)presents,
                     (unsigned)(now - lastReport), freshRows,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)uxTaskGetStackHighWaterMark(nullptr),
                     status.fault ? status.fault : status.scanning ? "search" : "tuned");
            // The decoder counts from each tune, so a total that fell started again.
            fpv_stats_t stats;
            fpv_video_stats(&stats);
            const auto since = [](uint32_t now, uint32_t then) { return now >= then ? now - then : now; };
            const uint32_t unlocked = unlockedBlocks.load(std::memory_order_relaxed);
            ESP_LOGI("fpv", "signal gain=%u clip_pm=%u peak=%u tip_khz=%d blank_khz=%d seen=%u synced=%u lines=%u fields=%u relocks=%u unlocked_blocks=%u blind_blocks=%u",
                     stats.gain, stats.clipped_pm, stats.peak, stats.tip_khz, stats.blank_khz,
                     (unsigned)since(stats.seen, before.seen),
                     (unsigned)since(stats.synced, before.synced), (unsigned)since(stats.lines, before.lines),
                     (unsigned)since(stats.fields, before.fields),
                     (unsigned)since(stats.relocks, before.relocks), (unsigned)(unlocked - previousUnlocked),
                     (unsigned)(stats.blind_blocks - before.blind_blocks));
            // Where the time goes: per block, the decoder's work and its wait for the next
            // one, and per second the page's drawing, the panel transfer and the turns the
            // receiver gave the page.
            const uint32_t reported = blocks - previousBlocks ? blocks - previousBlocks : 1;
            ESP_LOGI("fpv", "time block_work_us=%u block_wait_us=%u paint_ms_per_s=%u present_ms_per_s=%u lent_ms_per_s=%u turns=%u turn_max_us=%u gap_max_us=%u long_gaps=%u",
                     (unsigned)((stats.work_us - before.work_us) / reported),
                     (unsigned)((stats.wait_us - before.wait_us) / reported),
                     (unsigned)(paintUs / (now - lastReport)), (unsigned)(presentUs / (now - lastReport)),
                     (unsigned)((stats.lent_us - before.lent_us) / (now - lastReport)),
                     (unsigned)(stats.turns - before.turns), (unsigned)stats.turn_max_us,
                     (unsigned)stats.gap_max_us, (unsigned)(stats.long_gaps - before.long_gaps));
            paintUs = presentUs = 0;
            before = stats;
            previousUnlocked = unlocked;
            previousBlocks = blocks;
            presents = 0;
            lastReport = now;
        }
        // A picture's frames begin FrameMs apart. Without one the panel is polled for a tap.
        const uint32_t spent = nowMs() - now;
        vTaskDelay(pdMS_TO_TICKS(!status.standard ? 20 : spent < FrameMs ? FrameMs - spent : 1));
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
    publish(status);
    TaskHandle_t screen = nullptr;
    if (xTaskCreate(displayTask, "fpv_screen", 8192, nullptr, ScreenPriority, &screen) != pdPASS)
        returnWithoutDisplay(armed);
    fpv_video_page_task(screen);
    if (!status.fault) tune(status);
    vTaskPrioritySet(nullptr, ReceiverPriority);
    orderChannels();
    uint32_t tunedAt = nowMs(), lastActive = 0, lineLockAt = 0;
    unsigned missed = 0, scanPixels = 0, foldedPixels = 0;
    uint32_t blocks = 0, unlocked = 0;
    // Where the search is in searchOrder, and the best channel of this pass.
    using fpv::NoCandidate;
    unsigned searchAt = 0, best = 0;
    uint32_t bestPenalty = NoCandidate;
    const auto listenTo = [&](unsigned index) {
        status.band = index / ChannelsPerBand;
        status.channel = index % ChannelsPerBand;
    };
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
                if (status.scanning) {
                    searchAt = 0;
                    bestPenalty = NoCandidate;
                    listenTo(searchOrder[0]);
                }
                publish(status);
            }
        }
        if (status.fault) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const uint32_t now = nowMs();
        const uint32_t dwell = now - tunedAt;
        if (!retune && status.scanning && (dwell >= ScoreMs || (dwell >= EmptyMs && !lineLockAt))) {
            const unsigned index = searchOrder[searchAt];
            if (lineLockAt) {
                // A transmitter in reach locks on the channels either side of its own as
                // well. The pass keeps the one nearest to it.
                fpv_stats_t stats;
                fpv_video_stats(&stats);
                const uint32_t penalty = fpv::searchPenalty(scanPixels, foldedPixels, stats.tip_khz);
                ESP_LOGI("fpv", "search %c%u %u MHz line_lock_ms=%u samples=%u folded=%u tip_khz=%d blank_khz=%d penalty=%u gain=%u clip_pm=%u peak=%u relocks=%u",
                         Bands[status.band], status.channel + 1, frequencyOf(index), (unsigned)(lineLockAt - tunedAt),
                         scanPixels, foldedPixels, stats.tip_khz, stats.blank_khz, (unsigned)penalty,
                         stats.gain, stats.clipped_pm, stats.peak, (unsigned)stats.relocks);
                if (penalty < bestPenalty) {
                    bestPenalty = penalty;
                    best = index;
                }
            }
            // Two bands share some frequencies. One listen serves both.
            do ++searchAt;
            while (searchAt < ChannelCount && frequencyOf(searchOrder[searchAt]) == frequencyOf(index));
            if (searchAt < ChannelCount) {
                listenTo(searchOrder[searchAt]);
            } else if (bestPenalty != NoCandidate) {
                listenTo(best);
                status.scanning = false;
                ESP_LOGI("fpv", "search settled on %c%u %u MHz penalty=%u", Bands[status.band],
                         status.channel + 1, frequencyOf(best), (unsigned)bestPenalty);
            } else {
                searchAt = 0;
                listenTo(searchOrder[0]);
            }
            retune = true;
        }
        if (retune) {
            tune(status);
            tunedAt = now; lastActive = lineLockAt = 0;
            scanPixels = foldedPixels = 0;
        }
        fpv_block_t block{};
        if (!fpv_video_read(&block)) {
            status.standard = 0;
            if (++missed < 3) {
                tune(status);
                tunedAt = now; lastActive = lineLockAt = 0;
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
        if (!block.standard) unlockedBlocks.store(++unlocked, std::memory_order_relaxed);
        if (block.line_lock && !lineLockAt) lineLockAt = now ? now : 1;
        // One block without field lock does not take the picture off the page while its
        // rows were still arriving.
        const bool recent = lastActive && now - lastActive < 150;
        const unsigned standard = !recent ? 0 : block.standard ? block.standard : status.standard;
        if (status.standard != standard) {
            status.standard = standard;
            publish(status);
        }
    }
}
