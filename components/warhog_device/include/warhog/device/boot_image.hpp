#pragma once
#include "esp_ota_ops.h"
#include <cstring>

namespace warhog {
enum class BootApp { Recon, Analyser };
inline const esp_partition_t* installedImage(BootApp target) {
    const bool recon = target == BootApp::Recon;
    const auto* partition = esp_partition_find_first(ESP_PARTITION_TYPE_APP,
        recon ? ESP_PARTITION_SUBTYPE_APP_FACTORY : ESP_PARTITION_SUBTYPE_APP_OTA_0,
        recon ? "factory" : "analyser");
    esp_app_desc_t image{};
    const char* name = recon ? "sgtwarhog" : "warhog_analyser";
    return partition && esp_ota_get_partition_description(partition, &image) == ESP_OK &&
           std::strncmp(image.project_name, name, sizeof(image.project_name)) == 0 ? partition : nullptr;
}
}
