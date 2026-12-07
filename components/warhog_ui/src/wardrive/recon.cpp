#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui::wardrive {
using namespace theme;

namespace {
void surveyLog(Canvas& c, const Model& m) {
    const auto& p = c.palette();
    // A card can be offline while the radio is scanning. A reserved command can
    // still be waiting for that dwell to end, so report only storage readiness then.
    const char* log = "--";
    if (m.storageReady) {
        log = surveyScanning(m) ? (m.commandPending ? "READY" : "RECORDING") : "IDLE";
    } else if (m.ownerReady) log = "OFFLINE";
    constexpr int logX = 198;
    c.fillRect(logX, 19, ModeMenu::BesideKey - logX, 29, p.panel);
    c.text(logX + 6, 22, "SD LOG", p.secondary);
    c.text(logX + 6, 35, log, m.storageReady ? p.text : m.ownerReady ? p.accent : p.muted);
}

// A held, failing or stopped survey never falls back to a recording claim.
Caption surveyCaption(const Model& m) {
    if (m.activity == Activity::RadioError)
        return fault(m.ownerReady ? "RADIO UNAVAILABLE / SURVEY STOPPED" : "SURVEY TASK UNAVAILABLE");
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

const char* fusionLabel(const FusionStatus& fusion) {
    switch (fusion.mode) {
        case FusionMode::Initializing: return "FUSION INITIALIZING";
        case FusionMode::Suspended: return "FUSION SUSPENDED";
        case FusionMode::Disabled: return "FUSION DISABLED";
        case FusionMode::Active: break;
        default: return "FUSION UNKNOWN";
    }
    switch (fusion.calibration) {
        case SensorCalibration::Uncalibrated: return "IMU UNCALIBRATED";
        case SensorCalibration::Calibrating: return "IMU CALIBRATING";
        case SensorCalibration::Calibrated: return "IMU CALIBRATED";
        default: return "IMU CAL UNKNOWN";
    }
}
void gpsCard(Canvas& c, const Model& m) {
    const auto& p = c.palette();
    c.fillRect(8, ActionY, 126, 34, p.panel);
    c.text(14, 165, "GPS FIX", p.secondary);
    if (m.gpsLink == GpsLink::Ready) c.text(14, 189, fusionLabel(m.fusion), p.secondary);
    if (m.gpsLink != GpsLink::Ready || (!m.gpsFresh && m.receiverFix == FixSource::None)) {
        c.text(14, 176, gpsLinkLabel(m.gpsLink));
        return;
    }

    char line[24];
    if (m.gpsFresh) {
        drawLabel(c, 14, 173, fixLabel(m), p.text);
        std::snprintf(line, sizeof(line), "%u SAT", unsigned(m.satellites));
        textRight(c, 128, 165, line, p.secondary);
    } else {
        drawLabel(c, 14, 173, positionSourceText(m.receiverFix), p.text);
        textRight(c, 128, 165, "NO GEOTAG", p.accent);
    }
    const char* accuracy = line;
    const char* estimate = m.accuracyEstimated ? "~" : "";
    if (!(m.accuracyM > 0)) accuracy = "ACC --";
    else if (m.accuracyM > 100) accuracy = "ACC >100m";
    else if (m.accuracyM < 1) std::snprintf(line, sizeof(line), "ACC %s<1m", estimate);
    else std::snprintf(line, sizeof(line), "ACC %s%.0fm", estimate, double(m.accuracyM));
    textRight(c, 128, 177, accuracy, p.secondary);
}
} // namespace

void survey(Canvas& c, const Model& m, const Sarge& sarge) {
    const auto& colors = c.palette();
    char line[64];
    surveyLog(c, m);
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
    gpsCard(c, m);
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
