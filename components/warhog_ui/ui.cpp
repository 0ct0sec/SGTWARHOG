#include "warhog/ui.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace warhog::ui {
void drawPorkchopGrass(Canvas&, uint32_t, bool, bool);
namespace {
#include "donor/glcdfont.h"
constexpr uint16_t Dim = 0x7805;
constexpr uint16_t Soft = 0xC109;
constexpr int NavY = 200;
const char* const Tabs[] = {"SURVEY", "AVATAR", "JOURNAL", "CONFIG"};
const char* const Cosmetics[] = {"CLASSIC", "ROSE", "ICE", "GOLD", "FEDORA", "HYPE", "STAR CROWN", "ASCENDED"};
bool canReincarnate(const Model& m) { return m.level >= 100 && m.storageReady && !m.uploadBusy; }
bool canChangeCosmetic(const Model& m) {
    const uint32_t looks = m.unlockedCosmetics & 0xFFu;
    return m.storageReady && !m.uploadBusy && (looks & (looks - 1u)) != 0;
}
void textRight(Canvas& c, int right, int y, const char* s, uint16_t col = Pink, int scale = 1) {
    c.text(right - static_cast<int>(std::strlen(s)) * 6 * scale, y, s, col, scale);
}
void boundedText(Canvas& c, int x, int y, const char* s, size_t sourceCapacity,
                 int maxChars, uint16_t color = Pink, int scale = 1) {
    char line[64]{};
    int count = 0;
    while (count < maxChars && count < static_cast<int>(sourceCapacity) && s[count]) {
        const auto ch = static_cast<unsigned char>(s[count]);
        line[count] = ch >= 32 && ch < 127 ? s[count] : '?';
        ++count;
    }
    if (count == maxChars && count < static_cast<int>(sourceCapacity) && s[count] && count > 2) {
        line[count - 1] = '.';
        line[count - 2] = '.';
    }
    line[count] = 0;
    c.text(x, y, line, color, scale);
}
void button(Canvas& c, int x, int y, int w, const char* label, bool enabled = true) {
    c.drawRect(x, y, w, 32, enabled ? Pink : Dim);
    const int tx = x + (w - static_cast<int>(std::strlen(label)) * 6) / 2;
    c.text(tx, y + 12, label, enabled ? Pink : Soft);
}
const char* fixLabel(const Model& m) {
    if (!m.gpsFresh) return "NO FIX";
    switch (m.fixSource) {
        case FixSource::Gnss: return "GNSS";
        case FixSource::Fused: return "FUSED";
        case FixSource::DeadReckoning: return "DR";
        default: return "NO FIX";
    }
}
void rule(Canvas& c, int y) { c.fillRect(8, y, 304, 1, Dim); }
void row(Canvas& c, int y, const char* label, const char* value) {
    c.text(8, y, label, Soft);
    textRight(c, 310, y, value);
}
void number(char* out, size_t size, uint32_t value) { std::snprintf(out, size, "%lu", static_cast<unsigned long>(value)); }
void count(Canvas& c, int x, int y, uint32_t n) {
    char s[16]; number(s, sizeof(s), n); c.text(x, y, s, Pink, n > 999999 ? 1 : 2);
}
void chrome(Canvas& c, const Model& m, Page page) {
    c.clear();
    c.text(6, 4, "SGT.WARHOG");
    c.text(86, 4, m.uploadBusy ? "SYNC" : (m.scanning ? "AUTO" : "IDLE"), m.scanning ? Pink : Soft);
    char right[40];
    if (m.batteryPercent >= 0) std::snprintf(right, sizeof(right), "%d%% %s %.5s", m.batteryPercent, fixLabel(m), m.time);
    else std::snprintf(right, sizeof(right), "%s %.5s", fixLabel(m), m.time);
    textRight(c, 314, 4, right);
    c.fillRect(0, 16, Width, 13, Pink);
    char lv[20]; std::snprintf(lv, sizeof(lv), "LV %03u", static_cast<unsigned>(m.level));
    c.text(6, 19, lv, Black);
    boundedText(c, 54, 19, m.title, sizeof(m.title), 24, Black);
    c.drawRect(220, 19, 92, 7, Black);
    c.fillRect(222, 21, (88 * std::min<unsigned>(m.levelPercent, 100)) / 100, 3, Black);
    for (int i = 0; i < 4; ++i) {
        const bool selected = static_cast<int>(page) == i;
        c.fillRect(i * 80, NavY, 80, 40, selected ? Pink : Black);
        c.fillRect(i * 80, NavY, 80, 1, Pink);
        if (i) c.fillRect(i * 80, NavY + 5, 1, 30, selected ? Black : Dim);
        c.text(i * 80 + (80 - static_cast<int>(std::strlen(Tabs[i])) * 6) / 2,
               NavY + 17, Tabs[i], selected ? Black : Pink);
    }
}
void survey(Canvas& c, const Model& m, uint32_t now) {
    c.text(8, 37, "2.4 GHZ");
    c.text(112, 37, "5 GHZ");
    count(c, 8, 51, m.networks24);
    count(c, 112, 51, m.networks5);
    const bool discovery = m.lastDiscoveryMs != 0 && static_cast<uint32_t>(now - m.lastDiscoveryMs) < 1300;
    // Leave room above for unlocked headwear without painting over the XP bar.
    drawPig(c, 184, 48, now, discovery ? 2 : (m.scanning ? 3 : 0), true, m.scanning, m.selectedCosmetic, m.reducedMotion);
    c.text(8, 83, "SAVED NETWORKS", Soft);
    char stat[40]; std::snprintf(stat, sizeof(stat), "%lu GEOTAGGED", static_cast<unsigned long>(m.geotagged));
    c.text(8, 96, stat);
    rule(c, 116);
    c.text(8, 124, "LAST", Soft);
    boundedText(c, 44, 124, m.lastSsid, sizeof(m.lastSsid), 44);
    if (m.gpsFresh)
        std::snprintf(stat, sizeof(stat), "%s / %u SAT / %.0fM", fixLabel(m), static_cast<unsigned>(m.satellites), static_cast<double>(m.accuracyM));
    else
        std::snprintf(stat, sizeof(stat), "GPS / NO CURRENT POSITION");
    boundedText(c, 8, 144, stat, sizeof(stat), 36);
    boundedText(c, 8, 164, m.status, sizeof(m.status), 35);
    if (!m.storageReady) c.text(8, 180, "SD UNAVAILABLE / SEE JOURNAL", Soft);
    else if (m.uploadBusy) c.text(8, 180, "SURVEY HELD FOR SYNC", Soft);
    else if (!m.scanning) c.text(8, 180, "SURVEY IDLE", Soft);
    else c.text(8, 180, m.gpsFresh ? "RECORDING TO SD" : "SCANNING / AWAITING POSITION", Soft);
    button(c, 240, 159, 72, m.uploadBusy ? "SYNCING" : (m.scanning ? "PAUSE" : "RESUME"), !m.uploadBusy);
}
void avatar(Canvas& c, const Model& m, uint32_t now, bool sleeping, bool reacting, uint32_t reactionAge) {
    // Porkchop's native character/grass viewport stays 240 pixels wide.
    // Additional C5 height is used for companion status and touch controls.
    for (int i=0;i<17;++i) {
        const int sx=43+(i*47)%233, sy=52+(i*19)%45;
        c.fillRect(sx,sy,2,2,((now/700u+i)%4)==0&&!m.reducedMotion?Pink:Dim);
    }
    c.fillRect(8, 32, 130, 12, Black);
    char value[40];
    std::snprintf(value, sizeof(value), "LIFE %u / %s", static_cast<unsigned>(m.reincarnations + 1), sleeping ? "RESTING" : "PORKCHOP");
    c.text(10, 34, value, Soft);
    // Companion interactions change a bounded pose, never survey/progression.
    const bool discovery = m.lastDiscoveryMs != 0 && static_cast<uint32_t>(now - m.lastDiscoveryMs) < 1300;
    const bool walk = !sleeping && m.speedKph > 2.0f;
    const float t = std::min<uint32_t>(reactionAge, 400u) / 400.0f;
    const int hop = !m.reducedMotion && reacting ? static_cast<int>(4.0f*t*(1.0f-t)*8.0f) : 0;
    drawPig(c, 106, 78-hop, now, sleeping ? 4 : ((reacting || discovery) ? 2 : 1),
            true, walk, m.selectedCosmetic, m.reducedMotion);
    drawPorkchopGrass(c, now, walk, m.reducedMotion);
    if (reacting && !m.reducedMotion) {
        for (int side : {-1, 1}) {
            const int x=160+side*(68+static_cast<int>(reactionAge/30u)), y=92-static_cast<int>(reactionAge/40u);
            c.fillRect(x-3,y,9,3,Pink); c.fillRect(x,y-3,3,9,Pink);
        }
    }
    c.text(94,151,sleeping?"RESTING / TAP TO WAKE":"TAP YOUR PORKCHOP",Soft);
    unsigned earned = 0;
    for (uint64_t bits = m.achievements; bits; bits >>= 1u) earned += static_cast<unsigned>(bits & 1u);
    std::snprintf(value, sizeof(value), "PR00F %u/13", earned);
    button(c, 8, 163, 96, value);
    button(c, 112, 163, 96, Cosmetics[std::min<unsigned>(m.selectedCosmetic, 7)], canChangeCosmetic(m));
    const char* rebirthLabel = m.level < 100 ? "LV100 REBIRTH" : (!m.storageReady ? "SD REQUIRED" : "REBIRTH");
    button(c, 216, 163, 96, rebirthLabel, canReincarnate(m));
}
void journal(Canvas& c, const Model& m) {
    c.text(8, 39, "FIELD JOURNAL");
    char v[40]; number(v, sizeof(v), m.observations); row(c, 60, "OBSERVATIONS", v);
    number(v, sizeof(v), m.geotagged); row(c, 77, "GEOTAGGED NETWORKS", v);
    std::snprintf(v, sizeof(v), "%lu / %lu", static_cast<unsigned long>(m.queuedFiles), static_cast<unsigned long>(m.uploadedFiles)); row(c, 94, "QUEUED / UPLOADED", v);
    rule(c, 110);
    boundedText(c, 8, 120, m.storageStatus, sizeof(m.storageStatus), 50);
    boundedText(c, 8, 139, m.uploadStatus, sizeof(m.uploadStatus), 50, Soft);
    button(c, 8, 163, 148, "EXPORT CSV", m.storageReady && !m.uploadBusy);
    button(c, 164, 163, 148, m.uploadBusy ? "SYNCING..." : "SYNC WIGLE", m.storageReady && !m.uploadBusy);
}
void settings(Canvas& c, const Model& m) {
    c.text(8, 39, "CONFIG / ONE-TIME SETUP");
    row(c, 59, "TIME SOURCE", m.timeValid ? (m.timeFromGps ? "GPS UTC" : "NTP UTC") : "WAITING");
    row(c, 77, "GPS", fixLabel(m));
    row(c, 95, "WIFI", m.wifiConnected ? "CONNECTED" : "OFFLINE");
    rule(c, 110);
    c.text(8, 120, "EDIT SD:/warhog.json", Pink);
    boundedText(c, 8, 137, m.uploadStatus, sizeof(m.uploadStatus), 50, Soft);
    boundedText(c, 8, 151, m.setupStatus, sizeof(m.setupStatus), 50, Pink);
    button(c, 8, 163, 148, m.uploadBusy ? "SYNCING..." : (m.scanning ? "PAUSE SURVEY" : "RESUME SURVEY"), !m.uploadBusy);
    button(c, 164, 163, 148, m.uploadBusy ? "SYNCING..." : "SYNC NOW", !m.uploadBusy);
}
void achievements(Canvas& c, const Model& m) {
    static const char* const names[] = {
        "FIRST SNIFF", "TEN NETWORKS", "CENTURION", "1000 SNOUTS",
        "FIVE THOUSAND", "HIGH FIVE", "BOTH BANDS", "CARTOGRAPHER",
        "FUSED TRAIL", "HIDDEN SNOUT", "WPA3 SPOTTER", "LEVEL 100", "BORN AGAIN"
    };
    c.fillRect(4, 34, 312, 162, Black);
    c.drawRect(4, 34, 312, 162, Pink);
    c.text(14, 44, "SERVICE RECORD", Pink, 2);
    for (unsigned i = 0; i < 13; ++i) {
        const bool earned = (m.achievements & (uint64_t{1} << i)) != 0;
        const int x = 14 + (i / 7) * 152, y = 67 + (i % 7) * 16;
        c.text(x, y, earned ? "+" : "-", earned ? Pink : Dim);
        c.text(x + 12, y, names[i], earned ? Pink : Soft);
    }
    c.text(14, 183, "TAP TO RETURN", Soft);
}
void rebirth(Canvas& c, const Model& m) {
    c.fillRect(10, 38, 300, 155, Black);
    c.drawRect(10, 38, 300, 155, Pink);
    c.text(24, 52, "ONE MORE LIFE?", Pink, 2);
    c.text(24, 80, "LEVEL RETURNS TO 1.");
    c.text(24, 96, "NETWORKS AND ACHIEVEMENTS STAY.");
    c.text(24, 112, "YOUR NEXT LOOK STAYS UNLOCKED.");
    button(c, 22, 145, 130, "CANCEL");
    button(c, 168, 145, 130, "REINCARNATE", canReincarnate(m));
}
} // namespace

uint16_t Canvas::readPixel(int x, int y) const {
    if (!pixels_ || x < 0 || y < 0 || x >= width_ || y >= height_) return 0;
    return pixels_[y * width_ + x];
}
void Canvas::drawPixel(int x, int y, uint16_t color) {
    if (pixels_ && x >= 0 && y >= 0 && x < width_ && y < height_) pixels_[y * width_ + x] = color;
}
void Canvas::fillRect(int x, int y, int w, int h, uint16_t color) {
    if (!pixels_ || w <= 0 || h <= 0) return;
    const int x0 = std::max(x, 0), y0 = std::max(y, 0);
    const int x1 = std::min(x + w, width_), y1 = std::min(y + h, height_);
    for (int py = y0; py < y1; ++py) for (int px = x0; px < x1; ++px) pixels_[py * width_ + px] = color;
}
void Canvas::drawRect(int x, int y, int w, int h, uint16_t color) {
    fillRect(x, y, w, 1, color); fillRect(x, y + h - 1, w, 1, color);
    fillRect(x, y, 1, h, color); fillRect(x + w - 1, y, 1, h, color);
}
void Canvas::drawLine(int x0, int y0, int x1, int y1, uint16_t color) {
    const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        drawPixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        const int e = err * 2;
        if (e >= dy) { err += dy; x0 += sx; }
        if (e <= dx) { err += dx; y0 += sy; }
    }
}
void Canvas::text(int x, int y, const char* value, uint16_t color, int scale) {
    if (!value || scale < 1 || scale > 4) return;
    for (size_t i = 0; value[i] && i < 80; ++i) {
        const unsigned ch = static_cast<unsigned char>(value[i]);
        for (int col = 0; col < 5; ++col) {
            const uint8_t glyph = font[ch * 5 + col];
            for (int bit = 0; bit < 8; ++bit) if (glyph & (1u << bit)) fillRect(x + col * scale, y + bit * scale, scale, scale, color);
        }
        x += 6 * scale;
        if (x >= width_) break;
    }
}
void Ui::render(Canvas& c, const Model& m, uint32_t now) {
    lastRenderMs_ = now;
    if (!companionInitialized_) { companionInitialized_ = true; companionActivityMs_ = now; }
    if (m.lastDiscoveryMs != lastDiscoverySeen_ || m.speedKph > 2.0f) {
        companionActivityMs_ = now;
        lastDiscoverySeen_ = m.lastDiscoveryMs;
    }
    if (petActive_ && static_cast<uint32_t>(now - petStartedMs_) >= 400u) petActive_ = false;
    const bool sleeping = static_cast<uint32_t>(now - companionActivityMs_) >= 90000u;
    chrome(c, m, page_);
    switch (page_) {
        case Page::Survey: survey(c, m, now); break;
        case Page::Avatar: avatar(c, m, now, sleeping, petActive_, static_cast<uint32_t>(now - petStartedMs_)); break;
        case Page::Journal: journal(c, m); break;
        case Page::Settings: settings(c, m); break;
    }
    if (rebirthConfirmation_) rebirth(c, m);
    if (achievementsVisible_) achievements(c, m);
}
Action Ui::touch(int x, int y, const Model& m) {
    if (x < 0 || y < 0 || x >= Width || y >= Height) return Action::None;
    if (achievementsVisible_) { achievementsVisible_ = false; return Action::None; }
    if (rebirthConfirmation_) {
        if (y >= 145 && y < 177) {
            if (x >= 22 && x < 152) rebirthConfirmation_ = false;
            else if (x >= 168 && x < 298 && canReincarnate(m)) {
                rebirthConfirmation_ = false;
                return Action::Reincarnate;
            }
        }
        return Action::None;
    }
    if (y >= NavY) { setPage(static_cast<Page>(x / 80)); return Action::None; }
    switch (page_) {
        case Page::Survey:
            if (x >= 240 && x < 312 && y >= 159 && y < 191 && !m.uploadBusy) return Action::PauseResume;
            break;
        case Page::Avatar:
            if (x >= 88 && x < 232 && y >= 64 && y < 149) {
                petActive_ = true; petStartedMs_ = lastRenderMs_; companionActivityMs_ = lastRenderMs_;
                break;
            }
            if (y >= 163 && y < 195) {
                if (x >= 8 && x < 104) achievementsVisible_ = true;
                else if (x >= 112 && x < 208 && canChangeCosmetic(m)) return Action::NextCosmetic;
                else if (x >= 216 && x < 312 && canReincarnate(m)) rebirthConfirmation_ = true;
            }
            break;
        case Page::Journal:
            if (y >= 163 && y < 195 && x >= 8 && x < 312 && m.storageReady && !m.uploadBusy) {
                if (x < 156) return Action::Export;
                if (x >= 164 && !m.uploadBusy) return Action::Sync;
            }
            break;
        case Page::Settings:
            if (y >= 163 && y < 195 && x >= 8 && x < 312) {
                if (x < 156 && !m.uploadBusy) return Action::PauseResume;
                if (x >= 164 && !m.uploadBusy) return Action::Sync;
            }
            break;
    }
    return Action::None;
}
} // namespace warhog::ui
