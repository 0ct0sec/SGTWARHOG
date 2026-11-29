#include "warhog/signal_views.hpp"
#include "ui_theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

namespace warhog::ui {
namespace {
constexpr int Footer = 204, ListY = 49, RowStep = 35, RowHeight = 33;
// Plot rail cells. The second is wide enough for SPECTRUM at rail size, and
// THRU and RAD keep the half of the rail they share with nothing else.
constexpr int RailSource = 64, RailThru = 160, RailRad = 240;
constexpr int PlotX = 8, PlotY = 51, PlotW = 191, PlotH = 125;
constexpr int CenterX = PlotX + PlotW / 2, CenterY = PlotY + PlotH / 2;
constexpr float Radians = 0.01745329252f;
constexpr int RawX = 210, RawY = 20, RawW = 102, RawH = 27;
enum class Units { Rssi, Dbfs };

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

int strength(int db, Units units) {
    return units == Units::Rssi ? std::clamp(db + 95, 0, 75) :
                                  std::clamp(db + 90, 0, 90) * 75 / 90;
}

int inkLevel(int db, uint32_t ageMs, Units units) {
    return std::clamp(8 + strength(db, units) / 10 - int(ageMs / 5000), 3, 15);
}

// A sweep is read back against the live pose. Without one its totals are
// unknown, which is not the same reading as none.
const char* sweepCount(char (&out)[8], const signal::DirectionPlot& s, unsigned value) {
    if (s.poseFresh) std::snprintf(out, sizeof(out), "%u", value);
    else std::snprintf(out, sizeof(out), "--");
    return out;
}

constexpr int RadX = 8, RadY = 51, RadW = 213, RadH = 125;
constexpr int RadCx = RadX + RadW / 2, RadOrigin = RadY + RadH - 16;
constexpr int RadRadius = 92;

struct RadPoint { int x, y; };

RadPoint radialPoint(float angleDeg, int radius) {
    const float angle = angleDeg * Radians;
    return {RadCx + int(std::lround(radius * std::sin(angle))),
            RadOrigin - int(std::lround(radius * std::cos(angle)))};
}

void dottedRay(Canvas& c, RadPoint end, uint16_t ink) {
    const int dx = end.x - RadCx, dy = end.y - RadOrigin;
    const int steps = std::max(std::abs(dx), std::abs(dy));
    for (int d = 0; d <= steps; d += 4)
        c.drawPixel(RadCx + dx * d / steps, RadOrigin + dy * d / steps, ink);
}

void drawRadGraticule(Canvas& c, const signal::DirectionPlot& s, Units units, bool reducedMotion) {
    const auto& p = c.palette();
    // Pancetta's Geiger scope: five dotted spokes, two broken bows and
    // a 1.2-second expanding ping. The ping is a display reference only.
    for (int a = -60; a <= 60; a += 30) dottedRay(c, radialPoint(float(a), RadRadius), p.edge);
    for (int radius : {RadRadius / 3, 2 * RadRadius / 3}) {
        for (int a = -72; a <= 72; a += 12) {
            const auto point = radialPoint(float(a), radius);
            c.drawPixel(point.x, point.y, p.edge);
        }
    }
    if (s.poseFresh) {
        const int radius = reducedMotion ? RadRadius :
            4 + int((s.pose.ms % 1200) * (RadRadius - 4) / 1200);
        for (int a = -78; a <= 78; a += 6) {
            const auto point = radialPoint(float(a), radius);
            c.drawPixel(point.x, point.y, p.accent);
        }
    }
    const char* scope = units == Units::Rssi ? "WIFI" : "RAW I/Q";
    c.text(RadX + 5, RadY + 5, scope, p.accent);
    for (int x = RadX + 8 + int(std::strlen(scope)) * 6; x < RadX + RadW - 4; x += 3)
        c.drawPixel(x, RadY + 6, p.edge);
    const int mid = (RadY + RadOrigin) / 2;
    c.text(RadX + 4, mid - 3, "<", p.accent);
    c.text(RadX + RadW - 9, mid - 3, ">", p.accent);
    c.text(RadCx - 2, RadOrigin - 1, s.poseFresh ? "^" : "?", p.accent);
}

void radarCallout(Canvas& c, RadPoint point, int yaw, int peak, Units units, bool old) {
    const auto& p = c.palette();
    char tag[30], angle[8];
    // Right of the heading is positive and left negative. Dead ahead carries no sign.
    std::snprintf(angle, sizeof(angle), yaw ? "%+d" : "%d", yaw);
    std::snprintf(tag, sizeof(tag), "%s%s %s  %d %s", old ? "OLD " : "",
                  units == Units::Rssi ? "RX" : "IQ", angle, peak, units == Units::Rssi ? "dBm" : "dBFS");
    const int w = 6 + 6 * int(std::strlen(tag));
    const int x = point.x < RadCx ? RadX + RadW - w - 4 : RadX + 4;
    const int y = RadY + 15;
    const int attach = std::clamp(point.x, x + 1, x + w - 2);
    c.drawLine(attach, y + 9, point.x, point.y, p.accent);
    c.fillRect(x, y, w, 10, p.accent);
    c.text(x + 3, y + 1, tag, p.onAccent);
}

struct RadReturn {
    RadPoint point;
    float bearing;
    int db;
    uint32_t ageMs;
    unsigned count;
    bool inFan() const { return std::abs(bearing) <= 70.f; }
};

RadReturn projectReturn(float observerYaw, float measuredYaw, int db, uint32_t ageMs,
                        unsigned count, Units units) {
    const float bearing = std::remainder(measuredYaw - observerYaw, 360.f);
    // Unitless, square-root signal depth from Pancetta's Geiger fan.
    const float depth = 1.f - 0.98f * strength(db, units) / 75.f;
    const int radius = 4 + int(std::lround((RadRadius - 4) * std::sqrt(depth)));
    return {radialPoint(bearing, radius), bearing, db, ageMs, count};
}

void drawFreshReturn(Canvas& c, const RadReturn& r) {
    const auto ink = c.palette().accent;
    if (r.count > 1) c.drawRect(r.point.x - 2, r.point.y - 2, 5, 5, ink);
    c.fillRect(r.point.x, r.point.y, 2, 2, ink);
}

bool drawRad(Canvas& c, const signal::DirectionPlot& s, Units units, bool reducedMotion) {
    const auto& p = c.palette();
    c.fillRect(RadX, RadY, RadW, RadH, p.background);
    c.drawRect(RadX, RadY, RadW, RadH, p.edge);
    drawRadGraticule(c, s, units, reducedMotion);
    const auto freshMs = units == Units::Rssi ? signal::SignalFreshMs : signal::RawFreshMs;
    std::optional<RadReturn> lock, live;
    unsigned outside = 0, shown = 0;
    if (s.poseFresh) for (unsigned i = 0; i < s.sectors.size(); ++i) {
        const auto& sector = s.sectors[i];
        if (!sector.count) continue;
        auto r = projectReturn(s.pose.yawDeg, sector.yawDeg, sector.peakDb, sector.ageMs, sector.count, units);
        if (s.locked && int(i) == s.bestSector && r.inFan()) lock = r;
        // Each timestamp stays bound to its own measured heading and power.
        // A weaker new return cannot renew the old peak or inherit its lock.
        if (sector.ageMs > freshMs && sector.latestAgeMs <= freshMs)
            r = projectReturn(s.pose.yawDeg, sector.latestYawDeg, sector.latestDb, sector.latestAgeMs, sector.count, units);
        if (!r.inFan()) { ++outside; continue; }
        ++shown;
        if (r.ageMs > freshMs) {
            c.drawPixel(r.point.x, r.point.y, p.muted);
            continue;
        }
        drawFreshReturn(c, r);
        if (!live || r.db > live->db || (r.db == live->db && r.ageMs < live->ageMs)) live = r;
    }
    const bool oldLock = lock && lock->ageMs > freshMs;
    // Label an active return in preference to an old lock. The old lock
    // keeps its own symbol at the original peak. Both can occupy one pixel.
    const auto& tag = lock && (!oldLock || !live) ? lock : live;
    if (tag) radarCallout(c, tag->point, int(std::lround(tag->bearing)), tag->db, units, tag->ageMs > freshMs);
    if (lock) {
        const auto ink = oldLock ? p.muted : p.accent;
        c.drawRect(lock->point.x - 3, lock->point.y - 3, 7, 7, ink);
        c.fillRect(lock->point.x - 1, lock->point.y - 1, 3, 3, oldLock ? p.muted : p.text);
        cross(c, lock->point.x, lock->point.y, ink);
    }
    if (oldLock && live) drawFreshReturn(c, *live);
    char status[48], reads[8], beyond[8];
    std::snprintf(status, sizeof(status), "%s READ%s   %s OUT OF FAN%s", sweepCount(reads, s, s.sampleCount),
                  s.poseFresh && s.sampleCount == 1 ? "" : "S", sweepCount(beyond, s, outside),
                  oldLock && live ? "   OLD LOCK" : "");
    c.text(RadX + 4, RadY + RadH - 10, status, p.secondary);
    return shown != 0 || lock.has_value();
}

void wisp(Canvas& c, int x, int y, const signal::FieldCell& cell, Units units) {
    // Compact support across adjacent 15-degree cells. The falloff is zero
    // beyond the patch radius. Repeated support strengthens ink at its center.
    const int radius = 14 + strength(cell.peakDb, units) / 8;
    const int rr = radius * radius;
    const int level = std::clamp(inkLevel(cell.peakDb, cell.ageMs, units)
                                 + std::min<int>(cell.count, 4) - 3, 2, 15);
    const auto ink = c.palette().accent;
    // Anchor every patch to the same two-pixel raster so overlapping
    // observations accumulate consistently regardless of insertion order.
    for (int py = std::max(PlotY + 1, (y - radius) & ~1); py <= std::min(PlotY + PlotH - 2, y + radius); py += 2) {
        for (int px = std::max(PlotX + 2, (x - radius) & ~1); px <= std::min(PlotX + PlotW - 2, x + radius); px += 2) {
            const int dx = px - x, dy = py - y;
            const int weight = (rr - dx * dx - dy * dy) * level / rr;
            if (weight > 0) c.fillRect(px, py, 2, 2, lerp565<15>(c.readPixel(px, py), ink, weight));
        }
    }
}

bool project(float yawDeg, float inclineDeg, const signal::Pose& live, int& x, int& y) {
    const float angle = (yawDeg - live.yawDeg) * Radians;
    const float forward = std::cos(angle);
    if (forward <= 0) return false;
    const float side = std::sin(angle) / forward, inclineDelta = inclineDeg - live.pitchDeg;
    // Include kernels whose edge can still intersect the 90-degree field.
    if (std::abs(side) > 1.26f || std::abs(inclineDelta) > 64.f) return false;
    x = CenterX + int(std::lround(PlotW * 0.5f * side));
    y = CenterY - int(std::lround(PlotH * inclineDelta / 90.f));
    return true;
}

bool drawThru(Canvas& c, const signal::DirectionPlot& s, Units units) {
    const auto& p = c.palette();
    bool visible = false;
    if (s.poseFresh) {
        for (unsigned i = 0; i < std::min<unsigned>(s.cellCount, s.cells.size()); ++i) {
            const auto& cell = s.cells[i];
            int x, y;
            if (!cell.count || !project(cell.yawDegX10 * 0.1f, cell.inclineDegX10 * 0.1f, s.pose, x, y)) continue;
            wisp(c, x, y, cell, units);
            const int reach = 14 + strength(cell.peakDb, units) / 8;
            const int dx = x - std::clamp(x, PlotX + 1, PlotX + PlotW - 2);
            const int dy = y - std::clamp(y, PlotY + 1, PlotY + PlotH - 2);
            if (dx * dx + dy * dy < reach * reach) visible = true;
        }
    }
    cross(c, CenterX, CenterY, p.muted);
    if (s.poseFresh && s.locked && s.bestSector >= 0 && unsigned(s.bestSector) < s.sectors.size()) {
        const auto& peak = s.sectors[s.bestSector];
        int x, y;
        if (peak.count && project(peak.yawDeg, peak.pitchDeg, s.pose, x, y)) cross(c, x, y, p.text);
    }
    c.text(PlotX + 5, PlotY + 4, "RF FIELD", p.secondary);
    return visible;
}

void drawEvidence(Canvas& c, const signal::Snapshot& s) {
    const auto& p = c.palette();
    constexpr int x = 206, left = 213, right = 304, trendY = 122;
    c.fillRect(x, PlotY, 106, PlotH, p.panel);
    const bool fresh = s.hasTarget && s.targetAgeMs <= signal::SignalFreshMs;
    c.text(left, PlotY + 5, fresh || !s.hasTarget ? "LAST RX" : "LAST RX / OLD", p.secondary);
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
        const int yy = trendY + chartH - strength(s.trend[i], Units::Rssi) * (chartH + 6) / 75;
        if (i) c.drawLine(previousX, previousY, xx, yy, p.accent);
        else c.drawPixel(xx, yy, p.accent);
        previousX = xx; previousY = yy;
    }
    char total[8];
    std::snprintf(text, sizeof(text), "SECTORS  %s/12", sweepCount(total, s, s.occupiedSectors));
    c.text(left, 148, text, p.secondary);
    std::snprintf(text, sizeof(text), "ARC  %s DEG", sweepCount(total, s, s.coverageDeg));
    c.text(left, 162, text, p.secondary);
}

// The donor's wide layout puts a boxed instrument stack beside the scope.
// Keep the source units and the selected receiver's actual trace in that stack.
void drawRadStack(Canvas& c, const signal::DirectionPlot& s, const char* reading,
                  const char* receiver, bool measured, bool fresh, uint64_t ageMs,
                  const int8_t* values, unsigned count, unsigned capacity, Units units) {
    constexpr int left = 229, right = 306;
    const auto& p = c.palette();
    c.drawRect(225, RadY, 87, RadH, p.edge);
    char label[40];
    c.text(left, 55, units == Units::Rssi ? "BEACON RSSI" : "AC BURST PWR", p.secondary);
    c.text(left, 66, reading, fresh ? p.text : p.muted);
    c.text(left, 77, receiver, p.secondary);
    if (!measured) std::snprintf(label, sizeof(label), "AGE --");
    else if (ageMs < 1000) std::snprintf(label, sizeof(label), "AGE %ums", unsigned(ageMs));
    else std::snprintf(label, sizeof(label), "AGE %us", unsigned(std::min<uint64_t>(99999, ageMs / 1000)));
    c.text(left, 88, label, p.secondary);
    char total[8];
    std::snprintf(label, sizeof(label), "SEC %s/12", sweepCount(total, s, s.occupiedSectors));
    c.text(left, 99, label, p.secondary);
    std::snprintf(label, sizeof(label), "ARC %s DEG", sweepCount(total, s, s.coverageDeg));
    c.text(left, 110, label, p.secondary);
    c.text(left, 126, units == Units::Rssi ? "RSSI HISTORY" : "FFT -90..0", p.secondary);
    constexpr int top = 139, bottom = 166;
    c.drawRect(left, top, right - left + 1, bottom - top + 1, p.edge);
    int lastX = 0, lastY = 0;
    for (unsigned i = 0; i < count; ++i) {
        const int x = left + 1 + (capacity - count + i) * (right - left - 2) / (capacity - 1);
        const int db = strength(values[i], units);
        const int y = bottom - 1 - db * (bottom - top - 2) / 75;
        if (i) c.drawLine(lastX, lastY, x, y, fresh ? p.accent : p.muted);
        else c.drawPixel(x, y, fresh ? p.accent : p.muted);
        lastX = x; lastY = y;
    }
}

bool drawSpatial(Canvas& c, const signal::DirectionPlot& s, bool radar, Units units, bool reducedMotion) {
    const auto& p = c.palette();
    if (radar) return drawRad(c, s, units, reducedMotion);
    c.fillRect(PlotX, PlotY, PlotW, PlotH, p.background);
    bool visible;
    {
        Clipped clip(c, PlotX + 1, PlotY + 1, PlotW - 2, PlotH - 2);
        visible = drawThru(c, s, units);
    }
    c.drawRect(PlotX, PlotY, PlotW, PlotH, p.edge);
    return visible;
}

const char* orientationCue(const signal::DirectionPlot& s, bool visible) {
    if (!s.sampleCount) return "PAUSE TO RECORD SIGNAL AT THIS ORIENTATION";
    if (!visible) return "READINGS OUT OF VIEW / TURN OR CHANGE TILT";
    if (s.locked) return "CROSS = STRONGEST SUPPORTED SWEEP SECTOR";
    return "TURN, THEN PAUSE TO SAMPLE MORE DIRECTIONS";
}

void drawPlotFooter(Canvas& c, bool radar, bool raw) {
    c.text(8, 193, radar ? "RELATIVE YAW / STRONGER SIGNAL PLOTS CLOSER"
                          : "RELATIVE YAW / TILT CHANGE / WIDER = STRONGER", c.palette().secondary);
    const theme::RailItem rail[] = {{0, "RECON"}, {RailSource, raw ? "SPECTRUM" : "TARGETS"},
                                    {RailThru, "THRU", !radar}, {RailRad, "RAD", radar}};
    theme::drawRail(c, Footer, rail, 4);
}

void drawPlots(Canvas& c, const signal::Snapshot& s, bool radar, bool rawAvailable, const char* notice, bool reducedMotion) {
    const auto& p = c.palette();
    theme::drawHeading(c, radar ? "RAD" : "THRU");
    if (s.hasTarget) {
        theme::drawText(c, 80, 26, name(s.target), rawAvailable ? 21 : 38, p.text);
        char address[18];
        formatBssid(address, s.target.bssid);
        c.text(80, 37, address, p.secondary);
    }
    if (rawAvailable) {
        theme::drawButton(c, RawX, RawY, RawW, RawH, "CHANNEL I/Q", true, false, true);
    }
    const bool visible = drawSpatial(c, s, radar, Units::Rssi, reducedMotion);
    if (radar) {
        char reading[24] = "-- dBm", receiver[24] = "CH --";
        if (s.hasTarget) {
            std::snprintf(reading, sizeof(reading), "%d dBm", int(s.target.rssi));
            std::snprintf(receiver, sizeof(receiver), "CH %u", unsigned(s.target.channel));
        }
        drawRadStack(c, s, reading, receiver, s.hasTarget, s.hasTarget && s.targetAgeMs <= signal::SignalFreshMs,
                     s.targetAgeMs, s.trend.data(), std::min<unsigned>(s.trendCount, s.trend.size()),
                     s.trend.size(), Units::Rssi);
    } else drawEvidence(c, s);
    const char* state = !s.hasTarget ? "PICK A NETWORK IN TARGETS" :
        !s.poseFresh ? "HOLD STILL / FIRST ZERO FLAT, SCREEN UP FOR 1 SEC" :
        orientationCue(s, visible);
    if (notice && *notice) theme::drawMessage(c, 178, notice);
    else c.text(8, 180, state, p.text);
    drawPlotFooter(c, radar, false);
}

void drawRawEvidence(Canvas& c, const signal::RawSnapshot& s) {
    const auto& p = c.palette();
    const auto ink = s.fresh ? p.text : p.muted;
    c.fillRect(206, PlotY, 106, PlotH, p.panel);
    c.text(212, 56, s.hasBurst && !s.fresh ? "AC POWER / OLD" : "BURST AC POWER", p.secondary);
    char label[48] = "-- dBFS";
    if (s.hasBurst) std::snprintf(label, sizeof(label), "%.0f dBFS", double(s.acDbfs));
    theme::drawLabel(c, 212, 67, label, ink);
    if (s.hasBurst) {
        if (s.ageMs < 1000) std::snprintf(label, sizeof(label), "%ums AGO", unsigned(s.ageMs));
        else std::snprintf(label, sizeof(label), "%us AGO", unsigned(std::min<uint64_t>(99999, s.ageMs / 1000)));
        c.text(212, 87, label, p.secondary);
    }
    c.fillRect(212, 100, 94, 1, p.edge);
    c.text(212, 104, "FFT -90..0 dBFS", p.secondary);
    // Each column covers the same bandwidth. Digital silence and a missing
    // burst are distinguishable: the latter has no trace at all.
    constexpr int left = 213, right = 304, top = 114, bottom = 136;
    c.drawLine(left, bottom + 1, right, bottom + 1, p.edge);
    c.drawLine((left + right) / 2, bottom + 1, (left + right) / 2, bottom + 3, p.secondary);
    if (s.hasBurst) {
        int oldX = 0, oldY = 0;
        for (unsigned i = 0; i < s.fft.size(); ++i) {
            const int x = left + i * (right - left) / (s.fft.size() - 1);
            const int y = bottom - std::clamp(int(s.fft[i]) + 90, 0, 90) * (bottom - top) / 90;
            if (i) c.drawLine(oldX, oldY, x, y, s.fresh ? p.accent : p.muted);
            oldX = x; oldY = y;
        }
        std::snprintf(label, sizeof(label), "PK %.0f dBFS", double(s.peakDbfs));
        c.text(212, 144, label, ink);
    }
    char total[8];
    std::snprintf(label, sizeof(label), "SEC %s/12", sweepCount(total, s, s.occupiedSectors));
    c.text(212, 155, label, p.secondary);
    std::snprintf(label, sizeof(label), "ARC %s DEG", sweepCount(total, s, s.coverageDeg));
    c.text(212, 166, label, p.secondary);
}

void topRail(Canvas& c, const signal::DirectionPlot& s, bool targets, bool automatic) {
    const auto& p = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, 17, p.panel);
    c.text(8, 5, targets ? "WARDRIVE / VISION" :
           automatic ? "VISION / AUTO TILT" : "MANUAL / TAP TAB FOR AUTO", p.secondary);
    if (targets) return;
    char pose[36] = "REL YAW --  TILT --";
    if (s.poseFresh)
        std::snprintf(pose, sizeof(pose), "REL YAW %ld  TILT %ld", std::lround(s.pose.yawDeg),
                      std::lround(s.pose.pitchDeg));
    c.text(312 - int(std::strlen(pose)) * 6, 5, pose, p.secondary);
}
} // namespace

void SignalViews::open() {
    view_ = View::Targets;
    page_ = pages_ = rows_ = 0;
    lastPlot_ = View::Rad;
    automatic_ = true;
    candidate_ = View::Closed;
    expired_ = false;
    shownChannel_ = requestedChannel_ = 0;
}

void SignalViews::openRaw() {
    open();
    view_ = lastPlot_;
}

void SignalViews::updatePosture(const signal::DirectionPlot& s) {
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

void SignalViews::render(Canvas& c, const signal::Snapshot& s, const signal::TargetList& list,
                         bool rawAvailable, const char* notice) {
    if (!active()) return;
    updatePosture(s);
    topRail(c, s, wantsTargets(), automatic_);
    shownChannel_ = !wantsTargets() && rawAvailable && s.hasTarget ? s.target.channel : 0;
    if (wantsTargets()) drawTargets(c, s, list);
    else drawPlots(c, s, view_ == View::Rad, shownChannel_ != 0, notice, reducedMotion_);
}

void SignalViews::renderRaw(Canvas& c, const signal::RawSnapshot& s, const char* captureError) {
    if (!active()) return;
    updatePosture(s);
    const bool radar = view_ == View::Rad;
    const auto& p = c.palette();
    topRail(c, s, false, automatic_);
    theme::drawHeading(c, radar ? "RAD" : "THRU");
    char label[64];
    std::snprintf(label, sizeof(label), "CHANNEL I/Q   %d MHz", s.centerMHz);
    c.text(80, 26, label, p.text);
    if (s.hasBurst) std::snprintf(label, sizeof(label), "%d MHz SPAN   GAIN %u", s.rateMHz, unsigned(s.gainIndex));
    else std::snprintf(label, sizeof(label), "%d MHz SPAN", s.rateMHz);
    c.text(80, 37, label, p.secondary);
    const bool visible = drawSpatial(c, s, radar, Units::Dbfs, reducedMotion_);
    if (radar) {
        char reading[24] = "-- dBFS", receiver[24] = "FFT PK --";
        if (s.hasBurst) {
            std::snprintf(reading, sizeof(reading), "%.0f dBFS", double(s.acDbfs));
            std::snprintf(receiver, sizeof(receiver), "PK %.0f dBFS", double(s.peakDbfs));
        }
        drawRadStack(c, s, reading, receiver, s.hasBurst, s.fresh, s.ageMs, s.fft.data(),
                     s.hasBurst ? s.fft.size() : 0, s.fft.size(), Units::Dbfs);
    } else drawRawEvidence(c, s);
    const char* cue = !s.hasBurst ? "WAITING FOR FIRST RAW I/Q BURST" :
        !s.fresh ? "LAST BURST HELD / WAITING FOR NEW I/Q" :
        s.clipped ? "CLIPPED BURST / SPATIAL SAMPLE SKIPPED" :
        s.gainChanged ? "GAIN CHANGED IN BURST / SPATIAL SAMPLE SKIPPED" :
        !s.poseFresh ? "HOLD STILL / FIRST ZERO FLAT, SCREEN UP FOR 1 SEC" : orientationCue(s, visible);
    if (captureError && *captureError) theme::drawMessage(c, 178, captureError);
    else c.text(8, 180, cue, p.text);
    drawPlotFooter(c, radar, true);
}

void SignalViews::choosePlot(View chosen) {
    automatic_ = !automatic_ && chosen == view_;
    view_ = lastPlot_ = chosen;
    candidate_ = View::Closed;
}

RawAction SignalViews::touchRaw(int x, int y) {
    if (!active() || x < 0 || x >= Width || y < Footer || y >= Height) return RawAction::None;
    if (x < RailThru) {
        view_ = View::Closed;
        return x < RailSource ? RawAction::Recon : RawAction::Spectrum;
    }
    choosePlot(x < RailRad ? View::Thru : View::Rad);
    return RawAction::None;
}

uint16_t SignalViews::takeRawChannel() {
    const auto channel = requestedChannel_;
    requestedChannel_ = 0;
    return channel;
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
        if (x < RailSource) view_ = View::Closed;
        else if (x < RailThru) { view_ = View::Targets; rows_ = 0; }
        else choosePlot(x < RailRad ? View::Thru : View::Rad);
    } else if (x >= RawX && x < RawX + RawW && y >= RawY && y < RawY + RawH)
        requestedChannel_ = shownChannel_;
    return false;
}
} // namespace warhog::ui
