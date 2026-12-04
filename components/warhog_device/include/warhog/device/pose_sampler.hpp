#pragma once

#include "warhog/device/burst_pose.hpp"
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

    bool begin(Listener listener = nullptr, void* context = nullptr);

    // Start or stop the IMU. A stop ends the reference. The offset measured so far is kept.
    void run(bool wanted) { wanted_.store(wanted); }

    signal::Pose latest() const;

    // The readings on either side of a measurement taken from start to end. See PoseHistory.
    bool span(uint64_t start, uint64_t end, signal::Pose& before, signal::Pose& after) const;

    // The gyro's resting offset as last measured, for the image that takes over at a restart.
    bool bias(float out[3]) const;

    // An offset handed over at boot is passed on at the next restart even if the IMU never ran.
    void seedBias(const float in[3]);

    // Least free stack of the sampler task, for the health report. Zero without a task.
    unsigned stackFree() const;

private:
    Listener listener_ = nullptr;
    void* context_ = nullptr;
    SemaphoreHandle_t lock_ = nullptr;
    TaskHandle_t task_ = nullptr;
    std::atomic<bool> wanted_{false};
    signal::Pose latest_{};
    PoseHistory history_;
    float bias_[3]{};
    bool biasKnown_ = false;

    void publish(const signal::Pose& pose);

    [[noreturn]] void loop();
};
} // namespace warhog
