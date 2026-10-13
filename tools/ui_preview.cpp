#include "warhog/ui.hpp"
#include "warhog/settings.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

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
static void checks() {
    // A guard on each side catches any native renderer write beyond the target,
    // including awkward poses that partially leave the display at either edge.
    std::array<uint16_t, Width * Height + 2> target{};
    target.front() = target.back() = 0xBEEF;
    Canvas c(target.data() + 1);
    for (int x : {-80, -4, 0, 80, 248, 310, 400})
        for (int y : {-60, 0, 100, 232, 260})
            for (int mood = 0; mood < 7; ++mood)
                for (bool right : {false, true})
                    drawPig(c, x, y, 5280, mood, right, true, 4);
    assert(target.front() == 0xBEEF && target.back() == 0xBEEF);
    Ui ui;
    Model m;
    assert(ui.page() == Page::Survey);
    assert(ui.touch(-1, 240, m) == Action::None);
    assert(ui.touch(275, 177, m) == Action::PauseResume);
    ui.touch(100, 222, m);
    assert(ui.page() == Page::Avatar);
    assert(ui.touch(270, 177, m) == Action::None); // below level 100 cannot arm
    assert(ui.touch(230, 160, m) == Action::None);
    m.level = 100;
    assert(ui.touch(270, 177, m) == Action::None); // no SD cannot arm
    m.storageReady = true;
    assert(ui.touch(230, 160, m) == Action::None);
    assert(ui.touch(270, 177, m) == Action::None); // arm only
    assert(ui.touch(160, 160, m) == Action::None); // gap does not cancel
    assert(ui.touch(230, 160, m) == Action::Reincarnate);
    assert(ui.touch(230, 160, m) == Action::None); // cannot replay confirmation
    ui.touch(270, 177, m);
    m.storageReady = false;
    assert(ui.touch(230, 160, m) == Action::None); // recheck durable storage
    m.storageReady = true;
    m.level = 1;
    assert(ui.touch(230, 160, m) == Action::None); // recheck state at confirmation
    ui.touch(40, 160, m); // cancel remains available when confirmation is disabled
    assert(ui.touch(150, 180, m) == Action::None); // only CLASSIC is unlocked
    m.unlockedCosmetics = 3;
    assert(ui.touch(150, 180, m) == Action::NextCosmetic);
    m.storageReady = false;
    assert(ui.touch(150, 180, m) == Action::None); // no unsavable cosmetic changes
    ui.setPage(Page::Journal);
    assert(ui.touch(45, 180, m) == Action::None); // no SD cannot promise export
    m.storageReady = true;
    assert(ui.touch(45, 180, m) == Action::Export);
    m.uploadBusy = true;
    assert(ui.touch(45, 180, m) == Action::None); // no export queued during sync
    assert(ui.touch(240, 180, m) == Action::None); // no duplicate sync dispatch
    ui.setPage(Page::Avatar);
    m.level = 100;
    assert(ui.touch(150, 180, m) == Action::None);
    assert(ui.touch(270, 180, m) == Action::None);
    m.uploadBusy = false;
    assert(ui.touch(230, 160, m) == Action::None); // sync did not arm rebirth
    ui.touch(270, 180, m);
    m.uploadBusy = true;
    assert(ui.touch(230, 160, m) == Action::None); // sync starting disables confirmation
    ui.setPage(Page::Survey);
    assert(ui.touch(275, 177, m) == Action::None); // temporary sync pause is not user pause
    ui.setPage(Page::Settings);
    assert(ui.touch(45, 180, m) == Action::None);
    assert(ui.touch(240, 180, m) == Action::None);
    m.uploadBusy = false;
    m.storageReady = false;
    assert(ui.touch(240, 180, m) == Action::Sync); // config can still request NTP
    ui.render(c, m, 2100);
    const auto beforeSyncFailure = target;
    std::strcpy(m.uploadStatus, "WIFI CONNECT FAILED");
    ui.render(c, m, 2100);
    assert(target != beforeSyncFailure); // sync results are visible on Config
    for (int y = 151; y < 159; ++y)
        for (int x = 0; x < Width; ++x)
            assert(target[1 + y * Width + x] == beforeSyncFailure[1 + y * Width + x]);
    m.reducedMotion = true;
    c.clear(); drawPig(c, 100, 100, 0, 0, true, true, 0, true);
    const auto staticFrame = target;
    c.clear(); drawPig(c, 100, 100, 7000, 0, true, true, 0, true);
    assert(target == staticFrame);
    // Reduced motion freezes every decorative layer, including HYPE and grass.
    for (Page page : {Page::Survey, Page::Avatar, Page::Journal, Page::Settings}) {
        ui.setPage(page);
        for (uint8_t look : {0, 1, 5, 7}) {
            m.selectedCosmetic = look;
            ui.render(c, m, 2100);
            const auto first = target;
            ui.render(c, m, 7000);
            assert(target == first);
        }
    }
    // Headwear and wings must stay clear of the shared chrome and band totals.
    ui.setPage(Page::Survey);
    m.networks5 = 999999;
    m.selectedCosmetic = 0;
    ui.render(c, m, 2100);
    const auto noAccessory = target;
    for (uint8_t look : {4, 6, 7}) {
        m.selectedCosmetic = look;
        ui.render(c, m, 2100);
        for (int y = 0; y < 29; ++y)
            for (int x = 0; x < Width; ++x)
                assert(target[1 + y * Width + x] == noAccessory[1 + y * Width + x]);
        for (int y = 51; y < 65; ++y)
            for (int x = 100; x < 174; ++x)
                assert(target[1 + y * Width + x] == noAccessory[1 + y * Width + x]);
    }
    // Even a full status buffer must leave the pause button and footer intact.
    // Previously the status shared the button's row and was limited to 35 chars.
    m.status[0] = '\0';
    ui.render(c, m, 2100);
    const auto noStatus = target;
    std::memset(m.status, 'M', sizeof(m.status) - 1);
    m.status[sizeof(m.status) - 1] = '\0';
    ui.render(c, m, 2100);
    assert(target != noStatus);
    for (int y = 159; y < Height; ++y)
        for (int x = 0; x < Width; ++x)
            assert(target[1 + y * Width + x] == noStatus[1 + y * Width + x]);
    // Runtime retains the last survey status while the network owner works.
    // RECON must show the current uplink status throughout that temporary hold.
    m.uploadBusy = true;
    std::strcpy(m.uploadStatus, "CONNECTING / SYNCING");
    std::strcpy(m.status, "PASSIVE RECON");
    ui.render(c, m, 2100);
    const auto syncing = target;
    std::strcpy(m.status, "RECON PAUSED");
    ui.render(c, m, 2100);
    assert(target == syncing);
    std::strcpy(m.uploadStatus, "CHECKING RECEIPT");
    ui.render(c, m, 2100);
    assert(target != syncing);
    m.uploadBusy = false;
    // Companion touch is visual-only and cannot dispatch a core action.
    ui.setPage(Page::Avatar);
    ui.render(c, m, 1000);
    assert(ui.touch(180, 120, m) == Action::None);
    ui.render(c, m, 1400);
    assert(target.front() == 0xBEEF && target.back() == 0xBEEF);
    std::cout << "UI checks passed: clipped poses, guarded framebuffer, page routes, durable action gates, modal boundaries, all-page reduced motion, accessory and full-status clearance\n";
}
int main(int argc, char** argv) {
    checks();
    if (argc < 2) return 0;
    std::filesystem::path dir(argv[1]);
    std::filesystem::create_directories(dir);
    std::array<uint16_t, Width * Height> data{};
    Canvas c(data.data());
    Ui ui;
    Model m;
    m.storageReady = m.gpsFresh = m.timeValid = m.timeFromGps = true;
    m.fixSource = FixSource::Fused;
    m.satellites = 14;
    m.level = 42;
    m.levelPercent = 63;
    m.networks24 = 1284;
    m.networks5 = 637;
    m.geotagged = 1830;
    m.observations = 8192;
    m.queuedFiles = 3;
    m.uploadedFiles = 27;
    m.accuracyM = 2.1f;
    m.speedKph = 27.0f;
    m.achievements = 63;
    m.unlockedCosmetics = 7;
    std::strcpy(m.time, "14:32");
    std::strcpy(m.title, "SIGNAL SGT");
    std::strcpy(m.lastSsid, "COFFEE_AND_POOR_DECISIONS");
    std::strcpy(m.storageStatus, "SD READY / CSV JOURNALED");
    std::strcpy(m.uploadStatus, "3 FILES WAITING FOR WIFI");
    std::strcpy(m.status, "PASSIVE RECON");
    const char* names[] = {"survey", "avatar", "journal", "settings"};
    for (unsigned page = 0; page < 4; ++page) {
        ui.setPage(static_cast<Page>(page));
        ui.render(c, m, 2100);
        ppm(dir / (std::string(names[page]) + ".ppm"), data.data(), Width, Height);
    }
    // Fixture credentials only: previews never read the user's SD configuration.
    warhog::Config config;
    config.wifiNetworks = {{"COFFEE_AND_POOR_DECISIONS", "test-pass;123", false},
                           {"Guest WiFi", "", false}, {"Hidden Lab", "not-a-real-key", true}};
    SettingsEditor editor;
    editor.start(config);
    auto editorFrame = [&](const char* name) {
        editor.render(c); ppm(dir / (std::string(name) + ".ppm"), data.data(), Width, Height);
    };
    editorFrame("config-editor");
    editor.touch(20,48); editorFrame("wifi-profiles");
    editor.touch(270,48); editorFrame("wifi-qr");
    editor.touch(10,10); editor.touch(20,48); editorFrame("wifi-edit");
    editor.touch(20,48); editorFrame("keyboard-ssid");
    editor.touch(20,215); editorFrame("keyboard-upper");
    editor.touch(20,215); editorFrame("keyboard-symbols");
    editor.touch(280,215); editor.touch(20,88); editorFrame("keyboard-password-masked");
    editor.touch(280,10); editorFrame("keyboard-password-shown");
    editor.touch(280,215); editor.touch(180,128); editorFrame("wifi-forget");
    editor.start(config); editor.touch(20,88); editorFrame("wigle-edit");
    editor.touch(20,88); editorFrame("keyboard-api-token");
    Model failedSync = m;
    failedSync.wifiConnected = false;
    std::strcpy(failedSync.uploadStatus, "WIFI CONNECT FAILED");
    ui.setPage(Page::Settings); ui.render(c, failedSync, 2100);
    ppm(dir / "settings-sync-error.ppm", data.data(), Width, Height);
    ui.setPage(Page::Avatar); ui.touch(40, 177, m); ui.render(c, m, 2100);
    ppm(dir / "achievements.ppm", data.data(), Width, Height);
    ui.setPage(Page::Avatar); m.level = 100; ui.touch(270, 177, m); ui.render(c, m, 2100);
    ppm(dir / "rebirth.ppm", data.data(), Width, Height);
    ui.setPage(Page::Survey); m.scanning = false; std::strcpy(m.status, "RECON PAUSED"); ui.render(c, m, 2100);
    ppm(dir / "paused.ppm", data.data(), Width, Height);
    m.uploadBusy = true; std::strcpy(m.uploadStatus, "CONNECTING / SYNCING"); ui.render(c, m, 2100);
    ppm(dir / "syncing.ppm", data.data(), Width, Height);
    m.uploadBusy = false; m.storageReady = false; std::strcpy(m.storageStatus, "JOURNAL WRITE FAILED");
    ui.setPage(Page::Avatar); ui.render(c, m, 2100);
    ppm(dir / "avatar-sd-unavailable.ppm", data.data(), Width, Height);
    m.storageReady = true; m.scanning = true; m.selectedCosmetic = 7;
    m.networks5 = 999999; m.networks24 = UINT32_MAX;
    std::strcpy(m.status, "CAPTURE ON / XP LEDGER FULL");
    ui.setPage(Page::Survey); ui.render(c, m, 2100);
    ppm(dir / "survey-ascended.ppm", data.data(), Width, Height);
    m.gpsFresh = false; m.fixSource = FixSource::None;
    std::strcpy(m.status, "RECORD NOT SAVED / CHECK SD");
    m.storageReady = false;
    ui.render(c, m, 2100);
    ppm(dir / "survey-sd-error.ppm", data.data(), Width, Height);
    m = Model{}; m.storageReady = true;
    m.queuedFiles = m.uploadedFiles = m.geotagged = m.observations = UINT32_MAX;
    std::strcpy(m.storageStatus, "SD READY / JOURNAL OPEN");
    std::strcpy(m.uploadStatus, "UPLOAD UNKNOWN - CHECK RECEIPTS");
    ui.setPage(Page::Journal); ui.render(c, m, 2100);
    ppm(dir / "journal-max-counters.ppm", data.data(), Width, Height);
    m = Model{}; m.storageReady = true; m.reducedMotion = true;
    ui.setPage(Page::Avatar); ui.render(c, m, 100000);
    ppm(dir / "avatar-resting.ppm", data.data(), Width, Height);
    ui.setPage(Page::Survey); m = Model{}; m.scanning = false;
    std::strcpy(m.status, "LOADING SD JOURNAL"); ui.render(c, m, 0);
    ppm(dir / "first-boot.ppm", data.data(), Width, Height);
    // The atlas is drawn by the firmware's real renderer, no approximation.
    std::array<uint16_t, 1008 * 192> atlas{};
    Canvas a(atlas.data(), 1008, 192);
    for (int face = 0; face < 2; ++face)
        for (int mood = 0; mood < 7; ++mood) {
            const int x = mood * 144 + 22, y = face * 96 + 8;
            drawPig(a, x, y, 2100, mood, face != 0, false, 0, true);
            a.text(x + 14, y + 76, face ? "RIGHT" : "LEFT");
        }
    ppm(dir / "porkchop-atlas.ppm", atlas.data(), 1008, 192);
    std::array<uint16_t, 1728 * 96> animation{};
    Canvas ac(animation.data(), 1728, 96);
    for (int frame = 0; frame < 12; ++frame)
        drawPig(ac, frame * 144 + 22, 14, frame * 80u, 0, true, true);
    ppm(dir / "porkchop-walk.ppm", animation.data(), 1728, 96);
    std::cout << "Rendered native firmware previews into " << dir << '\n';
}
