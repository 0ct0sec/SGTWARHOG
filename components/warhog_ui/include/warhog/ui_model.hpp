#pragma once
#include "warhog_battery.h"
#include "warhog/care.hpp"
#include "warhog/csv_export.hpp"
#include "warhog/discovery.hpp"
#include "warhog/mode_menu.hpp"
#include "warhog/observation.hpp"
#include <optional>

namespace warhog::ui {
enum class Page : uint8_t { Survey, Avatar, Journal, Settings };
enum class Action : uint8_t {
    None, PauseResume, Sync, Export, Reincarnate, NextCosmetic, DismissNotice,
    Configure, SaveConfig, AddWifi, OpenSpectrum, OpenVision, OpenRawVision, OpenFpv,
    Feed, Play, Nap, Snack, Scritch
};
std::optional<CareAction> asCareAction(Action action);
using FixSource = PositionSource;
enum class GpsLink : uint8_t { Starting, Ready, Retrying, TaskFailed };
enum class Activity : uint8_t { Starting, Surveying, Paused, Exporting, Synchronizing, Saving, RadioError, Retrying };
struct ExportFeedback {
    uint64_t updatedMs = 0;
    // A manual request advances this when admitted. Background work advances it on completion.
    uint32_t attempt = 0;
    std::optional<ExportOutcome> outcome;
};
struct Model {
    bool busy() const;

    Activity activity = Activity::Starting;
    ExportFeedback manualExport, backgroundExport;
    bool ownerReady = false;
    bool spectrumInstalled = false;
    bool fpvInstalled = false;
    bool rawVisionInstalled = false;
    bool radioReady = false;
    bool commandPending = false;
    Action pendingAction = Action::None;
    bool wifiConfigured = false;
    bool wigleConfigured = false;
    bool journalCountsValid = false;
    bool receiptCountsValid = false;
    bool ledgerFull = false;
    bool noticeVisible = false;
    bool lastSeen = false;
    bool lastSaved = false;
    bool lastUnchanged = false;
    uint8_t scanChannel = 0;
    uint8_t channelCount = 0;
    uint8_t channelIndex = 0;
    uint8_t lastChannel = 0;
    int8_t lastRssi = 0;
    bool scanning = false;
    bool storageReady = false;
    bool wifiConnected = false;
    bool uploadBusy = false;
    bool gpsFresh = false;
    bool accuracyEstimated = false;
    bool timeValid = false;
    bool timeFromGps = false;
    bool reducedMotion = false;
    CareState care{};
    bool careReady = false;
    bool careRecoveryPending = false;
    bool careCheckpointFailed = false;
    GpsLink gpsLink = GpsLink::Starting;
    FixSource fixSource = FixSource::None;
    FixSource receiverFix = FixSource::None;
    FusionStatus fusion{};
    uint8_t satellites = 0;
    uint8_t level = 1;
    uint8_t levelPercent = 0;
    uint8_t selectedCosmetic = 0;
    warhog_battery_status_t battery = WARHOG_BATTERY_UNKNOWN;
    bool usbHost = false;
    bool recordingVoltage = false;
    bool usingPackEstimate = false;
    uint16_t reincarnations = 0;
    uint32_t unlockedCosmetics = 1;
    uint64_t achievements = 0;
    uint32_t networks24 = 0;
    uint32_t networks5 = 0;
    uint32_t geotagged = 0;
    uint32_t observations = 0;
    uint32_t queuedFiles = 0;
    uint32_t processingFiles = 0;
    uint32_t reviewFiles = 0;
    uint32_t uploadedFiles = 0;
    uint32_t discoveriesThisBoot = 0;
    sarge::Discovery discovery{};
    uint32_t unchangedThisBoot = 0, updatesThisBoot = 0;
    ObservationUpdate lastUpdate = ObservationUpdate::None;
    float speedKph = 0;
    float accuracyM = 0;
    char time[6] = "--:--";
    char title[24] = "BOOT PIG";
    char syncSsid[33] = "";
    char lastSsid[33] = "WAITING FOR FIRST SCAN";
    char status[48] = "PASSIVE RECON";
    char storageStatus[32] = "NO SD CARD";
    char uploadStatus[32] = "WIGLE NOT CONFIGURED";
    char configError[48] = "";
    // Shown until the survey task reports. The owner adds the replay percentage.
    char loadStatus[32] = "LOADING JOURNAL / PLEASE WAIT";
};

// Runtime the battery rail can show, in minutes. Negative means unavailable.
int16_t batteryMinutesLeft(const warhog_battery_status_t& battery, bool usbHost);

// The renderer and input dispatcher share the same availability decisions.
bool actionAvailable(Action action, const Model& model);
// The word a page shows beside its heading for what the survey task is doing.
const char* activityLabel(const Model& model);
// The mode sheet's rows as the survey image words them, for a page that belongs to
// Wardrive or to Vision. rows holds ModeCount entries. A way that is closed says what it
// is waiting for.
void surveyModes(const Model& model, Mode here, ModeRow* rows);
// Whether SPECTRUM on that sheet has a running survey to ask about first.
bool spectrumAsks(const Model& model);
} // namespace warhog::ui
