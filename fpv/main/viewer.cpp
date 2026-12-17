/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "readings.hpp"
#include "search.hpp"
#include "video.h"
#include "vendor/fpv_pixels.h"
#include "warhog/device/battery_monitor.hpp"
#include "warhog/device/boot_image.hpp"
#include "warhog/device/config_store.hpp"
#include "warhog/device/screen_input.hpp"
#include "warhog/device/vision_handoff.hpp"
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
using warhog::ui::FpvChannels;
using Action = warhog::ui::FpvAction;
constexpr unsigned Width = WARHOG_SCREEN_WIDTH, Height = WARHOG_SCREEN_HEIGHT;
constexpr unsigned ChannelCount = FpvChannels::Count, ChannelsPerBand = FpvChannels::PerBand;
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
    unsigned channel = 11, standard = 0; // An index into FpvChannels: F4.
    bool scanning = false;
    // Where a search is: the frequency it is listening to, counted from 1 in rising order,
    // in which pass since FIND, and the channels it has taken for a transmitter's own.
    unsigned searchAt = 0, pass = 0;
    uint64_t heard = 0;
    const char* fault = nullptr;
    const char* notice = nullptr; // A restart into another mode that did not happen.
};
// A tap's request to the receiver. A Tune names its channel. The page task gives up
// when the panel stops taking frames, and the unit then restarts into the image that
// opened this one.
struct Request {
    Action action;
    uint8_t channel;
    bool giveUp;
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
// On a panel wider than the picture: its columns within a frame, and alone on the panel.
const warhog_picture_t shape = warhog_board_picture();
const bool widePanel = shape.frame_width != Width;
const warhog::ui::FpvPanelRows::Columns frameColumns(shape.frame_width), panelColumns(shape.width);
Status published;
std::atomic<uint32_t> completedBlocks{0}, unlockedBlocks{0};
bool daylight;
unsigned brightness = 75;
// The ways out the mode sheet offers on this unit.
bool toWardrive, toVision, toSpectrum;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

unsigned frequencyOf(unsigned index) { return FpvChannels::mhz(index); }
char bandOf(unsigned index) { return FpvChannels::letter(index); }
unsigned numberOf(unsigned index) { return FpvChannels::number(index); }

// Every channel in rising frequency. A transmitter in reach also decodes on the channels
// beside its own, so a search hears them one after another and keeps the best.
uint8_t searchOrder[ChannelCount];
uint16_t plan[ChannelCount];  // Each channel's frequency, by index.
unsigned searchFrequencies;   // Two bands share some, and one listen serves both.
void orderChannels() {
    for (unsigned i = 0; i < ChannelCount; ++i) {
        searchOrder[i] = static_cast<uint8_t>(i);
        plan[i] = FpvChannels::mhz(i);
    }
    std::sort(searchOrder, searchOrder + ChannelCount, [](uint8_t a, uint8_t b) {
        return frequencyOf(a) != frequencyOf(b) ? frequencyOf(a) < frequencyOf(b) : a < b;
    });
    searchFrequencies = 0;
    for (unsigned i = 0; i < ChannelCount; ++i)
        if (!i || plan[searchOrder[i]] != plan[searchOrder[i - 1]]) ++searchFrequencies;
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
    fpv_video_tune(frequencyOf(status.channel));
}

warhog::ui::FpvStatus shown(const Status& status) {
    warhog::ui::FpvStatus page;
    page.channel = static_cast<uint8_t>(status.channel);
    page.standard = static_cast<uint8_t>(status.standard);
    page.searching = status.scanning;
    page.searchAt = static_cast<uint8_t>(status.searchAt);
    page.searchOf = static_cast<uint8_t>(searchFrequencies);
    page.pass = static_cast<uint16_t>(std::min(status.pass, 65535u));
    page.heard = status.heard;
    page.fault = status.fault;
    page.notice = status.notice;
    return page;
}

// One frame of a picture, as the panel driver asks for its rows.
struct LiveFrame {
    warhog::ui::FpvUi::Rows picture; // The rows the picture shows in. The rest are the page's.
    unsigned height;                 // Rows in a field of this standard.
    uint32_t began;                  // When the frame was begun, to tell a stale row by.
    bool shaded;                     // The mode sheet is up and shades what shows above it,
    uint16_t page;                   // with this, the scheme's page color.
};

// The receiver goes on placing rows while a frame is sent, so a row can be newer than
// the frame it goes out in. Its age is signed.
bool fresh(uint32_t updated, uint32_t now) { return updated && static_cast<int32_t>(now - updated) <= 300; }

// Never show a row from an old field as live after a prolonged gap.
const uint8_t* liveSamples(const LiveFrame& frame, unsigned source, uint8_t (&samples)[fpv_width]) {
    portENTER_CRITICAL(&guard);
    const uint32_t updated = field->updated[source];
    std::memcpy(samples, field->rows[source], sizeof(samples));
    portEXIT_CRITICAL(&guard);
    return fresh(updated, frame.began) ? samples : nullptr;
}

void liveRow(void* context, unsigned y, uint16_t* out) {
    const auto& frame = *static_cast<const LiveFrame*>(context);
    if (static_cast<int>(y) < frame.picture.first || static_cast<int>(y) >= frame.picture.end) {
        // The header and rail are in the page's frame.
        const uint16_t* drawn = pixels + y * Width;
        for (unsigned x = 0; x < Width; ++x) out[x] = static_cast<uint16_t>((drawn[x] << 8) | (drawn[x] >> 8));
        return;
    }
    uint8_t samples[fpv_width];
    const uint8_t* const live = liveSamples(frame, y * frame.height / Height, samples);
    if (widePanel) {
        std::memset(out, 0, Width * sizeof(*out));
        panelRows.spread(out + (Width - frameColumns.width) / 2, live, frameColumns);
    } else {
        panelRows.spread(out, live);
    }
    if (frame.shaded) warhog::ui::FpvPanelRows::shade(out, static_cast<int>(y), frame.page);
}

// A row of the picture alone, as the panel counts them.
void pictureRow(void* context, unsigned y, uint16_t* out) {
    const auto& frame = *static_cast<const LiveFrame*>(context);
    uint8_t samples[fpv_width];
    panelRows.spread(out, liveSamples(frame, y * frame.height / shape.height, samples), panelColumns);
}

void displayTask(void*) {
    Canvas canvas(pixels);
    canvas.setDaylight(daylight);
    warhog::ui::FpvUi page;
    page.setModes(toWardrive, toVision, toSpectrum);
    warhog::ScreenInput input(nowMs());
    bool lit = false;
    uint32_t lastReport = nowMs(), presents = 0, previousBlocks = 0, previousUnlocked = 0;
    unsigned failedPresents = 0;
    fpv_stats_t before{};
    uint32_t paintUs = 0, presentUs = 0;
    warhog::ui::FpvStatus drawn;
    bool drawnControls = true, drawnTable = true;
    // The gauge alone. The battery log is the survey's and the instrument's to write.
    static warhog::BatteryMonitor battery;
    // The header's sync share and the table's level, each of the channel tuned now.
    fpv::Readings readings;
    // The panel reports what is on it at the moment it is read, so a tap is seen only if
    // a reading falls while the finger is down. A tap that ended while a page was drawn
    // or sent waits here for the next turn. The longest time between two readings goes
    // to the console.
    bool tapped = false;
    uint32_t lastRead = 0, readGapMs = 0;
    const auto readPanel = [&] {
        const uint32_t at = nowMs();
        if (lastRead && at - lastRead > readGapMs) readGapMs = at - lastRead;
        lastRead = at;
        warhog_touch_t touch{};
        const bool sampled = warhog_board_touch_read(&touch) == ESP_OK;
        if (input.sample(at, sampled, touch.contacts, touch.x, touch.y, lit)) tapped = true;
    };
    for (;;) {
        Status status;
        portENTER_CRITICAL(&guard);
        status = published;
        portEXIT_CRITICAL(&guard);
        const uint32_t now = nowMs();
        battery.poll(now);
        if (!status.fault) {
            fpv_signal_t signal;
            fpv_video_signal(&signal);
            readings.update(now, status.channel, status.scanning, signal.synced, signal.flown, signal.gain,
                            signal.peak);
        }
        // A tap is taken on release, where the finger went down, as on every other page.
        readPanel();
        bool redraw = false;
        if (tapped) {
            tapped = false;
            const Action action = page.touch(input.x(), input.y(), shown(status));
            if (action != Action::None) {
                const Request request{action, page.tuneTo(), false};
                xQueueSend(actions, &request, 0);
            }
            redraw = true;
        }
        // A picture is sent every time round. The page's own rows only when they change.
        auto view = shown(status);
        view.sync = static_cast<int8_t>(readings.sync());
        // The level is read out over the table alone. A status the table is not drawn
        // from goes without it, so a picture's header is not drawn again each time the
        // level moves a decibel.
        if (page.tableVisible(view)) {
            view.level = readings.level();
            view.dbfs = static_cast<int8_t>(readings.dbfs());
            view.gain = static_cast<uint8_t>(readings.gain());
        }
        view.battery = battery.status;
        view.usbHost = battery.usbHost;
        const bool changed = redraw || !lit || !(view == drawn) || page.controlsVisible(view) != drawnControls ||
                             page.tableVisible(view) != drawnTable;
        const auto picture = page.pictureRows(view);
        const bool live = picture.first < picture.end;
        if (live || changed) {
            const int64_t paintStart = esp_timer_get_time();
            // The header and rail go into the page's frame when they change, and to the panel
            // with that frame's picture. After that only the picture's rows are sent, from
            // the field straight to the panel in the order they lie in. The table of
            // channels is all the page's, and goes out as any other page does.
            if (changed) page.render(canvas, view);
            const int64_t painted = esp_timer_get_time();
            // Drawing the table takes some 40 ms and sending it as long again, and a search
            // draws it for each frequency it listens to. A tap that began and ended within
            // those 80 ms was never seen, so the panel is read between the two and after.
            // A picture's frames are short, and go out as they did.
            if (!live) readPanel();
            const int64_t presentStart = esp_timer_get_time();
            bool presented;
            if (live) {
                LiveFrame frame{picture, status.standard == 2 ? 240u : 288u, nowMs(), page.shadesPicture(),
                                canvas.palette().background};
                // On a wider panel the page goes out with what stands beside the picture, and
                // after that the picture alone, in the panel's own pixels. Under the mode
                // sheet it stays in the frame's, which the shade is made of.
                if (widePanel && !changed && !frame.shaded)
                    presented = warhog_board_present_picture(pictureRow, &frame,
                                                             frame.picture.first * shape.height / Height,
                                                             (frame.picture.end * shape.height + Height - 1) / Height) == ESP_OK;
                else
                    presented = warhog_board_present_live(liveRow, &frame, changed ? 0 : frame.picture.first,
                                                          changed ? Height : frame.picture.end) == ESP_OK;
            } else {
                presented = warhog_board_present(pixels) == ESP_OK;
            }
            paintUs += static_cast<uint32_t>(painted - paintStart);
            presentUs += static_cast<uint32_t>(esp_timer_get_time() - presentStart);
            if (!live) readPanel();
            if (presented) {
                // A frame the panel did not take is drawn again.
                drawn = view;
                drawnControls = page.controlsVisible(view);
                drawnTable = page.tableVisible(view);
                ++presents;
                if (!lit && warhog_board_set_brightness(brightness) == ESP_OK) {
                    lit = true;
                    ESP_LOGI("fpv", "Viewer ready: %c%u %u MHz, %s", bandOf(status.channel),
                             numberOf(status.channel), frequencyOf(status.channel),
                             status.fault ? status.fault : "receiving");
                }
            }
            if (presented && lit) {
                failedPresents = 0;
            } else if (++failedPresents == 8) {
                ESP_LOGE("fpv", "Panel presentation failed; returning to launcher");
                const Request leave{Action::None, 0, true};
                xQueueSend(actions, &leave, 0);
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
            ESP_LOGI("fpv", "%c%u %u MHz sync=%s sync_pct=%d level_dbfs=%d blocks=%u lcd_presents=%u interval_ms=%u fresh_rows=%u internal_heap=%u screen_stack_min=%u state=%s",
                     bandOf(status.channel), numberOf(status.channel), frequencyOf(status.channel),
                     status.standard == 1 ? "PAL" : status.standard == 2 ? "NTSC" : "none", readings.sync(),
                     readings.dbfs(),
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
            ESP_LOGI("fpv", "signal gain=%u clip_pm=%u peak=%u tip_khz=%d blank_khz=%d mean_khz=%d seen=%u synced=%u lines=%u fields=%u relocks=%u unlocked_blocks=%u blind_blocks=%u",
                     stats.gain, stats.clipped_pm, stats.peak, stats.tip_khz, stats.blank_khz, stats.mean_khz,
                     (unsigned)since(stats.seen, before.seen),
                     (unsigned)since(stats.synced, before.synced), (unsigned)since(stats.lines, before.lines),
                     (unsigned)since(stats.fields, before.fields),
                     (unsigned)since(stats.relocks, before.relocks), (unsigned)(unlocked - previousUnlocked),
                     (unsigned)(stats.blind_blocks - before.blind_blocks));
            // Where the time goes: per block, the decoder's work and its wait for the next
            // one, and per second the page's drawing, the panel transfer and the turns the
            // receiver gave the page.
            const uint32_t reported = blocks - previousBlocks ? blocks - previousBlocks : 1;
            ESP_LOGI("fpv", "time block_work_us=%u block_wait_us=%u paint_ms_per_s=%u present_ms_per_s=%u lent_ms_per_s=%u turns=%u turn_max_us=%u gap_max_us=%u long_gaps=%u touch_gap_max_ms=%u",
                     (unsigned)((stats.work_us - before.work_us) / reported),
                     (unsigned)((stats.wait_us - before.wait_us) / reported),
                     (unsigned)(paintUs / (now - lastReport)), (unsigned)(presentUs / (now - lastReport)),
                     (unsigned)((stats.lent_us - before.lent_us) / (now - lastReport)),
                     (unsigned)(stats.turns - before.turns), (unsigned)stats.turn_max_us,
                     (unsigned)stats.gap_max_us, (unsigned)(stats.long_gaps - before.long_gaps),
                     (unsigned)readGapMs);
            paintUs = presentUs = readGapMs = 0;
            before = stats;
            previousUnlocked = unlocked;
            previousBlocks = blocks;
            presents = 0;
            lastReport = now;
        }
        // A picture's frames begin FrameMs apart. Without one the panel is polled for a tap.
        const uint32_t spent = nowMs() - now;
        vTaskDelay(pdMS_TO_TICKS(!live ? 20 : spent < FrameMs ? FrameMs - spent : 1));
    }
}

// Restart into the mode the sheet's row named. Comes back only when the unit cannot,
// with the line that says so.
const char* leaveFor(Action mode) {
    using warhog::BootApp;
    const bool spectrum = mode == Action::Spectrum;
    const auto* image = warhog::installedImage(spectrum ? BootApp::Analyser : BootApp::Recon);
    if (image && esp_ota_set_boot_partition(image) == ESP_OK) {
        // Vision is the survey image's list of networks. It opens on it when asked to
        // as it starts.
        if (mode == Action::Vision) warhog::iqhandoff::keepListRequest();
        fpv_video_stop();
        esp_restart();
    }
    return spectrum ? "SPECTRUM BOOT FAILED" : mode == Action::Vision ? "VISION BOOT FAILED" : "WARDRIVE BOOT FAILED";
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
    actions = xQueueCreate(4, sizeof(Request));
    if (!field || !pixels || !actions) returnWithoutDisplay(armed);
    if (warhog_board_sd_ready()) {
        warhog::Config settings;
        std::string error;
        if (warhog::loadConfig(settings, warhog::ConfigPath, error)) {
            daylight = settings.daylight;
            brightness = settings.brightness;
        }
    }
    orderChannels();
    toWardrive = warhog::installedImage(warhog::BootApp::Recon) != nullptr;
    toSpectrum = warhog::installedImage(warhog::BootApp::Analyser) != nullptr;
    // The request for the list rides the restart in memory both images must place alike.
    toVision = toWardrive && warhog::iqhandoff::available(warhog::BootApp::Recon);
    ESP_LOGI("fpv", "Mode sheet: wardrive=%d vision=%d spectrum=%d", toWardrive, toVision, toSpectrum);
    publish(status);
    TaskHandle_t screen = nullptr;
    if (xTaskCreate(displayTask, "fpv_screen", 8192, nullptr, ScreenPriority, &screen) != pdPASS)
        returnWithoutDisplay(armed);
    fpv_video_page_task(screen);
    if (!status.fault) tune(status);
    vTaskPrioritySet(nullptr, ReceiverPriority);
    uint32_t tunedAt = nowMs(), lastActive = 0, lineLockAt = 0;
    unsigned missed = 0, scanPixels = 0, foldedPixels = 0;
    uint32_t blocks = 0, unlocked = 0;
    // Where the search is in searchOrder, the best channel of this pass, and what each
    // channel was heard with since FIND.
    using fpv::NoCandidate;
    unsigned searchAt = 0, best = 0;
    uint32_t bestPenalty = NoCandidate;
    static uint32_t heard[ChannelCount];
    std::fill(heard, heard + ChannelCount, NoCandidate);
    for (;;) {
        Request request;
        bool retune = false;
        if (xQueueReceive(actions, &request, 0) == pdTRUE) {
            const Action action = request.action;
            if (request.giveUp) {
                fpv_video_stop();
                if (armed || warhog::prepareFpvReturn()) esp_restart();
            } else if (action == Action::Wardrive || action == Action::Vision || action == Action::Spectrum) {
                status.notice = leaveFor(action);
                publish(status);
            } else if (!status.fault) {
                status.notice = nullptr;
                // CH - and CH + go round the band the receiver is in.
                const unsigned band = status.channel - status.channel % ChannelsPerBand;
                const unsigned number = status.channel % ChannelsPerBand;
                const unsigned was = status.channel;
                switch (action) {
                case Action::Previous: status.channel = band + (number + ChannelsPerBand - 1) % ChannelsPerBand; break;
                case Action::Next: status.channel = band + (number + 1) % ChannelsPerBand; break;
                case Action::Tune:
                    if (request.channel < ChannelCount) status.channel = request.channel;
                    break;
                default: break;
                }
                // A tap on the channel that is showing a picture leaves that picture alone.
                const bool stay = action == Action::Tune && status.channel == was && !status.scanning;
                status.scanning = action == Action::Find && !status.scanning;
                retune = !stay && (action != Action::Find || status.scanning);
                if (status.scanning) {
                    searchAt = 0;
                    bestPenalty = NoCandidate;
                    std::fill(heard, heard + ChannelCount, NoCandidate);
                    status.heard = 0;
                    status.pass = status.searchAt = 1;
                    status.channel = searchOrder[0];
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
                const uint32_t penalty = fpv::searchPenalty(scanPixels, foldedPixels, stats.tip_khz, stats.mean_khz);
                ESP_LOGI("fpv", "search %c%u %u MHz line_lock_ms=%u samples=%u folded=%u tip_khz=%d blank_khz=%d mean_khz=%d off_khz=%d penalty=%u gain=%u clip_pm=%u peak=%u relocks=%u",
                         bandOf(index), numberOf(index), frequencyOf(index), (unsigned)(lineLockAt - tunedAt),
                         scanPixels, foldedPixels, stats.tip_khz, stats.blank_khz, stats.mean_khz,
                         fpv::tipOffsetKhz(stats.tip_khz, stats.mean_khz), (unsigned)penalty,
                         stats.gain, stats.clipped_pm, stats.peak, (unsigned)stats.relocks);
                if (penalty < bestPenalty) {
                    bestPenalty = penalty;
                    best = index;
                }
                // The table marks the channels this search has taken for a transmitter's own.
                if (penalty != NoCandidate) {
                    for (unsigned i = 0; i < ChannelCount; ++i)
                        if (plan[i] == plan[index]) heard[i] = penalty;
                    status.heard = fpv::transmitters(heard, plan, ChannelCount);
                }
            }
            // Two bands share some frequencies. One listen serves both.
            do ++searchAt;
            while (searchAt < ChannelCount && frequencyOf(searchOrder[searchAt]) == frequencyOf(index));
            if (searchAt < ChannelCount) {
                status.channel = searchOrder[searchAt];
                ++status.searchAt;
            } else if (bestPenalty != NoCandidate) {
                status.channel = best;
                status.scanning = false;
                // The channels marked, a bit for each: the high byte is band E.
                ESP_LOGI("fpv", "search settled on %c%u %u MHz penalty=%u heard=%02x%08x", bandOf(best),
                         numberOf(best), frequencyOf(best), (unsigned)bestPenalty,
                         (unsigned)(status.heard >> 32), (unsigned)status.heard);
            } else {
                searchAt = 0;
                status.channel = searchOrder[0];
                status.searchAt = 1;
                ++status.pass;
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
