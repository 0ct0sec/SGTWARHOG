#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui::wardrive {
using namespace theme;

namespace {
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
    if (m.ledgerFull) return state("CAPTURE CONTINUES / XP LEDGER FULL");
    return state("PASSIVE SURVEY / RECORDING TO SD");
}
} // namespace

void survey(Canvas& c, const Model& m, const Sarge& sarge) {
    const auto& colors = c.palette();
    char line[64];
    const bool countsReady = m.journalCountsValid;
    c.fillRect(8, 52, 156, 73, colors.panel);
    c.text(14, 56, "NETWORKS ON FILE", colors.secondary);
    const uint64_t total = uint64_t(m.networks24) + m.networks5;
    number(line, sizeof(line), total);
    c.text(14, 67, countsReady ? line : "--", countsReady ? colors.text : colors.muted,
           countsReady && std::strlen(line) > 7 ? 2 : 3);
    // Band share of saved networks. A solid and a hollow run match the legend below.
    constexpr int trackX = 14, trackY = 92, trackW = 144;
    if (countsReady && total) {
        const int rounded = static_cast<int>((trackW * uint64_t(m.networks24) + total / 2) / total);
        const int low = std::clamp(rounded, m.networks24 ? 1 : 0, m.networks5 ? trackW - 1 : trackW);
        if (low) c.fillRect(trackX, trackY, low, 3, colors.accent);
        if (low < trackW) c.drawRect(trackX + low, trackY, trackW - low, 3, colors.secondary);
    } else c.fillRect(trackX, trackY + 1, trackW, 1, colors.edge);
    c.fillRect(14, 100, 4, 4, colors.accent);
    c.text(21, 98, "2.4 GHz", colors.secondary);
    c.drawRect(88, 100, 4, 4, colors.secondary);
    c.text(95, 98, "5 GHz", colors.secondary);
    const bool compactBands = countsReady && std::max(m.networks24,m.networks5) >= 100000;
    number(line, sizeof(line), m.networks24);
    // An unknown count is as quiet as the unknown total above it.
    const uint16_t bandInk = countsReady ? colors.text : colors.muted;
    c.text(14, 108, countsReady ? line : "--", bandInk, compactBands ? 1 : 2);
    number(line, sizeof(line), m.networks5);
    c.text(88, 108, countsReady ? line : "--", bandInk, compactBands ? 1 : 2);
    sargeWindow(c, ReconWindow, 0, sarge);
    c.fillRect(8, 137, 304, 11, colors.panel);
    if (m.lastSeen) {
        c.text(8, 127, m.lastSaved ? "LAST RX / SAVED" : m.lastUnchanged ? "LAST RX / UNCHANGED" : "LAST RX / NOT SAVED", colors.secondary);
        boundedText(c, 14, 139, m.lastSsid, sizeof(m.lastSsid), 32, colors.text);
        std::snprintf(line, sizeof(line), "CH %u  %d dBm", unsigned(m.lastChannel), int(m.lastRssi));
        textRight(c, 306, 139, line, colors.secondary);
    } else {
        c.text(8, 127, "LAST RX", colors.secondary);
        c.text(14, 139, "NO NETWORK RECEIVED YET");
    }
    caption(c, m, surveyCaption(m));
    c.fillRect(8, ActionY, 216, 32, colors.panel);
    c.text(14, 169, "GPS FIX", colors.secondary);
    c.fillRect(133, ActionY+5, 1, 22, colors.edge);
    c.text(140, 169, "CHANNEL", colors.secondary);
    if (m.gpsLink == GpsLink::Ready && m.gpsFresh) {
        char accuracy[12];
        if (m.accuracyM < 1.0f) std::snprintf(accuracy, sizeof(accuracy), "<1m");
        else std::snprintf(accuracy, sizeof(accuracy), "%.0fm", double(m.accuracyM));
        std::snprintf(line, sizeof(line), "%s %u SAT %s%s", fixLabel(m), unsigned(m.satellites),
                      m.accuracyEstimated ? "~" : "", accuracy);
        boundedText(c, 14, 183, line, sizeof(line), 19, colors.text);
    } else c.text(14, 183, gpsLinkLabel(m.gpsLink));
    if (m.activity == Activity::Surveying && m.scanning && m.scanChannel && m.channelCount) {
        std::snprintf(line, sizeof(line), "CH%u %u/%u", unsigned(m.scanChannel), unsigned(m.channelIndex), unsigned(m.channelCount));
        c.text(140, 183, line);
    } else c.text(140, 183, "--");
    button(c, Pause, m.activity == Activity::Paused ? "RESUME" : "PAUSE",
           actionAvailable(Action::PauseResume,m), m.activity == Activity::Paused);
}
} // namespace warhog::ui::wardrive
