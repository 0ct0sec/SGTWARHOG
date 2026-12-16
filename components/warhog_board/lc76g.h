#pragma once

#include "warhog_board.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* Quectel LC76G on the bus that touch and motion use. The caller's mutex guards that
 * bus and is never held for longer than about 12 ms. */
esp_err_t lc76g_init(i2c_master_bus_handle_t bus, SemaphoreHandle_t mutex);
/* Up to WARHOG_GPS_DDC_CHUNK bytes of NMEA text, zero when there is nothing to hand
 * over yet, or WARHOG_GPS_READ_ERROR once the receiver has stopped answering. */
int lc76g_read(SemaphoreHandle_t mutex, uint8_t *data, size_t capacity);
