#include "runtime.hpp"
#include "navigation.hpp"
#include "warhog/journal_store.hpp"
#include "warhog/survey_engine.hpp"
#include "sync/network.hpp"
#include "warhog/device/boot_image.hpp"
#include "warhog/device/config_store.hpp"
#include "warhog/device/vision_handoff.hpp"
#include "warhog_board.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "nvs.h"
#include <algorithm>
#include <cstring>
#include <inttypes.h>
#include <utility>

namespace warhog::recon {
namespace {
// The survey task withdraws this notice once a scan succeeds again.
constexpr const char *ScanRetryNotice = "SCAN FAILED / RETRYING";
Auth convertAuth(wifi_auth_mode_t mode) {
    switch (mode) {
    case WIFI_AUTH_OPEN:
        return Auth::Open;
    case WIFI_AUTH_WEP:
        return Auth::Wep;
    case WIFI_AUTH_WPA_PSK:
        return Auth::Wpa;
    case WIFI_AUTH_WPA2_PSK:
        return Auth::Wpa2;
    case WIFI_AUTH_WPA_WPA2_PSK:
        return Auth::WpaWpa2;
    case WIFI_AUTH_WPA2_ENTERPRISE:
        return Auth::Enterprise;
    case WIFI_AUTH_WPA3_PSK:
        return Auth::Wpa3;
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return Auth::Wpa2Wpa3;
    default:
        return Auth::Unknown;
    }
}
ScanObservation scanObservation(const wifi_ap_record_t &ap) {
    ScanObservation observation;
    std::copy_n(ap.bssid, observation.bssid.size(), observation.bssid.begin());
    memcpy(observation.ssid.data(), ap.ssid, 32);
    observation.channel = ap.primary;
    observation.rssi = ap.rssi;
    observation.auth = convertAuth(ap.authmode);
    return observation;
}
// A reboot between the two images would otherwise release a user-requested
// pause. Only a paused handoff writes a marker. Recon consumes it on return.
bool consumeSpectrumPause() {
    nvs_handle_t store;
    if (nvs_open("warhog_mode", NVS_READWRITE, &store) != ESP_OK)
        return false;
    uint8_t paused = 0;
    if (nvs_get_u8(store, "return_paused", &paused) == ESP_OK &&
        nvs_erase_key(store, "return_paused") == ESP_OK)
        nvs_commit(store);
    nvs_close(store);
    return paused == 1;
}
bool rememberSpectrumPause() {
    nvs_handle_t store;
    if (nvs_open("warhog_mode", NVS_READWRITE, &store) != ESP_OK)
        return false;
    const bool ok = nvs_set_u8(store, "return_paused", 1) == ESP_OK && nvs_commit(store) == ESP_OK;
    nvs_close(store);
    return ok;
}
} // namespace

void Runtime::savePendingConfig(Config &config, bool &homeSeen) {
    activity(ui::Activity::Saving);
    auto candidate = settings.draft();
    if (!candidate)
        return;
    std::string error;
    const bool saved = warhog_board_sd_ready() && saveConfig(*candidate, ConfigPath, error);
    if (saved) {
        config = std::move(*candidate);
        homeSeen = false;
        publishConfig(config);
        Lock lock(modelMutex);
        model.configError[0] = '\0';
    }
    settings.finishSave({saved, std::move(error)});
}

// The other image takes over the IMU. Hand it the gyro offset this session measured.
void Runtime::restartIntoOtherImage() {
    float bias[3];
    if (poseSampler.bias(bias))
        iqhandoff::keepGyroBias(bias);
    battery.beforeRestart();
    esp_restart();
}

// One passive beacon dwell between ordinary survey channels. Only the survey
// task owns the radio, and these extra measurements never enter the journal.
void Runtime::scanVisionTarget() {
    VisionSession::Focus focus;
    {
        Lock l(modelMutex);
        if (!vision->begin(nowMs(), focus))
            return;
    }
    wifi_scan_config_t scan{};
    scan.channel = uint8_t(focus.target.channel);
    scan.bssid = focus.target.bssid.data();
    scan.show_hidden = true;
    scan.scan_type = WIFI_SCAN_TYPE_PASSIVE;
    scan.scan_time.passive = 130;
    const auto result = esp_wifi_scan_start(&scan, true);
    const auto end = nowMs();
    ScanObservation observation;
    bool received = false;
    if (result == ESP_OK) {
        wifi_ap_record_t ap{};
        if (esp_wifi_scan_get_ap_record(&ap) == ESP_OK) {
            observation = scanObservation(ap);
            received = true;
        }
        esp_wifi_clear_ap_list();
    }
    Lock l(modelMutex);
    vision->end(focus, end, received ? &observation : nullptr);
}
void Runtime::surveyTask() {
    {
        Lock lock(modelMutex);
        surveyTaskHandle = xTaskGetCurrentTaskHandle();
    }
    Config config = settings.saved();
    // Construct after PSRAM is initialized. Exact lifetime identities, no
    // eviction/reward farming; bounded 131072 entries (~3 MiB in PSRAM).
    SurveyEngine engine(131072);
    Store store("/sdcard/warhog");
    const auto replayStarted = nowMs();
    const bool sdMounted = warhog_board_sd_ready();
    if (sdMounted) {
        publishBoot({"reading journal", 10});
        struct ReplayProgress {
            Runtime &owner;
            TickType_t lastYield;
        } replay{*this, xTaskGetTickCount()};
        store.open(
            engine,
            [](unsigned percent, void *context) {
                auto &progress = *static_cast<ReplayProgress *>(context);
                {
                    Lock l(progress.owner.modelMutex);
                    auto &m = progress.owner.model;
                    snprintf(m.loadStatus, sizeof(m.loadStatus), "LOADING JOURNAL / %u%%", percent);
                    progress.owner.bootStatus.progress = 10 + percent / 2;
                }
                // Yield to the display during long cached replays, after releasing its lock.
                const auto now = xTaskGetTickCount();
                if (now - progress.lastYield >= pdMS_TO_TICKS(40)) {
                    progress.lastYield = now;
                    vTaskDelay(1);
                }
            },
            &replay);
    }
    // Counts and durations only. They show whether startup still scales with the card.
    ESP_LOGI(Tag, "Journal replay: events=%" PRIu64 " networks=%" PRIu32 " ready=%d ms=%" PRIu64,
             engine.sequence(), engine.progress().totalNetworks, int(store.ready()),
             nowMs() - replayStarted);
    updateModel(engine, store);
    // Replay can recover records that were never exported before power loss.
    // Seal that work even when the next survey sees only duplicates, but first
    // prove the saved exports a file at a time between scans. Reading the whole
    // card before starting the radio delayed every boot as the journal grew.
    bool sealingRecovered = store.ready() && engine.sequence() != 0;
    activity(ui::Activity::Starting);
    publishBoot({"starting radio", 65});
    const bool radioStarted = radioInit(config);
    if (radioStarted)
        publishBoot({"checking channels", 85});
    bool paused = consumeSpectrumPause();
    const auto *analyser = installedImage(BootApp::Analyser);
    const bool fpvInstalled = installedImage(BootApp::Fpv) != nullptr;
    const bool rawInstalled = analyser && iqhandoff::available(BootApp::Analyser);
    std::vector<uint8_t> channels;
    wifi_country_t country{};
    if (radioStarted && esp_wifi_get_country(&country) == ESP_OK) {
        for (uint8_t c = country.schan; c < country.schan + country.nchan && c <= 14; ++c)
            channels.push_back(c);
        constexpr uint8_t five[] = {36,  40,  44,  48,  52,  56,  60,  64,  100, 104,
                                    108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
                                    149, 153, 157, 161, 165, 169, 173, 177};
        for (size_t i = 0; i < sizeof(five); ++i)
            if (country.wifi_5g_channel_mask == 0 ||
                (country.wifi_5g_channel_mask & (1u << (i + 1))))
                channels.push_back(five[i]);
    }
    bool radioReady = !channels.empty();
    updateModel(engine, store);
    // The file counts need every CSV's fingerprint, which the proof supplies.
    if (sealingRecovered)
        networkProgress("CHECKING SAVED CSV FILES");
    else
        receiptCounts(store);
    surveyActivity(radioReady, paused);
    {
        Lock l(modelMutex);
        model.ownerReady = true;
        model.spectrumInstalled = analyser != nullptr;
        model.fpvInstalled = fpvInstalled;
        model.rawVisionInstalled = rawInstalled;
        model.channelCount = uint8_t(channels.size());
        if (!radioReady)
            bootStatus = {radioStarted ? "channels unavailable" : "radio unavailable",
                          bootStatus.progress, ui::BootResult::Failed};
        else if (!store.ready())
            bootStatus = {sdMounted ? "journal offline" : "SD card unavailable", 100,
                          ui::BootResult::Limited};
        else if (model.configError[0])
            bootStatus = {"using defaults", 100, ui::BootResult::Limited};
        else
            bootStatus = {paused ? "survey paused" : "survey ready", 100, ui::BootResult::Ready};
    }
    ESP_LOGI(Tag, "Survey owner ready: radio=%d channels=%u ms=%" PRIu64, int(radioReady),
             unsigned(channels.size()), nowMs());
    if (!radioReady)
        status(radioStarted ? "CHANNELS UNAVAILABLE" : "RADIO INIT FAILED");
    size_t channelIndex = 0;
    uint64_t lastSync = 0, lastExportAttempt = engine.sequence();
    bool homeSeen = false, scanRetrying = false;
    while (true) {
        // The previous dwell may have advanced progression or failed a
        // journal write. Revalidate queued actions against that current state.
        updateModel(engine, store);
        SurveyCommand command;
        xQueueReceive(commands, &command, 0);
        auto action = command.action;
        const auto now = nowMs();
        const bool hiddenSync = config.wifi() && config.wifi()->hidden;
        if (config.autoSync && (homeSeen || hiddenSync) &&
            (lastSync == 0 || now - lastSync >= 300000) && action == ui::Action::None) {
            // Serialize with opening the editor; a stale UI snapshot may not
            // start editing while the owner reserves an automatic sync.
            if (reserveCommand(ui::Action::Sync))
                action = ui::Action::Sync;
        }
        if (action != ui::Action::None && action != ui::Action::SaveConfig) {
            ui::Model current;
            {
                Lock l(modelMutex);
                current = model;
            }
            current.commandPending = false;
            if (!ui::actionAvailable(action, current)) {
                status(action == ui::Action::OpenRawVision ? "VISION UNAVAILABLE / RETRY"
                                                           : "ACTION UNAVAILABLE / TRY AGAIN");
                releaseCommand();
                action = ui::Action::None;
            }
        }
        switch (action) {
        case ui::Action::OpenRawVision: {
            const auto &requested = command.target;
            bool matches;
            {
                Lock l(modelMutex);
                const auto *selected = vision->tracker.selected();
                matches = selected && selected->bssid == requested.bssid &&
                          selected->channel == requested.channel;
            }
            if (matches && iqhandoff::selectBoot(BootApp::Analyser, requested))
                restartIntoOtherImage();
            status(matches ? "VISION BOOT FAILED / RETRY" : "VISION TARGET CHANGED / RETRY");
            break;
        }
        case ui::Action::OpenSpectrum:
        case ui::Action::OpenFpv: {
            if (paused && !rememberSpectrumPause()) {
                status("CANNOT SAVE SURVEY PAUSE");
                break;
            }
            const bool fpv = action == ui::Action::OpenFpv;
            if (fpv ? selectFpvBoot(BootApp::Recon) : analyser && esp_ota_set_boot_partition(analyser) == ESP_OK)
                restartIntoOtherImage();
            if (paused)
                consumeSpectrumPause();
            status(fpv ? "FPV VIDEO BOOT FAILED" : "ANALYSER IMAGE UNAVAILABLE");
            break;
        }
        case ui::Action::SaveConfig:
            savePendingConfig(config, homeSeen);
            break;
        case ui::Action::PauseResume:
            if (!radioReady) {
                status("RADIO UNAVAILABLE");
                break;
            }
            paused = !paused;
            status(paused ? "SURVEY PAUSED" : "SURVEY RESUMED");
            break;
        case ui::Action::Export:
            activity(ui::Activity::Exporting);
            lastExportAttempt = engine.sequence();
            exportCsv(store, lastExportAttempt, true);
            receiptCounts(store);
            break;
        case ui::Action::Sync: {
            homeSeen = false;
            if (!radioReady) {
                status("RADIO UNAVAILABLE");
                break;
            }
            const bool uploadEnabled = config.credentials() && store.ready();
            if (uploadEnabled) {
                activity(ui::Activity::Exporting);
                networkProgress("PREPARING CSV EXPORTS");
                lastExportAttempt = engine.sequence();
                ExportReport report;
                if (runExport(store, lastExportAttempt, report, false) == ExportOutcome::Failed) {
                    status(store.error().c_str());
                    networkProgress(store.error().c_str());
                    receiptCounts(store);
                    lastSync = nowMs();
                    break;
                }
            }
            activity(ui::Activity::Synchronizing);
            auto result =
                synchronize(config, store, {navigation::clockReady, navigation::receiveNetworkTime},
                            {[](const char *message, void *self) {
                                 static_cast<Runtime *>(self)->networkProgress(message);
                             },
                             this});
            networkProgress(result.message.c_str());
            status(result.message.c_str());
            if (uploadEnabled)
                receiptCounts(store);
            // Long network operations must not consume their own cooldown.
            lastSync = nowMs();
            break;
        }
        case ui::Action::Reincarnate:
            activity(ui::Activity::Saving);
            status(engine.reincarnate(Store::append, &store) ? "REBORN / XP RESET / SAME PIG"
                                                             : "REBIRTH FAILED / CHECK LV100 + SD");
            break;
        case ui::Action::NextCosmetic: {
            activity(ui::Activity::Saving);
            uint8_t c = engine.progress().selectedCosmetic;
            for (int i = 0; i < 32; ++i) {
                c = (c + 1) % 32;
                if (engine.progress().cosmetics & (1u << c))
                    break;
            }
            if (!engine.selectCosmetic(c, Store::append, &store))
                status("COSMETIC SAVE FAILED");
            break;
        }
        default:
            break;
        }
        updateModel(engine, store);
        surveyActivity(radioReady, paused);
        if (scanRetrying && radioReady && !paused)
            activity(ui::Activity::Retrying);
        if (action != ui::Action::None)
            releaseCommand();
        if (sealingRecovered && !store.proveNextExport(engine.sequence())) {
            if (!store.ready()) {
                sealingRecovered = false;
                receiptCounts(store);
                updateModel(engine, store);
                status(store.error().c_str());
                networkProgress(store.error().c_str());
                ESP_LOGE(Tag, "Saved export check stopped: %s", store.error().c_str());
            } else if (reserveCommand(ui::Action::Export)) {
                sealingRecovered = false;
                activity(ui::Activity::Exporting);
                lastExportAttempt = engine.sequence();
                const bool sealed = exportCsv(store, lastExportAttempt, false);
                receiptCounts(store);
                updateModel(engine, store);
                surveyActivity(radioReady, paused);
                if (scanRetrying && radioReady && !paused)
                    activity(ui::Activity::Retrying);
                releaseCommand();
                if (sealed)
                    ESP_LOGI(Tag, "Saved exports proven and recovered work sealed: ms=%" PRIu64,
                             nowMs());
                else
                    ESP_LOGW(Tag, "Recovered export failed: %s", store.error().c_str());
            }
        }
        if (!radioReady || paused) {
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }
        // Timestamp each channel dwell at its start, under the GPS lock.
        const auto capture = navigation::capture();
        wifi_scan_config_t scan{};
        scan.channel = channels[channelIndex];
        {
            Lock l(modelMutex);
            model.scanChannel = scan.channel;
            model.channelIndex = uint8_t(channelIndex + 1);
            model.channelCount = uint8_t(channels.size());
        }
        scan.show_hidden = true;
        scan.scan_type = WIFI_SCAN_TYPE_PASSIVE;
        scan.scan_time.passive = 140;
        const auto scanned = esp_wifi_scan_start(&scan, true);
        if (scanned == ESP_OK) {
            if (scanRetrying) {
                scanRetrying = false;
                surveyActivity(radioReady, paused);
                Lock l(modelMutex);
                if (strcmp(model.status, ScanRetryNotice) == 0)
                    model.noticeVisible = false;
            }
            uint16_t count = 0;
            esp_wifi_scan_get_ap_num(&count);
            for (uint16_t i = 0; i < count; ++i) {
                wifi_ap_record_t ap{};
                if (esp_wifi_scan_get_ap_record(&ap) != ESP_OK)
                    break;
                const auto obs = scanObservation(ap);
                if (config.wifi() && config.wifi()->ssid == obs.ssid.data())
                    homeSeen = true;
                const bool couldRecord = store.ready();
                ObservationUpdate update;
                auto result = engine.observe(obs, capture.position, capture.clock, capture.ms,
                                             Store::append, &store, &update);
                {
                    Lock l(modelMutex);
                    vision->tracker.observe(obs, capture.ms);
                    copyText(model.lastSsid, obs.ssid[0] ? obs.ssid.data() : "<HIDDEN>");
                    model.lastSeen = true;
                    model.lastSaved = result == ObserveResult::Stored;
                    model.lastUnchanged = result == ObserveResult::Duplicate;
                    model.lastChannel = uint8_t(obs.channel);
                    model.lastRssi = int8_t(obs.rssi);
                    if (result == ObserveResult::Duplicate) {
                        ++model.unchangedThisBoot;
                    } else if (update != ObservationUpdate::None) {
                        ++model.updatesThisBoot;
                        model.lastUpdate = update;
                    } else if (result == ObserveResult::Stored) {
                        const auto &record = engine.lastRecord();
                        ++model.discoveriesThisBoot;
                        model.discovery = {engine.progress().totalNetworks,
                                           uint8_t(record.radio.channel), int8_t(record.radio.rssi),
                                           !record.radio.ssid[0], record.position.valid};
                    }
                }
                if (result == ObserveResult::LedgerFull)
                    status("IDENTITY LEDGER FULL");
                else if (result == ObserveResult::StorageError && couldRecord)
                    status("RECORD NOT SAVED / CHECK SD");
            }
            esp_wifi_clear_ap_list();
            // An open plot gets two listens on its target for each survey channel.
            scanVisionTarget();
            scanVisionTarget();
        } else if (scanned == ESP_ERR_INVALID_ARG) {
            // A zero country mask delegates 5GHz regulatory filtering to the
            // driver. Remove rejected candidates from this boot's sweep.
            channels.erase(channels.begin() + channelIndex);
            {
                Lock l(modelMutex);
                model.channelCount = uint8_t(channels.size());
                model.channelIndex = 0;
                model.scanChannel = 0;
            }
            if (channels.empty()) {
                radioReady = false;
                surveyActivity(false, paused);
                status("NO ALLOWED CHANNELS");
                continue;
            }
            channelIndex %= channels.size();
            continue;
        } else {
            activity(ui::Activity::Retrying);
            if (!scanRetrying)
                status(ScanRetryNotice);
            scanRetrying = true;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        channelIndex = (channelIndex + 1) % channels.size();
        // Export by accumulated work, never wall-clock eligibility.
        if (engine.sequence() - lastExportAttempt >= 256 && store.ready()) {
            // Reserve before SD work so a tap cannot queue an operation that
            // was admitted against a stale idle-looking frame.
            if (reserveCommand(ui::Action::Export)) {
                activity(ui::Activity::Exporting);
                lastExportAttempt = engine.sequence();
                exportCsv(store, lastExportAttempt, false);
                receiptCounts(store);
                updateModel(engine, store);
                surveyActivity(radioReady, paused);
                releaseCommand();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}
} // namespace warhog::recon
