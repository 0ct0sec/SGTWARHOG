#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <cstdio>
#include <cstring>

namespace warhog::ui::wardrive {
using namespace theme;

namespace {
void journalTotal(Canvas& c, int y, const char* title, uint32_t value, bool valid) {
    const auto& colors = c.palette();
    c.text(15, y, title, colors.secondary);
    char digits[16];
    number(digits, sizeof(digits), value);
    const char* label = valid ? digits : "--";
    const int scale = std::strlen(label) > 7 ? 2 : 3;
    c.text(15, y + 12, label, valid ? colors.text : colors.secondary, scale);
}
// One cell of the two-by-two upload table: a caption above its count.
// Five digits fit at double size. A longer count uses the small font.
void receipt(Canvas& c, int x, int y, const char* title, uint32_t value, bool valid,
             bool flagged = false) {
    const auto& colors = c.palette();
    c.text(x, y, title, colors.secondary);
    char digits[16];
    number(digits, sizeof(digits), value);
    const char* label = valid ? digits : "--";
    const int scale = std::strlen(label) > 5 ? 1 : 2;
    const uint16_t ink = !valid ? colors.secondary : flagged ? colors.accent : colors.text;
    c.text(x, y + (scale == 1 ? 15 : 11), label, ink, scale);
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
    c.fillRect(8, y, 79, 29, colors.panel);
    for (int row=0; row<12; ++row) {
        for (int col=0; col<12; ++col) {
            if (icon[row] & (0x800u >> col)) c.drawPixel(14+col, y+9+row, ready ? colors.accent : colors.muted);
        }
    }
    c.text(32, y+11, title, colors.secondary);
    drawLabel(c, 98, y + (detail.empty() ? 7 : 2), value, colors.text);
    if (!detail.empty()) drawText(c, 98, y+18, detail, 32, colors.secondary);
    c.fillRect(96, y+28, 216, 1, colors.edge);
}
} // namespace

void journal(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    c.fillRect(8, 52, 151, 94, colors.panel);
    journalTotal(c, 56, "OBSERVATIONS", m.observations, m.journalCountsValid);
    c.fillRect(15, 97, 137, 1, colors.edge);
    journalTotal(c, 103, "MAPPED NETWORKS", m.geotagged, m.journalCountsValid);
    c.fillRect(166, 52, 146, 13, colors.panel);
    c.text(172, 55, "UPLOAD FILES", colors.secondary);
    const bool review = m.storageReady && m.receiptCountsValid && m.reviewFiles;
    receipt(c, 172, 70, "READY", m.queuedFiles, m.receiptCountsValid);
    receipt(c, 245, 70, "PROCESSING", m.processingFiles, m.receiptCountsValid);
    receipt(c, 172, 103, "REVIEW", m.reviewFiles, m.receiptCountsValid, review);
    receipt(c, 245, 103, "PROCESSED", m.uploadedFiles, m.receiptCountsValid);
    c.fillRect(166, 99, 146, 1, colors.edge);
    c.fillRect(239, 70, 1, 25, colors.edge);
    c.fillRect(239, 103, 1, 25, colors.edge);
    if (review) drawBadge(c,312,135,"CHECK WIGLE HISTORY");
    caption(c,m,loading(m) ? loadCaption(m) : !m.storageReady ? storageFault(m) :
                Caption{m.uploadStatus,sizeof(m.uploadStatus),false});
    button(c,Left,"EXPORT CSV",actionAvailable(Action::Export,m));
    const auto sync = syncControl(m);
    button(c,Right,sync.label,actionAvailable(sync.action,m),true);
}
void comms(Canvas& c, const Model& m) {
    const auto syncSsid = m.wifiConfigured ? bounded(m.syncSsid, sizeof(m.syncSsid)) : std::string_view{};
    commsRow(c,52,"WI-FI",m.wifiConnected ? "CONNECTED" : m.wifiConfigured ? "SAVED / OFFLINE" : "NO PROFILE",
             WifiIcon,m.wifiConnected,syncSsid);
    commsRow(c,84,"WIGLE",m.wigleConfigured ? "KEY SAVED" : "NO API KEY",KeyIcon,m.wigleConfigured);
    char fix[24];
    const char* gps = gpsLinkLabel(m.gpsLink);
    if (m.gpsLink == GpsLink::Ready && m.gpsFresh) {
        std::snprintf(fix,sizeof(fix),"%s / %u SAT",fixLabel(m),unsigned(m.satellites));
        gps = fix;
    }
    commsRow(c,116,"GPS",gps,PinIcon,m.gpsLink == GpsLink::Ready && m.gpsFresh);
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
