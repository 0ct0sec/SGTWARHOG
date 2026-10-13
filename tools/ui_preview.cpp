#include "warhog/ui.hpp"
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
    assert(ui.touch(270, 177, m) == Action::None); // arm only
    assert(ui.touch(230, 160, m) == Action::Reincarnate);
    assert(ui.touch(230, 160, m) == Action::None); // cannot replay confirmation
    ui.touch(270, 177, m);
    m.level = 1;
    assert(ui.touch(230, 160, m) == Action::None); // recheck state at confirmation
    ui.setPage(Page::Journal);
    assert(ui.touch(45, 180, m) == Action::None); // no SD cannot promise export
    m.storageReady = true;
    assert(ui.touch(45, 180, m) == Action::Export);
    m.uploadBusy = true;
    assert(ui.touch(240, 180, m) == Action::None); // no duplicate sync dispatch
    ui.setPage(Page::Survey);
    assert(ui.touch(275, 177, m) == Action::None); // temporary sync pause is not user pause
    ui.setPage(Page::Settings);
    assert(ui.touch(45, 180, m) == Action::None);
    m.reducedMotion = true;
    c.clear(); drawPig(c, 100, 100, 0, 0, true, true, 0, true);
    const auto staticFrame = target;
    c.clear(); drawPig(c, 100, 100, 7000, 0, true, true, 0, true);
    assert(target == staticFrame);
    // Companion touch is visual-only and cannot dispatch a core action.
    ui.setPage(Page::Avatar);
    ui.render(c, m, 1000);
    assert(ui.touch(180, 120, m) == Action::None);
    ui.render(c, m, 1400);
    assert(target.front() == 0xBEEF && target.back() == 0xBEEF);
    std::cout << "UI checks passed: clipped pig poses, guarded framebuffer, page routes, rebirth confirmation, export/sync gates, reduced motion\n";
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
    std::strcpy(m.title, "STREET VETERAN");
    std::strcpy(m.lastSsid, "COFFEE_AND_POOR_DECISIONS");
    std::strcpy(m.storageStatus, "SD READY / CSV JOURNALED");
    std::strcpy(m.uploadStatus, "3 FILES WAITING FOR WIFI");
    std::strcpy(m.status, "SCANNING 2.4 + 5 GHZ");
    const char* names[] = {"survey", "avatar", "journal", "settings"};
    for (unsigned page = 0; page < 4; ++page) {
        ui.setPage(static_cast<Page>(page));
        ui.render(c, m, 2100);
        ppm(dir / (std::string(names[page]) + ".ppm"), data.data(), Width, Height);
    }
    ui.setPage(Page::Avatar); ui.touch(40, 177, m); ui.render(c, m, 2100);
    ppm(dir / "achievements.ppm", data.data(), Width, Height);
    ui.setPage(Page::Avatar); m.level = 100; ui.touch(270, 177, m); ui.render(c, m, 2100);
    ppm(dir / "rebirth.ppm", data.data(), Width, Height);
    ui.setPage(Page::Survey); m = Model{}; ui.render(c, m, 0);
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
