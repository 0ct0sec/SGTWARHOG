#pragma once
#include "esp_ota_ops.h"
#include <cstring>

namespace warhog {
enum class BootApp { Recon, Analyser, Fpv };
inline const esp_partition_t* installedImage(BootApp target) {
    struct Image { esp_partition_subtype_t subtype; const char* label; const char* name; };
    static constexpr Image images[] = {
        {ESP_PARTITION_SUBTYPE_APP_FACTORY, "factory", "sgtwarhog"},
        {ESP_PARTITION_SUBTYPE_APP_OTA_0, "analyser", "warhog_analyser"},
        {ESP_PARTITION_SUBTYPE_APP_OTA_1, "fpv", "warhog_fpv"},
    };
    const auto index = static_cast<unsigned>(target);
    if (index >= sizeof(images) / sizeof(images[0])) return nullptr;
    const auto& wanted = images[index];
    const auto* partition = esp_partition_find_first(ESP_PARTITION_TYPE_APP, wanted.subtype, wanted.label);
    esp_app_desc_t image{};
    return partition && esp_ota_get_partition_description(partition, &image) == ESP_OK &&
           std::strncmp(image.project_name, wanted.name, sizeof(image.project_name)) == 0 ? partition : nullptr;
}
// Selects the viewer only after its return image has been recorded.
bool selectFpvBoot(BootApp caller);
// Called before the viewer takes over the radio. A watchdog or Exit then boots
// the caller. A standalone viewer with a WARHOG factory image returns there.
bool prepareFpvReturn();
}
