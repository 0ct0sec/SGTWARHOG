#pragma once

#include "settings_exchange.hpp"
#include "recon/vision_session.hpp"
#include "warhog/device/battery_monitor.hpp"
#include "warhog/device/pose_sampler.hpp"
#include "warhog/boot_screen.hpp"
#include "warhog/config.hpp"
#include "warhog/ui_model.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <cstdio>

namespace warhog {
class Store;
class SurveyEngine;
struct ExportReport;
} // namespace warhog

namespace warhog::recon {
inline constexpr char Tag[] = "warhog";
uint64_t nowMs();

class Lock {
  public:
    explicit Lock(SemaphoreHandle_t mutex) : mutex_(mutex) {
        xSemaphoreTake(mutex_, portMAX_DELAY);
    }
    ~Lock() {
        xSemaphoreGive(mutex_);
    }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;

  private:
    SemaphoreHandle_t mutex_;
};

template <size_t N> void copyText(char (&to)[N], const char *from) {
    std::snprintf(to, N, "%s", from);
}

// One instance for the lifetime of the Recon image. FreeRTOS passes it to each owner.
class Runtime {
  public:
    void start();

  private:
    void displayTask();
    void surveyTask();
    void gpsTask();

    // The survey, display and pose tasks share one lock for the model, boot and Vision state.
    SemaphoreHandle_t modelMutex = nullptr;
    QueueHandle_t commands = nullptr;
    ui::Model model;
    ui::BootStatus bootStatus{"checking GPS link", 0};
    uint64_t noticeUntilMs = 0;
    VisionSession *vision = nullptr;
    ScanObservation rawRequest;
    PoseSampler poseSampler;
    BatteryMonitor battery;

    // Allocated in PSRAM at boot, the snapshot belongs to the display task.
    signal::Snapshot *visionPlot = nullptr;
    ScanObservation priorVisionTarget;
    bool reopenVision = false, listAsked = false;
    TaskHandle_t uiTaskHandle = nullptr, surveyTaskHandle = nullptr;

    void status(const char *message);
    void activity(ui::Activity value);
    void publishBoot(ui::BootStatus state);
    void publishConfig(const Config &value);
    bool reserveCommand(ui::Action action);
    void releaseCommand();
    bool enqueueCommand(ui::Action action);

    friend class SettingsExchange;
    SettingsExchange settings{*this};
    void savePendingConfig(Config &config, bool &homeSeen);

    // The survey task owns storage and publishes its results to the model.
    void surveyActivity(bool radioReady, bool paused);
    void networkProgress(const char *message);
    void updateModel(const SurveyEngine &engine, const Store &store);
    void receiptCounts(const Store &store);
    ExportOutcome runExport(Store &store, uint64_t lastSequence, ExportReport &report, bool manual);
    bool exportCsv(Store &store, uint64_t lastSequence, bool manual);
    void scanVisionTarget();
    void restartIntoOtherImage();

    // Hardware wiring is captured at boot. Parser and trusted-clock access stays in gps_task.cpp.
    bool gpsDdc = true;
    uint32_t gpsBaud = WARHOG_GPS_DEFAULT_BAUD;
    void startGps(const Config &config);
    void publishGpsLink(ui::GpsLink link);
};
} // namespace warhog::recon
