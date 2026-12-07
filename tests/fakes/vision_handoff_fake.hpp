#pragma once
#include <cstddef>
#include <cstdint>

#define RTC_NOINIT_ATTR
enum { ESP_OK, ESP_FAIL, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_NVS_REMOVE_FAILED };
enum { ESP_RST_SW, ESP_RST_BROWNOUT, ESP_RST_WDT };
enum { ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, ESP_PARTITION_SUBTYPE_APP_OTA_0, ESP_PARTITION_SUBTYPE_APP_OTA_1 };
using esp_partition_subtype_t = int;
constexpr int NVS_READWRITE = 1;
using esp_err_t = int;
using nvs_handle_t = int;
enum nvs_type_t { NVS_TYPE_U8 = 0x01, NVS_TYPE_BLOB = 0x42 };
struct esp_image_header_t { uint8_t bytes[24]; };
struct esp_image_segment_header_t { uint8_t bytes[8]; };
struct esp_app_desc_t { char project_name[32]; uint8_t app_elf_sha256[32], unused[192]; };
struct esp_partition_t { int subtype; const char* label; esp_app_desc_t desc; };

const esp_partition_t* esp_partition_find_first(int, int, const char*);
const esp_partition_t* esp_ota_get_running_partition();
esp_err_t esp_ota_get_partition_description(const esp_partition_t*, esp_app_desc_t*);
esp_err_t esp_partition_read(const esp_partition_t*, size_t, void*, size_t);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t*);
int esp_reset_reason();
uint32_t esp_random();
esp_err_t nvs_flash_init();
esp_err_t nvs_open(const char*, int, nvs_handle_t*);
void nvs_close(nvs_handle_t);
esp_err_t nvs_find_key(nvs_handle_t, const char*, nvs_type_t*);
esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void*, size_t);
esp_err_t nvs_get_blob(nvs_handle_t, const char*, void*, size_t*);
esp_err_t nvs_erase_key(nvs_handle_t, const char*);
esp_err_t nvs_set_u8(nvs_handle_t, const char*, uint8_t);
esp_err_t nvs_get_u8(nvs_handle_t, const char*, uint8_t*);
esp_err_t nvs_commit(nvs_handle_t);
