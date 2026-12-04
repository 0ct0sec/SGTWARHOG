#pragma once

#include "warhog/device/burst_pose.hpp"
#include "warhog/signal_plot.hpp"
#include "warhog_board.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <atomic>

namespace warhog {
// The IMU has a task of its own, above the survey and the display. The heading is the sum
// of every gyro reading, so a reading missed while a frame is drawn, a strip waits for the
// SPI bus or a journal row is written is a turn that was never counted. This task owns the
// board's pose calls. Everything else reads what it publishes.
class PoseSampler {
public:
    // Called from the sampler task with every reading, the invalid one at a stop included.
    using Listener = void (*)(const signal::Pose&, void*);

    bool begin(Listener listener = nullptr, void* context = nullptr) {
        listener_ = listener;
        context_ = context;
        lock_ = xSemaphoreCreateMutex();
        return lock_ && xTaskCreate([](void* self) { static_cast<PoseSampler*>(self)->loop(); },
                                    "pose", StackBytes, this, Priority, &task_) == pdPASS;
    }

    // Start or stop the IMU. A stop ends the reference. The offset measured so far is kept.
    void run(bool wanted) { wanted_.store(wanted); }

    signal::Pose latest() const {
        if (!lock_) return {};
        xSemaphoreTake(lock_, portMAX_DELAY);
        const auto pose = latest_;
        xSemaphoreGive(lock_);
        return pose;
    }

    // The readings on either side of a measurement taken from start to end. See PoseHistory.
    bool span(uint64_t start, uint64_t end, signal::Pose& before, signal::Pose& after) const {
        if (!lock_) return false;
        xSemaphoreTake(lock_, portMAX_DELAY);
        const bool covered = history_.span(start, end, before, after);
        xSemaphoreGive(lock_);
        return covered;
    }

    // The gyro's resting offset as last measured, for the image that takes over at a restart.
    bool bias(float out[3]) const {
        if (lock_) xSemaphoreTake(lock_, portMAX_DELAY);
        const bool known = biasKnown_;
        for (unsigned i = 0; i < 3; ++i) out[i] = bias_[i];
        if (lock_) xSemaphoreGive(lock_);
        return known;
    }

    // An offset handed over at boot is passed on at the next restart even if the IMU never ran.
    void seedBias(const float in[3]) {
        for (unsigned i = 0; i < 3; ++i) bias_[i] = in[i];
        biasKnown_ = true;
    }

    // Least free stack of the sampler task, for the health report. Zero without a task.
    unsigned stackFree() const { return task_ ? unsigned(uxTaskGetStackHighWaterMark(task_)) : 0; }

private:
    // About the sensor's own conversion period, so nearly every conversion is read.
    static constexpr TickType_t Period = pdMS_TO_TICKS(16);
    static constexpr UBaseType_t Priority = 6;
    // Room for the listener and for an error line from the I2C driver, which formats on the
    // calling task. The console's pose_stack_min_bytes says how much was left over.
    static constexpr uint32_t StackBytes = 4096;
    Listener listener_ = nullptr;
    void* context_ = nullptr;
    SemaphoreHandle_t lock_ = nullptr;
    TaskHandle_t task_ = nullptr;
    std::atomic<bool> wanted_{false};
    signal::Pose latest_{};
    PoseHistory history_;
    float bias_[3]{};
    bool biasKnown_ = false;

    void publish(const signal::Pose& pose) {
        float bias[3];
        const bool known = warhog_board_pose_bias(bias);
        xSemaphoreTake(lock_, portMAX_DELAY);
        history_.push(pose);
        latest_ = pose;
        if (known) {
            for (unsigned i = 0; i < 3; ++i) bias_[i] = bias[i];
            biasKnown_ = true;
        }
        xSemaphoreGive(lock_);
        if (listener_) listener_(pose, context_);
    }

    [[noreturn]] void loop() {
        bool powered = false;
        TickType_t wake = xTaskGetTickCount();
        for (;;) {
            if (!wanted_.load()) {
                if (powered) {
                    publish({});
                    // A failed stop leaves the sensor converting. Try again next time round.
                    powered = warhog_board_stop_pose() != ESP_OK;
                }
                vTaskDelay(pdMS_TO_TICKS(40));
                wake = xTaskGetTickCount();
                continue;
            }
            const auto now = uint64_t(esp_timer_get_time() / 1000);
            warhog_pose_t reading{};
            const bool valid = warhog_board_sample_pose(now, &reading) == ESP_OK && reading.valid;
            powered = true;
            publish({valid, valid ? reading.reference : 0, reading.yaw_deg, reading.incline_deg,
                     valid ? reading.sample_ms : now});
            vTaskDelayUntil(&wake, Period);
        }
    }
};
} // namespace warhog
