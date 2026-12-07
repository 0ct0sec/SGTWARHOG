#include "runtime.hpp"
#include "navigation.hpp"
#include "recon/care_session.hpp"
#include "sync/network.hpp"
#include "warhog/battery_page.hpp"
#include "warhog/device/screen_input.hpp"
#include "warhog/settings.hpp"
#include "warhog/ui.hpp"
#include "warhog/signal_views.hpp"
#include "warhog_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include <cstring>

namespace warhog::recon {
namespace {
// The owner's word on a way out of Wardrive that the list or a plot asked for. Those
// pages show it in their caption row. Any other notice waits for RECON.
bool launchStatus(const char *s) {
    return strncmp(s, "VISION ", 7) == 0 || strcmp(s, "ANALYSER IMAGE UNAVAILABLE") == 0 ||
           strcmp(s, "FPV VIDEO BOOT FAILED") == 0 ||
           strcmp(s, "CANNOT SAVE SURVEY PAUSE") == 0 || strcmp(s, "BUSY / TRY AGAIN") == 0 ||
           strcmp(s, "ACTION UNAVAILABLE / TRY AGAIN") == 0;
}
} // namespace

void Runtime::openEditor(ui::SettingsEditor &editor, ui::Action action) {
    {
        Lock lock(modelMutex);
        if (!ui::actionAvailable(action, model))
            return;
        editorOpen = true;
    }
    editor.start(settings.saved(), action == ui::Action::AddWifi
                                       ? ui::SettingsEditor::Entry::AddWifi
                                       : ui::SettingsEditor::Entry::Home);
}

void Runtime::handleEditorTouch(ui::SettingsEditor &editor, int x, int y) {
    const auto result = editor.touch(x, y);
    bool ownerReady;
    {
        Lock lock(modelMutex);
        editorOpen = editor.active();
        ownerReady = model.ownerReady;
    }
    if (result != ui::SettingsEditor::Result::Save)
        return;
    if (!ownerReady) {
        editor.saveFinished(false, "STORAGE UNAVAILABLE / RETRY");
        return;
    }
    if (settings.stageDraft(editor.draft())) {
        if (enqueueCommand(ui::Action::SaveConfig)) {
            editor.saving();
            return;
        }
        settings.cancelDraft();
    }
    editor.saveFinished(false, "BUSY / TRY SAVE AGAIN");
}

void Runtime::displayTask() {
    auto *pixels = static_cast<uint16_t *>(
        heap_caps_malloc(ui::Width * ui::Height * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!pixels) {
        ESP_LOGE(Tag, "No framebuffer PSRAM");
        vTaskDelete(nullptr);
        return;
    }
    // From here the display task runs for the rest of the boot.
    {
        Lock lock(modelMutex);
        uiTaskHandle = xTaskGetCurrentTaskHandle();
    }
    ui::Canvas canvas(pixels);
    // The companion's state lives in the view. Keep it off this task's stack.
    static ui::Ui view;
    static ui::SignalViews signalView;
    auto &signalSnapshot = *visionPlot;
    // About 2.6 KB at 48 rows: kept off this task's stack and filled in place.
    static signal::TargetList targetList;
    uint64_t targetListAt = 0;
    bool poseRunning = false;
    HandsetMotion handsetMotion;
    auto stopPose = [&]() {
        if (!poseRunning)
            return;
        poseRunning = false;
        poseSampler.run(false);
        Lock l(modelMutex);
        vision->setPlotting(false);
        vision->sample({});
    };
    // A different life each boot.
    view.sarge().seed(esp_random());
    ui::SettingsEditor editor;
    uint8_t appliedBrightness = 0;
    auto present = [&](uint8_t brightness) {
        if (warhog_board_present(pixels) != ESP_OK) {
            ESP_LOGE(Tag, "Display submit failed");
            vTaskDelay(pdMS_TO_TICKS(1000));
            return false;
        }
        if (brightness != appliedBrightness) {
            if (warhog_board_set_brightness(brightness) != ESP_OK)
                return false;
            appliedBrightness = brightness;
        }
        return true;
    };
    const char *handoffLine = nullptr;
    {
        ui::BootScreen boot(ui::BootMode::Wardrive);
        const auto prefs = settings.readForDisplay().preferences;
        canvas.setDaylight(prefs.daylight);
        while (true) {
            // Journal replay can outlast several sample intervals on a well-used card.
            const auto now = nowMs();
            battery.poll(now);
            ui::BootStatus state;
            {
                Lock l(modelMutex);
                state = bootStatus;
                // A GPS retry can succeed (or a link can drop) while the
                // terminal result is still visible. Sample its current state.
                if (state.result == ui::BootResult::Ready && model.gpsLink != ui::GpsLink::Ready) {
                    state.line = model.gpsLink == ui::GpsLink::Retrying ? "retrying GPS link"
                                                                        : "GPS unavailable";
                    state.result = ui::BootResult::Limited;
                }
            }
            boot.render(canvas, state, uint32_t(now), prefs.reducedMotion);
            if (present(prefs.brightness) && boot.presented(uint32_t(nowMs()))) {
                handoffLine = state.line;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(40));
        }
    }
    CareSession care;
    care.open();
    if (!care.ready())
        ESP_LOGW(Tag, "Companion record unavailable");
    ScreenInput input(nowMs());
    bool findPriorTarget = reopenVision;
    if (reopenVision || listAsked)
        signalView.open();
    bool controlsVisible = false;
    bool blanked = false;
    ui::BatteryPage batteryPage;
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        const auto now = nowMs();
        const bool batteryUpdated = battery.poll(now);
        warhog_touch_t touch{};
        const bool valid = !handoffLine && warhog_board_touch_read(&touch) == ESP_OK;
        const bool tapped =
            input.sample(now, valid, touch.contacts, touch.x, touch.y, controlsVisible);
        auto [prefs, saveResult] = settings.readForDisplay();
        auto [daylight, reducedMotion, brightness, timeoutSeconds] = prefs;
        if (saveResult) {
            const char *message = saveResult->saved           ? "SETTINGS SAVED"
                                  : saveResult->error.empty() ? "SD REQUIRED / NOT SAVED"
                                                              : saveResult->error.c_str();
            editor.saveFinished(saveResult->saved, message);
        }
        const bool sleeping = !handoffLine && input.idle(now, timeoutSeconds);
        if (!controlsVisible || sleeping || editor.active() || signalView.active() ||
            batteryPage.active())
            view.sarge().windowVisible(false);
        const auto tickCare = [&] {
            care.tick(uint32_t(now), controlsVisible && !sleeping && !editor.active() &&
                                         !signalView.active() && !batteryPage.active() &&
                                         view.careClockRuns());
        };
        tickCare();
        if (sleeping) {
            stopPose();
            if (!blanked) {
                controlsVisible = false;
                appliedBrightness = 0;
                blanked = warhog_board_set_brightness(0) == ESP_OK;
            }
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(40));
            continue;
        }
        blanked = false;
        // Settings, the keyboard and QR codes change only on a tap or a save result.
        // The battery page also follows the sampler and the saved display preferences.
        const bool editorCurrent = editor.active() && !saveResult;
        const bool batteryCurrent = batteryPage.active() && !batteryUpdated &&
                                    appliedBrightness == brightness &&
                                    &canvas.palette() == (daylight ? &ui::Daylight : &ui::Classic);
        if (controlsVisible && !tapped && (editorCurrent || batteryCurrent)) {
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(40));
            continue;
        }
        ui::Model snapshot;
        {
            Lock l(modelMutex);
            if (model.noticeVisible && now >= noticeUntilMs)
                model.noticeVisible = false;
            snapshot = model;
        }
        snapshot.battery = battery.status;
        snapshot.recordingVoltage = battery.details.log == BatteryLogState::Recording;
        snapshot.usingPackEstimate = battery.details.usingProfile;
        const auto refreshCare = [&] {
            snapshot.care = care.state();
            snapshot.careReady = care.ready();
            snapshot.careRecoveryPending = care.recoveryPending();
            snapshot.careCheckpointFailed = care.checkpointFailed();
        };
        refreshCare();
        snapshot.usbHost = battery.usbHost;
        snapshot.reducedMotion = reducedMotion;
        navigation::populate(snapshot);
        snapshot.wifiConnected = networkConnected();
        if (tapped) {
            if (signalView.active()) {
                findPriorTarget = false;
                signal::Bssid selected{};
                if (signalView.touch(input.x(), input.y(), selected)) {
                    bool accepted = false, handOff = false;
                    ScanObservation requested;
                    {
                        Lock l(modelMutex);
                        for (unsigned i = 0; i < targetList.count; ++i) {
                            if (targetList.rows[i].bssid == selected) {
                                accepted = vision->tracker.selectDisplayed(
                                    targetList.rows[i], targetListAt - targetList.agesMs[i],
                                    nowMs());
                                break;
                            }
                        }
                        // There is one Vision, and it lives in the Spectrum image, where the
                        // network's beacons and the raw power of its channel are measured
                        // together. A pick goes straight there when that image can take it
                        // now. Otherwise it is plotted here, from the survey's own listens.
                        const auto *picked = accepted ? vision->tracker.selected() : nullptr;
                        handOff = picked && picked->channel != 14 &&
                                  ui::actionAvailable(ui::Action::OpenRawVision, snapshot);
                        if (handOff)
                            requested = *picked;
                    }
                    if (!handOff)
                        signalView.selectionResult(accepted);
                    else if (!enqueueCommand(ui::Action::OpenRawVision, requested))
                        status("VISION BUSY / TRY AGAIN");
                }
                const auto channel = signalView.takeRawChannel();
                if (channel && signalSnapshot.hasTarget &&
                    channel == signalSnapshot.target.channel) {
                    if (!enqueueCommand(ui::Action::OpenRawVision, signalSnapshot.target))
                        status("VISION BUSY / TRY AGAIN");
                }
                if (const auto mode = signalView.takeMode()) {
                    if (!enqueueCommand(*mode == ui::Mode::Fpv ? ui::Action::OpenFpv : ui::Action::OpenSpectrum))
                        status("BUSY / TRY AGAIN");
                }
            } else if (batteryPage.active()) {
                const uint32_t run = batteryPage.touch(input.x(), input.y(), battery.details);
                if (run)
                    battery.confirm(run);
            } else if (!editor.active() && !view.asking() && !view.choosingMode() &&
                       ui::BatteryPage::hitHeader(ui::BatteryPage::Header::Wardrive, input.x(),
                                                  input.y())) {
                // A question or the mode sheet takes every tap, the rail above it included.
                batteryPage.open();
            } else if (editor.active()) {
                handleEditorTouch(editor, input.x(), input.y());
            } else {
                auto action = view.touch(input.x(), input.y(), snapshot);
                if (const auto choice = ui::asCareAction(action)) {
                    if (care.tend(*choice))
                        view.careFinished(*choice, snapshot.care, care.state());
                    else
                        view.careActionFailed();
                } else if (action == ui::Action::OpenVision) {
                    signalView.open();
                } else if (action == ui::Action::Configure || action == ui::Action::AddWifi) {
                    openEditor(editor, action);
                } else if (action != ui::Action::None && !enqueueCommand(action))
                    status("BUSY / TRY AGAIN");
            }
            // Apply the new clock state at the tap timestamp. Even one frame of hunt time
            // could cross a decay boundary between admission and the next input sample.
            tickCare();
            refreshCare();
            // A tap can reserve a command or publish a notice after the frame snapshot.
            Lock l(modelMutex);
            snapshot.commandPending = model.commandPending;
            snapshot.pendingAction = model.pendingAction;
            snapshot.noticeVisible = model.noticeVisible;
            std::memcpy(snapshot.status, model.status, sizeof(snapshot.status));
        }
        if (!signalView.active())
            stopPose();
        if (signalView.active()) {
            const auto readAt = nowMs();
            poseSampler.run(true);
            poseRunning = true;
            {
                Lock l(modelMutex);
                // Back from the Spectrum image, the list opens with the network it plotted
                // marked as soon as the survey hears it again.
                if (findPriorTarget && vision->tracker.select(priorVisionTarget.bssid, readAt))
                    findPriorTarget = false;
                vision->setPlotting(!signalView.wantsTargets());
                // The sampler task keeps vision->pose current, whatever this frame costs.
                const auto &pose = vision->pose;
                if (handsetMotion.moved(signalView.wantsTargets() ? signal::Pose{} : pose))
                    input.keepAwake(readAt);
                const auto shownAt = nowMs();
                // A survey can replace a row between finger-down and release.
                // Keep showing the BSSID the user put their finger on.
                if (signalView.wantsTargets() && valid && !touch.contacts) {
                    targetListAt = shownAt;
                    vision->tracker.targets(shownAt, targetList);
                }
                vision->tracker.snapshot(shownAt, vision->pose, signalSnapshot);
            }
            canvas.setDaylight(daylight);
            const bool rawAvailable = signalSnapshot.hasTarget &&
                                      signalSnapshot.target.channel != 14 &&
                                      ui::actionAvailable(ui::Action::OpenRawVision, snapshot);
            std::optional<ui::Mode> opening;
            if (snapshot.pendingAction == ui::Action::OpenRawVision)
                opening = ui::Mode::Vision;
            else if (snapshot.pendingAction == ui::Action::OpenSpectrum)
                opening = ui::Mode::Spectrum;
            else if (snapshot.pendingAction == ui::Action::OpenFpv)
                opening = ui::Mode::Fpv;
            const char *launchNotice =
                snapshot.noticeVisible && launchStatus(snapshot.status) ? snapshot.status : nullptr;
            signalView.setReducedMotion(reducedMotion);
            // A pick restarts the unit into the Spectrum image whenever that image can take it.
            signalView.setHandoff(ui::actionAvailable(ui::Action::OpenRawVision, snapshot),
                                  ui::activityLabel(snapshot));
            // The list and a plot drawn here belong to Vision. Their mode sheet leads back
            // to RECON or on to Spectrum, in the survey's own words.
            ui::ModeRow modeRows[ui::ModeCount];
            ui::surveyModes(snapshot, ui::Mode::Vision, modeRows);
            signalView.setModes(modeRows, ui::spectrumAsks(snapshot));
            signalView.render(canvas, signalSnapshot, targetList, rawAvailable, launchNotice, opening);
        } else if (batteryPage.active()) {
            canvas.setDaylight(daylight);
            batteryPage.render(canvas, battery.details, false, battery.status, battery.usbHost);
        } else if (editor.active()) {
            brightness = editor.draft().brightness;
            editor.render(canvas);
        } else {
            canvas.setDaylight(daylight);
            view.render(canvas, snapshot, now);
        }
        controlsVisible = present(brightness);
        if (controlsVisible && handoffLine) {
            input = ScreenInput(nowMs());
            ESP_LOGI(Tag, "Wardrive boot: %s", handoffLine);
            handoffLine = nullptr;
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(40));
    }
}
} // namespace warhog::recon
