#include "warhog/ui_model.hpp"

namespace warhog::ui {
bool Model::busy() const {
    return commandPending || uploadBusy || activity == Activity::Exporting ||
           activity == Activity::Synchronizing || activity == Activity::Saving;
}

const char* activityLabel(const Model& m) {
    if (m.commandPending && m.activity != Activity::Exporting &&
        m.activity != Activity::Synchronizing && m.activity != Activity::Saving) return "WORKING";
    switch (m.activity) {
        case Activity::Starting: return "STARTING";
        case Activity::Surveying: return "SCANNING";
        case Activity::Paused: return "PAUSED";
        case Activity::Exporting: return "EXPORTING";
        case Activity::Synchronizing: return "SYNCING";
        case Activity::Saving: return "SAVING";
        case Activity::RadioError: return "RADIO ERROR";
        case Activity::Retrying: return "RETRYING";
    }
    return "STARTING";
}

void surveyModes(const Model& m, Mode here, ModeRow* rows) {
    const char* waiting = !m.ownerReady ? "LOADING THE JOURNAL / PLEASE WAIT" :
                          m.busy() ? "BUSY / TRY AGAIN WHEN THE WORK ENDS" : nullptr;
    rows[unsigned(Mode::Wardrive)] = {here == Mode::Wardrive ? "LOGS NETWORKS AS YOU MOVE" : "BACK TO RECON", true};
    const bool list = actionAvailable(Action::OpenVision, m);
    rows[unsigned(Mode::Vision)] = {
        here == Mode::Vision ? "PLOTS ONE SIGNAL AS YOU MOVE" :
        list ? "PICK A NETWORK TO PLOT AS YOU MOVE" :
        waiting ? waiting :
        !m.radioReady ? "RADIO NOT READY" : "RESUME THE SURVEY TO LIST NETWORKS",
        here == Mode::Vision || list};
    const bool instrument = actionAvailable(Action::OpenSpectrum, m);
    rows[unsigned(Mode::Spectrum)] = {
        !m.spectrumInstalled ? "NOT INSTALLED ON THIS UNIT" :
        !instrument ? waiting :
        spectrumAsks(m) ? "SWEEP THE BAND / WARDRIVE STOPS" : "SWEEP THE BAND / NOTHING IS LOGGED THERE",
        instrument};
    auto fpv = fpvModeRow(m.fpvInstalled);
    if (fpv.open && waiting) fpv = {waiting, false};
    else if (fpv.open && spectrumAsks(m)) fpv.line = "VIEW ANALOG VIDEO / WARDRIVE STOPS";
    rows[unsigned(Mode::Fpv)] = fpv;
}
// The survey task is scanning, or will again by itself after a failed dwell.
bool spectrumAsks(const Model& m) {
    return m.activity == Activity::Surveying || m.activity == Activity::Retrying;
}

std::optional<CareAction> asCareAction(Action action) {
    switch (action) {
        case Action::Feed: return CareAction::Feed;
        case Action::Play: return CareAction::Play;
        case Action::Nap: return CareAction::Nap;
        case Action::Snack: return CareAction::Snack;
        case Action::Scritch: return CareAction::Scritch;
        default: return std::nullopt;
    }
}
bool actionAvailable(Action action, const Model& m) {
    // Companion saves go to device storage independently of survey work and the SD card.
    if (const auto care = asCareAction(action)) return m.careReady && m.care.can(*care);
    if (m.busy()) return false;
    if (action==Action::Configure) return true;
    if (action==Action::AddWifi) return !m.wifiConfigured;
    if (!m.ownerReady) return false;
    switch (action) {
        case Action::PauseResume: return m.radioReady;
        case Action::OpenSpectrum: return m.spectrumInstalled;
        case Action::OpenFpv: return m.fpvInstalled;
        case Action::OpenVision: return m.radioReady && m.activity != Activity::Paused;
        case Action::OpenRawVision: return m.rawVisionInstalled && m.radioReady && m.activity == Activity::Surveying;
        case Action::Sync: return m.radioReady && m.wifiConfigured;
        case Action::Export: return m.storageReady;
        case Action::Reincarnate: return m.storageReady && m.level>=100;
        case Action::NextCosmetic: {
            const uint32_t looks=m.unlockedCosmetics&0xFFu;
            return m.storageReady && (looks&(looks-1u))!=0;
        }
        default: return false;
    }
}
} // namespace warhog::ui
