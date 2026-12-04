#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <cstdio>
#include <cstring>

namespace warhog::ui::wardrive {
using namespace theme;

namespace {
const char* const Tabs[TabCount] = {"RECON", "WARHOG", "AAR LOG", "COMMS"};
} // namespace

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
void companionButton(Canvas& c, Rect r, const char* label, const char* detail, bool enabled) {
    drawStackedButton(c, r.x, r.y, r.w, r.h, label, detail, enabled, false, false);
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
    } else if (page != Page::Survey) {
        // RECON pairs survey activity with SD logging beside its title.
        const char* activity = activityLabel(m);
        const int x = right - 6 * static_cast<int>(std::strlen(activity));
        // A live survey lights the indicator. Stopped and pending states keep an open outline.
        if (m.activity == Activity::Surveying && m.scanning && !m.busy())
            c.fillRect(x - 10, 31, 5, 5, colors.accent);
        else c.drawRect(x - 10, 31, 5, 5, colors.secondary);
        c.text(x, 30, activity, colors.secondary);
    }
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
        boundedText(c, 8, CaptionY, fallback.text, fallback.capacity, 50, c.palette().secondary);
    }
}
} // namespace warhog::ui::wardrive
