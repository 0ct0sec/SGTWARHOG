#include "warhog_board.h"

#include <string.h>

enum {
    minute_ms = 60000,
    stale_ms = 30000,
    history_size = 11,  /* Ten elapsed minutes at one history point per minute. */
    step_mv = 40,       /* About four ADC counts, a step in load or supply. */
    reversal_mv = 10,
    units_per_mv = 16
};

typedef struct {
    uint64_t ms;
    uint16_t mv;
} voltage_point_t;

static struct {
    uint64_t last_ms;
    int32_t filtered_units;
    uint16_t median_mv, recent_mv[2];
    uint8_t percent;
    warhog_battery_trend_t direction;
    uint16_t extreme_mv;
    unsigned history_count;
    voltage_point_t history[history_size];
} gauge;

/* Resting LiPo example from Analog Devices AN4189, table 1, at 10% intervals.
 * Keep extra precision for estimating a rate; the user sees only 5% steps. */
static unsigned charge_permille(uint16_t mv)
{
    static const uint16_t curve[] = {3306, 3687, 3741, 3775, 3793, 3821,
                                     3884, 3945, 4008, 4086, 4177};
    if (mv <= curve[0]) return 0;
    for (unsigned i = 1; i < sizeof(curve) / sizeof(curve[0]); ++i) {
        if (mv <= curve[i]) {
            const unsigned span = curve[i] - curve[i - 1];
            return (i - 1) * 100 + (mv - curve[i - 1]) * 100U / span;
        }
    }
    return 1000;
}

static uint8_t rounded_percent(uint16_t mv)
{
    return (uint8_t)((charge_permille(mv) + 25) / 50 * 5);
}

esp_err_t warhog_board_read_battery(uint16_t *millivolts, uint8_t *percent)
{
    if (!millivolts || !percent) return ESP_ERR_INVALID_ARG;
    esp_err_t result = warhog_board_read_battery_mv(millivolts);
    if (result == ESP_OK) *percent = rounded_percent(*millivolts);
    return result;
}

void warhog_board_reset_battery_trend(void)
{
    gauge.history_count = 0;
    gauge.direction = WARHOG_BATTERY_TREND_UNKNOWN;
}

static uint16_t median3(uint16_t a, uint16_t b, uint16_t c)
{
    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (c < a) return a;
    return c < b ? c : b;
}

static uint16_t filtered_mv(void)
{
    return (uint16_t)((gauge.filtered_units + units_per_mv / 2) / units_per_mv);
}

static void filter_voltage(uint16_t mv, uint64_t now_ms)
{
    if (!gauge.filtered_units) {
        gauge.filtered_units = mv * units_per_mv;
        gauge.median_mv = mv;
        gauge.recent_mv[0] = gauge.recent_mv[1] = mv;
        gauge.percent = rounded_percent(mv);
    } else {
        const uint16_t median = median3(gauge.recent_mv[0], gauge.recent_mv[1], mv);
        gauge.recent_mv[0] = gauge.recent_mv[1];
        gauge.recent_mv[1] = mv;
        if (median >= gauge.median_mv + step_mv || gauge.median_mv >= median + step_mv)
            warhog_board_reset_battery_trend();
        gauge.median_mv = median;
        /* Keep fractional millivolts across polls so a stable input converges
         * to the same reading from either direction. Across the valid BAT range
         * and gaps shorter than 30 seconds, the product fits in signed 32 bits. */
        const int32_t elapsed = (int32_t)(now_ms - gauge.last_ms);
        const int32_t difference = median * units_per_mv - gauge.filtered_units;
        gauge.filtered_units += difference * elapsed / (20000 + elapsed);
        /* Require another half an ADC count to cross a 5% display boundary. */
        const uint16_t filtered = filtered_mv();
        const uint8_t lower = rounded_percent(filtered - 5);
        const uint8_t upper = rounded_percent(filtered + 5);
        if (gauge.percent < lower) gauge.percent = lower;
        if (gauge.percent > upper) gauge.percent = upper;
    }
    gauge.last_ms = now_ms;
}

static void observe_trend(uint64_t now_ms, warhog_battery_status_t *status)
{
    voltage_point_t *history = gauge.history;
    const int mv = filtered_mv();
    /* A sustained reversal starts a new window, even between minute marks. */
    if (gauge.direction == WARHOG_BATTERY_TREND_FALLING) {
        if (mv < gauge.extreme_mv) gauge.extreme_mv = (uint16_t)mv;
        if (mv - gauge.extreme_mv >= reversal_mv) warhog_board_reset_battery_trend();
    } else if (gauge.direction == WARHOG_BATTERY_TREND_RISING) {
        if (mv > gauge.extreme_mv) gauge.extreme_mv = (uint16_t)mv;
        if (gauge.extreme_mv - mv >= reversal_mv) warhog_board_reset_battery_trend();
    }
    if (!gauge.history_count || now_ms - history[gauge.history_count - 1].ms >= minute_ms) {
        if (gauge.history_count == history_size) {
            memmove(history, history + 1, (history_size - 1) * sizeof(*history));
            --gauge.history_count;
        }
        history[gauge.history_count++] = (voltage_point_t){now_ms, (uint16_t)mv};
    }
    if (gauge.history_count < 5) return;

    /* The halves must agree about the direction. Never interpret a change
     * in terminal voltage as a measurement of charger or load current. */
    int lowest = mv, highest = mv;
    for (unsigned i = 0; i < gauge.history_count; ++i) {
        if (history[i].mv < lowest) lowest = history[i].mv;
        if (history[i].mv > highest) highest = history[i].mv;
    }
    const voltage_point_t mid = history[gauge.history_count / 2];
    const int early = mid.mv - history[0].mv, late = mv - mid.mv;
    if (highest - lowest < 20) {
        status->trend = WARHOG_BATTERY_TREND_STEADY;
    } else if (early >= 4 && late >= 4 && early + late >= 20 && highest - mv < reversal_mv) {
        status->trend = WARHOG_BATTERY_TREND_RISING;
    } else if (early <= -4 && late <= -4 && early + late <= -20 && mv - lowest < reversal_mv) {
        status->trend = WARHOG_BATTERY_TREND_FALLING;
    }
    if ((status->trend == WARHOG_BATTERY_TREND_FALLING || status->trend == WARHOG_BATTERY_TREND_RISING) &&
        gauge.direction != status->trend) {
        gauge.direction = status->trend;
        gauge.extreme_mv = (uint16_t)mv;
    }
    if (status->trend != WARHOG_BATTERY_TREND_FALLING || gauge.history_count < history_size)
        return;

    const int start_charge = (int)charge_permille(history[0].mv);
    const int mid_charge = (int)charge_permille(mid.mv);
    const int end_charge = (int)charge_permille((uint16_t)mv);
    const int first_drop = start_charge - mid_charge, last_drop = mid_charge - end_charge;
    /* The curve is poorly conditioned at its ends. Require >= 4 percentage
     * points of loss and comparable depletion rates in both halves. */
    if (start_charge >= 980 || end_charge < 100 || first_drop < 10 || last_drop < 10 ||
        first_drop + last_drop < 40 || history[history_size - 3].mv - mv < 4) return;
    const uint64_t first_ms = mid.ms - history[0].ms, last_ms = now_ms - mid.ms;
    const uint64_t first_rate = first_drop * last_ms, last_rate = last_drop * first_ms;
    if (first_rate > 2 * last_rate || last_rate > 2 * first_rate) return;
    const uint64_t duration = now_ms - history[0].ms;
    const uint64_t to_empty_ms = end_charge * duration / (first_drop + last_drop);
    if (to_empty_ms < 5 * minute_ms) return;
    status->minutes_remaining = (int16_t)((to_empty_ms + 5 * minute_ms / 2) / (5 * minute_ms) * 5);
}

void warhog_board_reset_battery(void)
{
    memset(&gauge, 0, sizeof(gauge));
}

bool warhog_board_sample_battery(uint64_t now_ms, warhog_battery_status_t *status)
{
    if (!status) return false;
    *status = (warhog_battery_status_t)WARHOG_BATTERY_UNKNOWN;
    uint16_t mv;
    esp_err_t result = warhog_board_read_battery_mv(&mv);
    if (now_ms < gauge.last_ms || now_ms - gauge.last_ms >= stale_ms ||
        result == ESP_ERR_INVALID_RESPONSE)
        warhog_board_reset_battery();
    if (result == ESP_OK) {
        filter_voltage(mv, now_ms);
        observe_trend(now_ms, status);
    } else status->trend = WARHOG_BATTERY_TREND_NO_SAMPLE;
    if (gauge.filtered_units) {
        status->millivolts = filtered_mv();
        status->percent = (int8_t)gauge.percent;
    }
    return result == ESP_OK;
}
