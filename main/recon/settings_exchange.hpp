#pragma once
#include "warhog/config.hpp"
#include "warhog/ui_model.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace warhog::ui {
class SettingsEditor;
}
namespace warhog::recon {
class Runtime;

struct DisplayPreferences {
    bool daylight, reducedMotion;
    uint8_t brightness;
    uint16_t timeoutSeconds;
};

// The display submits one draft at a time. The survey owner acknowledges it after SD persistence.
// Editor opening and automatic sync admission take this lock before the model lock.
class SettingsExchange {
  public:
    explicit SettingsExchange(Runtime &owner) : owner_(owner) {}
    bool initialize();
    bool loadAtBoot(std::string &error);
    Config saved() const;
    DisplayPreferences displayPreferences(ui::SettingsEditor *editor = nullptr);
    void openEditor(ui::SettingsEditor &editor, ui::Action action);
    void handleEditorTouch(ui::SettingsEditor &editor, int x, int y);
    bool reserveAutoSync();
    bool readPending(Config &out) const;
    void finishSave(const Config &candidate, bool saved, const std::string &error);

  private:
    Runtime &owner_;
    SemaphoreHandle_t mutex_ = nullptr;
    Config savedConfig, pendingConfig;
    bool configPending = false, configComplete = false, configSuccess = false, editorOpen = false;
    std::string configMessage;
};
} // namespace warhog::recon
