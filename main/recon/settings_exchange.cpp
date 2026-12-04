#include "runtime.hpp"
#include "warhog/settings.hpp"
#include "warhog_board.h"

namespace warhog::recon {
bool SettingsExchange::initialize() {
    mutex_ = xSemaphoreCreateMutex();
    return mutex_ != nullptr;
}
bool SettingsExchange::loadAtBoot(std::string &error) {
    return loadConfig(savedConfig, "/sdcard/warhog.json", error);
}
Config SettingsExchange::saved() const {
    Lock lock(mutex_);
    return savedConfig;
}

DisplayPreferences SettingsExchange::displayPreferences(ui::SettingsEditor *editor) {
    Lock lock(mutex_);
    if (editor && configComplete) {
        editor->saveFinished(configSuccess, configMessage.c_str());
        configComplete = false;
        pendingConfig = {};
    }
    return {savedConfig.daylight, savedConfig.reducedMotion, savedConfig.brightness,
            savedConfig.screenTimeoutSeconds};
}

bool SettingsExchange::reserveAutoSync() {
    Lock lock(mutex_);
    return !editorOpen && owner_.reserveCommand(ui::Action::Sync);
}

void SettingsExchange::openEditor(ui::SettingsEditor &editor, ui::Action action) {
    Lock l(mutex_);
    bool available;
    {
        Lock modelLock(owner_.modelMutex);
        available = ui::actionAvailable(action, owner_.model);
    }
    if (available) {
        editor.start(savedConfig, action == ui::Action::AddWifi ? ui::SettingsEditor::Entry::AddWifi
                                                                : ui::SettingsEditor::Entry::Home);
        editorOpen = true;
    }
}

void SettingsExchange::handleEditorTouch(ui::SettingsEditor &editor, int x, int y) {
    const auto result = editor.touch(x, y);
    Lock l(mutex_);
    editorOpen = editor.active();
    if (result != ui::SettingsEditor::Result::Save || configPending)
        return;
    {
        Lock modelLock(owner_.modelMutex);
        if (!owner_.model.ownerReady) {
            editor.saveFinished(false, "STORAGE UNAVAILABLE / RETRY");
            return;
        }
    }
    pendingConfig = editor.draft();
    configPending = true;
    if (owner_.enqueueCommand(ui::Action::SaveConfig)) {
        editor.saving();
        return;
    }
    configPending = false;
    pendingConfig = {};
    editor.saveFinished(false, "BUSY / TRY SAVE AGAIN");
}

bool SettingsExchange::readPending(Config &out) const {
    Lock lock(mutex_);
    if (!configPending)
        return false;
    out = pendingConfig;
    return true;
}

void SettingsExchange::finishSave(const Config &candidate, bool saved, const std::string &error) {
    Lock lock(mutex_);
    if (saved)
        savedConfig = candidate;
    configSuccess = saved;
    configMessage = saved ? "SETTINGS SAVED" : error.empty() ? "SD REQUIRED / NOT SAVED" : error;
    configPending = false;
    configComplete = true;
}

void Runtime::savePendingConfig(Config &config, bool &homeSeen) {
    activity(ui::Activity::Saving);
    Config candidate;
    if (!settings.readPending(candidate))
        return;
    std::string error;
    const bool saved =
        warhog_board_sd_ready() && saveConfig(candidate, "/sdcard/warhog.json", error);
    if (saved) {
        config = candidate;
        homeSeen = false;
        publishConfig(config);
        Lock l(modelMutex);
        model.configError[0] = '\0';
    }
    settings.finishSave(candidate, saved, error);
}
} // namespace warhog::recon
