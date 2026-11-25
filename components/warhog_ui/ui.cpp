#include "warhog/ui.hpp"
#include "ui_theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace warhog::ui {
namespace {
#include "donor/glcdfont.h"
using namespace theme;
constexpr int NavY = 204, ActionY = 164;
const char* const Tabs[] = {"RECON", "WARHOG", "AAR LOG", "COMMS"};
const char* const Cosmetics[] = {"CLASSIC", "ROSE", "ICE", "GOLD", "FEDORA", "HYPE", "STAR CROWN", "ASCENDED"};
struct Rect {
    int x, y, w, h;
    bool contains(int px, int py) const { return px >= x && px < x+w && py >= y && py < y+h; }
};
constexpr Rect Pause{232, ActionY, 80, 32};
constexpr Rect Left{8, ActionY, 148, 32}, Right{164, ActionY, 148, 32};
constexpr Rect Record{8, ActionY, 96, 32}, Look{112, ActionY, 96, 32}, Rebirth{216, ActionY, 96, 32};
constexpr Rect CancelTour{8, 196, 148, 40}, ConfirmTour{164, 196, 148, 40};
bool working(const Model& m) {
    return m.commandPending || m.uploadBusy || m.activity == Activity::Exporting ||
           m.activity == Activity::Synchronizing || m.activity == Activity::Saving;
}
void textRight(Canvas& c, int right, int y, const char* s, uint16_t col) {
    c.text(right - static_cast<int>(std::strlen(s)) * 6, y, s, col);
}
void boundedText(Canvas& c, int x, int y, const char* s, size_t capacity,
                 int maxChars, uint16_t color) {
    char line[64]{};
    const int limit = std::min(maxChars, 63);
    int count = 0;
    while (count < limit && count < static_cast<int>(capacity) && s[count]) {
        const auto ch = static_cast<unsigned char>(s[count]);
        line[count] = ch >= 32 && ch < 127 ? s[count] : '?';
        ++count;
    }
    if (count == limit && count < static_cast<int>(capacity) && s[count] && count > 2) {
        line[count-1] = '.'; line[count-2] = '.';
    }
    c.text(x, y, line, color);
}
// Double-size glyphs with a one-pixel letter gap fit the wide touch controls.
int largeAdvance(char ch) { return ch == ' ' ? 5 : 11; }
int largeWidth(const char* label) {
    int width = 0;
    for (; *label; ++label) width += largeAdvance(*label);
    return width;
}
void largeLabel(Canvas& c, int x, int y, const char* label, uint16_t color) {
    for (; *label; ++label) {
        if (*label != ' ') {
            const char glyph[] = {*label, 0};
            c.text(x, y, glyph, color, 2);
        }
        x += largeAdvance(*label);
    }
}
void button(Canvas& c, Rect r, const char* label, bool enabled = true, bool primary = false) {
    theme::drawButton(c, r.x, r.y, r.w, r.h, label, enabled, primary);
}
void buttonSurface(Canvas& c, Rect r, bool enabled, bool primary) {
    const auto& colors = c.palette();
    c.fillRect(r.x, r.y, r.w, r.h, !enabled ? colors.background : primary ? colors.accent : colors.panel);
    if (!enabled) {
        // Broken edges remain distinguishable from an enabled button in grayscale.
        for (int dx = 0; dx < r.w; dx += 8) {
            const int dash = std::min(4, r.w - dx);
            c.fillRect(r.x + dx, r.y, dash, 1, colors.edge);
            c.fillRect(r.x + dx, r.y + r.h - 1, dash, 1, colors.edge);
        }
    } else if (!primary) {
        c.drawRect(r.x, r.y, r.w, r.h, colors.edge);
    }
}
void companionButton(Canvas& c, Rect r, const char* label, const char* detail, bool enabled) {
    const auto& colors = c.palette();
    buttonSurface(c, r, enabled, false);
    largeLabel(c, r.x + (r.w-largeWidth(label))/2, r.y+3, label, enabled ? colors.text : colors.muted);
    c.text(r.x + (r.w-int(std::strlen(detail))*6)/2, r.y+21, detail, colors.muted);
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
void number(char* out, size_t size, uint64_t n) {
    std::snprintf(out, size, "%llu", static_cast<unsigned long long>(n));
}
void topRail(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    c.clear();
    c.text(8, 5, "SGT.WARHOG", colors.muted);
    c.drawRect(128, 4, 18, 9, colors.muted);
    c.fillRect(146, 6, 2, 5, colors.muted);
    char level[8] = "--";
    const int percent = m.batteryPercent;
    if (percent >= 0 && percent <= 100) {
        c.fillRect(130, 6, (14 * percent + 50) / 100, 5, colors.muted);
        std::snprintf(level, sizeof(level), "~%d%%", percent);
    }
    c.text(152, 5, level, colors.muted);
    char clock[32];
    const char* source = !m.timeValid ? "UTC" : m.timeFromGps ? "GPS UTC" : "NTP UTC";
    std::snprintf(clock, sizeof(clock), "%.5s %s", m.timeValid ? m.time : "--:--", source);
    textRight(c, 312, 5, clock, colors.muted);
}
void chrome(Canvas& c, const Model& m, Page page) {
    const auto& colors = c.palette();
    theme::drawHeading(c, Tabs[static_cast<unsigned>(page)]);
    if (page == Page::Avatar) {
        char tour[20] = "TOUR --";
        if (m.journalCountsValid)
            std::snprintf(tour, sizeof(tour), "TOUR %u", unsigned(m.reincarnations) + 1);
        textRight(c, 312, 30, tour, colors.secondary);
    } else {
        textRight(c, 312, 30, activityLabel(m), colors.secondary);
    }
    c.fillRect(0, NavY, Width, Height - NavY, colors.panel);
    for (int i=0; i<4; ++i) {
        const int x = i * 80;
        const bool selected = static_cast<int>(page) == i;
        if (selected) c.fillRect(x + 6, NavY, 68, 3, colors.accent);
        largeLabel(c, x + (80-largeWidth(Tabs[i]))/2, 216, Tabs[i], selected ? colors.accent : colors.muted);
    }
}
void notice(Canvas& c, const Model& m, const char* fallback) {
    const char* value = m.noticeVisible ? m.status : fallback;
    size_t capacity = m.noticeVisible ? sizeof(m.status) : std::strlen(fallback)+1;
    if (m.activity == Activity::Synchronizing || m.uploadBusy) {
        value = m.uploadStatus; capacity = sizeof(m.uploadStatus);
    }
    boundedText(c, 8, 151, value, capacity, 50, m.noticeVisible ? c.palette().accent : c.palette().secondary);
}
void survey(Canvas& c, const Model& m, uint32_t now) {
    const auto& colors = c.palette();
    char line[64];
    const bool countsReady = m.journalCountsValid;
    c.fillRect(8, 52, 156, 69, colors.panel);
    c.text(15, 56, "NETWORKS ON FILE", colors.secondary);
    number(line, sizeof(line), uint64_t(m.networks24) + m.networks5);
    c.text(15, 68, countsReady ? line : "--", countsReady ? colors.accent : colors.muted,
           countsReady && std::strlen(line) > 7 ? 2 : 3);
    c.text(15, 93, "2.4 GHz", colors.secondary);
    c.text(92, 93, "5 GHz", colors.secondary);
    const bool compactBands = countsReady && std::max(m.networks24,m.networks5) >= 100000;
    number(line, sizeof(line), m.networks24);
    c.text(15, 103, countsReady ? line : "--", colors.text, compactBands ? 1 : 2);
    number(line, sizeof(line), m.networks5);
    c.text(92, 103, countsReady ? line : "--", colors.text, compactBands ? 1 : 2);
    const bool discovery = m.lastDiscoveryMs && static_cast<uint32_t>(now-m.lastDiscoveryMs) < 1300;
    drawPig(c, 188, 69, now, discovery ? 2 : m.scanning ? 3 : 0, true, m.scanning,
            countsReady ? m.selectedCosmetic : 0, m.reducedMotion);
    if (m.lastSeen) {
        c.text(8, 127, m.lastSaved ? "LAST RX / SAVED" : m.lastUnchanged ? "LAST RX / UNCHANGED" : "LAST RX / NOT SAVED", colors.secondary);
        boundedText(c, 8, 139, m.lastSsid, sizeof(m.lastSsid), 32, colors.text);
        std::snprintf(line, sizeof(line), "CH %u  %d dBm", unsigned(m.lastChannel), int(m.lastRssi));
        textRight(c, 312, 139, line, colors.secondary);
    } else {
        c.text(8, 127, "LAST RX", colors.secondary);
        c.text(8, 139, "NO NETWORK RECEIVED YET");
    }
    const char* state = m.activity == Activity::RadioError ? "RADIO / SURVEY OWNER UNAVAILABLE" :
        m.activity == Activity::Exporting ? "EXPORTING CSV / SURVEY HELD" :
        m.activity == Activity::Saving ? "SAVING CHANGES / SURVEY HELD" :
        m.activity == Activity::Starting && m.journalCountsValid ? "STARTING RADIO" :
        !m.ownerReady || m.activity == Activity::Starting ? "LOADING JOURNAL / PLEASE WAIT" :
        !m.storageReady ? m.storageStatus : !m.radioReady ? "RADIO UNAVAILABLE" :
        m.activity == Activity::Retrying ? "SCAN FAILED / RETRYING" :
        m.commandPending ? "COMMAND PENDING" :
        m.activity == Activity::Paused ? "SURVEY PAUSED BY YOU" :
        m.ledgerFull ? "CAPTURE CONTINUES / XP LEDGER FULL" : "PASSIVE SURVEY / RECORDING TO SD";
    notice(c, m, state);
    c.fillRect(8, ActionY, 216, 32, colors.panel);
    c.fillRect(133, ActionY+5, 1, 22, colors.edge);
    c.text(14, 169, "GPS FIX", colors.secondary);
    c.text(140, 169, "CHANNEL", colors.secondary);
    if (m.gpsFresh) {
        char accuracy[12];
        if (m.accuracyM < 1.0f) std::snprintf(accuracy, sizeof(accuracy), "<1m");
        else std::snprintf(accuracy, sizeof(accuracy), "%.0fm", double(m.accuracyM));
        std::snprintf(line, sizeof(line), "%s %u SAT %s%s", fixLabel(m), unsigned(m.satellites),
                      m.accuracyEstimated ? "~" : "", accuracy);
        boundedText(c, 14, 183, line, sizeof(line), 19, colors.text);
    } else c.text(14, 183, "NO FIX");
    if (m.activity == Activity::Surveying && m.scanning && m.scanChannel && m.channelCount) {
        std::snprintf(line, sizeof(line), "%u  (%u/%u)", unsigned(m.scanChannel), unsigned(m.channelIndex), unsigned(m.channelCount));
        c.text(140, 183, line);
    } else c.text(140, 183, "--");
    button(c, Pause, m.activity == Activity::Paused ? "RESUME" : "PAUSE",
           actionAvailable(Action::PauseResume,m), m.activity == Activity::Paused);
}
unsigned earnedCount(const Model& m) {
    unsigned earned = 0;
    for (uint64_t bits = m.achievements & 0x1FFFu; bits; bits >>= 1u) earned += unsigned(bits & 1u);
    return earned;
}
void avatar(Canvas& c, const Model& m, uint32_t now, bool sleeping, bool reacting, uint32_t age) {
    const auto& colors = c.palette();
    char line[48];
    const bool discovery = m.lastDiscoveryMs && static_cast<uint32_t>(now-m.lastDiscoveryMs) < 1300;
    const float t = std::min<uint32_t>(age,400u)/400.0f;
    const int hop = !m.reducedMotion && reacting ? int(4.0f*t*(1.0f-t)*8.0f) : 0;
    drawPig(c, 30, 77-hop, now, sleeping ? 4 : reacting || discovery ? 2 : 1,
            true, !sleeping && m.speedKph>2.0f, m.journalCountsValid ? m.selectedCosmetic : 0, m.reducedMotion);
    c.fillRect(168, 52, 144, 92, colors.panel);
    if (m.journalCountsValid) boundedText(c, 176, 60, m.title, sizeof(m.title), 21, colors.secondary);
    else c.text(176, 60, "RANK UNAVAILABLE", colors.secondary);
    c.text(176, 90, "LEVEL", colors.secondary);
    std::snprintf(line, sizeof(line), "%u", unsigned(m.level));
    c.text(212, 77, m.journalCountsValid ? line : "--", m.journalCountsValid ? colors.accent : colors.muted, 3);
    const unsigned percent = std::min<unsigned>(m.levelPercent, 100);
    c.drawRect(175, 109, 130, 6, colors.edge);
    if (m.journalCountsValid) c.fillRect(176, 110, 128*percent/100, 4, colors.accent);
    c.text(176, 124, m.journalCountsValid && m.level >= 100 ? "MAX LEVEL" : "LEVEL PROGRESS", colors.secondary);
    std::snprintf(line, sizeof(line), "%u%%", percent);
    textRight(c, 304, 124, m.journalCountsValid ? line : "--", colors.text);
    const char* caption = sleeping ? "RESTING / TAP WARHOG TO WAKE" :
        reacting ? "MORALE UP. SKILLS UNCHANGED." : "TAP WARHOG / MY RANK EXCEEDS MY ANTENNA.";
    notice(c, m, !m.storageReady ? m.storageStatus : working(m) ? "WORK IN PROGRESS / PLEASE WAIT" : caption);
    std::snprintf(line, sizeof(line), "%u/13 EARNED", earnedCount(m));
    companionButton(c, Record, "RECORD", m.journalCountsValid ? line : "UNAVAILABLE", true);
    companionButton(c, Look, "RESTYLE", m.journalCountsValid ? Cosmetics[std::min<unsigned>(m.selectedCosmetic,7)] : "--",
                    actionAvailable(Action::NextCosmetic,m));
    const char* rebirthDetail = !m.storageReady ? "SD REQUIRED" : m.level < 100 ? "AT LEVEL 100" : "NEXT TOUR";
    companionButton(c, Rebirth, "REBIRTH", rebirthDetail, actionAvailable(Action::Reincarnate,m));
}
void metric(Canvas& c, Rect tile, const char* title, uint32_t value, int maxScale, bool valid) {
    const auto& colors = c.palette();
    c.fillRect(tile.x, tile.y, tile.w, tile.h, colors.panel);
    c.text(tile.x+6, tile.y+4, title, colors.secondary);
    char digits[16];
    number(digits, sizeof(digits), value);
    const char* label = valid ? digits : "--";
    const int scale = std::min(maxScale, (tile.w-12) / (6*static_cast<int>(std::strlen(label))));
    c.text(tile.x+6, tile.y+tile.h-4-7*scale, label, valid ? colors.text : colors.secondary, scale);
}
void journal(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    metric(c,{8,52,148,41},"OBSERVATIONS",m.observations,3,m.journalCountsValid);
    metric(c,{164,52,148,41},"MAPPED NETWORKS",m.geotagged,3,m.journalCountsValid);
    c.text(8,99,"UPLOAD FILES",colors.secondary);
    metric(c,{8,110,77,34},"READY",m.queuedFiles,2,m.receiptCountsValid);
    metric(c,{85,110,77,34},"PROCESSING",m.processingFiles,2,m.receiptCountsValid);
    metric(c,{162,110,77,34},"REVIEW",m.reviewFiles,2,m.receiptCountsValid);
    metric(c,{239,110,73,34},"PROCESSED",m.uploadedFiles,2,m.receiptCountsValid);
    notice(c,m,!m.storageReady ? m.storageStatus : m.uploadStatus);
    button(c,Left,"EXPORT CSV",actionAvailable(Action::Export,m));
    button(c,Right,m.wigleConfigured ? "SYNC WIGLE" : "SYNC NOW",actionAvailable(Action::Sync,m),true);
}
// Pixel masks for the three services, drawn at native size.
constexpr uint16_t WifiIcon[] = {
    0x000,0x0F0,0x3FC,0x606,0x801,0x0F0,0x198,0x204,0x000,0x060,0x060,0x000
};
constexpr uint16_t KeyIcon[] = {
    0x000,0x380,0x6C0,0x440,0x440,0x6C0,0x3E0,0x030,0x019,0x00F,0x006,0x000
};
constexpr uint16_t PinIcon[] = {
    0x1F8,0x30C,0x606,0x666,0x666,0x606,0x30C,0x198,0x0F0,0x060,0x060,0x000
};
void commsRow(Canvas& c, int y, const char* title, const char* value, const uint16_t (&icon)[12]) {
    const auto& colors = c.palette();
    for (int row=0; row<12; ++row) {
        for (int col=0; col<12; ++col) {
            if (icon[row] & (0x800u >> col)) c.drawPixel(16+col,y+9+row,colors.secondary);
        }
    }
    c.text(38,y+12,title,colors.secondary);
    largeLabel(c,122,y+8,value,colors.text);
}
void settings(Canvas& c, const Model& m) {
    c.fillRect(8,52,304,92,c.palette().panel);
    commsRow(c,52,"WI-FI",m.wifiConnected ? "CONNECTED" : m.wifiConfigured ? "SAVED / OFFLINE" : "NO PROFILE",WifiIcon);
    commsRow(c,83,"WIGLE",m.wigleConfigured ? "KEY SAVED" : "NO API KEY",KeyIcon);
    char gps[40];
    if (m.gpsFresh) std::snprintf(gps,sizeof(gps),"%s / %u SAT",fixLabel(m),unsigned(m.satellites));
    else std::snprintf(gps,sizeof(gps),"WAITING FOR FIX");
    commsRow(c,114,"GPS",gps,PinIcon);
    const bool setupFault = std::strcmp(m.setupStatus,"GPS / NTP AUTO TIME SYNC") != 0 &&
                            std::strcmp(m.setupStatus,"GPS TRANSPORT READY") != 0;
    notice(c,m,setupFault ? m.setupStatus : m.uploadStatus);
    button(c,Left,"EDIT SETTINGS",actionAvailable(Action::Configure,m),true);
    button(c,Right,"SYNC NOW",actionAvailable(Action::Sync,m));
}
void achievements(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    static const char* const names[]={"FIRST CONTACT","TEN ON FILE","CENTURION","1K FIELD NOTES","5K PAPER TRAIL","5 GHZ SCOUT","DUAL BAND","MAP DETAIL","FUSED FIX","HIDDEN SSID","WPA3 SPOTTER","LEVEL 100","RE-ENLISTED"};
    theme::drawHeading(c,"SERVICE RECORD");
    char total[20] = "UNAVAILABLE";
    if (m.journalCountsValid) std::snprintf(total,sizeof(total),"%u/13 EARNED",earnedCount(m));
    textRight(c,312,30,total,colors.secondary);
    for (unsigned i=0;i<13;++i) {
        const bool earned=m.journalCountsValid && (m.achievements&(uint64_t{1}<<i));
        const int x=8+(i/7)*156,y=54+(i%7)*21;
        if (earned) {
            c.drawLine(x+5,y+9,x+7,y+11,colors.accent);
            c.drawLine(x+7,y+11,x+12,y+6,colors.accent);
        } else if (m.journalCountsValid) c.fillRect(x+6,y+8,7,1,colors.edge);
        c.text(x+20,y+5,names[i],earned ? colors.text : colors.muted);
    }
    button(c,{8,196,304,40},"BACK TO WARHOG");
}
void rebirth(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    theme::drawHeading(c,"RE-ENLIST?");
    c.fillRect(8,52,304,122,colors.panel);
    c.text(20,66,"NEXT TOUR",colors.secondary);
    c.text(20,84,"RETURN TO LEVEL 1",colors.text,2);
    c.text(20,117,"NETWORKS AND ACHIEVEMENTS STAY.",colors.secondary);
    c.text(20,133,"UNLOCKED LOOKS STAY AVAILABLE.",colors.secondary);
    button(c,CancelTour,"CANCEL",true,true);
    button(c,ConfirmTour,"REINCARNATE",actionAvailable(Action::Reincarnate,m));
}
} // namespace

void theme::drawHeading(Canvas& c, const char* title) {
    c.text(8,26,title,c.palette().text,2);
}

void theme::drawButton(Canvas& c, int x, int y, int w, int h, const char* label,
                       bool enabled, bool primary, bool compact) {
    const auto& colors = c.palette();
    buttonSurface(c,{x,y,w,h},enabled,primary);
    const uint16_t ink = !enabled ? colors.muted : primary ? colors.onAccent : colors.text;
    const int width = largeWidth(label);
    if (!compact && w >= 80 && h >= 24 && width <= w-10) {
        largeLabel(c, x + (w - width)/2, y + (h - 14)/2, label, ink);
        return;
    }
    c.text(x + (w - int(std::strlen(label))*6)/2, y + (h - 8)/2, label, ink);
}

bool actionAvailable(Action action, const Model& m) {
    if (working(m)) return false;
    if (action==Action::Configure) return true;
    if (!m.ownerReady) return false;
    switch (action) {
        case Action::PauseResume: return m.radioReady;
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
    lastRenderMs_=now;
    if (!companionInitialized_) { companionInitialized_=true; companionActivityMs_=now; }
    if (m.lastDiscoveryMs!=lastDiscoverySeen_ || m.speedKph>2.0f) {
        companionActivityMs_=now; lastDiscoverySeen_=m.lastDiscoveryMs;
    }
    if (petActive_ && static_cast<uint32_t>(now-petStartedMs_)>=400u) petActive_=false;
    const bool sleeping=static_cast<uint32_t>(now-companionActivityMs_)>=90000u;
    topRail(c,m);
    if (rebirthConfirmation_) { rebirth(c,m); return; }
    if (achievementsVisible_) { achievements(c,m); return; }
    chrome(c,m,page_);
    switch (page_) {
        case Page::Survey: survey(c,m,now); break;
        case Page::Avatar: avatar(c,m,now,sleeping,petActive_,static_cast<uint32_t>(now-petStartedMs_)); break;
        case Page::Journal: journal(c,m); break;
        case Page::Settings: settings(c,m); break;
    }
}
Action Ui::touch(int x, int y, const Model& m) {
    if (x<0 || y<0 || x>=Width || y>=Height) return Action::None;
    if (achievementsVisible_) { achievementsVisible_=false; return Action::None; }
    if (rebirthConfirmation_) {
        if (CancelTour.contains(x,y)) rebirthConfirmation_=false;
        else if (ConfirmTour.contains(x,y) && actionAvailable(Action::Reincarnate,m)) {
            rebirthConfirmation_=false; return Action::Reincarnate;
        }
        return Action::None;
    }
    if (y>=NavY) { setPage(static_cast<Page>(x/80)); return Action::None; }
    switch (page_) {
        case Page::Survey:
            if (Pause.contains(x,y) && actionAvailable(Action::PauseResume,m)) return Action::PauseResume;
            break;
        case Page::Avatar:
            if (Rect{8,50,152,96}.contains(x,y)) {
                petActive_=true; petStartedMs_=lastRenderMs_; companionActivityMs_=lastRenderMs_;
            } else if (Record.contains(x,y)) achievementsVisible_=true;
            else if (Look.contains(x,y) && actionAvailable(Action::NextCosmetic,m)) return Action::NextCosmetic;
            else if (Rebirth.contains(x,y) && actionAvailable(Action::Reincarnate,m)) rebirthConfirmation_=true;
            break;
        case Page::Journal:
            if (Left.contains(x,y) && actionAvailable(Action::Export,m)) return Action::Export;
            if (Right.contains(x,y) && actionAvailable(Action::Sync,m)) return Action::Sync;
            break;
        case Page::Settings:
            if (Left.contains(x,y) && actionAvailable(Action::Configure,m)) return Action::Configure;
            if (Right.contains(x,y) && actionAvailable(Action::Sync,m)) return Action::Sync;
            break;
    }
    return Action::None;
}
} // namespace warhog::ui
