#pragma once

#include "warhog/device/battery_log.hpp"
#include "warhog/battery_details.hpp"
#include "warhog_battery.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <atomic>
#include <mutex>
#include <type_traits>

namespace warhog {
// The UI owns the gauge. The worker owns every SD handle; its last published
// profile is small enough to copy through a one-element FreeRTOS mailbox.
class BatteryMonitor {
public:
    warhog_battery_status_t status = WARHOG_BATTERY_UNKNOWN;
    BatteryDetails details;
    bool usbHost = false;

    void start(BatteryMode mode);
    bool poll(uint64_t nowMs);
    void confirm(uint32_t candidateId);
    void beforeRestart();

private:
    enum class Command { Sample, Confirm, Stop };
    struct Request {
        Command command;
        uint64_t ms = 0;
        uint32_t id = 0, serial = 0;
        uint16_t mv = 0;
        bool host = false, gap = false;
    };
    struct Reply {
        BatteryProfile profile{};
        BatteryDetails details;
        uint32_t serial = 0;
    };
    // FreeRTOS copies queue elements as raw bytes.
    static_assert(std::is_trivially_copyable_v<Request> && std::is_trivially_copyable_v<Reply>);
    bool run();
    bool submit(const Request& request);
    void applyEstimate();

    BatteryMode mode_ = BatteryMode::Wardrive;
    QueueHandle_t requests_ = nullptr, replies_ = nullptr, stopped_ = nullptr;
    std::mutex submissions_;
    std::atomic_bool stopping_{false};
    BatteryProfile profile_{};
    uint64_t nextSampleMs_ = 0, nextLogMs_ = 0;
    uint32_t confirmSerial_ = 0;
    int16_t genericMinutes_ = -1;
    bool haveFresh_ = false, dropped_ = false;
};
} // namespace warhog
