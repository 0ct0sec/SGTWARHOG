#include "warhog/device/pose_sampler.hpp"
#include "warhog_board.h"
#include "esp_timer.h"

namespace warhog {
namespace {
// About the sensor's own conversion period, so nearly every conversion is read.
constexpr TickType_t Period = pdMS_TO_TICKS(16);
constexpr UBaseType_t Priority = 6;
// Room for the listener and for an error line from the I2C driver, which formats on the
// calling task. The console's pose_stack_min_bytes says how much was left over.
constexpr uint32_t StackBytes = 4096;
} // namespace

bool PoseSampler::begin(Listener listener, void* context) {
    if (task_) return false;
    lock_ = xSemaphoreCreateMutex();
    if (!lock_) return false;
    listener_ = listener;
    context_ = context;
    if (xTaskCreate([](void* self) { static_cast<PoseSampler*>(self)->loop(); },
                    "pose", StackBytes, this, Priority, &task_) == pdPASS)
        return true;
    vSemaphoreDelete(lock_);
    lock_ = nullptr;
    return false;
}

signal::Pose PoseSampler::latest() const {
    if (!lock_) return {};
    xSemaphoreTake(lock_, portMAX_DELAY);
    const auto pose = latest_;
    xSemaphoreGive(lock_);
    return pose;
}

bool PoseSampler::span(uint64_t start, uint64_t end, signal::Pose& before, signal::Pose& after) const {
    if (!lock_) return false;
    xSemaphoreTake(lock_, portMAX_DELAY);
    const bool covered = history_.span(start, end, before, after);
    xSemaphoreGive(lock_);
    return covered;
}

bool PoseSampler::bias(float out[3]) const {
    if (lock_) xSemaphoreTake(lock_, portMAX_DELAY);
    const bool known = biasKnown_;
    for (unsigned i = 0; i < 3; ++i) out[i] = bias_[i];
    if (lock_) xSemaphoreGive(lock_);
    return known;
}

void PoseSampler::seedBias(const float in[3]) {
    for (unsigned i = 0; i < 3; ++i) bias_[i] = in[i];
    biasKnown_ = true;
}

unsigned PoseSampler::stackFree() const { return task_ ? unsigned(uxTaskGetStackHighWaterMark(task_)) : 0; }

void PoseSampler::publish(const signal::Pose& pose) {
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

[[noreturn]] void PoseSampler::loop() {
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
                 valid ? reading.sample_ms : now,
                 {valid ? reading.walk_reference : 0, reading.forward_m, reading.right_m, reading.up_m}});
        vTaskDelayUntil(&wake, Period);
    }
}
} // namespace warhog
