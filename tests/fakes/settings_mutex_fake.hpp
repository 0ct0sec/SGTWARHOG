#pragma once
#include <cassert>

// The contract drives the display and survey steps in a chosen order on one thread.
using SemaphoreHandle_t = bool *;
inline constexpr unsigned portMAX_DELAY = ~0u;

inline SemaphoreHandle_t xSemaphoreCreateMutex() {
    static bool held = false;
    return &held;
}
inline void xSemaphoreTake(SemaphoreHandle_t mutex, unsigned wait) {
    assert(mutex && !*mutex && wait == portMAX_DELAY);
    *mutex = true;
}
inline void xSemaphoreGive(SemaphoreHandle_t mutex) {
    assert(mutex && *mutex);
    *mutex = false;
}
