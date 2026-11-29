#pragma once

#include "warhog_board.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

esp_err_t qmi8658_sample(i2c_master_bus_handle_t bus, SemaphoreHandle_t mutex,
                         uint64_t now_ms, warhog_pose_t *pose);
esp_err_t qmi8658_stop(SemaphoreHandle_t mutex);
/* The measured resting offset, in sensor axes. Call from the sampling task. */
bool qmi8658_bias(float degrees_per_second[3]);
void qmi8658_set_bias(const float degrees_per_second[3]);
