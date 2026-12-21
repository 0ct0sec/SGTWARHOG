/* SPDX-FileCopyrightText: 2026 RocketGod
 * SPDX-FileCopyrightText: 2026 slickrick773
 * SPDX-License-Identifier: MIT
 * The read under ESP-IDF is from the port of WardriveESP to this board, the wake-up
 * from ESP32-C5-BSP. The sequence itself is Waveshare's LC76G_RPI_I2C example. See
 * LICENSE-WS-C5-35. */
#include "lc76g.h"
#include "board_config.h"

#include "freertos/task.h"

enum {
    /* Requests go to one address and answers come from another. The third takes text
     * for the receiver, and a byte written there restarts an idle transmitter. */
    COMMAND_ADDR = 0x50, ANSWER_ADDR = 0x54, TEXT_ADDR = 0x58,
    STEP_MS = 5, LOCK_MS = 50, ANSWER_MS = 300, PROBE_MS = 100,
    POLL_MS = 200, EMPTY_LIMIT = 8, FAILURE_LIMIT = 5,
    /* The receiver never holds this much, so a larger figure is a garbled one. */
    IMPOSSIBLE_LENGTH = 35 * 1024,
    /* It keeps what nobody read. After this long with nobody reading, what has piled
     * up holds an old position, and would be logged as a new one. The clock decides,
     * not the amount: how much it sends in a second depends on the satellites in view. */
    UNREAD_MS = 2000
};
/* Left alone it lists every satellite in view, about a thousand bytes a second, and the
 * firmware reads two sentences of that. Asking for those two leaves the bus to touch
 * and motion. Quectel's numbers: GGA 0, GLL 1, GSA 2, GSV 3, RMC 4, VTG 5. The receiver
 * forgets this when it loses power. */
static const uint8_t sentence_rates[][2] = {{3, 0}, {2, 0}, {1, 0}, {5, 0}, {0, 1}, {4, 1}};
enum { SENTENCE_COUNT = sizeof(sentence_rates) / sizeof(sentence_rates[0]) };
#define TEXT_WAITING UINT32_C(0xAA510008)
#define TEXT_SEND UINT32_C(0xAA512000)
#define ROOM_LEFT UINT32_C(0xAA510004)
#define TEXT_TAKE UINT32_C(0xAA531000)

static i2c_master_bus_handle_t i2c;
static i2c_master_dev_handle_t command_dev, answer_dev, text_dev;
static TickType_t polled_at, read_at;
static bool resting, reading, skipping;
static unsigned empties, failures, sentences_set;

static void pause_step(void) { vTaskDelay(pdMS_TO_TICKS(STEP_MS)); }

static esp_err_t command(uint32_t reg, uint32_t length)
{
    const uint8_t bytes[] = {(uint8_t)reg, (uint8_t)(reg >> 8), (uint8_t)(reg >> 16), (uint8_t)(reg >> 24),
                             (uint8_t)length, (uint8_t)(length >> 8), (uint8_t)(length >> 16), (uint8_t)(length >> 24)};
    return i2c_master_transmit(command_dev, bytes, sizeof(bytes), ANSWER_MS);
}

/* Call the receiver, ask for one number and read it. These three stay under one lock:
 * traffic for another chip in between makes the receiver refuse the answer. Reading
 * the text afterwards has no such limit. */
static esp_err_t ask(SemaphoreHandle_t mutex, uint32_t reg, uint32_t *value, bool *busy)
{
    const uint8_t call = 0;
    uint8_t answer[4];
    pause_step();
    *busy = xSemaphoreTake(mutex, pdMS_TO_TICKS(LOCK_MS)) != pdTRUE;
    if (*busy) return ESP_ERR_TIMEOUT;
    esp_err_t result = i2c_master_transmit(command_dev, &call, 1, ANSWER_MS);
    if (result != ESP_OK) {
        /* Asleep, it answers to a touch at its other two addresses. */
        (void)i2c_master_probe(i2c, ANSWER_ADDR, PROBE_MS);
        (void)i2c_master_probe(i2c, TEXT_ADDR, PROBE_MS);
    } else {
        pause_step();
        result = command(reg, sizeof(answer));
        if (result == ESP_OK) {
            pause_step();
            result = i2c_master_receive(answer_dev, answer, sizeof(answer), ANSWER_MS);
        }
    }
    xSemaphoreGive(mutex);
    if (result == ESP_OK)
        *value = answer[0] | (uint32_t)answer[1] << 8 | (uint32_t)answer[2] << 16 | (uint32_t)answer[3] << 24;
    return result;
}

static esp_err_t fetch(SemaphoreHandle_t mutex, uint8_t *data, size_t count, bool *busy)
{
    pause_step();
    *busy = xSemaphoreTake(mutex, pdMS_TO_TICKS(LOCK_MS)) != pdTRUE;
    if (*busy) return ESP_ERR_TIMEOUT;
    esp_err_t result = command(TEXT_SEND, count);
    xSemaphoreGive(mutex);
    if (result != ESP_OK) return result;
    pause_step();
    *busy = xSemaphoreTake(mutex, pdMS_TO_TICKS(LOCK_MS)) != pdTRUE;
    if (*busy) return ESP_ERR_TIMEOUT;
    result = i2c_master_receive(answer_dev, data, count, ANSWER_MS);
    xSemaphoreGive(mutex);
    return result;
}

static bool send_text(SemaphoreHandle_t mutex, const uint8_t *text, size_t length)
{
    uint32_t room;
    bool busy;
    if (ask(mutex, ROOM_LEFT, &room, &busy) != ESP_OK || room < length) return false;
    pause_step();
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(LOCK_MS)) != pdTRUE) return false;
    esp_err_t result = command(TEXT_TAKE, length);
    if (result == ESP_OK) {
        pause_step();
        result = i2c_master_transmit(text_dev, text, length, ANSWER_MS);
    }
    xSemaphoreGive(mutex);
    return result == ESP_OK;
}
/* After a spell with nobody reading, the receiver stops offering text until it has
 * been sent a byte. */
static void wake(SemaphoreHandle_t mutex)
{
    const uint8_t nothing = 0;
    (void)send_text(mutex, &nothing, 1);
}
static bool set_sentence(SemaphoreHandle_t mutex, unsigned sentence, unsigned rate)
{
    static const char digits[] = "0123456789ABCDEF";
    char text[] = "$PAIR062,0,0*00\r\n";
    uint8_t sum = 0;
    text[9] = digits[sentence];
    text[11] = digits[rate];
    for (unsigned i = 1; i < 12; ++i) sum ^= (uint8_t)text[i];
    text[13] = digits[sum >> 4];
    text[14] = digits[sum & 15];
    return send_text(mutex, (const uint8_t *)text, sizeof(text) - 1);
}

static esp_err_t add_device(uint8_t address, i2c_master_dev_handle_t *device)
{
    if (*device) return ESP_OK;
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = address, .scl_speed_hz = BOARD_I2C_HZ,
        .scl_wait_us = 100000 /* It stretches the clock while it gets an answer ready. */
    };
    return i2c_master_bus_add_device(i2c, &config, device);
}

esp_err_t lc76g_init(i2c_master_bus_handle_t bus, SemaphoreHandle_t mutex)
{
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    i2c = bus;
    esp_err_t result = i2c_master_probe(bus, COMMAND_ADDR, PROBE_MS);
    if (result != ESP_OK) {
        (void)i2c_master_probe(bus, ANSWER_ADDR, PROBE_MS);
        (void)i2c_master_probe(bus, TEXT_ADDR, PROBE_MS);
    }
    if (result == ESP_OK) result = add_device(COMMAND_ADDR, &command_dev);
    if (result == ESP_OK) result = add_device(ANSWER_ADDR, &answer_dev);
    if (result == ESP_OK) result = add_device(TEXT_ADDR, &text_dev);
    xSemaphoreGive(mutex);
    resting = reading = skipping = false;
    empties = failures = sentences_set = 0;
    return result;
}

int lc76g_read(SemaphoreHandle_t mutex, uint8_t *data, size_t capacity)
{
    if (!text_dev || !data || capacity == 0) return WARHOG_GPS_READ_ERROR;
    /* Once everything has been read, leave the bus alone for a while. */
    if (resting && xTaskGetTickCount() - polled_at < pdMS_TO_TICKS(POLL_MS)) return 0;
    uint32_t waiting = 0;
    size_t count = 0;
    bool busy;
    esp_err_t result = ask(mutex, TEXT_WAITING, &waiting, &busy);
    if (result == ESP_OK && waiting >= IMPOSSIBLE_LENGTH) result = ESP_ERR_INVALID_RESPONSE;
    if (result == ESP_OK && waiting) {
        count = waiting < capacity ? waiting : capacity;
        if (count > WARHOG_GPS_DDC_CHUNK) count = WARHOG_GPS_DDC_CHUNK;
        result = fetch(mutex, data, count, &busy);
    }
    if (busy) return 0; /* Touch or motion had the bus. The text waits for the next turn. */
    polled_at = xTaskGetTickCount();
    resting = result != ESP_OK || waiting <= count;
    if (result != ESP_OK) {
        if (++failures < FAILURE_LIMIT) return 0;
        failures = 0;
        return WARHOG_GPS_READ_ERROR;
    }
    failures = 0;
    /* Nobody was reading for a while: throw away what piled up, to the last byte. */
    if (!reading || polled_at - read_at > pdMS_TO_TICKS(UNREAD_MS)) skipping = true;
    reading = true;
    read_at = polled_at;
    const bool old = skipping;
    if (waiting <= count) {
        skipping = false;
        /* One request a turn, while there is nothing left to read. */
        if (sentences_set < SENTENCE_COUNT &&
            set_sentence(mutex, sentence_rates[sentences_set][0], sentence_rates[sentences_set][1]))
            ++sentences_set;
    }
    if (!waiting) {
        if (++empties >= EMPTY_LIMIT) {
            empties = 0;
            wake(mutex);
        }
        return 0;
    }
    empties = 0;
    return old ? 0 : (int)count;
}
