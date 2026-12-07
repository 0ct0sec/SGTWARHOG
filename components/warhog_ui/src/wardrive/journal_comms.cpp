#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <cstdio>
#include <cstring>

namespace warhog::ui::wardrive {
using namespace theme;

namespace {
constexpr int CardY = 52, CardHeight = 94, Inset = 7;
void journalCard(Canvas& c, Rect column, const char* heading) {
    const auto& colors = c.palette();
    c.fillRect(column.x, CardY, column.w, CardHeight, colors.panel);
    c.text(column.x + Inset, CardY + 4, heading, colors.text);
    c.fillRect(column.x + Inset, CardY + 14, column.w - 2 * Inset, 1, colors.edge);
}
void journalTotal(Canvas& c, int y, const char* title, uint32_t value, bool valid) {
    const auto& colors = c.palette();
    c.text(Left.x + Inset, y, title, colors.secondary);
    char digits[16];
    number(digits, sizeof(digits), value);
    const char* label = valid ? digits : "--";
    const int scale = countWidth(label, 3) <= Left.w - 2 * Inset ? 3 : 2;
    drawCount(c, Left.x + Inset, y + 10, label, scale, valid ? colors.text : colors.muted);
}
void receipt(Canvas& c, int y, const char* title, uint32_t value, bool valid, bool flagged = false) {
    const auto& colors = c.palette();
    c.text(Right.x + Inset, y + 3, title, colors.secondary);
    char digits[16];
    number(digits, sizeof(digits), value);
    const char* label = valid ? digits : "--";
    const int scale = std::strlen(label) > 5 ? 1 : 2;
    const uint16_t ink = !valid ? colors.muted : flagged ? colors.accent : colors.text;
    const int right = Right.x + Right.w - Inset;
    drawCount(c, right - countWidth(label, scale), y + (scale == 1 ? 3 : 0), label, scale, ink);
}
struct SyncControl {
    Action action;
    const char* label;
};
SyncControl syncControl(const Model& m) {
    if (!m.wifiConfigured) return {Action::AddWifi, "ADD WI-FI"};
    return {Action::Sync, m.wigleConfigured && m.storageReady ? "SYNC WIGLE" : "SYNC TIME"};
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
void commsRow(Canvas& c, int y, const char* title, const char* value, const uint16_t (&icon)[12],
              bool ready, std::string_view detail = {}) {
    const auto& colors = c.palette();
    c.fillRect(8, y, 304, 29, colors.panel);
    c.fillRect(79, y + 5, 1, 19, colors.edge);
    for (int row=0; row<12; ++row) {
        for (int col=0; col<12; ++col) {
            if (icon[row] & (0x800u >> col)) c.drawPixel(14+col, y+9+row, ready ? colors.accent : colors.muted);
        }
    }
    c.text(32, y+11, title, colors.secondary);
    drawLabel(c, 88, y + (detail.empty() ? 7 : 2), value, colors.text);
    if (!detail.empty()) drawText(c, 88, y + 18, detail, 32, colors.secondary);
}
} // namespace

void journal(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    journalCard(c, Left, "JOURNAL");
    journalTotal(c, 71, "OBSERVATIONS", m.observations, m.journalCountsValid);
    journalTotal(c, 109, "MAPPED NETWORKS", m.geotagged, m.journalCountsValid);
    journalCard(c, Right, "UPLOAD FILES");
    const bool review = m.storageReady && m.receiptCountsValid && m.reviewFiles;
    receipt(c, 70, "READY", m.queuedFiles, m.receiptCountsValid);
    receipt(c, 86, "PROCESSING", m.processingFiles, m.receiptCountsValid);
    receipt(c, 102, "PROCESSED", m.uploadedFiles, m.receiptCountsValid);
    receipt(c, 118, "REVIEW", m.reviewFiles, m.receiptCountsValid, review);
    if (review) {
        c.fillRect(Right.x, 134, Right.w, 12, colors.accent);
        c.text(Right.x + Inset, 136, "CHECK WIGLE HISTORY", colors.onAccent);
    }
    caption(c,m,loading(m) ? loadCaption(m) : !m.storageReady ? storageFault(m) :
                Caption{m.uploadStatus,sizeof(m.uploadStatus),false});
    const auto sync = syncControl(m);
    const bool canSync = actionAvailable(sync.action, m);
    button(c,Left,"EXPORT CSV",actionAvailable(Action::Export,m),!canSync);
    button(c,Right,sync.label,canSync,true);
}
void comms(Canvas& c, const Model& m) {
    const auto syncSsid = m.wifiConfigured ? bounded(m.syncSsid, sizeof(m.syncSsid)) : std::string_view{};
    commsRow(c,52,"WI-FI",m.wifiConnected ? "CONNECTED" : m.wifiConfigured ? "SAVED / OFFLINE" : "NO PROFILE",
             WifiIcon,m.wifiConnected,syncSsid);
    commsRow(c,84,"WIGLE",m.wigleConfigured ? "KEY SAVED" : "NO API KEY",KeyIcon,m.wigleConfigured);
    char fix[24];
    const char* gps = gpsLinkLabel(m.gpsLink);
    const bool hasFix = m.gpsLink == GpsLink::Ready && (m.gpsFresh || m.receiverFix != FixSource::None);
    if (hasFix) {
        if (m.gpsFresh) std::snprintf(fix,sizeof(fix),"%s / %u SAT",fixLabel(m),unsigned(m.satellites));
        else std::snprintf(fix,sizeof(fix),"%s / NO GEOTAG",fixLabel(m));
        gps = fix;
    }
    commsRow(c,116,"GPS",gps,PinIcon,hasFix);
    caption(c,m,m.configError[0] ? Caption{m.configError,sizeof(m.configError),true}
                                 : Caption{m.uploadStatus,sizeof(m.uploadStatus),false});
    const auto sync = syncControl(m);
    button(c,Left,"EDIT SETTINGS",actionAvailable(Action::Configure,m),m.wifiConfigured);
    button(c,Right,sync.label,actionAvailable(sync.action,m),!m.wifiConfigured);
}

Action journalCommsTouch(Page page, int x, int y, const Model& model) {
    const auto left = page == Page::Journal ? Action::Export : Action::Configure;
    if (Left.contains(x, y) && actionAvailable(left, model)) return left;
    if (Right.contains(x, y)) {
        const auto sync = syncControl(model);
        if (actionAvailable(sync.action, model)) return sync.action;
    }
    return Action::None;
}
} // namespace warhog::ui::wardrive
