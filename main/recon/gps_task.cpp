#include "runtime.hpp"
#include "m8_output.hpp"
#include "navigation.hpp"
#include "warhog/gnss.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "warhog_board.h"
#include <inttypes.h>
#include <sys/time.h>

namespace warhog::recon {
namespace {
SemaphoreHandle_t gpsMutex;
GnssParser gps;
TrustedClock trustedClock;
const char *fusionText(FusionMode mode) {
    switch (mode) {
    case FusionMode::Initializing: return "initializing";
    case FusionMode::Active: return "active";
    case FusionMode::Suspended: return "suspended";
    case FusionMode::Disabled: return "disabled";
    default: return "unknown";
    }
}
const char *calibrationText(SensorCalibration calibration) {
    switch (calibration) {
    case SensorCalibration::Uncalibrated: return "uncalibrated";
    case SensorCalibration::Calibrating: return "calibrating";
    case SensorCalibration::Calibrated: return "calibrated";
    default: return "unknown";
    }
}
} // namespace

namespace navigation {
bool initialize() {
    gpsMutex = xSemaphoreCreateMutex();
    return gpsMutex != nullptr;
}
Capture capture() {
    Lock l(gpsMutex);
    return {gps.position(), trustedClock, nowMs()};
}
void populate(ui::Model &snapshot) {
    Lock l(gpsMutex);
    const auto fixNow = nowMs();
    const auto &pos = gps.position();
    snapshot.gpsFresh = pos.usable(fixNow);
    snapshot.satellites = fixNow >= pos.receivedMs && fixNow - pos.receivedMs <= kPositionMaxAgeMs
                              ? pos.satellites
                              : 0;
    snapshot.fixSource = snapshot.gpsFresh ? pos.source : ui::FixSource::None;
    snapshot.receiverFix = gps.navPvtSource(fixNow);
    snapshot.fusion = gps.fusionStatus(fixNow);
    snapshot.speedKph = snapshot.gpsFresh ? pos.speedMps * 3.6f : 0;
    snapshot.accuracyM = snapshot.gpsFresh || snapshot.receiverFix != ui::FixSource::None ? pos.accuracyM : 0;
    snapshot.accuracyEstimated = snapshot.gpsFresh && pos.accuracyEstimated;
    const int64_t utc = trustedClock.utc(fixNow);
    snapshot.timeValid = utc > 0;
    snapshot.timeFromGps = trustedClock.source(fixNow) == TimeSource::Gnss;
    if (utc > 0) {
        // The rail only shows UTC hours and minutes. A POSIX day has 86,400 seconds.
        const unsigned minutesOfDay = static_cast<unsigned>(utc % 86400) / 60;
        const unsigned hour = minutesOfDay / 60, minute = minutesOfDay % 60;
        snapshot.time[0] = char('0' + hour / 10);
        snapshot.time[1] = char('0' + hour % 10);
        snapshot.time[2] = ':';
        snapshot.time[3] = char('0' + minute / 10);
        snapshot.time[4] = char('0' + minute % 10);
        snapshot.time[5] = '\0';
    }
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
} // namespace navigation

void Runtime::publishGpsLink(ui::GpsLink state) {
    Lock l(modelMutex);
    model.gpsLink = state;
}

void Runtime::startGps(const Config &config) {
    const bool lc76g = warhog_board_gps_is_lc76g();
    gpsDdc = config.ddc || lc76g;
    gpsBaud = config.gpsBaud;
    ESP_LOGI(Tag, "GPS configured: %s", lc76g ? "LC76G over I2C" : gpsDdc ? "I2C/DDC at 0x42" : "UART");
    const esp_err_t gpsInit =
        gpsDdc ? warhog_board_gps_ddc_init(0x42) : warhog_board_gps_uart_init(config.gpsBaud);
    publishGpsLink(gpsInit == ESP_OK ? ui::GpsLink::Ready : ui::GpsLink::Retrying);
    if (gpsInit != ESP_OK)
        ESP_LOGW(Tag, "GPS transport unavailable (%s), retrying", esp_err_to_name(gpsInit));
    if (xTaskCreate([](void *self) { static_cast<Runtime *>(self)->gpsTask(); }, "gps", 6144, this,
                    5, nullptr) != pdPASS) {
        publishGpsLink(ui::GpsLink::TaskFailed);
        ESP_LOGE(Tag, "GPS task allocation failed");
    }
}

void Runtime::gpsTask() {
    uint8_t bytes[256];
    uint64_t lastUtc = UINT64_MAX;
    int64_t lastUtcValue = 0;
    uint16_t lastUtcFraction = 0;
    uint64_t receivedBytes = 0, lastReport = nowMs();
    uint64_t lastDataMs = lastReport;
    M8OutputSetup output(gpsDdc, gpsDdc ? warhog_board_gps_ddc_write : warhog_board_gps_uart_write);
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
            uint32_t valid, rejected, pvt, esf;
            const char *fix = "none";
            FusionStatus fusion;
            {
                Lock l(gpsMutex);
                valid = gps.validMessages();
                rejected = gps.rejectedMessages();
                pvt = gps.navPvtMessages();
                esf = gps.esfStatusMessages();
                const auto &pos = gps.position();
                if (pos.usable(now))
                    fix = pos.source == PositionSource::Gnss && pos.accuracyEstimated
                              ? "NMEA" : positionSourceText(pos.source);
                else if (const auto rawFix = gps.navPvtSource(now); rawFix != PositionSource::None)
                    fix = positionSourceText(rawFix);
                fusion = gps.fusionStatus(now);
            }
            // Both tasks keep their handles valid for the rest of the boot once published.
            TaskHandle_t display, survey;
            {
                Lock lock(modelMutex);
                display = uiTaskHandle;
                survey = surveyTaskHandle;
            }
            // No coordinates or credentials: retain enough evidence to
            // distinguish GPS traffic/errors, memory pressure and real resets.
            // A zero stack figure means that task is unavailable.
            ESP_LOGI(
                Tag,
                "Health uptime=%" PRIu64 "s gps=%s ready=%d bytes=%" PRIu64 " valid=%" PRIu32
                " rejected=%" PRIu32 " read_errors=%" PRIu32 " init_errors=%" PRIu32
                " internal_free=%u internal_min=%u gps_stack_min_bytes=%u"
                " ui_stack_min_bytes=%u survey_stack_min_bytes=%u pose_stack_min_bytes=%u "
                "psram_free=%u pvt=%" PRIu32 " esf_status=%" PRIu32
                " fix=%s fusion=%s calibration=%s",
                now / 1000, gpsDdc ? "ddc" : "uart", int(transportReady), receivedBytes, valid,
                rejected, readErrors, initErrors,
                unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                unsigned(uxTaskGetStackHighWaterMark(nullptr)),
                unsigned(display ? uxTaskGetStackHighWaterMark(display) : 0),
                unsigned(survey ? uxTaskGetStackHighWaterMark(survey) : 0), poseSampler.stackFree(),
                unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), pvt, esf, fix,
                fusionText(fusion.mode), calibrationText(fusion.calibration));
        }
        if (!transportReady) {
            transportReady = (gpsDdc ? warhog_board_gps_ddc_init(0x42)
                                     : warhog_board_gps_uart_init(gpsBaud)) == ESP_OK;
            if (!transportReady) {
                ++initErrors;
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
            publishGpsLink(ui::GpsLink::Ready);
            output.restart(gps);
            lastDataMs = now;
            ESP_LOGI(Tag, "GPS transport ready after retry");
        }
        int n = gpsDdc ? warhog_board_gps_ddc_read(bytes, sizeof(bytes))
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
            // Unplugging a UART receiver produces silence, not a read error.
            if (now - lastDataMs >= 10000) {
                gps.resetStream();
                output.restart(gps);
                lastUtc = UINT64_MAX;
            }
            lastDataMs = now;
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
        // The GPS task owns the parser. Keep transport writes outside gpsMutex
        // so a busy shared DDC bus cannot stall display or survey snapshots.
        if (!warhog_board_gps_is_lc76g() && !output.update(gps, nowMs()))
            ESP_LOGW(Tag, "GPS message configuration write failed; continuing to receive");
        if (n < 0 || (gpsDdc && n < WARHOG_GPS_DDC_CHUNK))
            vTaskDelay(pdMS_TO_TICKS(20));
        else
            // Drain a full DDC chunk promptly; yield even under continuous
            // UART traffic so this higher-priority task cannot starve the UI.
            vTaskDelay(1);
    }
}
} // namespace warhog::recon
