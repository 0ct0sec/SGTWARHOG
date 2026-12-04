#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui::wardrive {
using namespace theme;

namespace {
bool surveyScanning(const Model& m) {
    return m.ownerReady && m.radioReady && m.activity == Activity::Surveying && m.scanning &&
           !m.uploadBusy;
}

void surveyStatus(Canvas& c, const Model& m) {
    const auto& p = c.palette();
    const bool scanning = surveyScanning(m);
    auto mark = ActivityMark::Idle;
    const char* heading = m.commandPending ? "COMMAND PENDING" : "SURVEY";
    const char* activity = "STARTING";
    switch (m.uploadBusy ? Activity::Synchronizing : m.activity) {
        case Activity::Surveying:
            activity = scanning ? "SCANNING" : "WAITING";
            if (scanning) mark = ActivityMark::Running;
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
        case Activity::RadioError: activity = "STOPPED"; break;
        case Activity::Retrying: activity = "RETRYING"; break;
        case Activity::Starting: break;
    }
    c.fillRect(82, 19, 112, 29, p.panel);
    drawActivityMark(c, 88, 22, mark, p.accent);
    c.text(98, 22, heading, p.secondary);
    drawLabel(c, 88, 31, activity, p.text);

    // A card can be offline while the radio is scanning. A reserved command can
    // still be waiting for that dwell to end, so report only storage readiness then.
    const char* log = "--";
    if (m.storageReady) {
        log = scanning ? (m.commandPending ? "READY" : "RECORDING") : "IDLE";
    } else if (m.ownerReady) log = "OFFLINE";
    constexpr int logX = 198;
    c.fillRect(logX, 19, ModeMenu::BesideKey - logX, 29, p.panel);
    c.text(logX + 6, 22, "SD LOG", p.secondary);
    c.text(logX + 6, 35, log, m.storageReady ? p.text : m.ownerReady ? p.accent : p.muted);
}

// A held, failing or stopped survey never falls back to a recording claim.
Caption surveyCaption(const Model& m) {
    if (m.activity == Activity::RadioError) return fault("RADIO UNAVAILABLE / SURVEY STOPPED");
    if (m.activity == Activity::Exporting) return state("EXPORTING CSV / SURVEY HELD");
    if (m.activity == Activity::Saving) return state("SAVING CHANGES / SURVEY HELD");
    if (m.activity == Activity::Starting && m.journalCountsValid) return state("STARTING RADIO");
    if (!m.ownerReady || m.activity == Activity::Starting) return loadCaption(m);
    if (!m.storageReady) return storageFault(m);
    if (!m.radioReady) return fault("RADIO UNAVAILABLE");
    if (m.activity == Activity::Retrying) return fault("SCAN FAILED / RETRYING");
    if (m.commandPending) return state("WORKING / PLEASE WAIT");
    if (m.activity == Activity::Paused) return state("SURVEY PAUSED BY YOU");
    if (!surveyScanning(m)) return state("WAITING FOR SCAN");
    if (m.ledgerFull) return state("CAPTURE CONTINUES / XP LEDGER FULL");
    return state("PASSIVE SURVEY / RECORDING TO SD");
}
// A narrow thousands space keeps even the ten-digit journal total legible at 2x.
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
void bandRow(Canvas& c, int y, const char* band, bool solid, uint32_t count, bool known, int scale) {
    const auto& p = c.palette();
    if (solid) c.fillRect(14, y + 5, 4, 4, p.accent);
    else c.drawRect(14, y + 5, 4, 4, p.secondary);
    c.text(22, y + 3, band, p.secondary);
    char digits[16] = "--";
    if (known) number(digits, sizeof(digits), count);
    drawCount(c, 158 - countWidth(digits, scale), y + (scale == 1 ? 3 : 0),
              digits, scale, known ? p.text : p.muted);
}
} // namespace

void survey(Canvas& c, const Model& m, const Sarge& sarge) {
    const auto& colors = c.palette();
    char line[64];
    surveyStatus(c, m);
    const bool countsReady = m.journalCountsValid;
    c.fillRect(8, 52, 156, 73, colors.panel);
    c.text(14, 55, "NETWORKS ON FILE", colors.secondary);
    const uint64_t total = uint64_t(m.networks24) + m.networks5;
    number(line, sizeof(line), total);
    drawCount(c, 14, 65, countsReady ? line : "--", countsReady && std::strlen(line) > 7 ? 2 : 3,
              countsReady ? colors.text : colors.muted);
    // Band share of saved networks. A solid and a hollow run match the legend below.
    constexpr int trackX = 14, trackY = 89, trackW = 144;
    if (countsReady && total) {
        const int rounded = static_cast<int>((trackW * uint64_t(m.networks24) + total / 2) / total);
        const int low = std::clamp(rounded, m.networks24 ? 1 : 0, m.networks5 ? trackW - 1 : trackW);
        if (low) c.fillRect(trackX, trackY, low, 3, colors.accent);
        if (low < trackW) c.drawRect(trackX + low, trackY, trackW - low, 3, colors.secondary);
    } else c.fillRect(trackX, trackY + 1, trackW, 1, colors.edge);
    // Both rows use the same type size. Seven digits with thousands spaces fit beside 2.4 GHz.
    const int bandScale = countsReady && std::max(m.networks24, m.networks5) >= 10000000 ? 1 : 2;
    bandRow(c, 93, "2.4 GHz", true, m.networks24, countsReady, bandScale);
    bandRow(c, 109, "5 GHz", false, m.networks5, countsReady, bandScale);
    sargeWindow(c, ReconWindow, 0, sarge);
    // The receipt starts beside Sarge and continues under his window for the full SSID.
    c.fillRect(8, 127, 156, 21, colors.panel);
    c.fillRect(164, 138, 148, 10, colors.panel);
    c.text(14, 129, "LAST RX", colors.secondary);
    if (m.lastSeen) {
        const char* outcome = m.lastSaved ? "SAVED" : m.lastUnchanged ? "UNCHANGED" : "NOT SAVED";
        textRight(c, 158, 129, outcome, m.lastSaved || m.lastUnchanged ? colors.text : colors.accent);
        boundedText(c, 14, 139, m.lastSsid, sizeof(m.lastSsid), 32, colors.text);
        std::snprintf(line, sizeof(line), "CH %u  %d dBm", unsigned(m.lastChannel), int(m.lastRssi));
        textRight(c, 306, 139, line, colors.secondary);
    } else {
        c.text(14, 139, "NO NETWORK RECEIVED YET");
    }
    caption(c, m, surveyCaption(m));
    c.fillRect(8, ActionY, 126, Pause.h, colors.panel);
    c.text(14, 167, "GPS FIX", colors.secondary);
    if (m.gpsLink == GpsLink::Ready && m.gpsFresh) {
        drawLabel(c, 14, 178, fixLabel(m), colors.text);
        std::snprintf(line, sizeof(line), "%u SAT", unsigned(m.satellites));
        textRight(c, 128, 167, line, colors.secondary);
        const char* estimate = m.accuracyEstimated ? "~" : "";
        if (m.accuracyM < 1.0f) std::snprintf(line, sizeof(line), "ACC %s<1m", estimate);
        else std::snprintf(line, sizeof(line), "ACC %s%.0fm", estimate, double(m.accuracyM));
        textRight(c, 128, 183, std::strlen(line) <= 9 ? line : "ACC --", colors.secondary);
    } else c.text(14, 183, gpsLinkLabel(m.gpsLink));
    // A wide gutter separates GPS from the scan controls. Only the button accepts a tap.
    constexpr int scanX = 142, scanTextX = scanX + 6;
    c.fillRect(scanX, ActionY, Pause.x - 2 - scanX, Pause.h, colors.panel);
    c.text(scanTextX, 167, "SCAN", colors.secondary);
    if (surveyScanning(m) && m.scanChannel && m.channelIndex && m.channelIndex <= m.channelCount) {
        std::snprintf(line, sizeof(line), "%u/%u", unsigned(m.channelIndex), unsigned(m.channelCount));
        textRight(c, 224, 167, line, colors.secondary);
        std::snprintf(line, sizeof(line), "CH %u", unsigned(m.scanChannel));
        drawLabel(c, scanTextX, 178, line, colors.text);
    } else drawLabel(c, scanTextX, 178, "--", colors.muted);
    button(c, Pause, m.activity == Activity::Paused ? "RESUME" : "PAUSE",
           actionAvailable(Action::PauseResume,m), m.activity == Activity::Paused);
}
} // namespace warhog::ui::wardrive
