#include "runtime.hpp"
#include "esp_timer.h"

namespace warhog::recon {
uint64_t nowMs() {
    return uint64_t(esp_timer_get_time() / 1000);
}
void Runtime::status(const char *s) {
    Lock l(modelMutex);
    copyText(model.status, s);
    model.noticeVisible = s && *s;
    noticeUntilMs = model.noticeVisible ? nowMs() + 8000 : 0;
}
void Runtime::activity(ui::Activity value) {
    Lock l(modelMutex);
    model.activity = value;
    model.scanning = value == ui::Activity::Surveying;
    model.uploadBusy = value == ui::Activity::Synchronizing;
}
void Runtime::publishConfig(const Config &value) {
    Lock l(modelMutex);
    model.reducedMotion = value.reducedMotion;
    if (value.reducedMotion) {
        model.manualExport.outcome.reset();
        model.backgroundExport.outcome.reset();
    }
    const auto *wifi = value.wifi();
    model.wifiConfigured = wifi != nullptr;
    copyText(model.syncSsid, wifi ? wifi->ssid.c_str() : "");
    model.wigleConfigured = value.credentials();
    copyText(model.uploadStatus, !model.wifiConfigured    ? "TIME SYNC AND UPLOAD USE WI-FI"
                                 : !model.wigleConfigured ? "ADD A WIGLE KEY FOR UPLOADS"
                                                          : "WI-FI AND WIGLE KEY SAVED");
}
bool Runtime::reserveCommand(ui::Action action) {
    Lock l(modelMutex);
    const bool allowed = action == ui::Action::SaveConfig
                             ? model.ownerReady && !model.commandPending
                             : ui::actionAvailable(action, model);
    if (!allowed || (action == ui::Action::Sync && editorOpen))
        return false;
    model.commandPending = true;
    model.pendingAction = action;
    return true;
}
void Runtime::releaseCommand() {
    Lock l(modelMutex);
    model.commandPending = false;
    model.pendingAction = ui::Action::None;
}
bool Runtime::enqueueCommand(ui::Action action, const ScanObservation &target) {
    if (!reserveCommand(action))
        return false;
    if (action == ui::Action::Export) {
        // Supersede the prior AAR result even if the owner subsequently declines the command.
        Lock l(modelMutex);
        ++model.manualExport.attempt;
        model.manualExport.updatedMs = nowMs();
        model.manualExport.outcome.reset();
    }
    const SurveyCommand command{action, target};
    if (xQueueSend(commands, &command, 0) == pdTRUE)
        return true;
    releaseCommand();
    return false;
}
void Runtime::publishBoot(ui::BootStatus state) {
    Lock l(modelMutex);
    bootStatus = state;
}
} // namespace warhog::recon
