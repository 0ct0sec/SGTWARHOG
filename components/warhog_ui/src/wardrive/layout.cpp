#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <cstdio>
#include <cstring>

namespace warhog::ui::wardrive {
using namespace theme;

namespace {
const char* const Tabs[TabCount] = {"RECON", "WARHOG", "AAR LOG", "COMMS"};

constexpr int ActivityWidth = 112;
void surveyActivity(Canvas& c, const Model& m, int x) {
    const auto& p = c.palette();
    auto mark = ActivityMark::Idle;
    const char* heading = m.commandPending ? "COMMAND PENDING" : "SURVEY";
    const char* activity = "STARTING";
    switch (m.uploadBusy ? Activity::Synchronizing : m.activity) {
        case Activity::Surveying:
            if (surveyScanning(m)) {
                activity = "SCANNING";
                mark = ActivityMark::Running;
            } else activity = "WAITING";
            break;
        case Activity::Paused:
            activity = "PAUSED";
            mark = ActivityMark::Paused;
            break;
        case Activity::Exporting:
        case Activity::Synchronizing:
        case Activity::Saving:
            heading = "SURVEY HELD";
            activity = m.uploadBusy ? "SYNCING" : activityLabel(m);
            mark = ActivityMark::Paused;
            break;
        case Activity::RadioError:
            if (m.ownerReady && !m.commandPending) heading = "RADIO FAULT";
            activity = "STOPPED";
            break;
        case Activity::Retrying: activity = "RETRYING"; break;
        case Activity::Starting: break;
    }
    c.fillRect(x, 19, ActivityWidth, 29, p.panel);
    drawActivityMark(c, x + 6, 22, mark, p.accent);
    c.text(x + 16, 22, heading, p.secondary);
    drawLabel(c, x + 6, 31, activity, p.text);
}
} // namespace

bool surveyScanning(const Model& m) {
    return m.ownerReady && m.radioReady && m.activity == Activity::Surveying && m.scanning &&
           !m.uploadBusy;
}

void sargeWindow(Canvas& c, Rect frame, int plate, const Sarge& sarge) {
    const Rect scene = sceneIn(frame, plate);
    // The frame is part of the restyle. The nameplate drawn over the companion page
    // stays in the page palette: it is a readout, not part of his world.
    const auto& palette = c.palette();
    c.drawRect(frame.x, frame.y, frame.w, frame.h,
               windowShade(palette, sarge.restyle(palette), WindowFrame));
    sarge.draw(c, scene.x, scene.y, scene.w, scene.h);
}
void textRight(Canvas& c, int right, int y, const char* s, uint16_t col) {
    c.text(right - static_cast<int>(std::strlen(s)) * 6, y, s, col);
}
// The owner terminates model text. The capacity bounds a damaged buffer.
std::string_view bounded(const char* s, size_t capacity) {
    size_t length = 0;
    while (length < capacity && s[length]) ++length;
    return {s, length};
}
void boundedText(Canvas& c, int x, int y, const char* s, size_t capacity,
                 int maxChars, uint16_t color) {
    drawText(c, x, y, bounded(s, capacity), maxChars, color);
}
void button(Canvas& c, Rect r, const char* label, bool enabled, bool primary) {
    theme::drawButton(c, r.x, r.y, r.w, r.h, label, enabled, primary);
}
void companionButton(Canvas& c, Rect r, const char* label, const char* detail, bool enabled, bool primary) {
    drawStackedButton(c, r.x, r.y, r.w, r.h, label, detail, enabled, primary, false);
}
const char* fixLabel(const Model& m) {
    if (!m.gpsFresh) return positionSourceText(m.receiverFix);
    // GGA/RMC supplies an HDOP estimate and cannot distinguish a fused satellite fix.
    if (m.fixSource == FixSource::Gnss && m.accuracyEstimated) return "NMEA";
    return positionSourceText(m.fixSource);
}
const char* gpsLinkLabel(GpsLink link) {
    switch (link) {
        case GpsLink::Starting: return "STARTING";
        case GpsLink::Ready: return "WAITING FOR FIX";
        case GpsLink::Retrying: return "RETRYING LINK";
        case GpsLink::TaskFailed: return "REBOOT FOR GPS";
    }
    return "NO FIX";
}
void number(char* out, size_t size, uint64_t n) {
    std::snprintf(out, size, "%llu", static_cast<unsigned long long>(n));
}
// A narrow thousands space keeps long counters readable on both journal pages.
int countWidth(std::string_view digits, int scale) {
    const int n = static_cast<int>(digits.size());
    return (6 * n + 2 * ((n - 1) / 3)) * scale;
}
void drawCount(Canvas& c, int x, int y, std::string_view digits, int scale, uint16_t ink) {
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) x += 2 * scale;
        const char glyph[] = {digits[i], '\0'};
        c.text(x, y, glyph, ink, scale);
        x += 6 * scale;
    }
}
void topRail(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, 17, colors.panel);
    c.fillRect(8, 4, 3, 9, colors.accent);
    c.text(16, 5, "SGT.WARHOG", colors.text);
    // The longest readout, such as "~2h15 LEFT", ends six columns short of the clock.
    theme::drawBattery(c, m.battery, m.usbHost, RailBatteryX, 5, false);
    char clock[32];
    const char* source = !m.timeValid ? "UTC" : m.timeFromGps ? "GPS UTC" : "NTP UTC";
    std::snprintf(clock, sizeof(clock), "%.5s %s", m.timeValid ? m.time : "--:--", source);
    textRight(c, 312, 5, clock, colors.muted);
}
void chrome(Canvas& c, const Model& m, Page page, const ModeMenu& modes) {
    const auto& colors = c.palette();
    theme::drawHeading(c, Tabs[static_cast<unsigned>(page)]);
    // The way to the other modes has the heading row's corner on every tab. What the row
    // reads out ends short of it.
    modes.drawKey(c);
    constexpr int right = ModeMenu::BesideKey;
    if (page == Page::Avatar) {
        button(c, CareEntry, "CARE");
        char tour[20] = "TOUR --";
        if (m.journalCountsValid)
            std::snprintf(tour, sizeof(tour), "TOUR %u%s", unsigned(m.reincarnations) + 1,
                          m.reincarnations == UINT16_MAX ? "+" : "");
        textRight(c, right, 30, tour, colors.secondary);
    } else surveyActivity(c, m, page == Page::Survey ? 82 : right - ActivityWidth);
    RailItem tabs[TabCount];
    for (int i=0; i<TabCount; ++i) tabs[i] = {i * TabWidth, Tabs[i], static_cast<int>(page) == i};
    drawRail(c, NavY, tabs, TabCount);
}
Caption state(const char* literal) { return {literal, std::strlen(literal) + 1, false}; }
Caption fault(const char* literal) { return {literal, std::strlen(literal) + 1, true}; }
Caption storageFault(const Model& m) { return {m.storageStatus, sizeof(m.storageStatus), true}; }
// The survey task has not published SD or journal state yet.
bool loading(const Model& m) { return !m.ownerReady && m.activity != Activity::RadioError; }
Caption loadCaption(const Model& m) { return {m.loadStatus, sizeof(m.loadStatus), false}; }
// Sync progress replaces the caption. Timed notices and faults use the message strip.
void caption(Canvas& c, const Model& m, Caption fallback) {
    if (m.activity == Activity::Synchronizing || m.uploadBusy) {
        boundedText(c, 8, CaptionY, m.uploadStatus, sizeof(m.uploadStatus), 50, c.palette().secondary);
    } else if (m.noticeVisible) {
        drawMessage(c, NoticeY, bounded(m.status, sizeof(m.status)));
    } else if (fallback.fault) {
        drawMessage(c, NoticeY, bounded(fallback.text, fallback.capacity));
    } else {
        if (m.activity == Activity::Exporting)
            fallback = state(m.pendingAction == Action::Sync ? "PREPARING CSV FOR SYNC / SURVEY HELD"
                                                             : "EXPORTING CSV / SURVEY HELD");
        else if (m.activity == Activity::Saving) fallback = state("SAVING CHANGES / SURVEY HELD");
        boundedText(c, 8, CaptionY, fallback.text, fallback.capacity, 50, c.palette().secondary);
    }
}
} // namespace warhog::ui::wardrive
