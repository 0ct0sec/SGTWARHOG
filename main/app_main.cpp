#include "network.hpp"
#include "analyser_boot.hpp"
#include "battery_monitor.hpp"
#include "care_session.hpp"
#include "pose_sampler.hpp"
#include "screen_input.hpp"
#include "storage.hpp"
#include "vision_session.hpp"
#include "vision_handoff.hpp"
#include "warhog/boot_screen.hpp"
#include "warhog/signal_views.hpp"
#include "warhog/ui.hpp"
#include "warhog/settings.hpp"
#include "warhog_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <inttypes.h>
#include <new>
#include <sys/time.h>

using namespace warhog;
namespace {
constexpr const char *Tag = "warhog";
// The survey task withdraws this notice once a scan succeeds again.
constexpr const char *ScanRetryNotice = "SCAN FAILED / RETRYING";
SemaphoreHandle_t modelMutex, gpsMutex, configMutex;
QueueHandle_t commands;
TaskHandle_t uiTaskHandle, surveyTaskHandle; // Written once by app_main for the health report.
ui::Model model;
// The session's field and its plot are about 60 KB together. app_main places both in PSRAM
// before any task starts. The session is protected by modelMutex, and radio observations
// are available even without SD. The plot belongs to the display task.
VisionSession *vision;
signal::Snapshot *visionPlot;
PoseSampler poseSampler; // Feeds the session under modelMutex from its own task.
ScanObservation rawRequest; // Protected by modelMutex, for the reserved OpenRawVision command.
ScanObservation priorVisionTarget; // Initialized before starting the display task.
bool reopenVision = false;
// TARGETS in the instrument image asked for the list with no network to mark in it.
bool listAsked = false;
BatteryMonitor battery;
ui::BootStatus bootStatus{"checking GPS link", 0}; // Protected by modelMutex.
Config config;
// Boot-only hardware settings remain immutable for the GPS reader.
// The survey task alone persists and publishes mutable settings.
struct HardwareConfig {
    bool ddc = true;
    uint32_t gpsBaud = WARHOG_GPS_DEFAULT_BAUD;
} hardwareConfig;
Config savedConfig, pendingConfig;
bool configPending = false, configComplete = false, configSuccess = false, editorOpen = false;
std::string configMessage;
uint64_t noticeUntilMs = 0; // Protected by modelMutex, like model.status.
std::atomic<bool> surveyOwnerReady{false};
GnssParser gps;
TrustedClock trustedClock;
uint64_t nowMs() {
    return uint64_t(esp_timer_get_time() / 1000);
}
struct Lock {
    SemaphoreHandle_t m;
    explicit Lock(SemaphoreHandle_t h) : m(h) {
        xSemaphoreTake(m, portMAX_DELAY);
    }
    ~Lock() {
        xSemaphoreGive(m);
    }
};
template <size_t N> void copy(char (&to)[N], const char *from) {
    snprintf(to, N, "%s", from);
}
void status(const char *s) {
    Lock l(modelMutex);
    copy(model.status, s);
    model.noticeVisible = s && *s;
    noticeUntilMs = model.noticeVisible ? nowMs() + 8000 : 0;
}
// The owner's word on a way out of Wardrive that the list or a plot asked for. Those
// pages show it in their caption row. Any other notice waits for RECON.
bool launchStatus(const char *s) {
    return strncmp(s, "VISION ", 7) == 0 || strcmp(s, "ANALYSER IMAGE UNAVAILABLE") == 0 ||
           strcmp(s, "CANNOT SAVE SURVEY PAUSE") == 0 || strcmp(s, "BUSY / TRY AGAIN") == 0 ||
           strcmp(s, "ACTION UNAVAILABLE / TRY AGAIN") == 0;
}
void activity(ui::Activity value) {
    Lock l(modelMutex);
    model.activity = value;
    model.scanning = value == ui::Activity::Surveying;
    model.uploadBusy = value == ui::Activity::Synchronizing;
}
void surveyActivity(bool radioReady, bool paused) {
    Lock l(modelMutex);
    model.radioReady = radioReady;
    model.activity = !radioReady ? ui::Activity::RadioError
                     : paused   ? ui::Activity::Paused
                                : ui::Activity::Surveying;
    model.scanning = radioReady && !paused;
    model.uploadBusy = false;
}
void publishConfig(const Config &value) {
    Lock l(modelMutex);
    model.reducedMotion = value.reducedMotion;
    if (value.reducedMotion) {
        model.manualExport.outcome.reset();
        model.backgroundExport.outcome.reset();
    }
    const auto *wifi = value.wifi();
    model.wifiConfigured = wifi != nullptr;
    copy(model.syncSsid, wifi ? wifi->ssid.c_str() : "");
    model.wigleConfigured = value.credentials();
    copy(model.uploadStatus, !model.wifiConfigured    ? "TIME SYNC AND UPLOAD USE WI-FI"
                             : !model.wigleConfigured ? "ADD A WIGLE KEY FOR UPLOADS"
                                                      : "WIGLE READY TO SYNC");
}
bool reserveCommand(ui::Action action) {
    Lock l(modelMutex);
    const bool allowed = action == ui::Action::SaveConfig
                             ? model.ownerReady && !model.commandPending
                             : ui::actionAvailable(action, model);
    if (!allowed)
        return false;
    model.commandPending = true;
    return true;
}
void releaseCommand() {
    Lock l(modelMutex);
    model.commandPending = false;
}
bool enqueueCommand(ui::Action action) {
    if (!reserveCommand(action))
        return false;
    if (action == ui::Action::Export) {
        // Supersede the prior AAR result even if the owner subsequently declines the command.
        Lock l(modelMutex);
        ++model.manualExport.attempt;
        model.manualExport.updatedMs = nowMs();
        model.manualExport.outcome.reset();
    }
    if (xQueueSend(commands, &action, 0) == pdTRUE)
        return true;
    releaseCommand();
    return false;
}
void networkProgress(const char *message, void *) {
    Lock l(modelMutex);
    copy(model.uploadStatus, message);
}
void journalProgress(unsigned percent, void *context) {
    {
        Lock l(modelMutex);
        snprintf(model.loadStatus, sizeof(model.loadStatus), "LOADING JOURNAL / %u%%", percent);
        bootStatus.progress = 10 + percent / 2;
    }
    // Cached reads need not block. Give the lower-priority display a turn
    // during long replays, without holding the model lock or pacing short ones.
    auto &lastYield = *static_cast<TickType_t *>(context);
    const auto now = xTaskGetTickCount();
    if (now - lastYield >= pdMS_TO_TICKS(40)) {
        lastYield = now;
        vTaskDelay(1);
    }
}
void publishBoot(ui::BootStatus state) {
    Lock l(modelMutex);
    bootStatus = state;
}
ExportOutcome runExport(Store &store, uint64_t lastSequence, ExportReport &report, bool manual) {
    const auto outcome = store.exportBatches(lastSequence, &report) ? report.outcome : ExportOutcome::Failed;
    Lock l(modelMutex);
    if (!model.reducedMotion) {
        auto &feedback = manual ? model.manualExport : model.backgroundExport;
        if (!manual)
            ++feedback.attempt;
        feedback.outcome = outcome;
        feedback.updatedMs = nowMs();
    }
    return outcome;
}
bool exportCsv(Store &store, uint64_t lastSequence, bool manual) {
    ExportReport report;
    const auto outcome = runExport(store, lastSequence, report, manual);
    char written[32];
    const char *message = "JOURNAL EMPTY / NO CSV";
    switch (outcome) {
    case ExportOutcome::Failed:
        status(store.error().c_str());
        networkProgress(store.error().c_str(), nullptr);
        return false;
    case ExportOutcome::Written:
        snprintf(written, sizeof(written), "%zu CSV FILE%s SAVED", report.filesWritten,
                 report.filesWritten == 1 ? "" : "S");
        message = written;
        break;
    case ExportOutcome::UpToDate:
        message = "CSV FILES UP TO DATE";
        break;
    case ExportOutcome::NoEligibleRows:
        message = "NO NEW ROWS WITH GPS AND UTC";
        break;
    case ExportOutcome::EmptyJournal:
        break;
    }
    if (manual)
        status(message);
    networkProgress(message, nullptr);
    return true;
}
void updateModel(const SurveyEngine &engine, const Store &store) {
    const auto &p = engine.progress();
    Lock l(modelMutex);
    model.storageReady = store.ready();
    model.journalCountsValid = store.journalLoaded();
    model.ledgerFull = engine.ledgerFull();
    model.level = p.level();
    model.levelPercent = p.levelPercent();
    model.networks24 = p.totalNetworks - p.networks5G;
    model.networks5 = p.networks5G;
    model.geotagged = p.geoNetworks;
    model.observations = uint32_t(std::min(engine.observationCount(), uint64_t(UINT32_MAX)));
    model.reincarnations = uint16_t(std::min(p.reincarnations, uint32_t(UINT16_MAX)));
    model.achievements = p.achievements;
    model.unlockedCosmetics = p.cosmetics;
    model.selectedCosmetic = p.selectedCosmetic;
    copy(model.title, p.title());
    copy(model.storageStatus, store.ready()           ? "SD JOURNAL OK"
                              : store.error().empty() ? "INSERT SD AND REBOOT"
                                                      : store.error().c_str());
}
void receiptCounts(const Store &store) {
    std::vector<UploadBatch> queue;
    const bool readable = store.uploadQueue(queue);
    uint32_t pending = 0, processing = 0, review = 0, done = 0;
    for (const auto &item : queue) {
        const auto &r = item.receipt;
        if (r.state == 'D')
            ++done;
        else if (r.state == 'N')
            ++pending;
        else if (r.state == 'P')
            ++processing;
        else
            ++review;
    }
    Lock l(modelMutex);
    model.queuedFiles = pending;
    model.processingFiles = processing;
    model.reviewFiles = review;
    model.uploadedFiles = done;
    model.receiptCountsValid = readable;
    if (!readable)
        copy(model.uploadStatus, "SD EXPORTS UNAVAILABLE");
}
bool clockReady() {
    Lock l(gpsMutex);
    return trustedClock.utc(nowMs()) > 0;
}
void receiveNetworkTime(int64_t utc, uint64_t receivedMs) {
    Lock l(gpsMutex);
    if (trustedClock.sync(utc, receivedMs, TimeSource::Ntp)) {
        timeval tv{};
        tv.tv_sec = trustedClock.utc(nowMs());
        settimeofday(&tv, nullptr);
    }
}
void publishGpsLink(ui::GpsLink state) {
    Lock l(modelMutex);
    model.gpsLink = state;
}
void feedVision(const signal::Pose& pose, void*) {
    Lock l(modelMutex);
    vision->sample(pose);
}
// The other image takes over the IMU. Hand it the gyro offset this session measured.
void restartIntoOtherImage() {
    float bias[3];
    if (poseSampler.bias(bias)) iqhandoff::keepGyroBias(bias);
    battery.beforeRestart();
    esp_restart();
}
void gpsTask(void *) {
    uint8_t bytes[256];
    uint64_t lastUtc = UINT64_MAX;
    int64_t lastUtcValue = 0;
    uint16_t lastUtcFraction = 0;
    uint64_t receivedBytes = 0, lastReport = nowMs();
    uint32_t readErrors = 0, initErrors = 0;
    bool transportReady;
    {
        Lock l(modelMutex);
        transportReady = model.gpsLink == ui::GpsLink::Ready;
    }
    while (true) {
        const auto now = nowMs();
        if (now - lastReport >= 30000) {
            lastReport = now;
            uint32_t valid, rejected;
            {
                Lock l(gpsMutex);
                valid = gps.validMessages();
                rejected = gps.rejectedMessages();
            }
            // No coordinates or credentials: retain enough evidence to
            // distinguish GPS traffic/errors, memory pressure and real resets.
            // A zero stack figure means that task was never created.
            ESP_LOGI(Tag, "Health uptime=%" PRIu64 "s gps=%s ready=%d bytes=%" PRIu64
                     " valid=%" PRIu32 " rejected=%" PRIu32 " read_errors=%" PRIu32
                     " init_errors=%" PRIu32 " internal_free=%u internal_min=%u gps_stack_min_bytes=%u"
                     " ui_stack_min_bytes=%u survey_stack_min_bytes=%u pose_stack_min_bytes=%u psram_free=%u",
                     now / 1000, hardwareConfig.ddc ? "ddc" : "uart", int(transportReady), receivedBytes,
                     valid, rejected, readErrors, initErrors,
                     unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                     unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                     unsigned(uxTaskGetStackHighWaterMark(nullptr)),
                     unsigned(uiTaskHandle ? uxTaskGetStackHighWaterMark(uiTaskHandle) : 0),
                     unsigned(surveyTaskHandle ? uxTaskGetStackHighWaterMark(surveyTaskHandle) : 0),
                     poseSampler.stackFree(), unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
        }
        if (!transportReady) {
            transportReady = (hardwareConfig.ddc ? warhog_board_gps_ddc_init(0x42)
                                  : warhog_board_gps_uart_init(hardwareConfig.gpsBaud)) == ESP_OK;
            if (!transportReady) {
                ++initErrors;
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
            publishGpsLink(ui::GpsLink::Ready);
            ESP_LOGI(Tag, "GPS transport ready after retry");
        }
        int n = hardwareConfig.ddc ? warhog_board_gps_ddc_read(bytes, sizeof(bytes))
                                   : warhog_board_gps_uart_read(bytes, sizeof(bytes), 30);
        if (n < 0) {
            ++readErrors;
            {
                Lock l(gpsMutex);
                gps.resetStream();
                lastUtc = UINT64_MAX;
            }
            if (n == WARHOG_GPS_READ_ERROR) {
                transportReady = false;
                publishGpsLink(ui::GpsLink::Retrying);
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
        }
        if (n > 0) {
            receivedBytes += unsigned(n);
            Lock l(gpsMutex);
            const auto now = nowMs();
            for (int i = 0; i < n; ++i)
                gps.feed(bytes[i], now);
            if (gps.utc() > 0 && (gps.utcReceivedMs() != lastUtc || gps.utc() != lastUtcValue ||
                                 gps.utcFractionMs() != lastUtcFraction)) {
                lastUtc = gps.utcReceivedMs();
                lastUtcValue = gps.utc();
                lastUtcFraction = gps.utcFractionMs();
                if (trustedClock.sync(gps.utc(), lastUtc, TimeSource::Gnss, gps.utcFractionMs())) {
                    timeval tv{};
                    tv.tv_sec = gps.utc();
                    tv.tv_usec = gps.utcFractionMs() * 1000;
                    settimeofday(&tv, nullptr);
                }
            }
        }
        if (n < 0 || (hardwareConfig.ddc && n < WARHOG_GPS_DDC_CHUNK))
            vTaskDelay(pdMS_TO_TICKS(20));
        else
            // Drain a full DDC chunk promptly; yield even under continuous
            // UART traffic so this higher-priority task cannot starve the UI.
            vTaskDelay(1);
    }
}
void uiTask(void *) {
    auto *pixels = static_cast<uint16_t *>(
        heap_caps_malloc(ui::Width * ui::Height * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!pixels) {
        ESP_LOGE(Tag, "No framebuffer PSRAM");
        uiTaskHandle = nullptr; // The health report must not query a deleted task.
        vTaskDelete(nullptr);
        return;
    }
    ui::Canvas canvas(pixels);
    // The companion's state lives in the view. Keep it off this task's stack.
    static ui::Ui view;
    static ui::SignalViews signalView;
    auto &signalSnapshot = *visionPlot;
    // About 2.6 KB at 48 rows: kept off this task's stack and filled in place.
    static signal::TargetList targetList;
    uint64_t targetListAt = 0;
    bool poseRunning = false;
    // A pick was handed to the survey owner, which restarts into the Spectrum image. So
    // was SPECTRUM from the list's mode sheet.
    bool openingVision = false, openingSpectrum = false;
    HandsetMotion handsetMotion;
    auto stopPose = [&]() {
        if (!poseRunning) return;
        poseRunning = false;
        poseSampler.run(false);
        Lock l(modelMutex);
        vision->setPlotting(false);
        vision->sample({});
    };
    // A different life each boot.
    view.sarge().seed(esp_random());
    ui::SettingsEditor editor;
    uint8_t appliedBrightness = 0;
    auto present = [&](uint8_t brightness) {
        if (warhog_board_present(pixels) != ESP_OK) {
            ESP_LOGE(Tag, "Display submit failed");
            vTaskDelay(pdMS_TO_TICKS(1000));
            return false;
        }
        if (brightness != appliedBrightness) {
            if (warhog_board_set_brightness(brightness) != ESP_OK)
                return false;
            appliedBrightness = brightness;
        }
        return true;
    };
    const char *handoffLine = nullptr;
    {
        ui::BootScreen boot(ui::BootMode::Wardrive);
        uint8_t brightness;
        bool reducedMotion;
        {
            Lock l(configMutex);
            canvas.setDaylight(savedConfig.daylight);
            brightness = savedConfig.brightness;
            reducedMotion = savedConfig.reducedMotion;
        }
        while (true) {
            // Journal replay can outlast several sample intervals on a well-used card.
            const auto now = nowMs();
            battery.poll(now);
            ui::BootStatus state;
            {
                Lock l(modelMutex);
                state = bootStatus;
                // A GPS retry can succeed (or a link can drop) while the
                // terminal result is still visible. Sample its current state.
                if (state.result == ui::BootResult::Ready && model.gpsLink != ui::GpsLink::Ready) {
                    state.line = model.gpsLink == ui::GpsLink::Retrying
                                     ? "retrying GPS link" : "GPS unavailable";
                    state.result = ui::BootResult::Limited;
                }
            }
            boot.render(canvas, state, uint32_t(now), reducedMotion);
            if (present(brightness) && boot.presented(uint32_t(nowMs()))) {
                handoffLine = state.line;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(40));
        }
    }
    CareSession care;
    care.open();
    if (!care.ready()) ESP_LOGW(Tag, "Companion record unavailable");
    ScreenInput input(nowMs());
    bool findPriorTarget = reopenVision;
    if (reopenVision || listAsked) signalView.open();
    bool controlsVisible = false;
    bool blanked = false;
    ui::BatteryPage batteryPage;
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        const auto now = nowMs();
        const bool batteryUpdated = battery.poll(now);
        warhog_touch_t touch{};
        const bool valid = !handoffLine && warhog_board_touch_read(&touch) == ESP_OK;
        const bool tapped = input.sample(now, valid, touch.pressed, touch.x, touch.y, controlsVisible);
        uint16_t timeoutSeconds;
        bool daylight, reducedMotion;
        uint8_t brightness;
        {
            Lock l(configMutex);
            timeoutSeconds = savedConfig.screenTimeoutSeconds;
            reducedMotion = savedConfig.reducedMotion;
            daylight = savedConfig.daylight;
            brightness = savedConfig.brightness;
            if (configComplete) {
                editor.saveFinished(configSuccess, configMessage.c_str());
                configComplete = false;
                pendingConfig = {};
            }
        }
        const bool sleeping = !handoffLine && input.idle(now, timeoutSeconds);
        if (!controlsVisible || sleeping || editor.active() || signalView.active() || batteryPage.active())
            view.sarge().windowVisible(false);
        const auto tickCare = [&] {
            care.tick(uint32_t(now), controlsVisible && !sleeping && !editor.active() &&
                      !signalView.active() && !batteryPage.active() && view.careClockRuns());
        };
        tickCare();
        if (sleeping) {
            stopPose();
            if (!blanked) {
                controlsVisible = false;
                appliedBrightness = 0;
                blanked = warhog_board_set_brightness(0) == ESP_OK;
            }
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(40));
            continue;
        }
        blanked = false;
        // The battery page has no animation or survey readouts. Keep polling input
        // and power while its displayed frame is current.
        if (batteryPage.active() && controlsVisible && !tapped && !batteryUpdated &&
            appliedBrightness == brightness && &canvas.palette() == (daylight ? &ui::Daylight : &ui::Classic)) {
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(40));
            continue;
        }
        ui::Model snapshot;
        {
            Lock l(modelMutex);
            if (model.noticeVisible && now >= noticeUntilMs)
                model.noticeVisible = false;
            snapshot = model;
        }
        snapshot.battery = battery.status;
        snapshot.recordingVoltage = battery.details.log == ui::BatteryLogState::Recording;
        snapshot.usingPackEstimate = battery.details.usingProfile;
        const auto refreshCare = [&] {
            snapshot.care = care.state();
            snapshot.careReady = care.ready();
            snapshot.careRecoveryPending = care.recoveryPending();
            snapshot.careCheckpointFailed = care.checkpointFailed();
        };
        refreshCare();
        snapshot.usbHost = battery.usbHost;
        snapshot.reducedMotion = reducedMotion;
        {
            Lock l(gpsMutex);
            const auto fixNow = nowMs();
            const auto &pos = gps.position();
            snapshot.gpsFresh = pos.usable(fixNow);
            snapshot.satellites = fixNow >= pos.receivedMs &&
                                  fixNow - pos.receivedMs <= kPositionMaxAgeMs ? pos.satellites : 0;
            snapshot.fixSource =
                snapshot.gpsFresh ? static_cast<ui::FixSource>(pos.source) : ui::FixSource::None;
            snapshot.speedKph = snapshot.gpsFresh ? pos.speedMps * 3.6f : 0;
            snapshot.accuracyM = snapshot.gpsFresh ? pos.accuracyM : 0;
            snapshot.accuracyEstimated = snapshot.gpsFresh && pos.accuracyEstimated;
            const int64_t utc = trustedClock.utc(fixNow);
            snapshot.timeValid = utc > 0;
            snapshot.timeFromGps = trustedClock.source(fixNow) == TimeSource::Gnss;
            if (utc > 0) {
                time_t t = utc;
                tm tmUtc{};
                gmtime_r(&t, &tmUtc);
                snprintf(snapshot.time, sizeof(snapshot.time), "%02d:%02d", tmUtc.tm_hour,
                         tmUtc.tm_min);
            }
        }
        snapshot.wifiConnected = networkConnected();
        if (tapped) {
            if (signalView.active()) {
                findPriorTarget = false;
                signal::Bssid selected{};
                if (signalView.touch(input.x(), input.y(), selected)) {
                    bool accepted = false, handOff = false;
                    {
                        Lock l(modelMutex);
                        for (unsigned i = 0; i < targetList.count; ++i) {
                            if (targetList.rows[i].bssid == selected) {
                                accepted = vision->tracker.selectDisplayed(targetList.rows[i],
                                    targetListAt - targetList.agesMs[i], nowMs());
                                break;
                            }
                        }
                        // There is one Vision, and it lives in the Spectrum image, where the
                        // network's beacons and the raw power of its channel are measured
                        // together. A pick goes straight there when that image can take it
                        // now. Otherwise it is plotted here, from the survey's own listens.
                        const auto *picked = accepted ? vision->tracker.selected() : nullptr;
                        handOff = picked && picked->channel != 14 &&
                                  ui::actionAvailable(ui::Action::OpenRawVision, snapshot);
                        if (handOff) rawRequest = *picked;
                    }
                    if (!handOff) signalView.selectionResult(accepted);
                    else if (enqueueCommand(ui::Action::OpenRawVision)) openingVision = true;
                    else status("VISION BUSY / TRY AGAIN");
                }
                const auto channel = signalView.takeRawChannel();
                if (channel && signalSnapshot.hasTarget && channel == signalSnapshot.target.channel) {
                    {
                        Lock l(modelMutex);
                        rawRequest = signalSnapshot.target;
                    }
                    if (!enqueueCommand(ui::Action::OpenRawVision)) status("VISION BUSY / TRY AGAIN");
                }
                // SPECTRUM on the list's mode sheet, asked about first while the survey runs.
                if (signalView.takeSpectrum()) {
                    if (enqueueCommand(ui::Action::OpenSpectrum)) openingSpectrum = true;
                    else status("BUSY / TRY AGAIN");
                }
            } else if (batteryPage.active()) {
                const uint32_t run = batteryPage.touch(input.x(), input.y(), battery.details);
                if (run) battery.confirm(run);
            } else if (!editor.active() && !view.asking() && !view.choosingMode() &&
                       ui::BatteryPage::hitHeader(ui::BatteryPage::Header::Wardrive, input.x(), input.y())) {
                // A question or the mode sheet takes every tap, the rail above it included.
                batteryPage.open();
            } else if (editor.active()) {
                const auto result = editor.touch(input.x(), input.y());
                Lock l(configMutex);
                editorOpen = editor.active();
                if (result == ui::SettingsEditor::Result::Save && !configPending) {
                    if (!surveyOwnerReady.load()) {
                        editor.saveFinished(false, "STORAGE UNAVAILABLE / RETRY");
                    } else {
                        pendingConfig = editor.draft();
                        configPending = true;
                        const auto action = ui::Action::SaveConfig;
                        if (enqueueCommand(action))
                            editor.saving();
                        else {
                            configPending = false;
                            pendingConfig = {};
                            editor.saveFinished(false, "BUSY / TRY SAVE AGAIN");
                        }
                    }
                }
            } else {
                auto action = view.touch(input.x(), input.y(), snapshot);
                if (const auto choice = ui::asCareAction(action)) {
                    if (care.tend(*choice))
                        view.careFinished(*choice, snapshot.care, care.state());
                    else
                        view.careActionFailed();
                } else if (action == ui::Action::OpenVision) {
                    signalView.open();
                } else if (action == ui::Action::Configure || action == ui::Action::AddWifi) {
                    Lock l(configMutex);
                    bool available;
                    {
                        Lock modelLock(modelMutex);
                        available = ui::actionAvailable(action, model);
                    }
                    if (available) {
                        editor.start(savedConfig, action == ui::Action::AddWifi
                            ? ui::SettingsEditor::Entry::AddWifi : ui::SettingsEditor::Entry::Home);
                        editorOpen = true;
                    }
                } else if (action != ui::Action::None && !enqueueCommand(action))
                    status("BUSY / TRY AGAIN");
            }
            // Apply the new clock state at the tap timestamp. Even one frame of hunt time
            // could cross a decay boundary between admission and the next input sample.
            tickCare();
            refreshCare();
        }
        // Reflect admission and save completion in the frame submitted now,
        // rather than leaving an actionable-looking button for one extra frame.
        {
            Lock l(modelMutex);
            snapshot.commandPending = model.commandPending;
        }
        if (!signalView.active()) stopPose();
        if (signalView.active()) {
            const auto readAt = nowMs();
            poseSampler.run(true);
            poseRunning = true;
            {
                Lock l(modelMutex);
                // Back from the Spectrum image, the list opens with the network it plotted
                // marked as soon as the survey hears it again.
                if (findPriorTarget && vision->tracker.select(priorVisionTarget.bssid, readAt))
                    findPriorTarget = false;
                vision->setPlotting(!signalView.wantsTargets());
                // The sampler task keeps vision->pose current, whatever this frame costs.
                const auto& pose = vision->pose;
                // Turning the handset is how a plot is worked. Without this the screen
                // would sleep on its timer in the middle of a sweep and take the sweep with it.
                if (handsetMotion.moved(pose.valid && !signalView.wantsTargets(), pose.epoch, pose.yawDeg,
                                        pose.pitchDeg, pose.ms))
                    input.keepAwake(readAt);
                const auto shownAt = nowMs();
                // A survey can replace a row between finger-down and release.
                // Keep showing the BSSID the user put their finger on.
                if (signalView.wantsTargets() && valid && !touch.pressed) {
                    targetListAt = shownAt;
                    vision->tracker.targets(shownAt, targetList);
                }
                vision->tracker.snapshot(shownAt, vision->pose, signalSnapshot);
            }
            canvas.setDaylight(daylight);
            const bool rawAvailable = signalSnapshot.hasTarget && signalSnapshot.target.channel != 14 &&
                                      ui::actionAvailable(ui::Action::OpenRawVision, snapshot);
            // The request stands until the owner restarts the unit or says why it cannot.
            if (!snapshot.commandPending) openingVision = openingSpectrum = false;
            const char *launchNotice = snapshot.noticeVisible && launchStatus(snapshot.status) ? snapshot.status :
                openingVision ? "OPENING VISION / SURVEY HELD" :
                openingSpectrum ? "OPENING SPECTRUM / SURVEY HELD" : nullptr;
            signalView.setReducedMotion(reducedMotion);
            // A pick restarts the unit into the Spectrum image whenever that image can take it.
            signalView.setHandoff(ui::actionAvailable(ui::Action::OpenRawVision, snapshot),
                                  ui::activityLabel(snapshot));
            // The list and a plot drawn here belong to Vision. Their mode sheet leads back
            // to RECON or on to Spectrum, in the survey's own words.
            ui::ModeRow modeRows[ui::ModeCount];
            ui::surveyModes(snapshot, ui::Mode::Vision, modeRows);
            signalView.setModes(modeRows, ui::spectrumAsks(snapshot));
            signalView.render(canvas, signalSnapshot, targetList, rawAvailable, launchNotice);
        } else if (batteryPage.active()) {
            canvas.setDaylight(daylight);
            batteryPage.render(canvas, battery.details, false, battery.status, battery.usbHost);
        } else if (editor.active()) {
            brightness = editor.draft().brightness;
            editor.render(canvas);
        } else {
            canvas.setDaylight(daylight);
            view.render(canvas, snapshot, now);
        }
        controlsVisible = present(brightness);
        if (controlsVisible && handoffLine) {
            input = ScreenInput(nowMs());
            ESP_LOGI(Tag, "Wardrive boot: %s", handoffLine);
            handoffLine = nullptr;
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(40));
    }
}
Auth convertAuth(wifi_auth_mode_t mode) {
    switch (mode) {
    case WIFI_AUTH_OPEN:
        return Auth::Open;
    case WIFI_AUTH_WEP:
        return Auth::Wep;
    case WIFI_AUTH_WPA_PSK:
        return Auth::Wpa;
    case WIFI_AUTH_WPA2_PSK:
        return Auth::Wpa2;
    case WIFI_AUTH_WPA_WPA2_PSK:
        return Auth::WpaWpa2;
    case WIFI_AUTH_WPA2_ENTERPRISE:
        return Auth::Enterprise;
    case WIFI_AUTH_WPA3_PSK:
        return Auth::Wpa3;
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return Auth::Wpa2Wpa3;
    default:
        return Auth::Unknown;
    }
}
ScanObservation scanObservation(const wifi_ap_record_t& ap) {
    ScanObservation observation;
    std::copy_n(ap.bssid, observation.bssid.size(), observation.bssid.begin());
    memcpy(observation.ssid.data(), ap.ssid, 32);
    observation.channel = ap.primary;
    observation.rssi = ap.rssi;
    observation.auth = convertAuth(ap.authmode);
    return observation;
}

// One passive beacon dwell between ordinary survey channels. Only the survey
// task owns the radio, and these extra measurements never enter the journal.
void scanVisionTarget() {
    VisionSession::Focus focus;
    {
        Lock l(modelMutex);
        if (!vision->begin(nowMs(), focus)) return;
    }
    wifi_scan_config_t scan{};
    scan.channel = uint8_t(focus.target.channel);
    scan.bssid = focus.target.bssid.data();
    scan.show_hidden = true;
    scan.scan_type = WIFI_SCAN_TYPE_PASSIVE;
    scan.scan_time.passive = 130;
    const auto result = esp_wifi_scan_start(&scan, true);
    const auto end = nowMs();
    ScanObservation observation;
    bool received = false;
    if (result == ESP_OK) {
        wifi_ap_record_t ap{};
        if (esp_wifi_scan_get_ap_record(&ap) == ESP_OK) {
            observation = scanObservation(ap);
            received = true;
        }
        esp_wifi_clear_ap_list();
    }
    Lock l(modelMutex);
    vision->end(focus, end, received ? &observation : nullptr);
}
// A reboot between the two images would otherwise release a user-requested
// pause. Only a paused handoff writes a marker. Recon consumes it on return.
bool consumeSpectrumPause() {
    nvs_handle_t store;
    if (nvs_open("warhog_mode", NVS_READWRITE, &store) != ESP_OK)
        return false;
    uint8_t paused = 0;
    if (nvs_get_u8(store, "return_paused", &paused) == ESP_OK &&
        nvs_erase_key(store, "return_paused") == ESP_OK)
        nvs_commit(store);
    nvs_close(store);
    return paused == 1;
}
bool rememberSpectrumPause() {
    nvs_handle_t store;
    if (nvs_open("warhog_mode", NVS_READWRITE, &store) != ESP_OK)
        return false;
    const bool ok = nvs_set_u8(store, "return_paused", 1) == ESP_OK && nvs_commit(store) == ESP_OK;
    nvs_close(store);
    return ok;
}
void surveyTask(void *) {
    Config config;
    {
        Lock l(configMutex);
        config = savedConfig;
    }
    // Construct after PSRAM is initialized. Exact lifetime identities, no
    // eviction/reward farming; bounded 131072 entries (~3 MiB in PSRAM).
    SurveyEngine engine(131072);
    Store store("/sdcard/warhog");
    const auto replayStarted = nowMs();
    const bool sdMounted = warhog_board_sd_ready();
    if (sdMounted) {
        publishBoot({"reading journal", 10});
        auto lastYield = xTaskGetTickCount();
        store.open(engine, journalProgress, &lastYield);
    }
    // Counts and durations only. They show whether startup still scales with the card.
    ESP_LOGI(Tag, "Journal replay: events=%" PRIu64 " networks=%" PRIu32 " ready=%d ms=%" PRIu64,
             engine.sequence(), engine.progress().totalNetworks, int(store.ready()),
             nowMs() - replayStarted);
    updateModel(engine, store);
    // Replay can recover records that were never exported before power loss.
    // Seal that work even when the next survey sees only duplicates, but first
    // prove the saved exports a file at a time between scans. Reading the whole
    // card before starting the radio delayed every boot as the journal grew.
    bool sealingRecovered = store.ready() && engine.sequence() != 0;
    activity(ui::Activity::Starting);
    publishBoot({"starting radio", 65});
    const bool radioStarted = radioInit(config);
    if (radioStarted)
        publishBoot({"checking channels", 85});
    bool paused = consumeSpectrumPause();
    const auto* analyser = installedImage(BootApp::Analyser);
    const bool rawInstalled = analyser && iqhandoff::available(BootApp::Analyser);
    std::vector<uint8_t> channels;
    wifi_country_t country{};
    if (radioStarted && esp_wifi_get_country(&country) == ESP_OK) {
        for (uint8_t c = country.schan; c < country.schan + country.nchan && c <= 14; ++c)
            channels.push_back(c);
        constexpr uint8_t five[] = {36,  40,  44,  48,  52,  56,  60,  64,  100, 104,
                                    108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
                                    149, 153, 157, 161, 165, 169, 173, 177};
        for (size_t i = 0; i < sizeof(five); ++i)
            if (country.wifi_5g_channel_mask == 0 ||
                (country.wifi_5g_channel_mask & (1u << (i + 1))))
                channels.push_back(five[i]);
    }
    bool radioReady = !channels.empty();
    updateModel(engine, store);
    // The file counts need every CSV's fingerprint, which the proof supplies.
    if (sealingRecovered)
        networkProgress("CHECKING SAVED CSV FILES", nullptr);
    else
        receiptCounts(store);
    surveyActivity(radioReady, paused);
    {
        Lock l(modelMutex);
        model.ownerReady = true;
        model.spectrumInstalled = analyser != nullptr;
        model.rawVisionInstalled = rawInstalled;
        model.channelCount = uint8_t(channels.size());
        if (!radioReady)
            bootStatus = {radioStarted ? "channels unavailable" : "radio unavailable",
                          bootStatus.progress, ui::BootResult::Failed};
        else if (!store.ready())
            bootStatus = {sdMounted ? "journal offline" : "SD card unavailable",
                          100, ui::BootResult::Limited};
        else if (model.configError[0])
            bootStatus = {"using defaults", 100, ui::BootResult::Limited};
        else
            bootStatus = {paused ? "survey paused" : "survey ready", 100, ui::BootResult::Ready};
    }
    surveyOwnerReady.store(true);
    ESP_LOGI(Tag, "Survey owner ready: radio=%d channels=%u ms=%" PRIu64, int(radioReady),
             unsigned(channels.size()), nowMs());
    if (!radioReady)
        status(radioStarted ? "CHANNELS UNAVAILABLE" : "RADIO INIT FAILED");
    size_t channelIndex = 0;
    uint64_t lastSync = 0, lastExportAttempt = engine.sequence();
    bool homeSeen = false, scanRetrying = false;
    while (true) {
        // The previous dwell may have advanced progression or failed a
        // journal write. Revalidate queued actions against that current state.
        updateModel(engine, store);
        ui::Action action = ui::Action::None;
        xQueueReceive(commands, &action, 0);
        const auto now = nowMs();
        const bool hiddenSync = config.wifi() && config.wifi()->hidden;
        if (config.autoSync && (homeSeen || hiddenSync) &&
            (lastSync == 0 || now - lastSync >= 300000) && action == ui::Action::None) {
            // Serialize with opening the editor; a stale UI snapshot may not
            // start editing while the owner reserves an automatic sync.
            Lock l(configMutex);
            if (!editorOpen && reserveCommand(ui::Action::Sync))
                action = ui::Action::Sync;
        }
        if (action != ui::Action::None && action != ui::Action::SaveConfig) {
            ui::Model current;
            {
                Lock l(modelMutex);
                current = model;
            }
            current.commandPending = false;
            if (!ui::actionAvailable(action, current)) {
                status(action == ui::Action::OpenRawVision ? "VISION UNAVAILABLE / RETRY" : "ACTION UNAVAILABLE / TRY AGAIN");
                releaseCommand();
                action = ui::Action::None;
            }
        }
        switch (action) {
        case ui::Action::OpenRawVision: {
            ScanObservation requested;
            bool matches;
            {
                Lock l(modelMutex);
                requested = rawRequest;
                const auto *selected = vision->tracker.selected();
                matches = selected && selected->bssid == requested.bssid && selected->channel == requested.channel;
            }
            if (matches && iqhandoff::selectBoot(BootApp::Analyser, requested))
                restartIntoOtherImage();
            status(matches ? "VISION BOOT FAILED / RETRY" : "VISION TARGET CHANGED / RETRY");
            break;
        }
        case ui::Action::OpenSpectrum:
            if (paused && !rememberSpectrumPause()) {
                status("CANNOT SAVE SURVEY PAUSE");
                break;
            }
            if (analyser && esp_ota_set_boot_partition(analyser) == ESP_OK)
                restartIntoOtherImage();
            if (paused)
                consumeSpectrumPause();
            status("ANALYSER IMAGE UNAVAILABLE");
            break;
        case ui::Action::SaveConfig: {
            activity(ui::Activity::Saving);
            Config candidate;
            {
                Lock l(configMutex);
                if (!configPending)
                    break;
                candidate = pendingConfig;
            }
            std::string error;
            const bool saved =
                warhog_board_sd_ready() && saveConfig(candidate, "/sdcard/warhog.json", error);
            if (saved) {
                config = candidate;
                homeSeen = false;
                publishConfig(config);
                Lock l(modelMutex);
                model.configError[0] = '\0';
            }
            {
                Lock l(configMutex);
                if (saved)
                    savedConfig = config;
                configSuccess = saved;
                configMessage = saved           ? "SETTINGS SAVED"
                                : error.empty() ? "SD REQUIRED / NOT SAVED"
                                                : error;
                configPending = false;
                configComplete = true;
            }
            break;
        }
        case ui::Action::PauseResume:
            if (!radioReady) {
                status("RADIO UNAVAILABLE");
                break;
            }
            paused = !paused;
            status(paused ? "SURVEY PAUSED" : "SURVEY RESUMED");
            break;
        case ui::Action::Export:
            activity(ui::Activity::Exporting);
            lastExportAttempt = engine.sequence();
            exportCsv(store, lastExportAttempt, true);
            receiptCounts(store);
            break;
        case ui::Action::Sync: {
            homeSeen = false;
            if (!radioReady) {
                status("RADIO UNAVAILABLE");
                break;
            }
            const bool uploadEnabled = config.credentials() && store.ready();
            if (uploadEnabled) {
                activity(ui::Activity::Exporting);
                networkProgress("PREPARING CSV EXPORTS", nullptr);
                lastExportAttempt = engine.sequence();
                ExportReport report;
                if (runExport(store, lastExportAttempt, report, false) == ExportOutcome::Failed) {
                    status(store.error().c_str());
                    networkProgress(store.error().c_str(), nullptr);
                    receiptCounts(store);
                    lastSync = nowMs();
                    break;
                }
            }
            activity(ui::Activity::Synchronizing);
            auto result = synchronize(config, store, {clockReady, receiveNetworkTime},
                                      {networkProgress, nullptr});
            networkProgress(result.message.c_str(), nullptr);
            status(result.message.c_str());
            if (uploadEnabled)
                receiptCounts(store);
            // Long network operations must not consume their own cooldown.
            lastSync = nowMs();
            break;
        }
        case ui::Action::Reincarnate:
            activity(ui::Activity::Saving);
            status(engine.reincarnate(Store::append, &store) ? "REBORN / XP RESET / SAME PIG"
                                                             : "REBIRTH FAILED / CHECK LV100 + SD");
            break;
        case ui::Action::NextCosmetic: {
            activity(ui::Activity::Saving);
            uint8_t c = engine.progress().selectedCosmetic;
            for (int i = 0; i < 32; ++i) {
                c = (c + 1) % 32;
                if (engine.progress().cosmetics & (1u << c))
                    break;
            }
            if (!engine.selectCosmetic(c, Store::append, &store))
                status("COSMETIC SAVE FAILED");
            break;
        }
        default:
            break;
        }
        updateModel(engine, store);
        surveyActivity(radioReady, paused);
        if (scanRetrying && radioReady && !paused)
            activity(ui::Activity::Retrying);
        if (action != ui::Action::None)
            releaseCommand();
        if (sealingRecovered && !store.proveNextExport(engine.sequence())) {
            if (!store.ready()) {
                sealingRecovered = false;
                receiptCounts(store);
                updateModel(engine, store);
                status(store.error().c_str());
                networkProgress(store.error().c_str(), nullptr);
                ESP_LOGE(Tag, "Saved export check stopped: %s", store.error().c_str());
            } else if (reserveCommand(ui::Action::Export)) {
                sealingRecovered = false;
                activity(ui::Activity::Exporting);
                lastExportAttempt = engine.sequence();
                const bool sealed = exportCsv(store, lastExportAttempt, false);
                receiptCounts(store);
                updateModel(engine, store);
                surveyActivity(radioReady, paused);
                if (scanRetrying && radioReady && !paused)
                    activity(ui::Activity::Retrying);
                releaseCommand();
                if (sealed)
                    ESP_LOGI(Tag, "Saved exports proven and recovered work sealed: ms=%" PRIu64,
                             nowMs());
                else
                    ESP_LOGW(Tag, "Recovered export failed: %s", store.error().c_str());
            }
        }
        if (!radioReady || paused) {
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }
        // Single-channel dwell limits position/time uncertainty to ~140ms,
        // rather than assigning one late fix to a whole multi-second sweep.
        Position position;
        TrustedClock clock;
        uint64_t captured;
        {
            Lock l(gpsMutex);
            position = gps.position();
            clock = trustedClock;
            // Timestamp the same locked snapshot. A GPS update received while
            // waiting for this lock must not look newer than the observation.
            captured = nowMs();
        }
        wifi_scan_config_t scan{};
        scan.channel = channels[channelIndex];
        {
            Lock l(modelMutex);
            model.scanChannel = scan.channel;
            model.channelIndex = uint8_t(channelIndex + 1);
            model.channelCount = uint8_t(channels.size());
        }
        scan.show_hidden = true;
        scan.scan_type = WIFI_SCAN_TYPE_PASSIVE;
        scan.scan_time.passive = 140;
        const auto scanned = esp_wifi_scan_start(&scan, true);
        if (scanned == ESP_OK) {
            if (scanRetrying) {
                scanRetrying = false;
                surveyActivity(radioReady, paused);
                Lock l(modelMutex);
                if (strcmp(model.status, ScanRetryNotice) == 0)
                    model.noticeVisible = false;
            }
            uint16_t count = 0;
            esp_wifi_scan_get_ap_num(&count);
            for (uint16_t i = 0; i < count; ++i) {
                wifi_ap_record_t ap{};
                if (esp_wifi_scan_get_ap_record(&ap) != ESP_OK)
                    break;
                const auto obs = scanObservation(ap);
                if (config.wifi() && config.wifi()->ssid == obs.ssid.data())
                    homeSeen = true;
                const bool couldRecord = store.ready();
                ObservationUpdate update;
                auto result = engine.observe(obs, position, clock, captured, Store::append, &store, &update);
                {
                    Lock l(modelMutex);
                    vision->tracker.observe(obs, captured);
                    copy(model.lastSsid, obs.ssid[0] ? obs.ssid.data() : "<HIDDEN>");
                    model.lastSeen = true;
                    model.lastSaved = result == ObserveResult::Stored;
                    model.lastUnchanged = result == ObserveResult::Duplicate;
                    model.lastChannel = uint8_t(obs.channel);
                    model.lastRssi = int8_t(obs.rssi);
                    if (result == ObserveResult::Duplicate) {
                        ++model.unchangedThisBoot;
                    } else if (update != ObservationUpdate::None) {
                        ++model.updatesThisBoot;
                        model.lastUpdate = update;
                    } else if (result == ObserveResult::Stored) {
                        const auto &record = engine.lastRecord();
                        ++model.discoveriesThisBoot;
                        model.discovery = {engine.progress().totalNetworks, uint8_t(record.radio.channel),
                                           int8_t(record.radio.rssi), !record.radio.ssid[0],
                                           record.position.valid};
                    }
                }
                if (result == ObserveResult::LedgerFull)
                    status("IDENTITY LEDGER FULL");
                else if (result == ObserveResult::StorageError && couldRecord)
                    status("RECORD NOT SAVED / CHECK SD");
            }
            esp_wifi_clear_ap_list();
            // An open plot gets two listens on its target for each survey channel.
            scanVisionTarget();
            scanVisionTarget();
        } else if (scanned == ESP_ERR_INVALID_ARG) {
            // A zero country mask delegates 5GHz regulatory filtering to the
            // driver. Remove rejected candidates from this boot's sweep.
            channels.erase(channels.begin() + channelIndex);
            {
                Lock l(modelMutex);
                model.channelCount = uint8_t(channels.size());
                model.channelIndex = 0;
                model.scanChannel = 0;
            }
            if (channels.empty()) {
                radioReady = false;
                surveyActivity(false, paused);
                status("NO ALLOWED CHANNELS");
                continue;
            }
            channelIndex %= channels.size();
            continue;
        } else {
            activity(ui::Activity::Retrying);
            if (!scanRetrying)
                status(ScanRetryNotice);
            scanRetrying = true;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        channelIndex = (channelIndex + 1) % channels.size();
        // Export by accumulated work, never wall-clock eligibility.
        if (engine.sequence() - lastExportAttempt >= 256 && store.ready()) {
            // Reserve before SD work so a tap cannot queue an operation that
            // was admitted against a stale idle-looking frame.
            if (reserveCommand(ui::Action::Export)) {
                activity(ui::Activity::Exporting);
                lastExportAttempt = engine.sequence();
                exportCsv(store, lastExportAttempt, false);
                receiptCounts(store);
                updateModel(engine, store);
                surveyActivity(radioReady, paused);
                releaseCommand();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}
} // namespace

extern "C" void app_main() {
    reopenVision = iqhandoff::take(BootApp::Recon, priorVisionTarget);
    listAsked = iqhandoff::takeListRequest();
    ESP_LOGI(Tag, "Boot reset_reason=%d", int(esp_reset_reason()));
    modelMutex = xSemaphoreCreateMutex();
    gpsMutex = xSemaphoreCreateMutex();
    configMutex = xSemaphoreCreateMutex();
    commands = xQueueCreate(8, sizeof(ui::Action));
    if (!modelMutex || !gpsMutex || !configMutex || !commands) {
        ESP_LOGE(Tag, "Runtime allocation failed");
        return;
    }
    if (warhog_board_init() != ESP_OK) {
        ESP_LOGE(Tag, "Board initialization failed");
        return;
    }
    auto *sessionMemory = heap_caps_malloc(sizeof(VisionSession), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    auto *plotMemory = heap_caps_malloc(sizeof(signal::Snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!sessionMemory || !plotMemory) {
        ESP_LOGE(Tag, "No Vision PSRAM");
        return;
    }
    vision = new (sessionMemory) VisionSession;
    visionPlot = new (plotMemory) signal::Snapshot;
    // The analyser may have measured the gyro's resting offset moments ago.
    float gyroBias[3];
    if (iqhandoff::takeGyroBias(gyroBias)) {
        warhog_board_set_pose_bias(gyroBias);
        poseSampler.seedBias(gyroBias);
    }
    if (!poseSampler.begin(feedVision))
        ESP_LOGE(Tag, "Pose task allocation failed");
    battery.start(BatteryMode::Wardrive);
    std::string configError;
    if (!loadConfig(config, "/sdcard/warhog.json", configError)) {
        status(configError.c_str());
        copy(model.configError, configError.c_str());
        ESP_LOGE(Tag, "Invalid configuration; safe defaults in use");
    }
    savedConfig = config;
    hardwareConfig = {config.ddc, config.gpsBaud};
    publishConfig(config);
    if (xTaskCreate(uiTask, "ui", 8192, nullptr, 3, &uiTaskHandle) != pdPASS)
        ESP_LOGE(Tag, "UI task allocation failed");
    ESP_LOGI(Tag, "GPS configured: %s", config.ddc ? "I2C/DDC at 0x42" : "UART");
    const esp_err_t gpsInit = config.ddc ? warhog_board_gps_ddc_init(0x42)
                                         : warhog_board_gps_uart_init(config.gpsBaud);
    publishGpsLink(gpsInit == ESP_OK ? ui::GpsLink::Ready : ui::GpsLink::Retrying);
    if (gpsInit != ESP_OK)
        ESP_LOGW(Tag, "GPS transport unavailable (%s), retrying", esp_err_to_name(gpsInit));
    if (xTaskCreate(gpsTask, "gps", 6144, nullptr, 5, nullptr) != pdPASS) {
        publishGpsLink(ui::GpsLink::TaskFailed);
        ESP_LOGE(Tag, "GPS task allocation failed");
    }
    publishBoot({"preparing survey", 5});
    if (xTaskCreate(surveyTask, "survey", 12288, nullptr, 4, &surveyTaskHandle) != pdPASS) {
        publishBoot({"survey unavailable", 5, ui::BootResult::Failed});
        activity(ui::Activity::RadioError);
        status("SURVEY TASK ALLOCATION FAILED");
        ESP_LOGE(Tag, "Survey task allocation failed");
    }
}
