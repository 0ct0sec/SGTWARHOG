#pragma once

#include <stdint.h>

typedef enum {
    WARHOG_BATTERY_TREND_UNKNOWN,
    WARHOG_BATTERY_TREND_STEADY,
    WARHOG_BATTERY_TREND_RISING,
    WARHOG_BATTERY_TREND_FALLING,
    WARHOG_BATTERY_TREND_NO_SAMPLE /* Latest poll failed. Nonzero voltage is the last reading. */
} warhog_battery_trend_t;

typedef struct {
    uint16_t millivolts;       /* Filtered voltage at the BAT connector, 0 if unknown. */
    int8_t percent;            /* Approximate state of charge, rounded to 5%, -1 if unknown. */
    warhog_battery_trend_t trend;
    int16_t minutes_remaining; /* At the recent observed depletion rate, -1 if unknown. */
} warhog_battery_status_t;

#define WARHOG_BATTERY_UNKNOWN {0, -1, WARHOG_BATTERY_TREND_UNKNOWN, -1}
