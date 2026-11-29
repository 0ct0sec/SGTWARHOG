#include "warhog/ui.hpp"
#include "warhog/battery_page.hpp"
#include "warhog/boot_screen.hpp"
#include "warhog/urboar_logo.hpp"
#include "warhog/settings.hpp"
#include "warhog/core.hpp"
#include "preview_reel.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using namespace warhog::ui;
static void ppm(const std::filesystem::path& path, const uint16_t* data, int width, int height) {
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << width << ' ' << height << "\n255\n";
    for (int i = 0; i < width * height; ++i) {
        const auto c = data[i];
        const char rgb[] = {static_cast<char>(((c >> 11) & 31) * 255 / 31),
                            static_cast<char>(((c >> 5) & 63) * 255 / 63),
                            static_cast<char>((c & 31) * 255 / 31)};
        out.write(rgb, 3);
    }
    if (!out) throw std::runtime_error("preview write failed");
}
static void bootPreview(const std::filesystem::path& dir, Canvas& canvas,
                        const std::array<uint16_t, Width * Height>& pixels, BootMode mode) {
    const bool survey = mode == BootMode::Wardrive;
    const std::string name = survey ? "boot-wardrive" : "boot-spectrum";
    constexpr BootStatus wardrive[] = {
        {"checking GPS link", 0}, {"preparing survey", 5}, {"reading journal", 10}, {"starting radio", 65},
        {"checking channels", 85}, {"survey ready", 100, BootResult::Ready},
    };
    constexpr BootStatus spectrum[] = {
        {"starting receiver", 25}, {"tuning receiver", 50}, {"awaiting first frame", 75},
        {"first frame captured", 100, BootResult::Ready},
    };
    const auto* stages = survey ? wardrive : spectrum;
    const size_t count = survey ? std::size(wardrive) : std::size(spectrum);
    BootScreen boot(mode);
    PreviewReel reel;
    constexpr unsigned frameMs = 40, stageMs = 400; // Synthetic milestone times.
    for (unsigned now = 0; ; now += frameMs) {
        const auto stage = std::min<size_t>(now / stageMs, count - 1);
        boot.render(canvas, stages[stage], now, false);
        reel.append(pixels);
        if (boot.presented(now)) break;
        if (now >= 5000) throw std::runtime_error("boot preview never reached handoff");
    }
    reel.save(dir / ("reel-" + name + ".idx"), frameMs);

    BootScreen still(mode);
    still.render(canvas, stages[2], 0, true);
    ppm(dir / (name + ".ppm"), pixels.data(), Width, Height);
    const BootStatus fault = survey ? BootStatus{"journal offline", 100, BootResult::Limited}
                                    : BootStatus{"receiver init failed", 25, BootResult::Failed};
    still.render(canvas, fault, 0, true);
    ppm(dir / (name + "-fault.ppm"), pixels.data(), Width, Height);
}
static void renderFrames(const std::filesystem::path& dir, bool daylight) {
    std::filesystem::create_directories(dir);
    std::array<uint16_t, Width * Height> data{};
    Canvas c(data.data());
    c.setDaylight(daylight);
    bootPreview(dir, c, data, BootMode::Wardrive);
    bootPreview(dir, c, data, BootMode::Spectrum);
    constexpr int logoCell = UrboarLogoSize + 8;
    std::array<uint16_t, logoCell * logoCell * UrboarLogoFrameCount> logoPixels{};
    Canvas logos(logoPixels.data(), logoCell * UrboarLogoFrameCount, logoCell);
    logos.setDaylight(daylight);
    logos.clear();
    for (unsigned pose = 0; pose < UrboarLogoFrameCount; ++pose) {
        drawUrboarLogo(logos, int(pose) * logoCell + logoCell / 2, logoCell / 2, pose, 0,
                      logos.palette().text);
    }
    ppm(dir / "urboar-chew.ppm", logoPixels.data(), logos.width(), logos.height());
    Ui ui;
    // The companion moves, so each screen is run for a moment and its last frame kept. Whatever
    // he is doing in a frame is incidental. sarge_preview shows his routines on purpose.
    uint32_t clock = 0;
    const auto show = [&](const Model& model, uint32_t forMs = 400) {
        for (const uint32_t end = clock + forMs; clock < end; clock += 40) ui.render(c, model, clock);
    };
    Model m;
    m.ownerReady = m.radioReady = m.scanning = m.wifiConfigured = m.wigleConfigured = true;
    m.journalCountsValid = m.receiptCountsValid = m.lastSeen = m.lastSaved = true;
    m.spectrumInstalled = true; // The standard build flashes both images.
    m.activity = Activity::Surveying;
    m.scanChannel = m.lastChannel = 44; m.lastRssi = -62;
    m.channelIndex = 15; m.channelCount = 40;
    m.storageReady = m.gpsFresh = m.timeValid = m.timeFromGps = true;
    m.gpsLink = GpsLink::Ready;
    m.fixSource = FixSource::Fused;
    m.satellites = 14;
    m.level = 42;
    m.levelPercent = 63;
    m.battery = {3900, 65, WARHOG_BATTERY_TREND_FALLING, 90};
    BatteryPage batteryPage;
    batteryPage.open();
    BatteryDetails batteryLog;
    batteryLog.log = BatteryLogState::Recording;
    batteryLog.recordingId = 12;
    batteryLog.profileSeconds = 10800;
    batteryLog.usingProfile = true;
    batteryPage.render(c, batteryLog, false, m.battery, false);
    ppm(dir / "battery-log.ppm", data.data(), Width, Height);
    batteryLog.log = BatteryLogState::Host;
    batteryLog.candidateId = 11;
    batteryLog.candidateSeconds = 9000;
    batteryLog.usingProfile = false;
    batteryPage.touch(235, 215, batteryLog);
    batteryPage.render(c, batteryLog, true, {3850, 55, WARHOG_BATTERY_TREND_STEADY, -1}, true);
    ppm(dir / "battery-review.ppm", data.data(), Width, Height);
    m.networks24 = 1284;
    m.networks5 = 637;
    m.geotagged = 1830;
    m.observations = 8192;
    m.queuedFiles = 3;
    m.processingFiles = 2;
    m.reviewFiles = 1;
    m.uploadedFiles = 27;
    m.accuracyM = 2.1f;
    m.speedKph = 27.0f;
    m.achievements = warhog::FirstSniff | warhog::TenNetworks | warhog::Centurion |
                     warhog::ThousandSnouts | warhog::HighFive | warhog::BothBands |
                     warhog::Cartographer | warhog::FusedTrail;
    m.unlockedCosmetics = 7;
    std::strcpy(m.time, "14:32");
    std::strcpy(m.syncSsid, "COFFEE_AND_POOR_DECISIONS");
    std::strcpy(m.title, "SIGNAL SGT");
    std::strcpy(m.lastSsid, "COFFEE_AND_POOR_DECISIONS");
    std::strcpy(m.storageStatus, "SD JOURNAL OK");
    std::strcpy(m.uploadStatus, "WIGLE READY TO SYNC");
    std::strcpy(m.status, "SURVEY RESUMED");
    const char* names[] = {"survey", "avatar", "journal", "settings"};
    show(m, 14000);
    for (unsigned page = 0; page < 4; ++page) {
        ui.setPage(static_cast<Page>(page));
        show(m);
        ppm(dir / (std::string(names[page]) + ".ppm"), data.data(), Width, Height);
    }
    // A timed notice replaces the page caption for eight seconds on the device.
    Model notified = m;
    notified.noticeVisible = true;
    ui.setPage(Page::Survey); show(notified);
    ppm(dir / "survey-notice.ppm", data.data(), Width, Height);
    std::strcpy(notified.status, "2 CSV FILES SAVED");
    ui.setPage(Page::Journal); show(notified);
    ppm(dir / "journal-notice.ppm", data.data(), Width, Height);
    Model reconOnly = m;
    reconOnly.spectrumInstalled = false;
    ui.setPage(Page::Survey); show(reconOnly);
    ppm(dir / "survey-no-analyser.ppm", data.data(), Width, Height);
    Model busy = m;
    busy.commandPending = true;
    show(busy);
    ppm(dir / "survey-working.ppm", data.data(), Width, Height);
    // Fixture credentials only: previews never read the user's SD configuration.
    warhog::Config config;
    config.daylight = daylight;
    config.apiName = "preview-account";
    config.apiToken = "example-token-for-local-ui-preview";
    config.wifiNetworks = {{"COFFEE_AND_POOR_DECISIONS", "test-pass;123", false},
                           {"Guest WiFi", "", false}, {"Hidden Lab", "not-a-real-key", true}};
    SettingsEditor editor;
    editor.start(config);
    auto editorFrame = [&](const char* name) {
        editor.render(c); ppm(dir / (std::string(name) + ".ppm"), data.data(), Width, Height);
    };
    editorFrame("config-editor");
    editor.touch(150,160); editorFrame("display");
    editor.touch(150,215);
    editor.touch(20,125); editorFrame("config-dirty");
    editor.touch(20,215); editorFrame("config-discard");
    editor.touch(20,215); editor.saving(); editorFrame("config-saving");
    editor.saveFinished(false,"SD WRITE FAILED / CHANGES NOT SAVED"); editorFrame("config-save-failure");
    editor.start(config);
    editor.touch(20,60); editorFrame("wifi-profiles");
    editor.touch(270,60); editorFrame("wifi-qr");
    editor.touch(10,10); editor.touch(20,60); editorFrame("wifi-edit");
    editor.touch(20,60); editorFrame("keyboard-ssid");
    editor.touch(20,215); editorFrame("keyboard-upper");
    editor.touch(20,215); editorFrame("keyboard-symbols");
    editor.touch(280,215); editor.touch(20,105); editorFrame("keyboard-password-masked");
    editor.touch(280,10); editorFrame("keyboard-password-shown");
    editor.touch(280,215); editor.touch(20,170); editorFrame("wifi-forget");
    editor.start(config); editor.touch(180,60); editorFrame("wigle-edit");
    editor.touch(20,105); editorFrame("keyboard-api-token");

    warhog::Config empty;
    empty.daylight = daylight;
    editor.start(empty);
    editor.touch(20,60); editorFrame("wifi-empty");
    editor.touch(220,215); editorFrame("wifi-add");
    editor.touch(220,215); editorFrame("wifi-add-invalid");

    auto full = config;
    full.wifiNetworks.push_back({"Guest Annex", "", false});
    full.wifiNetworks.push_back({"0123456789ABCDEFGHIJKLMNOPQRSTUV", "example-only", true});
    full.activeWifi = full.wifiNetworks.size() - 1;
    editor.start(full);
    editor.touch(20,60); editorFrame("wifi-full");
    editor.touch(20,164); editor.touch(20,60); editorFrame("keyboard-full");
    editor.touch(220,215); editor.touch(220,215); editorFrame("wifi-kept");

    for (uint8_t brightness : {5, 100}) {
        auto atLimit = config;
        atLimit.brightness = brightness;
        editor.start(atLimit);
        editor.touch(150,160);
        editorFrame(brightness == 5 ? "display-minimum" : "display-maximum");
    }

    Model repeat = m;
    repeat.lastSaved = false;
    repeat.lastUnchanged = true;
    repeat.lastChannel = 165;
    repeat.lastRssi = -110;
    std::strcpy(repeat.lastSsid, "0123456789ABCDEFGHIJKLMNOPQRSTUV");
    ui.setPage(Page::Survey); show(repeat);
    ppm(dir / "survey-unchanged.ppm", data.data(), Width, Height);
    Model failedSync = m;
    failedSync.wifiConnected = false;
    std::strcpy(failedSync.uploadStatus, "WI-FI CONNECT FAILED");
    ui.setPage(Page::Settings); show(failedSync);
    ppm(dir / "settings-sync-error.ppm", data.data(), Width, Height);
    Model badConfig = m;
    badConfig.gpsFresh = false;
    badConfig.gpsLink = GpsLink::TaskFailed;
    std::strcpy(badConfig.configError, "INVALID WARHOG.JSON");
    show(badConfig);
    ppm(dir / "comms-config-error.ppm", data.data(), Width, Height);
    Model setup;
    setup.activity = Activity::Surveying;
    setup.scanning = setup.ownerReady = setup.radioReady = setup.storageReady = true;
    setup.journalCountsValid = setup.receiptCountsValid = true;
    setup.gpsLink = GpsLink::Ready;
    std::strcpy(setup.uploadStatus, "TIME SYNC AND UPLOAD USE WI-FI");
    show(setup);
    ppm(dir / "comms-add-wifi.ppm", data.data(), Width, Height);
    setup.wifiConfigured = true;
    std::strcpy(setup.syncSsid, "Guest WiFi");
    setup.gpsLink = GpsLink::Retrying;
    std::strcpy(setup.uploadStatus, "ADD A WIGLE KEY FOR UPLOADS");
    show(setup);
    ppm(dir / "comms-time-sync.ppm", data.data(), Width, Height);
    ui.setPage(Page::Avatar); ui.touch(40, 177, m); show(m);
    ppm(dir / "achievements.ppm", data.data(), Width, Height);
    ui.touch(60, 66, m); show(m);
    ppm(dir / "award-earned.ppm", data.data(), Width, Height);
    ui.touch(80, 216, m); ui.touch(260, 216, m); show(m);
    ppm(dir / "achievements-page-two.ppm", data.data(), Width, Height);
    ui.touch(220, 66, m); show(m);
    ppm(dir / "award-locked.ppm", data.data(), Width, Height);
    Model veteran = m;
    veteran.level = veteran.levelPercent = 100;
    veteran.achievements |= warhog::LevelHundred;
    std::strcpy(veteran.title, "BRASS LIABILITY");
    ui.setPage(Page::Avatar); ui.touch(270, 177, veteran); show(veteran);
    ppm(dir / "rebirth.ppm", data.data(), Width, Height);
    ui.setPage(Page::Survey); m.scanning = false; m.activity = Activity::Paused; std::strcpy(m.status, "SURVEY PAUSED"); show(m);
    ppm(dir / "paused.ppm", data.data(), Width, Height);
    m.uploadBusy = true; m.activity = Activity::Synchronizing; std::strcpy(m.uploadStatus, "CHECKING RECEIPTS / PAGE 2"); show(m);
    ppm(dir / "syncing.ppm", data.data(), Width, Height);
    m.uploadBusy = false; m.activity = Activity::Paused; m.storageReady = false; std::strcpy(m.storageStatus, "JOURNAL WRITE FAILED");
    ui.setPage(Page::Avatar); show(m);
    ppm(dir / "avatar-sd-unavailable.ppm", data.data(), Width, Height);
    m.storageReady = true; m.scanning = true; m.activity = Activity::Surveying; m.selectedCosmetic = 7;
    m.unlockedCosmetics = 0xFF;
    m.networks5 = 999999; m.networks24 = UINT32_MAX;
    std::strcpy(m.status, "CAPTURE ON / XP LEDGER FULL");
    m.ledgerFull = true;
    ui.setPage(Page::Survey); show(m);
    ppm(dir / "survey-ascended.ppm", data.data(), Width, Height);
    m.gpsFresh = false; m.fixSource = FixSource::None;
    std::strcpy(m.status, "RECORD NOT SAVED / CHECK SD");
    m.storageReady = false;
    m.lastSaved = false;
    show(m);
    ppm(dir / "survey-sd-error.ppm", data.data(), Width, Height);
    m = Model{}; m.storageReady = m.ownerReady = m.radioReady = m.scanning = m.wifiConfigured = m.receiptCountsValid = true;
    m.journalCountsValid = true;
    m.activity = Activity::Surveying;
    m.queuedFiles = m.uploadedFiles = m.processingFiles = m.reviewFiles = m.geotagged = m.observations = UINT32_MAX;
    std::strcpy(m.storageStatus, "SD READY / JOURNAL OPEN");
    std::strcpy(m.uploadStatus, "UPLOAD UNKNOWN / CHECK ACCOUNT");
    ui.setPage(Page::Journal); show(m);
    ppm(dir / "journal-max-counters.ppm", data.data(), Width, Height);
    m.receiptCountsValid = false; show(m);
    ppm(dir / "journal-unavailable-counts.ppm",data.data(),Width,Height);
    m.commandPending = true; m.activity = Activity::Exporting; m.scanning = false;
    show(m); ppm(dir / "journal-exporting.ppm",data.data(),Width,Height);
    m.commandPending = false; m.activity = Activity::RadioError; m.radioReady = false;
    ui.setPage(Page::Survey); show(m);
    ppm(dir / "survey-radio-error.ppm",data.data(),Width,Height);
    m.activity = Activity::Retrying; m.radioReady = true;
    std::strcpy(m.status,"SCAN FAILED / RETRYING"); m.noticeVisible=true;
    show(m); ppm(dir / "survey-retrying.ppm",data.data(),Width,Height);
    m = Model{}; m.ownerReady = m.storageReady = m.journalCountsValid = true;
    ui.setPage(Page::Avatar); show(m);
    ui.sarge().perform(sarge::Gag::Doze);
    show(m, 24000);
    ppm(dir / "avatar-resting.ppm", data.data(), Width, Height);
    m.reducedMotion = true;
    show(m);
    ppm(dir / "avatar-reduced-motion.ppm", data.data(), Width, Height);
    m.reducedMotion = false;
    // Before the survey task has read the card, every page reports the load rather than a fault.
    ui.setPage(Page::Survey); m = Model{}; m.scanning = false;
    ui = Ui{};
    show(m, 3600);
    ppm(dir / "first-boot.ppm", data.data(), Width, Height);
    // The owner replaces the wait with the share of the journal replayed so far.
    std::strcpy(m.loadStatus, "LOADING JOURNAL / 42%");
    ui.setPage(Page::Journal); show(m);
    ppm(dir / "journal-loading.ppm", data.data(), Width, Height);
    m.ownerReady = m.radioReady = m.scanning = true;
    m.activity = Activity::Surveying;
    ui.setPage(Page::Journal); show(m);
    ppm(dir / "journal-no-sd.ppm", data.data(), Width, Height);
    ui.setPage(Page::Avatar); show(m);
    ppm(dir / "avatar-no-sd.ppm", data.data(), Width, Height);
    constexpr int cellWidth = 144, cellHeight = 112;
    constexpr const char* moods[] = {"NEUTRAL", "HAPPY", "EXCITED", "HUNTING", "SLEEPY", "SAD", "ANGRY"};
    std::vector<uint16_t> atlas(7 * cellWidth * 2 * cellHeight);
    Canvas poses(atlas.data(), 7 * cellWidth, 2 * cellHeight);
    poses.setDaylight(daylight);
    poses.clear();
    for (int face = 0; face < 2; ++face) {
        for (int mood = 0; mood < 7; ++mood) {
            const int x = mood * cellWidth, y = face * cellHeight;
            drawPig(poses, x + 20, y + 20, 2100, mood, face != 0, false, 0, true);
            char label[24];
            std::snprintf(label, sizeof(label), "%s / %s", moods[mood], face ? "RIGHT" : "LEFT");
            poses.text(x + 8, y + 96, label);
        }
    }
    ppm(dir / "porkchop-atlas.ppm", atlas.data(), poses.width(), poses.height());

    std::vector<uint16_t> looks(4 * cellWidth * 2 * cellHeight);
    Canvas cosmetics(looks.data(), 4 * cellWidth, 2 * cellHeight);
    cosmetics.setDaylight(daylight);
    cosmetics.clear();
    for (int id = 0; id < 8; ++id) {
        const int x = (id % 4) * cellWidth, y = (id / 4) * cellHeight;
        drawPig(cosmetics, x + 20, y + 20, 1080, 0, true, false, id);
        cosmetics.text(x + 8, y + 96, warhog::cosmeticName(id));
    }
    ppm(dir / "porkchop-cosmetics.ppm", looks.data(), cosmetics.width(), cosmetics.height());

    std::vector<uint16_t> animation(12 * cellWidth * 96);
    Canvas walk(animation.data(), 12 * cellWidth, 96);
    walk.setDaylight(daylight);
    walk.clear();
    for (int frame = 0; frame < 12; ++frame)
        drawPig(walk, frame * cellWidth + 20, 14, frame * 80u, 0, true, true);
    ppm(dir / "porkchop-walk.ppm", animation.data(), walk.width(), walk.height());
}
int main(int argc, char** argv) {
    if (argc < 2) return 0;
    const std::filesystem::path dir(argv[1]);
    renderFrames(dir, false);
    renderFrames(dir / "daylight", true);
    std::cout << "Rendered Classic and Daylight previews into " << dir << '\n';
}
