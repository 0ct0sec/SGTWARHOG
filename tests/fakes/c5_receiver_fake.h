#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CONFIG_IDF_TARGET_ESP32C5 1
#define CONFIG_ESP_PHY_ENABLE_CERT_TEST 1
#define ESP_IDF_VERSION_VAL(major, minor, patch) ((major) * 65536 + (minor) * 256 + (patch))
#define ESP_IDF_VERSION ESP_IDF_VERSION_VAL(5, 5, 5)
#define SOC_RESERVE_MEMORY_REGION(start, end, name)                                                \
    _Static_assert((start) == 0x40820000 && (end) == 0x40840000, "unexpected modem bank")

typedef int esp_err_t;
typedef struct {
    int placeholder;
} wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() {0}
enum {
    ESP_OK = 0,
    ESP_ERR_INVALID_STATE = 0x103,
    ESP_ERR_INVALID_ARG = 0x102,
    ESP_LOG_WARN = 2,
    WIFI_STORAGE_RAM = 1,
    WIFI_MODE_NULL = 0,
    WIFI_PS_NONE = 0,
    WIFI_SECOND_CHAN_NONE = 0,
    WIFI_BAND_MODE_AUTO = 3,
    WIFI_PKT_MGMT = 0,
    WIFI_PKT_MISC = 3,
    PERIPH_BT_MODULE = 5,
};

int nvs_flash_init(void);
int esp_event_loop_create_default(void);
int esp_wifi_init(const wifi_init_config_t *config);
int esp_wifi_set_storage(int storage);
int esp_wifi_set_mode(int mode);
int esp_wifi_start(void);
int esp_wifi_set_ps(int mode);
int esp_wifi_set_promiscuous(bool enable);
typedef struct {
    signed rssi : 8;
    signed noise_floor : 8;
    unsigned sig_len : 14;
    unsigned dump_len : 14;
    unsigned channel : 8;
    unsigned rx_state : 8;
} wifi_pkt_rx_ctrl_t;
typedef struct {
    uint8_t schan, nchan;
    uint32_t wifi_5g_channel_mask;
} wifi_country_t;
int esp_wifi_set_country_code(const char *code, bool ieee80211d);
int esp_wifi_set_band_mode(int mode);
int esp_wifi_get_country(wifi_country_t *country);
typedef struct {
    wifi_pkt_rx_ctrl_t rx_ctrl;
    uint8_t payload[];
} wifi_promiscuous_pkt_t;
typedef int wifi_promiscuous_pkt_type_t;
typedef void (*wifi_promiscuous_cb_t)(void *buffer, wifi_promiscuous_pkt_type_t type);
int esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t callback);
int esp_wifi_set_channel(int channel, int secondary);
int esp_wifi_stop(void);
int esp_wifi_deinit(void);
void modem_clock_module_enable(int module);
void esp_log_level_set(const char *tag, int level);
void esp_rom_delay_us(unsigned us);
int64_t esp_timer_get_time(void);
const char *esp_err_to_name(int err);
void fake_log(const char *tag, const char *format, ...);
#define ESP_LOGE(...) fake_log(__VA_ARGS__)

uint32_t fake_register_read(unsigned address);
void fake_register_write(unsigned address, uint32_t value);
#define REG_READ(address) fake_register_read(address)
#define REG_WRITE(address, value) fake_register_write(address, value)
