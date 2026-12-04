#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace warhog::recon {
class Lock {
  public:
    explicit Lock(SemaphoreHandle_t mutex) : mutex_(mutex) {
        xSemaphoreTake(mutex_, portMAX_DELAY);
    }
    ~Lock() {
        xSemaphoreGive(mutex_);
    }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;

  private:
    SemaphoreHandle_t mutex_;
};
} // namespace warhog::recon
