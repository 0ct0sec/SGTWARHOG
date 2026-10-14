#include "warhog/ui.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace warhog::ui {
namespace {
#include "donor/glcdfont.h"
constexpr uint16_t Dim = 0x7805, Soft = 0xC109, Panel = 0x2001;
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
bool working(const Model& m) {
    return m.commandPending || m.uploadBusy || m.activity == Activity::Exporting ||
           m.activity == Activity::Synchronizing || m.activity == Activity::Saving;
}
void textRight(Canvas& c, int right, int y, const char* s, uint16_t col = Pink, int scale = 1) {
    c.text(right - static_cast<int>(std::strlen(s)) * 6 * scale, y, s, col, scale);
}
void boundedText(Canvas& c, int x, int y, const char* s, size_t capacity,
                 int maxChars, uint16_t color = Pink, int scale = 1) {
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
    c.text(x, y, line, color, scale);
}
void button(Canvas& c, Rect r, const char* label, bool enabled = true, bool primary = false) {
    c.fillRect(r.x, r.y, r.w, r.h, enabled && primary ? Pink : Panel);
    if (!primary || !enabled) c.drawRect(r.x, r.y, r.w, r.h, enabled ? Soft : Dim);
    c.text(r.x + (r.w - static_cast<int>(std::strlen(label))*6)/2, r.y + (r.h-8)/2,
           label, !enabled ? Soft : primary ? Black : Pink);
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
void badge(Canvas& c, const char* label) {
    c.fillRect(216, 25, 96, 20, Panel);
    c.text(216 + (96-static_cast<int>(std::strlen(label))*6)/2, 31, label);
}
void number(char* out, size_t size, uint64_t n) {
    std::snprintf(out, size, "%llu", static_cast<unsigned long long>(n));
}
void chrome(Canvas& c, const Model& m, Page page) {
    c.clear();
    c.fillRect(0, 0, Width, 17, Pink);
    c.text(8, 5, "SGT.WARHOG", Black);
    char clock[32];
    const char* source = !m.timeValid ? "UTC" : m.timeFromGps ? "GPS UTC" : "NTP UTC";
    if (m.batteryPercent >= 0)
        std::snprintf(clock, sizeof(clock), "%d%%  %.5s %s", m.batteryPercent, m.timeValid ? m.time : "--:--", source);
    else std::snprintf(clock, sizeof(clock), "%.5s %s", m.timeValid ? m.time : "--:--", source);
    textRight(c, 312, 5, clock, Black);
    c.text(8, 27, Tabs[static_cast<unsigned>(page)], Pink, 2);
    badge(c, activityLabel(m));
    for (int i=0; i<4; ++i) {
        const bool selected = static_cast<int>(page) == i;
        c.fillRect(i*80, NavY, 80, 36, selected ? Panel : Black);
        c.fillRect(i*80+8, NavY, 64, selected ? 3 : 1, selected ? Pink : Dim);
        char n[4]; std::snprintf(n, sizeof(n), "%02d", i+1);
        c.text(i*80+8, 212, n, selected ? Pink : Dim);
        c.text(i*80+8, 226, Tabs[i], selected ? Pink : Soft);
    }
}
void notice(Canvas& c, const Model& m, const char* fallback, uint16_t color = Soft) {
    const char* value = m.noticeVisible ? m.status : fallback;
    size_t capacity = m.noticeVisible ? sizeof(m.status) : std::strlen(fallback)+1;
    if (m.activity == Activity::Synchronizing || m.uploadBusy) {
        value = m.uploadStatus; capacity = sizeof(m.uploadStatus);
    }
    boundedText(c, 8, 151, value, capacity, 50, m.noticeVisible ? Pink : color);
}
void survey(Canvas& c, const Model& m, uint32_t now) {
    char line[64];
    number(line, sizeof(line), uint64_t(m.networks24) + m.networks5);
    c.text(8, 55, line, Pink, std::strlen(line) > 6 ? 2 : 3);
    c.text(8, 83, "NETWORKS ON FILE", Soft);
    c.text(8, 100, "2.4 GHZ", Soft);
    number(line, sizeof(line), m.networks24); textRight(c, 158, 100, line);
    c.text(8, 113, "5 GHZ", Soft);
    number(line, sizeof(line), m.networks5); textRight(c, 158, 113, line);
    const bool discovery = m.lastDiscoveryMs && static_cast<uint32_t>(now-m.lastDiscoveryMs) < 1300;
    drawPig(c, 188, 65, now, discovery ? 2 : m.scanning ? 3 : 0, true, m.scanning,
            m.selectedCosmetic, m.reducedMotion);
    c.text(8, 127, m.lastSeen ? (m.lastSaved ? "LAST RX / SAVED" : m.lastUnchanged ? "LAST RX / UNCHANGED" : "LAST RX / NOT SAVED") : "WAITING FOR FIRST RX", Soft);
    boundedText(c, 8, 139, m.lastSsid, sizeof(m.lastSsid), m.lastSeen ? 30 : 50);
    if (m.lastSeen) {
        std::snprintf(line, sizeof(line), "%u / %dDBM", unsigned(m.lastChannel), int(m.lastRssi));
        textRight(c, 312, 139, line, Soft);
    }
    const char* state = m.activity == Activity::RadioError ? "RADIO / SURVEY OWNER UNAVAILABLE" :
        m.activity == Activity::Exporting ? "EXPORTING CSV / SURVEY HELD" :
        m.activity == Activity::Saving ? "SAVING CHANGES / SURVEY HELD" :
        !m.ownerReady ? "LOADING JOURNAL / PLEASE WAIT" :
        !m.storageReady ? m.storageStatus : !m.radioReady ? "RADIO UNAVAILABLE" :
        m.activity == Activity::Retrying ? "SCAN FAILED / RETRYING" :
        m.activity == Activity::Paused ? "SURVEY PAUSED BY YOU" :
        m.ledgerFull ? "CAPTURE CONTINUES / XP LEDGER FULL" : "PASSIVE SURVEY / RECORDING TO SD";
    notice(c, m, state);
    if (m.gpsFresh)
        std::snprintf(line, sizeof(line), "%s %u SAT / %.0fM", fixLabel(m), unsigned(m.satellites), double(m.accuracyM));
    else std::snprintf(line, sizeof(line), "GPS / WAITING FOR FIX");
    boundedText(c, 8, 170, line, sizeof(line), 36, Soft);
    if (m.scanning && m.scanChannel)
        std::snprintf(line, sizeof(line), "CH %u  /  %u OF %u", unsigned(m.scanChannel), unsigned(m.channelIndex), unsigned(m.channelCount));
    else std::snprintf(line, sizeof(line), "%s", working(m) ? "SURVEY HELD FOR WORK" : "AUTOMATIC 2.4 + 5 GHZ");
    boundedText(c, 8, 185, line, sizeof(line), 36, Soft);
    button(c, Pause, working(m) ? "WORKING" : m.activity == Activity::Paused ? "RESUME" : "PAUSE",
           actionAvailable(Action::PauseResume,m));
}
void avatar(Canvas& c, const Model& m, uint32_t now, bool sleeping, bool reacting, uint32_t age) {
    char line[48]; std::snprintf(line, sizeof(line), "TOUR %u", unsigned(m.reincarnations)+1);
    badge(c, line);
    const bool discovery = m.lastDiscoveryMs && static_cast<uint32_t>(now-m.lastDiscoveryMs) < 1300;
    const float t = std::min<uint32_t>(age,400u)/400.0f;
    const int hop = !m.reducedMotion && reacting ? int(4.0f*t*(1.0f-t)*8.0f) : 0;
    drawPig(c, 30, 77-hop, now, sleeping ? 4 : reacting || discovery ? 2 : 1,
            true, !sleeping && m.speedKph>2.0f, m.selectedCosmetic, m.reducedMotion);
    c.fillRect(8, 145, 152, 1, Dim);
    boundedText(c, 178, 58, m.title, sizeof(m.title), 22, Soft);
    std::snprintf(line, sizeof(line), "%03u", unsigned(m.level));
    c.text(178, 76, line, Pink, 3); c.text(238, 91, "LEVEL", Soft);
    c.fillRect(178, 108, 134, 5, Dim);
    c.fillRect(178, 108, 134*std::min<unsigned>(m.levelPercent,100)/100, 5, Pink);
    std::snprintf(line, sizeof(line), "%u%% TO NEXT RANK", unsigned(std::min<uint8_t>(m.levelPercent,100)));
    c.text(178, 122, m.level>=100 ? "MAX RANK / REBIRTH" : line, Soft);
    const char* caption = sleeping ? "RESTING / TAP WARHOG TO WAKE" :
        reacting ? "MORALE UP. SKILLS UNCHANGED." : "TAP WARHOG / MY RANK EXCEEDS MY ANTENNA.";
    notice(c, m, !m.storageReady ? m.storageStatus : working(m) ? "WORK IN PROGRESS / PLEASE WAIT" : caption);
    unsigned earned=0;
    for (uint64_t bits=m.achievements & 0x1FFFu; bits; bits>>=1u) earned+=unsigned(bits&1u);
    std::snprintf(line, sizeof(line), "RECORD %u/13", earned);
    button(c, Record, line);
    button(c, Look, Cosmetics[std::min<unsigned>(m.selectedCosmetic,7)], actionAvailable(Action::NextCosmetic,m));
    button(c, Rebirth, m.level<100 ? "LV100 REBIRTH" : !m.storageReady ? "SD REQUIRED" : "REBIRTH", actionAvailable(Action::Reincarnate,m));
}
void metric(Canvas& c, int x, int y, const char* title, uint32_t value, bool valid=true) {
    c.fillRect(x, y, 96, 40, Panel);
    c.text(x+6, y+5, title, Soft);
    char s[16]; number(s,sizeof(s),value);
    c.text(x+6, y+19, valid ? s : "--", Pink, valid && value>999999 ? 1 : 2);
}
void journal(Canvas& c, const Model& m) {
    metric(c,8,54,"OBSERVATIONS",m.observations);
    metric(c,112,54,"MAPPED NETS",m.geotagged);
    metric(c,216,54,"READY FILES",m.queuedFiles,m.receiptCountsValid);
    metric(c,8,99,"PROCESSING",m.processingFiles,m.receiptCountsValid);
    metric(c,112,99,"CHECK FILES",m.reviewFiles,m.receiptCountsValid);
    metric(c,216,99,"PROCESSED",m.uploadedFiles,m.receiptCountsValid);
    notice(c,m,!m.storageReady ? m.storageStatus : m.uploadStatus);
    button(c,Left,"EXPORT CSV",actionAvailable(Action::Export,m));
    button(c,Right,working(m) ? "WORKING..." : m.wigleConfigured ? "SYNC WIGLE" : "SYNC NOW",actionAvailable(Action::Sync,m),true);
}
void linkRow(Canvas& c, int y, const char* title, const char* value, const char* marker) {
    c.fillRect(8,y,304,26,Panel);
    c.text(16,y+9,marker,Soft); c.text(40,y+9,title,Soft); textRight(c,304,y+9,value);
}
void settings(Canvas& c, const Model& m) {
    linkRow(c,54,"WIFI",m.wifiConnected ? "CONNECTED" : m.wifiConfigured ? "SAVED / OFFLINE" : "ADD A NETWORK","01");
    linkRow(c,84,"WIGLE",m.wigleConfigured ? "KEY SAVED" : "ADD API KEY","02");
    char gps[40];
    if (m.gpsFresh) std::snprintf(gps,sizeof(gps),"%s / %u SAT",fixLabel(m),unsigned(m.satellites));
    else std::snprintf(gps,sizeof(gps),"WAITING FOR FIX");
    linkRow(c,114,"GPS",gps,"03");
    const bool setupFault = std::strcmp(m.setupStatus,"GPS / NTP AUTO TIME SYNC") != 0 &&
                            std::strcmp(m.setupStatus,"GPS TRANSPORT READY") != 0;
    notice(c,m,setupFault ? m.setupStatus : m.uploadStatus);
    button(c,Left,"EDIT SETTINGS",actionAvailable(Action::Configure,m),true);
    button(c,Right,working(m) ? "WORKING..." : "SYNC NOW",actionAvailable(Action::Sync,m));
}
void achievements(Canvas& c, const Model& m) {
    static const char* const names[]={"FIRST CONTACT","TEN ON FILE","CENTURION","1K FIELD NOTES","5K PAPER TRAIL","5 GHZ SCOUT","DUAL BAND","MAP DETAIL","FUSED FIX","HIDDEN SSID","WPA3 SPOTTER","LEVEL 100","RE-ENLISTED"};
    c.fillRect(0,17,Width,NavY-17,Black);
    c.text(8,29,"SERVICE RECORD",Pink,2);
    c.text(8,52,"EARNED, NOT ISSUED.",Soft);
    for (unsigned i=0;i<13;++i) {
        const bool earned=m.achievements&(uint64_t{1}<<i);
        const int x=8+(i/7)*156,y=72+(i%7)*16;
        c.fillRect(x,y,8,8,earned ? Pink : Panel);
        c.text(x+14,y,names[i],earned ? Pink : Soft);
    }
    c.text(8,191,"TAP ANYWHERE TO RETURN",Soft);
}
void rebirth(Canvas& c, const Model& m) {
    c.fillRect(0,17,Width,NavY-17,Black);
    c.text(8,29,"RE-ENLIST?",Pink,2);
    c.fillRect(8,58,304,88,Panel);
    c.text(16,69,"LEVEL RETURNS TO 1.");
    c.text(16,92,"NETWORKS AND ACHIEVEMENTS STAY.",Soft);
    c.text(16,115,"UNLOCKED LOOKS STAY AVAILABLE.",Soft);
    button(c,Left,"CANCEL");
    button(c,Right,"REINCARNATE",actionAvailable(Action::Reincarnate,m),true);
}
} // namespace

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
    chrome(c,m,page_);
    switch (page_) {
        case Page::Survey: survey(c,m,now); break;
        case Page::Avatar: avatar(c,m,now,sleeping,petActive_,static_cast<uint32_t>(now-petStartedMs_)); break;
        case Page::Journal: journal(c,m); break;
        case Page::Settings: settings(c,m); break;
    }
    if (rebirthConfirmation_) rebirth(c,m);
    if (achievementsVisible_) achievements(c,m);
}
Action Ui::touch(int x, int y, const Model& m) {
    if (x<0 || y<0 || x>=Width || y>=Height) return Action::None;
    if (achievementsVisible_) { achievementsVisible_=false; return Action::None; }
    if (rebirthConfirmation_) {
        if (Left.contains(x,y)) rebirthConfirmation_=false;
        else if (Right.contains(x,y) && actionAvailable(Action::Reincarnate,m)) {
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
