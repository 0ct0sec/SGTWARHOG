#include "warhog/ui.hpp"
#include "warhog/progression.hpp"
#include "preview_reel.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

// Renders the companion in motion with the firmware's own code: contact sheets of consecutive
// frames, and frame sequences that ui_preview.py turns into animated images. Telemetry is synthetic
// and each routine is requested here, so a sheet shows what he can do, not how often he does it.
using namespace warhog::ui;
namespace fs = std::filesystem;
using sarge::Gag;
using sarge::Topic;

namespace {
void ppm(const fs::path& path, const uint16_t* data, int width, int height) {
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

struct Shot {
    int x, y, w, h;
};
// His window on each page with two pixels of the page around it.
constexpr Shot ReconShot{166, 50, 148, 89}, HogShot{6, 48, 308, 100};
constexpr uint32_t FrameMs = 40;

// One device: a display, a model and a clock that advances a frame at a time.
struct Stage {
    std::array<uint16_t, Width * Height> pixels{};
    Canvas canvas{pixels.data()};
    Ui ui;
    Model model;
    uint32_t now = 0;
    Stage(bool daylight, Page page, uint32_t seed = 7) {
        canvas.setDaylight(daylight);
        ui.setPage(page);
        ui.sarge().seed(seed);
        auto& m = model;
        m.ownerReady = m.radioReady = m.scanning = m.wifiConfigured = m.wigleConfigured = true;
        m.journalCountsValid = m.receiptCountsValid = m.lastSeen = m.lastSaved = true;
        m.spectrumInstalled = m.storageReady = m.timeValid = m.timeFromGps = true;
        m.activity = Activity::Surveying;
        m.gpsLink = GpsLink::Ready;
        m.scanChannel = m.lastChannel = 44;
        m.lastRssi = -62;
        m.channelIndex = 15;
        m.channelCount = 40;
        m.level = 42;
        m.levelPercent = 63;
        m.battery.percent = 65;
        m.networks24 = 1284;
        m.networks5 = 637;
        m.discoveriesThisBoot = 1;
        m.discovery = {m.networks24 + m.networks5, m.lastChannel, m.lastRssi, false, false};
        m.geotagged = 1830;
        m.observations = 8192;
        m.unlockedCosmetics = 0xFF;
        m.achievements = warhog::FirstSniff | warhog::TenNetworks | warhog::Centurion;
        std::strcpy(m.time, "14:32");
        std::strcpy(m.title, "SIGNAL SGT");
        std::strcpy(m.lastSsid, "COFFEE_AND_POOR_DECISIONS");
        std::strcpy(m.storageStatus, "SD JOURNAL OK");
        std::strcpy(m.uploadStatus, "WI-FI AND WIGLE KEY SAVED");
    }
    void frame() {
        ui.render(canvas, model, now);
        now += FrameMs;
    }
    void run(uint32_t ms) {
        for (const uint32_t end = now + ms; now < end;) frame();
    }
    // A new network reaches the ledger.
    void discover() {
        ++model.networks24;
        ++model.discoveriesThisBoot;
        model.discovery = {model.networks24 + model.networks5, model.lastChannel, model.lastRssi, false, model.gpsFresh};
    }
};

// Consecutive crops laid out left to right, top to bottom.
struct Sheet {
    Shot shot;
    int columns, rows, count = 0;
    std::vector<uint16_t> pixels;
    Sheet(Shot crop, int perRow, int total)
        : shot(crop), columns(perRow), rows((total + perRow - 1) / perRow),
          pixels(static_cast<size_t>(crop.w) * perRow * crop.h * ((total + perRow - 1) / perRow)) {}
    void add(const Stage& stage) {
        if (count >= columns * rows) return;
        const int left = (count % columns) * shot.w, top = (count / columns) * shot.h;
        for (int y = 0; y < shot.h; ++y)
            for (int x = 0; x < shot.w; ++x)
                pixels[static_cast<size_t>(top + y) * (shot.w * columns) + left + x] =
                    stage.pixels[static_cast<size_t>(shot.y + y) * Width + shot.x + x];
        ++count;
    }
    void save(const fs::path& path) const { ppm(path, pixels.data(), shot.w * columns, shot.h * rows); }
};

using Direct = std::function<void(Stage&)>;
// Lets him settle, applies the direction, then keeps one frame in every `every`.
void strip(const fs::path& dir, const std::string& name, bool daylight, Page page, int frames, int every,
           const Direct& direct, uint32_t settleMs = 9000, uint32_t seed = 7) {
    const Shot shot = page == Page::Survey ? ReconShot : HogShot;
    Stage stage(daylight, page, seed);
    stage.run(settleMs);
    stage.ui.sarge().perform(Gag::None);
    if (direct) direct(stage);
    Sheet sheet(shot, page == Page::Survey ? 6 : 3, frames);
    for (int i = 0; i < frames * every; ++i) {
        stage.frame();
        if (i % every == 0) sheet.add(stage);
    }
    sheet.save(dir / ("sarge-" + name + ".ppm"));
}
// Every frame of a directed scene, written as palette indices for ui_preview.py to animate.
void reel(const fs::path& dir, const std::string& name, bool daylight, Page page,
          const std::vector<std::pair<uint32_t, Direct>>& cues, uint32_t lengthMs, uint32_t seed = 7) {
    Stage stage(daylight, page, seed);
    PreviewReel frames;
    size_t next = 0;
    while (stage.now < lengthMs) {
        while (next < cues.size() && stage.now >= cues[next].first) cues[next++].second(stage);
        stage.frame();
        frames.append(stage.pixels);
    }
    frames.save(dir / ("reel-" + name + ".idx"), FrameMs);
}
Direct gag(Gag which) {
    return [which](Stage& stage) { stage.ui.sarge().perform(which); };
}
Direct line(Topic topic) {
    return [topic](Stage& stage) { stage.ui.sarge().say(topic); };
}

void render(const fs::path& dir, bool daylight) {
    fs::create_directories(dir);
    // What he can do, a few frames at a time.
    strip(dir, "enter", daylight, Page::Survey, 18, 2, nullptr, 0);
    strip(dir, "stroll", daylight, Page::Survey, 24, 3, gag(Gag::Stroll));
    strip(dir, "peek", daylight, Page::Survey, 36, 8, gag(Gag::Peek));
    strip(dir, "close-up", daylight, Page::Survey, 24, 4, gag(Gag::CloseUp));
    strip(dir, "trip", daylight, Page::Survey, 24, 3, gag(Gag::Trip));
    strip(dir, "far", daylight, Page::Avatar, 18, 8, gag(Gag::Far));
    strip(dir, "wrap", daylight, Page::Avatar, 18, 8, gag(Gag::Wrap));
    strip(dir, "moonwalk", daylight, Page::Avatar, 18, 5, gag(Gag::Moonwalk));
    strip(dir, "salute", daylight, Page::Survey, 18, 4, gag(Gag::Salute));
    strip(dir, "tail-chase", daylight, Page::Survey, 24, 4, gag(Gag::TailChase));
    strip(dir, "dig", daylight, Page::Survey, 24, 5, gag(Gag::Dig));
    strip(dir, "glitch", daylight, Page::Survey, 18, 2, gag(Gag::Glitch));
    strip(dir, "listen", daylight, Page::Survey, 18, 4, gag(Gag::Listen));
    strip(dir, "drill", daylight, Page::Survey, 24, 4, gag(Gag::Drill));
    strip(dir, "stargaze", daylight, Page::Avatar, 18, 3, gag(Gag::Stargaze));
    strip(dir, "find", daylight, Page::Survey, 24, 2, [](Stage& stage) { stage.discover(); });
    // The same news at two signal strengths: one in his face and one he has to lean in for.
    strip(dir, "find-near", daylight, Page::Survey, 18, 2, [](Stage& stage) { stage.model.lastRssi = -34; stage.discover(); });
    strip(dir, "find-faint", daylight, Page::Survey, 18, 3, [](Stage& stage) { stage.model.lastRssi = -91; stage.discover(); });
    // A tap beside him turns him toward it.
    strip(dir, "poke-beside", daylight, Page::Avatar, 9, 4, [](Stage& stage) { stage.ui.touch(292, 100, stage.model); });
    strip(dir, "weary", daylight, Page::Survey, 12, 12, [](Stage& stage) { stage.model.battery.percent = 5; });
    strip(dir, "cheer", daylight, Page::Avatar, 18, 3, [](Stage& stage) { ++stage.model.level; });
    strip(dir, "poke", daylight, Page::Survey, 18, 3, [](Stage& stage) { stage.ui.touch(240, 100, stage.model); });
    strip(dir, "doze", daylight, Page::Survey, 24, 8, gag(Gag::Doze));
    strip(dir, "walk", daylight, Page::Avatar, 18, 3, [](Stage& stage) { stage.model.gpsFresh = true; stage.model.speedKph = 5; });
    strip(dir, "gallop", daylight, Page::Avatar, 18, 3, [](Stage& stage) { stage.model.gpsFresh = true; stage.model.speedKph = 90; });
    strip(dir, "talk", daylight, Page::Survey, 24, 12, line(Topic::Idle));
    strip(dir, "talk-wide", daylight, Page::Avatar, 18, 12, line(Topic::Idle), 9000, 11);
    // Three beats: the balloon comes down between them, longest before the last, where he blinks.
    strip(dir, "beats", daylight, Page::Survey, 36, 5, line(Topic::Sync));
    strip(dir, "shout", daylight, Page::Survey, 12, 6, line(Topic::Move));
    strip(dir, "dream", daylight, Page::Survey, 12, 12, [](Stage& stage) {
        stage.ui.sarge().perform(Gag::Doze);
        stage.run(5000);
        stage.ui.sarge().say(Topic::Dream);
    });
    // The four kinds of country. He walks on until he reaches each one.
    constexpr const char* Country[] = {"board", "meadow", "road", "waste"};
    for (int biome = 0; biome < 4; ++biome) {
        strip(dir, std::string("country-") + Country[biome], daylight, Page::Avatar, 3, 50, [biome](Stage& stage) {
            for (int attempt = 0; attempt < 40 && static_cast<int>(stage.ui.sarge().biome()) != biome; ++attempt) {
                stage.ui.sarge().perform(Gag::Wrap);
                stage.run(16000);
            }
            stage.ui.sarge().perform(Gag::Stroll);
        });
    }
    // Looks, at rest.
    {
        Stage stage(daylight, Page::Survey);
        stage.model.reducedMotion = true;
        Sheet sheet(ReconShot, 4, 8);
        for (uint8_t look = 0; look < 8; ++look) {
            stage.model.selectedCosmetic = look;
            stage.frame();
            sheet.add(stage);
        }
        sheet.save(dir / "sarge-looks.ppm");
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 0;
    const fs::path dir(argv[1]);
    render(dir, false);
    render(dir / "daylight", true);
    // The reels take the longest. Pass "sheets" to skip them.
    if (argc > 2 && std::string(argv[2]) == "sheets") return 0;
    // Directed scenes for the animated previews.
    const std::vector<std::pair<uint32_t, Direct>> recon = {
        {3200, line(Topic::Scan)},
        {9000, gag(Gag::Stroll)},
        {12500, [](Stage& stage) { stage.discover(); }},
        {17000, gag(Gag::Peek)},
        {27000, gag(Gag::Trip)},
        {33000, gag(Gag::CloseUp)},
    };
    const std::vector<std::pair<uint32_t, Direct>> hog = {
        {3200, line(Topic::Idle)},
        {10000, gag(Gag::Moonwalk)},
        {16000, [](Stage& stage) { stage.model.gpsFresh = true; stage.model.speedKph = 6; }},
        {24000, [](Stage& stage) { stage.model.speedKph = 70; }},
        {32000, [](Stage& stage) { stage.model.speedKph = 0; }},
        {37000, gag(Gag::Wrap)},
    };
    for (bool daylight : {false, true}) {
        const fs::path out = daylight ? dir / "daylight" : dir;
        reel(out, "recon", daylight, Page::Survey, recon, 42000);
        reel(out, "warhog", daylight, Page::Avatar, hog, 46000);
    }
    std::cout << "Rendered the companion's contact sheets and reels into " << dir << '\n';
}
