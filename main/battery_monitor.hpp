#pragma once

#include "warhog_board.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"

namespace warhog {
// Each image has one display task. Keep sampling on the same cadence with the
// panel awake or asleep so the estimate includes the whole session.
struct BatteryMonitor {
    warhog_battery_status_t status = WARHOG_BATTERY_UNKNOWN;
    bool usbHost = false;

    bool poll(uint64_t nowMs) {
        if (nowMs < nextSampleMs_)
            return false;
        nextSampleMs_ = nowMs + 10000;
        // SOF packets positively identify a USB data host. A charger or
        // power bank can supply power without appearing here.
        const bool connected = usb_serial_jtag_is_connected();
        if (connected != usbHost)
            warhog_board_reset_battery_trend();
        usbHost = connected;
        warhog_board_sample_battery(nowMs, &status);
        if (usbHost)
            status.minutes_remaining = -1;
        if (nowMs >= nextLogMs_) {
            ESP_LOGI("battery", "terminal_mv=%u estimate_pct=%d usb_host=%d minutes_remaining=%d",
                     unsigned(status.millivolts), int(status.percent), int(usbHost), int(status.minutes_remaining));
            nextLogMs_ = nowMs + 60000;
        }
        return true;
    }

private:
    uint64_t nextSampleMs_ = 0;
    uint64_t nextLogMs_ = 0;
};
} // namespace warhog
