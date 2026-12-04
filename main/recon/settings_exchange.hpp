#pragma once
#include "warhog/config.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <optional>

namespace warhog::recon {
struct DisplayPreferences {
    bool daylight, reducedMotion;
    uint8_t brightness;
    uint16_t timeoutSeconds;
};
struct SaveResult {
    bool saved;
    std::string error;
};
struct DisplaySettings {
    DisplayPreferences preferences;
    std::optional<SaveResult> result;
};

// The display submits one draft at a time. The survey owner acknowledges it after SD persistence.
class SettingsExchange {
  public:
    bool initialize(const Config &initial);
    Config saved() const;
    DisplaySettings readForDisplay();
    bool stageDraft(const Config &draft);
    void cancelDraft();
    std::optional<Config> draft() const;
    void finishSave(SaveResult result);

  private:
    SemaphoreHandle_t mutex_ = nullptr;
    Config savedConfig;
    std::optional<Config> pendingConfig;
    std::optional<SaveResult> result;
};
} // namespace warhog::recon
