#include "warhog/device/boot_image.hpp"
#include "nvs.h"
#include "nvs_flash.h"

namespace warhog {
bool selectFpvBoot(BootApp caller) {
    const auto* viewer = installedImage(BootApp::Fpv);
    if (!viewer || caller == BootApp::Fpv || installedImage(caller) != esp_ota_get_running_partition())
        return false;
    nvs_handle_t handle;
    if (nvs_open("warhog_mode", NVS_READWRITE, &handle) != ESP_OK) return false;
    const bool saved = nvs_set_u8(handle, "fpv_return", caller == BootApp::Analyser ? 1 : 0) == ESP_OK &&
                       nvs_commit(handle) == ESP_OK;
    const bool selected = saved && esp_ota_set_boot_partition(viewer) == ESP_OK;
    if (!selected && nvs_erase_key(handle, "fpv_return") == ESP_OK) nvs_commit(handle);
    nvs_close(handle);
    return selected;
}
bool prepareFpvReturn() {
    nvs_handle_t handle;
    const bool opened = nvs_flash_init() == ESP_OK && nvs_open("warhog_mode", NVS_READWRITE, &handle) == ESP_OK;
    uint8_t returnTo = 0;
    const bool recorded = opened && nvs_get_u8(handle, "fpv_return", &returnTo) == ESP_OK;
    const auto* analyser = recorded && returnTo == 1 ? installedImage(BootApp::Analyser) : nullptr;
    bool armed = analyser && esp_ota_set_boot_partition(analyser) == ESP_OK;
    if (!armed) {
        const auto* factory = installedImage(BootApp::Recon);
        armed = factory && esp_ota_set_boot_partition(factory) == ESP_OK;
    }
    if (opened) {
        if (armed && recorded && nvs_erase_key(handle, "fpv_return") == ESP_OK) nvs_commit(handle);
        nvs_close(handle);
    }
    return armed;
}
}
