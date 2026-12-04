#include "warhog/device/battery_monitor.hpp"
#include "warhog_board.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "freertos/task.h"

namespace warhog {
void BatteryMonitor::start(BatteryMode mode) {
    mode_ = mode;
    if (!warhog_board_sd_ready()) {
        details.log = ui::BatteryLogState::NoCard;
        return;
    }
    requests_ = xQueueCreate(6, sizeof(Request));
    replies_ = xQueueCreate(1, sizeof(Reply));
    stopped_ = xSemaphoreCreateBinary();
    auto worker = [](void* context) {
        auto& monitor = *static_cast<BatteryMonitor*>(context);
        monitor.run();
        xSemaphoreGive(monitor.stopped_);
        vTaskDelete(nullptr);
    };
    if (requests_ && replies_ && stopped_ &&
        xTaskCreate(worker, "battery_sd", 6144, this, 2, nullptr) == pdPASS) return;
    if (requests_) vQueueDelete(requests_);
    if (replies_) vQueueDelete(replies_);
    if (stopped_) vSemaphoreDelete(stopped_);
    requests_ = replies_ = nullptr;
    stopped_ = nullptr;
    details.log = ui::BatteryLogState::Error;
    ESP_LOGE("battery", "Could not start SD logger");
}

void BatteryMonitor::run() {
    BatteryLog log("/sdcard/battery", mode_);
    Reply reply;
    Request request{};
    bool host = false;
    for (;;) {
        if (xQueueReceive(requests_, &request, portMAX_DELAY) != pdTRUE) continue;
        if (request.command == Command::Stop) {
            if (!log.interrupt()) {
                vTaskDelay(pdMS_TO_TICKS(100));
                if (!log.interrupt()) ESP_LOGW("battery", "SD failed to mark mode exit");
            }
            return;
        }
        if (request.command == Command::Confirm) {
            reply.details.save = log.confirm(request.id) ? ui::BatterySave::Saved : ui::BatterySave::Failed;
            reply.serial = request.serial;
        } else {
            host = request.host;
            if (request.gap) log.interrupt();
            log.sample(request.ms, request.mv, host);
        }
        reply.details.log = !log.ready() ? ui::BatteryLogState::Error :
                            host ? ui::BatteryLogState::Host :
                            log.recording() ? ui::BatteryLogState::Recording : ui::BatteryLogState::Waiting;
        reply.profile = log.profile();
        reply.details.profileSeconds = reply.profile.durationSeconds;
        reply.details.recordingId = log.recordingId();
        reply.details.candidateId = log.candidateId();
        reply.details.candidateSeconds = log.candidateSeconds();
        xQueueOverwrite(replies_, &reply);
    }
}

void BatteryMonitor::applyEstimate() {
    details.usingProfile = false;
    status.minutes_remaining = genericMinutes_;
    if (usbHost || !haveFresh_ || status.trend == WARHOG_BATTERY_TREND_RISING) {
        status.minutes_remaining = -1;
        return;
    }
    const int16_t minutes = profile_.remainingMinutes(status.millivolts);
    if (minutes >= 0) {
        status.minutes_remaining = minutes;
        details.usingProfile = true;
    }
}

bool BatteryMonitor::poll(uint64_t nowMs) {
    Reply reply;
    const bool updated = replies_ && xQueueReceive(replies_, &reply, 0) == pdTRUE;
    if (updated) {
        profile_ = reply.profile;
        // Sample replies can predate a queued confirmation or a failed
        // enqueue. Only the corresponding confirmation can replace its state.
        if (reply.serial != confirmSerial_) reply.details.save = details.save;
        if (dropped_) reply.details.log = ui::BatteryLogState::Error;
        details = reply.details;
        applyEstimate();
    }
    // SOF packets identify a USB data host. A wall charger has no such signal.
    const bool connected = usb_serial_jtag_is_connected();
    if (nowMs < nextSampleMs_ && connected == usbHost) return updated;
    if (connected != usbHost) warhog_board_reset_battery();
    usbHost = connected;
    nextSampleMs_ = nowMs + 10000;
    haveFresh_ = warhog_board_sample_battery(nowMs, &status);
    genericMinutes_ = status.minutes_remaining;
    applyEstimate();
    if (requests_) {
        Request sample{Command::Sample};
        sample.ms = nowMs;
        sample.mv = haveFresh_ ? status.millivolts : 0;
        sample.host = usbHost;
        sample.gap = dropped_;
        dropped_ = xQueueSend(requests_, &sample, 0) != pdTRUE;
        if (dropped_) details.log = ui::BatteryLogState::Error;
    }
    if (nowMs >= nextLogMs_) {
        ESP_LOGI("battery", "terminal_mv=%u estimate_pct=%d usb_host=%d minutes_remaining=%d pack_eta=%d",
                 unsigned(status.millivolts), int(status.percent), int(usbHost),
                 int(status.minutes_remaining), int(details.usingProfile));
        nextLogMs_ = nowMs + 60000;
    }
    return true;
}

void BatteryMonitor::confirm(uint32_t candidateId) {
    Request request{Command::Confirm};
    request.id = candidateId;
    request.serial = ++confirmSerial_;
    if (requests_ && xQueueSend(requests_, &request, 0) == pdTRUE) {
        details.save = ui::BatterySave::Pending;
    } else details.save = ui::BatterySave::Failed;
}

void BatteryMonitor::beforeRestart() {
    if (!requests_) return;
    const Request stop{Command::Stop};
    // Normal handoffs close the session explicitly. On a failed card the
    // per-row sync leaves the same recovery boundary as an unexpected reset.
    if (xQueueSend(requests_, &stop, pdMS_TO_TICKS(1000)) != pdTRUE ||
        xSemaphoreTake(stopped_, pdMS_TO_TICKS(3000)) != pdTRUE)
        ESP_LOGW("battery", "SD logger did not acknowledge mode exit");
}
} // namespace warhog
