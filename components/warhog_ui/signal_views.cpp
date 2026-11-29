#include "warhog/signal_views.hpp"
#include "ui_theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr int Footer = 204, ListY = 49, RowStep = 35, RowHeight = 33;
constexpr int PlotX = 8, PlotY = 51, PlotW = 191, PlotH = 125;
constexpr int CenterX = PlotX + PlotW / 2, CenterY = PlotY + PlotH / 2;
constexpr float Radians = 0.01745329252f;

std::string_view name(const ScanObservation& ap) {
    const auto end = std::find(ap.ssid.begin(), ap.ssid.end(), '\0');
    if (end == ap.ssid.begin()) return "<hidden>";
    return {ap.ssid.data(), static_cast<size_t>(end - ap.ssid.begin())};
}

void formatBssid(char (&out)[18], const signal::Bssid& mac) {
    std::snprintf(out, sizeof(out), "%02X:%02X:%02X:%02X:%02X:%02X",
                  unsigned(mac[0]), unsigned(mac[1]), unsigned(mac[2]),
                  unsigned(mac[3]), unsigned(mac[4]), unsigned(mac[5]));
}

void cross(Canvas& c, int x, int y, uint16_t color) {
    c.drawLine(x - 6, y, x - 2, y, color);
    c.drawLine(x + 2, y, x + 6, y, color);
    c.drawLine(x, y - 6, x, y - 2, color);
    c.drawLine(x, y + 2, x, y + 6, color);
}

void ring(Canvas& c, int radius) {
    int x = radius, y = 0, error = 1 - radius;
    const uint16_t ink = c.palette().edge;
    while (x >= y) {
        for (const int sx : {-1, 1}) for (const int sy : {-1, 1}) {
            c.drawPixel(CenterX + sx * x, CenterY + sy * y, ink);
            c.drawPixel(CenterX + sx * y, CenterY + sy * x, ink);
        }
        ++y;
        if (error < 0) error += 2 * y + 1;
        else { --x; error += 2 * (y - x) + 1; }
    }
}

int strength(int rssi) { return std::clamp(rssi + 95, 0, 75); }

// Ink and apparent depth describe receiver strength on this unitless display.
// Neither curve estimates the radio's physical distance.
int inkLevel(const signal::Sector& s) {
    const int age = std::min<int>(s.ageMs / 5000, 6);
    return std::clamp(8 + strength(s.peakRssi) / 10 - age, 3, 15);
}

void drawRad(Canvas& c, const signal::Snapshot& s) {
    const auto& p = c.palette();
    ring(c, 50); ring(c, 32); ring(c, 14);
    for (int d = -50; d <= 50; d += 5) {
        c.drawPixel(CenterX + d, CenterY, p.edge);
        c.drawPixel(CenterX, CenterY + d, p.edge);
    }
    c.text(PlotX + 5, PlotY + 4, "PLAN", p.secondary);
    c.text(PlotX + PlotW - 32, PlotY + 4, "FWD ^", p.secondary);
    c.drawLine(CenterX - 3, CenterY + 2, CenterX, CenterY - 3, p.text);
    c.drawLine(CenterX, CenterY - 3, CenterX + 3, CenterY + 2, p.text);
    if (!s.poseFresh) return;
    int peakX = -1, peakY = -1;
    for (unsigned i = 0; i < s.sectors.size(); ++i) {
        const auto& v = s.sectors[i];
        if (!v.count) continue;
        const float angle = (v.yawDeg - s.pose.yawDeg) * Radians;
        const float radius = 48.f - 36.f * strength(v.peakRssi) / 75.f;
        const int x = CenterX + int(std::lround(radius * std::sin(angle)));
        const int y = CenterY - int(std::lround(radius * std::cos(angle)));
        c.fillRect(x - 2, y - 2, 5, 5, lerp565<15>(p.panel, p.accent, inkLevel(v)));
        if (s.locked && int(i) == s.bestSector) { peakX = x; peakY = y; }
    }
    if (peakX >= 0) cross(c, peakX, peakY, p.text);
}

void wisp(Canvas& c, int x, int y, const signal::Sector& sector) {
    const int radius = 5 + strength(sector.peakRssi) / 6;
    const int rr = radius * radius;
    const int level = inkLevel(sector);
    const auto ink = c.palette().accent;
    for (int dy = -radius; dy <= radius; dy += 2) {
        for (int dx = -radius; dx <= radius; dx += 2) {
            const int weight = (rr - dx * dx - dy * dy) * level / rr;
            if (weight > 0) {
                const int px = x + dx, py = y + dy;
                c.fillRect(px, py, 2, 2, lerp565<15>(c.readPixel(px, py), ink, weight));
            }
        }
    }
}

bool drawThru(Canvas& c, const signal::Snapshot& s) {
    const auto& p = c.palette();
    c.text(PlotX + 5, PlotY + 4, "RF FIELD", p.secondary);
    for (int x = PlotX + 4; x < PlotX + PlotW - 2; x += 5) c.drawPixel(x, CenterY, p.edge);
    for (int y = PlotY + 5; y < PlotY + PlotH - 2; y += 5) c.drawPixel(CenterX, y, p.edge);
    cross(c, CenterX, CenterY, p.muted);
    if (!s.poseFresh) return false;

    // Horizontal is relative yaw with a 90-degree field. Vertical compares
    // handset inclines. The IMU reports 0 flat to 90 upright, which supplies
    // no signed elevation for an emitter or for a through-screen camera.
    int peakX = 0, peakY = 0;
    bool visible = false, peakVisible = false;
    for (unsigned i = 0; i < s.sectors.size(); ++i) {
        const auto& v = s.sectors[i];
        if (!v.count) continue;
        const float angle = (v.yawDeg - s.pose.yawDeg) * Radians;
        const float forward = std::cos(angle);
        if (forward <= 0) continue;
        const float side = std::sin(angle) / forward;
        const float inclineDelta = v.pitchDeg - s.pose.pitchDeg;
        constexpr float focal = PlotW / 2.f;
        if (std::abs(side) >= 1.f || std::abs(inclineDelta) >= 45.f) continue;
        const int x = CenterX + int(std::lround(focal * side));
        const int y = CenterY - int(std::lround(PlotH * inclineDelta / 90.f));
        wisp(c, x, y, v);
        visible = true;
        if (s.locked && int(i) == s.bestSector) { peakX = x; peakY = y; peakVisible = true; }
    }
    if (peakVisible) cross(c, peakX, peakY, p.text);
    return visible;
}

void drawEvidence(Canvas& c, const signal::Snapshot& s) {
    const auto& p = c.palette();
    constexpr int x = 206, left = 213, right = 304, trendY = 122;
    c.fillRect(x, PlotY, 106, PlotH, p.panel);
    const bool fresh = s.hasTarget && s.targetAgeMs <= signal::SignalFreshMs;
    c.text(left, PlotY + 5, fresh ? "LAST RX" : "LAST RX / OLD", p.secondary);
    char text[40];
    if (s.hasTarget) std::snprintf(text, sizeof(text), "%d dBm", int(s.target.rssi));
    else std::snprintf(text, sizeof(text), "-- dBm");
    theme::drawLabel(c, left, PlotY + 17, text, fresh ? p.text : p.muted);
    if (s.hasTarget) {
        const unsigned age = unsigned(std::min<uint64_t>(99999, s.targetAgeMs / 1000));
        std::snprintf(text, sizeof(text), "CH%u  %us AGO", unsigned(s.target.channel), age);
        c.text(left, PlotY + 36, text, p.secondary);
    }
    c.fillRect(left, 99, right - left + 1, 1, p.edge);
    c.text(left, 104, "RSSI HISTORY", p.secondary);
    // The horizontal axis counts readings. A missing reading never adds ink.
    constexpr int chartH = 17;
    c.drawLine(left, trendY + chartH, right, trendY + chartH, p.edge);
    int previousX = 0, previousY = 0;
    const unsigned count = std::min<unsigned>(s.trendCount, s.trend.size());
    for (unsigned i = 0; i < count; ++i) {
        const int readingsAgo = int(count - 1 - i);
        const int xx = right - readingsAgo * (right - left) / int(s.trend.size() - 1);
        const int yy = trendY + chartH - strength(s.trend[i]) * (chartH + 6) / 75;
        if (i) c.drawLine(previousX, previousY, xx, yy, p.accent);
        else c.drawPixel(xx, yy, p.accent);
        previousX = xx; previousY = yy;
    }
    std::snprintf(text, sizeof(text), "SECTORS  %u/12", s.occupiedSectors);
    c.text(left, 148, text, p.secondary);
    std::snprintf(text, sizeof(text), "ARC  %u DEG", s.coverageDeg);
    c.text(left, 162, text, p.secondary);
}

void drawPlots(Canvas& c, const signal::Snapshot& s, bool radar) {
    const auto& p = c.palette();
    theme::drawHeading(c, radar ? "RAD" : "THRU");
    if (s.hasTarget) {
        theme::drawText(c, 80, 26, name(s.target), 38, p.text);
        char address[18];
        formatBssid(address, s.target.bssid);
        c.text(80, 37, address, p.secondary);
    }
    c.fillRect(PlotX, PlotY, PlotW, PlotH, p.panel);
    bool visible = true;
    {
        Clipped clip(c, PlotX + 1, PlotY + 1, PlotW - 2, PlotH - 2);
        if (radar) drawRad(c, s);
        else visible = drawThru(c, s);
    }
    c.drawRect(PlotX, PlotY, PlotW, PlotH, p.edge);
    drawEvidence(c, s);
    const char* state = !s.hasTarget ? "PICK A NETWORK IN TARGETS" :
        !s.poseFresh ? "HOLD STILL FOR GYRO / RSSI HISTORY AVAILABLE" :
        !s.sampleCount ? "PAUSE TO RECORD SIGNAL AT THIS ORIENTATION" :
        !visible ? "READINGS OUT OF VIEW / TURN OR CHANGE TILT" :
        s.locked ? "CROSS = STRONGEST SUPPORTED SWEEP SECTOR" :
                   "TURN, THEN PAUSE TO SAMPLE MORE DIRECTIONS";
    c.text(8, 180, state, p.text);
    c.text(8, 193, radar ? "RELATIVE YAW / STRONGER SIGNAL PLOTS CLOSER"
                          : "RELATIVE YAW / TILT CHANGE / WIDER = STRONGER", p.secondary);
    const theme::RailItem rail[] = {{0, "RECON"}, {80, "TARGETS"}, {160, "THRU", !radar}, {240, "RAD", radar}};
    theme::drawRail(c, Footer, rail, 4);
}
} // namespace

void SignalViews::open() {
    view_ = View::Targets;
    page_ = pages_ = rows_ = 0;
    lastPlot_ = View::Rad;
    automatic_ = true;
    candidate_ = View::Closed;
    expired_ = false;
}

void SignalViews::updatePosture(const signal::Snapshot& s) {
    // Pancetta's 0.75 g and 0.65 g face-normal thresholds correspond to
    // roughly 41 and 50 degrees of face incline. Count only fresh samples
    // from one uninterrupted IMU reference toward the 400 ms dwell.
    const auto& pose = s.pose;
    const View proposed = pose.pitchDeg <= 41.f ? View::Rad :
                          pose.pitchDeg >= 50.f ? View::Thru : View::Closed;
    if (!automatic_ || !s.poseFresh || proposed == View::Closed || proposed == lastPlot_) {
        candidate_ = View::Closed;
        return;
    }
    if (proposed != candidate_ || pose.epoch != candidateEpoch_ || pose.ms < candidateLastMs_ ||
        pose.ms - candidateLastMs_ > 250) {
        candidate_ = proposed;
        candidateEpoch_ = pose.epoch;
        candidateSinceMs_ = pose.ms;
    }
    candidateLastMs_ = pose.ms;
    if (pose.ms - candidateSinceMs_ >= 400) {
        lastPlot_ = proposed;
        if (!wantsTargets()) view_ = proposed;
        candidate_ = View::Closed;
    }
}

void SignalViews::selectionResult(bool accepted) {
    if (!wantsTargets()) return;
    expired_ = !accepted;
    if (accepted) view_ = lastPlot_;
}

void SignalViews::drawTargets(Canvas& c, const signal::Snapshot& s, const signal::TargetList& list) {
    const auto& p = c.palette();
    theme::drawHeading(c, "TARGETS");
    const unsigned count = std::min<unsigned>(list.count, list.rows.size());
    pages_ = (count + PageSize - 1) / PageSize;
    page_ = pages_ ? std::min(page_, pages_ - 1) : 0;
    rows_ = std::min(PageSize, count - page_ * PageSize);
    char text[40];
    if (pages_) {
        std::snprintf(text, sizeof(text), "PAGE %u/%u", page_ + 1, pages_);
        c.text(248, 30, text, p.secondary);
    }
    for (unsigned row = 0; row < rows_; ++row) {
        const unsigned index = page_ * PageSize + row;
        const auto& ap = list.rows[index];
        const int y = ListY + int(row) * RowStep;
        shown_[row] = ap.bssid;
        theme::drawControlSurface(c, 8, y, 304, RowHeight, true, false);
        if (s.hasTarget && ap.bssid == s.target.bssid) c.fillRect(10, y + 4, 3, RowHeight - 8, p.accent);
        theme::drawText(c, 16, y + 5, name(ap), 34, p.text);
        char address[18];
        formatBssid(address, ap.bssid);
        std::snprintf(text, sizeof(text), "%s  CH%u", address, unsigned(ap.channel));
        c.text(16, y + 19, text, p.secondary);
        std::snprintf(text, sizeof(text), "%d dBm", int(ap.rssi));
        c.text(288 - int(std::strlen(text)) * 6, y + 5, text, p.text);
        const unsigned age = unsigned(std::min<uint64_t>(99999, list.agesMs[index] / 1000));
        std::snprintf(text, sizeof(text), "%us AGO", age);
        c.text(288 - int(std::strlen(text)) * 6, y + 19, text, p.secondary);
        theme::drawChevron(c, 297, y + 12, p.secondary);
    }
    if (!rows_) {
        c.fillRect(8, ListY, 304, 124, p.panel);
        theme::drawLabel(c, 16, 85, "NO NETWORKS YET", p.text);
        c.text(16, 111, "Targets appear as the survey hears them.", p.secondary);
    }
    if (expired_) theme::drawMessage(c, 189, "TARGET EXPIRED / CHOOSE ANOTHER");
    const theme::RailItem rail[] = {{0, "RECON"}, {107, "PREV", false, page_ > 0},
                                    {214, "NEXT", false, page_ + 1 < pages_}};
    theme::drawRail(c, Footer, rail, 3);
}

void SignalViews::render(Canvas& c, const signal::Snapshot& s, const signal::TargetList& list) {
    if (!active()) return;
    updatePosture(s);
    const auto& p = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, 17, p.panel);
    c.text(8, 5, wantsTargets() ? "WARDRIVE / VISION" :
           automatic_ ? "VISION / AUTO TILT" : "MANUAL / TAP TAB FOR AUTO", p.secondary);
    if (!wantsTargets()) {
        char pose[36] = "REL YAW --  TILT --";
        if (s.poseFresh)
            std::snprintf(pose, sizeof(pose), "REL YAW %ld  TILT %ld", std::lround(s.pose.yawDeg),
                          std::lround(s.pose.pitchDeg));
        c.text(312 - int(std::strlen(pose)) * 6, 5, pose, p.secondary);
    }
    if (wantsTargets()) drawTargets(c, s, list);
    else drawPlots(c, s, view_ == View::Rad);
}

bool SignalViews::touch(int x, int y, Bssid& selected) {
    if (!active() || x < 0 || x >= Width || y < 0 || y >= Height) return false;
    if (wantsTargets()) {
        if (y >= Footer) {
            if (x < 107) view_ = View::Closed;
            else if (x < 214) { if (page_) --page_; }
            else if (page_ + 1 < pages_) ++page_;
            rows_ = 0;
            expired_ = false;
        } else if (x >= 8 && x < 312 && y >= ListY && (y - ListY) % RowStep < RowHeight) {
            const unsigned row = unsigned(y - ListY) / RowStep;
            if (row < rows_) { selected = shown_[row]; return true; }
        }
    } else if (y >= Footer) {
        if (x < 80) view_ = View::Closed;
        else if (x < 160) { view_ = View::Targets; rows_ = 0; }
        else {
            const View chosen = x < 240 ? View::Thru : View::Rad;
            automatic_ = !automatic_ && chosen == view_;
            view_ = lastPlot_ = chosen;
            candidate_ = View::Closed;
        }
    }
    return false;
}
} // namespace warhog::ui
