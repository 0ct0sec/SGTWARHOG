#include "recon/runtime.hpp"
#include "recon/navigation.hpp"
#include "warhog/device/config_store.hpp"
#include "warhog/device/vision_handoff.hpp"
#include "warhog_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include <new>

namespace warhog::recon {
void Runtime::start() {
    reopenVision = iqhandoff::take(BootApp::Recon, priorVisionTarget);
    listAsked = iqhandoff::takeListRequest();
    ESP_LOGI(Tag, "Boot reset_reason=%d", int(esp_reset_reason()));
    modelMutex = xSemaphoreCreateMutex();
    const bool gpsReady = navigation::initialize();
    // Admission allows one outstanding command, including its immutable target.
    commands = xQueueCreate(1, sizeof(SurveyCommand));
    if (!modelMutex || !gpsReady || !commands) {
        ESP_LOGE(Tag, "Runtime allocation failed");
        return;
    }
    if (warhog_board_init() != ESP_OK) {
        ESP_LOGE(Tag, "Board initialization failed");
        return;
    }
    Config config;
    std::string configError;
    if (!loadConfig(config, ConfigPath, configError)) {
        status(configError.c_str());
        copyText(model.configError, configError.c_str());
        ESP_LOGE(Tag, "Invalid configuration; safe defaults in use");
    }
    if (!settings.initialize(config)) {
        ESP_LOGE(Tag, "Settings mutex allocation failed");
        return;
    }
    auto *sessionMemory =
        heap_caps_malloc(sizeof(VisionSession), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    auto *plotMemory =
        heap_caps_malloc(sizeof(signal::Snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!sessionMemory || !plotMemory) {
        ESP_LOGE(Tag, "No Vision PSRAM");
        return;
    }
    vision = new (sessionMemory) VisionSession;
    visionPlot = new (plotMemory) signal::Snapshot;
    // The analyser may have measured the gyro's resting offset moments ago.
    float gyroBias[3];
    if (iqhandoff::takeGyroBias(gyroBias)) {
        warhog_board_set_pose_bias(gyroBias);
        poseSampler.seedBias(gyroBias);
    }
    if (!poseSampler.begin(
            [](const signal::Pose &pose, void *self) {
                auto &runtime = *static_cast<Runtime *>(self);
                Lock lock(runtime.modelMutex);
                runtime.vision->sample(pose);
            },
            this))
        ESP_LOGE(Tag, "Pose task allocation failed");
    battery.start(BatteryMode::Wardrive);
    publishConfig(config);
    if (xTaskCreate([](void *self) { static_cast<Runtime *>(self)->displayTask(); }, "ui", 8192,
                    this, 3, nullptr) != pdPASS)
        ESP_LOGE(Tag, "UI task allocation failed");
    startGps(config);
    publishBoot({"preparing survey", 5});
    if (xTaskCreate([](void *self) { static_cast<Runtime *>(self)->surveyTask(); }, "survey", 12288,
                    this, 4, nullptr) != pdPASS) {
        publishBoot({"survey unavailable", 5, ui::BootResult::Failed});
        activity(ui::Activity::RadioError);
        status("SURVEY TASK ALLOCATION FAILED");
        ESP_LOGE(Tag, "Survey task allocation failed");
    }
}
} // namespace warhog::recon

extern "C" void app_main() {
    static warhog::recon::Runtime runtime;
    runtime.start();
}
