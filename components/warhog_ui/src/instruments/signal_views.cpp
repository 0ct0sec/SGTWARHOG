#include "warhog/signal_views.hpp"
#include "warhog/spectrum_ui.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

namespace warhog::ui {
namespace {
constexpr int Footer = 204, ListY = 49, RowStep = 35, RowHeight = 33;
// The initial picker has two cells. A picker opened from a plot adds a way back.
constexpr int RailThru = 107, RailRad = 214, RailNext = 160;
constexpr int PlotX = 8, PlotY = 51, PlotW = 191, PlotH = 125;
constexpr int CenterX = PlotX + PlotW / 2, CenterY = PlotY + PlotH / 2;
constexpr float Radians = 0.01745329252f;
// The button beside a plot's heading ends four columns short of the mode key, and the
// network's name and address end four short of the button.
constexpr int RawX = 186, RawY = 20, RawW = 82, RawH = 27;
constexpr int NameX = 80, NameCells = (RawX - 4 - NameX) / 6, LoneNameCells = (ModeMenu::BesideKey - NameX) / 6;
static_assert(RawX + RawW + 4 == ModeMenu::KeyX && NameCells == 17 && LoneNameCells == 30);
// The level key in the caption row: fifteen blocks between LO and HI.
constexpr int KeyX = 252, KeyStep = 3;
enum class Units { Rssi, Dbfs };
// What a plot is drawn from: its unit, the age at which a return stops being fresh, and
// the names it goes by in the scope's title and in a tag.
struct Source {
    Units units;
    uint64_t freshMs;
    const char* scope;
    const char* tag;
};
constexpr Source Survey{Units::Rssi, signal::SignalFreshMs, "WIFI", "RX"};
constexpr Source Beacons{Units::Rssi, signal::BeaconFreshMs, "NETWORK", "RX"};
constexpr Source Raw{Units::Dbfs, signal::RawFreshMs, "RAW I/Q", "IQ"};
// One reading of a sweep, and what it was read from.
struct Layer {
    const signal::DirectionPlot& plot;
    const Source& source;
};
// What a plot put on screen: any of its own readings, its own lock, and the other reading's lock.
struct Drawn {
    bool readings = false, lock = false, companion = false;
};

std::string_view name(const ScanObservation& ap) {
    const auto end = std::find(ap.ssid.begin(), ap.ssid.end(), '\0');
    if (end == ap.ssid.begin()) return "<hidden>";
    return {ap.ssid.data(), static_cast<size_t>(end - ap.ssid.begin())};
}

bool instrumentTarget(const ScanObservation& ap) {
    return ap.valid() && SpectrumUi::supportsCenter(channelFrequency(ap.channel));
}

void formatBssid(char (&out)[18], const signal::Bssid& mac) {
    std::snprintf(out, sizeof(out), "%02X:%02X:%02X:%02X:%02X:%02X",
                  unsigned(mac[0]), unsigned(mac[1]), unsigned(mac[2]),
                  unsigned(mac[3]), unsigned(mac[4]), unsigned(mac[5]));
}

// The Spectrum instrument's sixteen-step level key, floor first: cool shadows, coral
// shoulders and a pale hot end, with lightness reversed in Daylight. The field and the
// fan take their heat from these steps. signal_views_contracts reads the instrument's
// own key and holds the two together.
using HeatRamp = std::array<uint16_t, 16>;
constexpr HeatRamp heatRamp(uint16_t floor, uint16_t cool, uint16_t warm, uint16_t hot) {
    HeatRamp ramp{};
    for (int i = 0; i <= 5; ++i) {
        ramp[i] = lerp565<5>(floor, cool, i);
        ramp[5 + i] = lerp565<5>(cool, warm, i);
        ramp[10 + i] = lerp565<5>(warm, hot, i);
    }
    return ramp;
}
constexpr auto ClassicHeat = heatRamp(Classic.panel, 0x2392, 0xEBEF, 0xFF72);
constexpr auto DaylightHeat = heatRamp(Daylight.panel, 0x7D37, 0xA2F0, 0x5847);
const HeatRamp& heatColors(const Canvas& c) {
    return &c.palette() == &Daylight ? DaylightHeat : ClassicHeat;
}

int strength(int db, Units units) {
    return units == Units::Rssi ? std::clamp(db + 95, 0, 75) :
                                  std::clamp(db + 90, 0, 90) * 75 / 90;
}
// A level's step on the key, from 1 at the floor of the scale to 15.
int heatLevel(int db, Units units) { return 1 + strength(db, units) * 14 / 75; }
// How far a reading's heat reaches around the pose it was measured at. The reach draws
// in by two pixels for every twenty seconds the reading has aged, until the field lets it
// go after two minutes. Its color stays the level it was measured at.
// It never draws in below nine pixels. At the edge of THRU, readings five degrees apart
// stand fifteen pixels apart and seven above one another, and nine still closes that gap.
constexpr int MinReach = 9;
int heatReach(int db, uint32_t ageMs, Units units) {
    return std::max(MinReach, 14 + strength(db, units) / 8 - 2 * int(ageMs / 20000));
}
// A field cell's age, kept in tenths of a second.
uint32_t cellAgeMs(const signal::FieldCell& cell) { return cell.ageDs * 100u; }
// Tenths of a degree from the live heading round to a cell's, in (-1800, 1800].
int turnX10(const signal::FieldCell& cell, const signal::Pose& live) {
    int turn = (cell.yawDegX10 - int(std::lround(live.yawDeg * 10))) % 3600;
    if (turn > 1800) turn -= 3600;
    else if (turn <= -1800) turn += 3600;
    return turn;
}

// Heat is drawn in square blocks, coarse enough to read as pixels of its own. The grid
// covers the inside of the plot frame, which THRU and RAD share. The one UI task draws
// one plot at a time, so the grid is kept off its stack.
constexpr int HeatBlock = 6;
constexpr int HeatLeft = PlotX + 1, HeatTop = PlotY + 1, HeatWidth = PlotW - 2, HeatHeight = PlotH - 2;
constexpr int HeatCols = (HeatWidth + HeatBlock - 1) / HeatBlock, HeatRows = (HeatHeight + HeatBlock - 1) / HeatBlock;
// A raised block holds its step in the low bits. HeatOwn marks one that a reading was
// measured in, as against one that only lies within reach of a reading nearby.
constexpr uint8_t HeatStep = 0x0F, HeatOwn = 0x80;
// Readings five degrees apart stand eight pixels apart at the middle of THRU. Within this
// distance of a reading a block is that reading's own, and there is always one.
constexpr int OwnReach = 5;
std::array<uint8_t, HeatCols * HeatRows> heatGrid;

void clearHeat() { heatGrid.fill(0); }

// Raise every block whose center the reading reaches. The blocks at the reading are its
// own: they take its step whole, and the hottest reading measured in a block keeps it.
// Beyond them the step falls with the square of the distance, down to step 1 at the rim,
// and the hottest reading in reach decides a block that no reading owns. A sparse sweep
// shows as patches. A dense one reads block by block as it was measured.
void addHeat(int x, int y, int reach, int level) {
    const int rr = reach * reach;
    const int first = std::max(0, (y - reach - HeatTop) / HeatBlock);
    const int last = std::min(HeatRows - 1, (y + reach - HeatTop) / HeatBlock);
    const int left = std::max(0, (x - reach - HeatLeft) / HeatBlock);
    const int right = std::min(HeatCols - 1, (x + reach - HeatLeft) / HeatBlock);
    for (int row = first; row <= last; ++row) {
        const int dy = HeatTop + row * HeatBlock + HeatBlock / 2 - y;
        for (int col = left; col <= right; ++col) {
            const int dx = HeatLeft + col * HeatBlock + HeatBlock / 2 - x;
            const int dd = dx * dx + dy * dy;
            if (dd >= rr) continue;
            auto& block = heatGrid[row * HeatCols + col];
            const bool owned = block & HeatOwn;
            if (dd <= OwnReach * OwnReach)
                block = HeatOwn | uint8_t(owned ? std::max<int>(block & HeatStep, level) : level);
            else if (!owned)
                block = std::max<uint8_t>(block, uint8_t((level * (rr - dd) + rr - 1) / rr));
        }
    }
}

// Paint the raised blocks whose center the plot admits. The rest keep the page color.
template<typename Admits>
void paintHeat(Canvas& c, Admits admits) {
    const auto& heat = heatColors(c);
    for (int row = 0; row < HeatRows; ++row) {
        for (int col = 0; col < HeatCols; ++col) {
            const int level = heatGrid[row * HeatCols + col] & HeatStep;
            const int x = HeatLeft + col * HeatBlock, y = HeatTop + row * HeatBlock;
            if (!level || !admits(x + HeatBlock / 2, y + HeatBlock / 2)) continue;
            c.fillRect(x, y, std::min(HeatBlock, HeatLeft + HeatWidth - x),
                       std::min(HeatBlock, HeatTop + HeatHeight - y), heat[level]);
        }
    }
}

// A mark can stand on heat of any step, so each is drawn in its ink over a surround of
// the page color one pixel wide.
void cross(Canvas& c, int x, int y, uint16_t color) {
    const auto page = c.palette().background;
    c.fillRect(x - 7, y - 1, 6, 3, page);
    c.fillRect(x + 2, y - 1, 6, 3, page);
    c.fillRect(x - 1, y - 7, 3, 6, page);
    c.fillRect(x - 1, y + 2, 3, 6, page);
    c.drawLine(x - 6, y, x - 2, y, color);
    c.drawLine(x + 2, y, x + 6, y, color);
    c.drawLine(x, y - 6, x, y - 2, color);
    c.drawLine(x, y + 2, x, y + 6, color);
}

void leader(Canvas& c, int x0, int y0, int x1, int y1, uint16_t ink) {
    const auto page = c.palette().background;
    c.drawLine(x0 - 1, y0, x1 - 1, y1, page);
    c.drawLine(x0 + 1, y0, x1 + 1, y1, page);
    c.drawLine(x0, y0 - 1, x1, y1 - 1, page);
    c.drawLine(x0, y0 + 1, x1, y1 + 1, page);
    c.drawLine(x0, y0, x1, y1, ink);
}

// Where two readings share a sweep, the one that is not plotted keeps its lock on the
// plot: an open box with that reading's tag beside it, on the page color. The tag goes
// to the left of the box where the frame leaves it no room on the right.
void companionLock(Canvas& c, int x, int y, const char* tag) {
    const auto& p = c.palette();
    c.fillRect(x - 4, y - 4, 9, 9, p.background);
    c.drawRect(x - 3, y - 3, 7, 7, p.secondary);
    const int w = int(std::strlen(tag)) * 6 + 3;
    const int left = x + 5 + w <= PlotX + PlotW - 1 ? x + 5 : x - 4 - w;
    c.fillRect(left, y - 5, w, 11, p.background);
    c.text(left + 2, y - 3, tag, p.secondary);
}
// A sweep's bearing as a mark to draw: where the fit of its readings puts the signal, how
// far to either side that may be out, the level the fit expects with the unit turned
// there, and how long since a reading last bore on it.
struct LockMark {
    float yawDeg, inclineDeg, sigmaDeg;
    int db;
    uint32_t ageMs;
};
std::optional<LockMark> lockOf(const signal::DirectionPlot& s) {
    if (!s.poseFresh || !s.locked) return std::nullopt;
    const auto& fit = s.bearing;
    // THRU's vertical axis measures handset tilt. Keep a walking azimuth on its
    // center row and read the independently measured elevation in the side panel.
    return LockMark{fit.deg, fit.walking ? s.pose.pitchDeg : fit.inclineDeg, fit.sigmaDeg,
                    int(std::lround(fit.peakDb())), s.bearingAgeMs};
}

// How long ago, in the largest unit that keeps it to three digits: seconds to 99, minutes
// to 99, then hours. A picked network is kept however long it has been silent, and its
// plot may stand for hours. Counted in seconds alone the line reached five digits and
// ran past the edge of the panel that holds it.
using Since = char[12];
const char* since(Since& out, uint64_t ms) {
    const uint64_t seconds = ms / 1000;
    if (seconds < 100) std::snprintf(out, sizeof(out), "%us AGO", unsigned(seconds));
    else if (seconds < 6000) std::snprintf(out, sizeof(out), "%um AGO", unsigned(seconds / 60));
    else std::snprintf(out, sizeof(out), "%uh AGO", unsigned(std::min<uint64_t>(999, seconds / 3600)));
    return out;
}

// A sweep is read back against the live pose. Without one its totals are
// unknown, which is not the same reading as none.
const char* sweepCount(char (&out)[8], const signal::DirectionPlot& s, unsigned value) {
    if (s.poseFresh) std::snprintf(out, sizeof(out), "%u", value);
    else std::snprintf(out, sizeof(out), "--");
    return out;
}

// The fan stands in the frame THRU uses, so the reading panel beside either plot is the same.
constexpr int RadCx = CenterX, RadOrigin = PlotY + PlotH - 16;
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

// The scope's title row stands above the reach of the fan: a return at the rim is drawn
// from PlotY + 14 down. The title has the row's left end and a return's tag its right.
constexpr int TitleRow = 5, TagRight = PlotX + PlotW - 4;

void drawRadGraticule(Canvas& c, const signal::DirectionPlot& s, const Source& source, bool reducedMotion) {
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
    const char* scope = source.scope;
    c.text(PlotX + 5, PlotY + TitleRow, scope, p.accent);
    for (int x = PlotX + 8 + int(std::strlen(scope)) * 6; x < TagRight; x += 3)
        c.drawPixel(x, PlotY + TitleRow + 1, p.edge);
    const int mid = (PlotY + RadOrigin) / 2;
    c.text(PlotX + 4, mid - 3, "<", p.accent);
    c.text(PlotX + PlotW - 9, mid - 3, ">", p.accent);
    if (s.poseFresh) c.text(RadCx - 2, RadOrigin - 1, "^", p.accent);
    else {
        // Without a pose the apex asks which way is ahead. The mark is seven rows tall where
        // the caret is three, so it stands higher, on a plate of the page color: clear of
        // the spokes that meet there and four rows above the readout under the fan.
        c.fillRect(RadCx - 4, RadOrigin - 7, 9, 10, p.background);
        c.text(RadCx - 2, RadOrigin - 5, "?", p.accent);
    }
}

// The inverse tag that reads a return out: which reading, the angle off the heading, the
// level and its unit. It ends the title row, lettered on the title's own rows. A weak
// return plots at the rim, so a tag inside the fan would lie across the mark it reads out
// whenever a faint network stood ahead.
struct Callout {
    char text[30];
    int x, y, w;
    static constexpr int Height = 10;
};
Callout radarCallout(int yaw, int peak, const Source& source, bool old) {
    Callout tag{};
    char angle[8];
    // Right of the heading is positive and left negative. Dead ahead carries no sign.
    std::snprintf(angle, sizeof(angle), yaw ? "%+d" : "%d", yaw);
    std::snprintf(tag.text, sizeof(tag.text), "%s%s %s  %d %s", old ? "OLD " : "",
                  source.tag, angle, peak, source.units == Units::Rssi ? "dBm" : "dBFS");
    tag.w = 6 + 6 * int(std::strlen(tag.text));
    tag.x = TagRight - tag.w;
    tag.y = PlotY + TitleRow - 1;
    return tag;
}
// The line that joins a tag to its return, from the foot of the tag.
void drawCalloutLeader(Canvas& c, const Callout& tag, RadPoint point) {
    const int attach = std::clamp(point.x, tag.x + 1, tag.x + tag.w - 2);
    leader(c, attach, tag.y + Callout::Height - 1, point.x, point.y, c.palette().accent);
}
// The tag itself, three clear columns past the end of the title's dotted rule.
void drawCallout(Canvas& c, const Callout& tag) {
    const auto& p = c.palette();
    c.fillRect(tag.x - 3, tag.y, 3, Callout::Height, p.background);
    c.fillRect(tag.x, tag.y, tag.w, Callout::Height, p.accent);
    c.text(tag.x + 3, tag.y + 1, tag.text, p.onAccent);
}

struct RadReturn {
    RadPoint point;
    float bearing;
    int db;
    uint32_t ageMs;
    unsigned count;
    int radius;
    bool inFan() const { return std::abs(bearing) <= 70.f; }
};

RadReturn projectReturn(float observerYaw, float measuredYaw, int db, uint32_t ageMs,
                        unsigned count, Units units) {
    const float bearing = std::remainder(measuredYaw - observerYaw, 360.f);
    // Unitless, square-root signal depth from Pancetta's Geiger fan.
    const float depth = 1.f - 0.98f * strength(db, units) / 75.f;
    const int radius = 4 + int(std::lround((RadRadius - 4) * std::sqrt(depth)));
    return {radialPoint(bearing, radius), bearing, db, ageMs, count, radius};
}

// How far to either side a bearing may be out, as dots along the arc its lock stands on,
// each on a surround of the page color. The fan's edge cuts the arc short.
void drawSpreadArc(Canvas& c, const RadReturn& lock, float sigmaDeg, uint16_t ink) {
    const auto page = c.palette().background;
    // A dot about every four pixels of arc, and one at each end of the spread.
    const float arc = 2 * sigmaDeg * Radians * float(lock.radius);
    const int steps = std::max(2, int(arc / 4 + 0.5f));
    for (int i = 0; i <= steps; ++i) {
        const float off = -sigmaDeg + 2 * sigmaDeg * float(i) / float(steps);
        if (std::abs(lock.bearing + off) > 72.f) continue;
        const auto point = radialPoint(lock.bearing + off, lock.radius);
        c.fillRect(point.x - 1, point.y - 1, 3, 3, page);
        c.drawPixel(point.x, point.y, ink);
    }
}

void drawFreshReturn(Canvas& c, const RadReturn& r) {
    const auto& p = c.palette();
    if (r.count > 1) {
        c.fillRect(r.point.x - 3, r.point.y - 3, 7, 7, p.background);
        c.drawRect(r.point.x - 2, r.point.y - 2, 5, 5, p.accent);
    } else c.fillRect(r.point.x - 1, r.point.y - 1, 4, 4, p.background);
    c.fillRect(r.point.x, r.point.y, 2, 2, p.accent);
}

// Heat belongs inside the fan: within two degrees of its edge spokes and three pixels of its rim.
bool inFanWedge(int x, int y) {
    const int dx = x - RadCx, up = RadOrigin - y;
    constexpr int rim = RadRadius + 3;
    // tan(72 degrees) is 3.078.
    return up > 0 && dx * dx + up * up <= rim * rim && std::abs(dx) * 1000 <= up * 3078;
}

Drawn drawRad(Canvas& c, const Layer& layer, const Layer* also, bool reducedMotion) {
    const auto& p = c.palette();
    const auto& s = layer.plot;
    const auto units = layer.source.units;
    c.fillRect(PlotX, PlotY, PlotW, PlotH, p.background);
    // The same measured patches THRU shows, seen from above: bearing across and level as depth.
    clearHeat();
    if (s.poseFresh) for (unsigned i = 0; i < std::min<unsigned>(s.cellCount, s.cells.size()); ++i) {
        const auto& cell = s.cells[i];
        // Most of a full field lies behind the fan. Turn those cells away before any trigonometry.
        if (!cell.count || std::abs(turnX10(cell, s.pose)) > 705) continue;
        const auto r = projectReturn(s.pose.yawDeg, cell.yawDegX10 * 0.1f, cell.peakDb, cellAgeMs(cell), cell.count, units);
        if (r.inFan())
            addHeat(r.point.x, r.point.y, heatReach(cell.peakDb, cellAgeMs(cell), units), heatLevel(cell.peakDb, units));
    }
    paintHeat(c, inFanWedge);
    c.drawRect(PlotX, PlotY, PlotW, PlotH, p.edge);
    drawRadGraticule(c, s, layer.source, reducedMotion);
    // The other reading's lock goes on first, so every mark of the plotted one lies over it.
    Drawn drawn;
    if (const auto mark = s.poseFresh && also ? lockOf(also->plot) : std::nullopt) {
        const auto r = projectReturn(s.pose.yawDeg, mark->yawDeg, mark->db, mark->ageMs, 1, also->source.units);
        drawn.companion = r.inFan();
        if (drawn.companion) companionLock(c, r.point.x, r.point.y, also->source.tag);
    }
    const auto freshMs = layer.source.freshMs;
    std::optional<RadReturn> lock, live;
    float lockSpread = 0;
    // The lock stands at the fitted bearing, as deep in the fan as the level fitted there.
    if (const auto mark = lockOf(s)) {
        const auto r = projectReturn(s.pose.yawDeg, mark->yawDeg, mark->db, mark->ageMs, 1, units);
        if (r.inFan()) {
            lock = r;
            lockSpread = mark->sigmaDeg;
        }
    }
    std::array<RadReturn, signal::SectorCount> returns;
    unsigned outside = 0, shown = 0;
    if (s.poseFresh) for (unsigned i = 0; i < s.sectors.size(); ++i) {
        const auto& sector = s.sectors[i];
        if (!sector.count) continue;
        auto r = projectReturn(s.pose.yawDeg, sector.yawDeg, sector.peakDb, sector.ageMs, sector.count, units);
        // Each timestamp stays bound to its own measured heading and power.
        // A weaker new return cannot renew the old peak.
        if (sector.ageMs > freshMs && sector.latestAgeMs <= freshMs)
            r = projectReturn(s.pose.yawDeg, sector.latestYawDeg, sector.latestDb, sector.latestAgeMs, sector.count, units);
        if (!r.inFan()) { ++outside; continue; }
        returns[shown++] = r;
        if (r.ageMs <= freshMs && (!live || r.db > live->db || (r.db == live->db && r.ageMs < live->ageMs)))
            live = r;
    }
    // A bearing is renewed by every reading that bears on it. One that has had none for as
    // long as a return stays fresh is old: the signal has gone quiet, and no return is live.
    const bool oldLock = lock && lock->ageMs > freshMs;
    // The tag reads the bearing out while there is one, and the strongest live return until then.
    const auto& tagged = lock ? lock : live;
    Callout tag{};
    if (tagged) {
        tag = radarCallout(int(std::lround(tagged->bearing)), tagged->db, layer.source, tagged->ageMs > freshMs);
        drawCalloutLeader(c, tag, tagged->point);
    }
    // The marks go on after the leader, whose surround would otherwise cut into the one it ends at.
    for (unsigned i = 0; i < shown; ++i) {
        const auto& r = returns[i];
        if (r.ageMs <= freshMs) drawFreshReturn(c, r);
        else {
            c.fillRect(r.point.x - 1, r.point.y - 1, 3, 3, p.background);
            c.drawPixel(r.point.x, r.point.y, p.muted);
        }
    }
    if (lock) {
        const auto ink = oldLock ? p.muted : p.accent;
        const int x = lock->point.x, y = lock->point.y;
        // The spread goes on first, so the mark itself lies over the middle of it.
        if (lockSpread >= 1) drawSpreadArc(c, *lock, lockSpread, ink);
        cross(c, x, y, ink);
        c.fillRect(x - 4, y - 4, 9, 9, p.background);
        c.drawRect(x - 3, y - 3, 7, 7, ink);
        c.fillRect(x - 1, y - 1, 3, 3, oldLock ? p.muted : p.text);
        c.drawLine(x - 4, y, x - 2, y, ink);
        c.drawLine(x + 2, y, x + 4, y, ink);
        c.drawLine(x, y - 4, x, y - 2, ink);
        c.drawLine(x, y + 2, x, y + 4, ink);
    }
    // The tag goes on last, so that no mark lies over its lettering.
    if (tagged) drawCallout(c, tag);
    char status[40], reads[8], beyond[8];
    std::snprintf(status, sizeof(status), "%s READ%s  %s OUT OF FAN", sweepCount(reads, s, s.sampleCount),
                  s.poseFresh && s.sampleCount == 1 ? "" : "S", sweepCount(beyond, s, outside));
    c.text(PlotX + 4, PlotY + PlotH - 10, status, p.secondary);
    drawn.lock = lock.has_value();
    drawn.readings = shown != 0 || drawn.lock;
    return drawn;
}

bool project(float yawDeg, float inclineDeg, const signal::Pose& live, int& x, int& y) {
    const float angle = (yawDeg - live.yawDeg) * Radians;
    const float forward = std::cos(angle);
    if (forward <= 0) return false;
    const float side = std::sin(angle) / forward, inclineDelta = inclineDeg - live.pitchDeg;
    // Include readings whose heat can still reach into the 90-degree field.
    if (std::abs(side) > 1.26f || std::abs(inclineDelta) > 64.f) return false;
    x = CenterX + int(std::lround(PlotW * 0.5f * side));
    y = CenterY - int(std::lround(PlotH * inclineDelta / 90.f));
    return true;
}

Drawn drawThru(Canvas& c, const Layer& layer, const Layer* also, const char* title) {
    const auto& p = c.palette();
    const auto& s = layer.plot;
    const auto units = layer.source.units;
    Drawn drawn;
    // One reading per measured 5-degree patch of yaw and incline. Unsampled
    // directions raise no block and stay the page color.
    clearHeat();
    if (s.poseFresh) {
        const int liveIncline = int(std::lround(s.pose.pitchDeg * 10));
        for (unsigned i = 0; i < std::min<unsigned>(s.cellCount, s.cells.size()); ++i) {
            const auto& cell = s.cells[i];
            int x, y;
            // Most of a full field lies outside the view. Turn those cells away before any trigonometry.
            if (!cell.count || std::abs(turnX10(cell, s.pose)) > 520 ||
                std::abs(cell.inclineDegX10 - liveIncline) > 645 ||
                !project(cell.yawDegX10 * 0.1f, cell.inclineDegX10 * 0.1f, s.pose, x, y)) continue;
            const int reach = heatReach(cell.peakDb, cellAgeMs(cell), units);
            addHeat(x, y, reach, heatLevel(cell.peakDb, units));
            const int dx = x - std::clamp(x, PlotX + 1, PlotX + PlotW - 2);
            const int dy = y - std::clamp(y, PlotY + 1, PlotY + PlotH - 2);
            if (dx * dx + dy * dy < reach * reach) drawn.readings = true;
        }
    }
    paintHeat(c, [](int, int) { return true; });
    cross(c, CenterX, CenterY, p.muted);
    int x, y;
    // The other reading's lock goes on first, so the plotted one's cross lies over it.
    if (const auto mark = s.poseFresh && also ? lockOf(also->plot) : std::nullopt) {
        // Shown while the box itself lies inside the frame.
        drawn.companion = project(mark->yawDeg, mark->inclineDeg, s.pose, x, y) &&
                          x > PlotX + 4 && x < PlotX + PlotW - 5 && y > PlotY + 4 && y < PlotY + PlotH - 5;
        if (drawn.companion) companionLock(c, x, y, also->source.tag);
    }
    if (const auto mark = lockOf(s)) {
        // Shown while the middle of the cross lies inside the frame.
        drawn.lock = project(mark->yawDeg, mark->inclineDeg, s.pose, x, y) &&
                     x > PlotX && x < PlotX + PlotW - 1 && y > PlotY && y < PlotY + PlotH - 1;
        if (drawn.lock) {
            // How far to either side the bearing may be out: a bar through the cross with a
            // tick at each end, on a surround of the page color. An end beyond the view
            // runs to the frame.
            if (mark->sigmaDeg >= 1) {
                int left = PlotX, right = PlotX + PlotW - 1, unused;
                const bool hasLeft = project(mark->yawDeg - mark->sigmaDeg, mark->inclineDeg, s.pose, left, unused);
                const bool hasRight = project(mark->yawDeg + mark->sigmaDeg, mark->inclineDeg, s.pose, right, unused);
                if (!hasLeft) left = PlotX;
                if (!hasRight) right = PlotX + PlotW - 1;
                c.fillRect(left - 1, y - 1, right - left + 3, 3, p.background);
                c.drawLine(left, y, right, y, p.text);
                for (const int end : {left, right}) {
                    c.fillRect(end - 1, y - 4, 3, 9, p.background);
                    c.drawLine(end, y - 3, end, y + 3, p.text);
                }
            }
            cross(c, x, y, p.text);
        }
    }
    // The title keeps a plate of the page color over whatever heat lies behind it.
    c.fillRect(PlotX + 1, PlotY + 1, 4 + int(std::strlen(title)) * 6 + 2, 12, p.background);
    c.text(PlotX + 5, PlotY + 4, title, p.secondary);
    return drawn;
}

void drawSweepTotals(Canvas& c, const signal::DirectionPlot& s) {
    const auto& p = c.palette();
    const auto ink = s.poseFresh ? p.text : p.muted;
    constexpr int left = 213, right = 305;
    char count[8], value[16];
    if (s.locked && s.bearing.walking) {
        c.text(left, 155, "WALK AZ", p.secondary);
        std::snprintf(value, sizeof(value), "%d DEG", int(std::lround(s.bearing.deg)) % 360);
        c.text(right - int(std::strlen(value)) * 6, 155, value, ink);
        c.text(left, 166, "ELEV", p.secondary);
        if (s.bearing.hasElevation)
            std::snprintf(value, sizeof(value), "%+d DEG", int(std::lround(s.bearing.inclineDeg)));
        else std::snprintf(value, sizeof(value), "--");
        c.text(right - int(std::strlen(value)) * 6, 166, value, ink);
        return;
    }
    c.text(left, 155, "SECTORS", p.secondary);
    std::snprintf(value, sizeof(value), "%s/12", sweepCount(count, s, s.occupiedSectors));
    c.text(right - int(std::strlen(value)) * 6, 155, value, ink);
    c.text(left, 166, "ARC", p.secondary);
    std::snprintf(value, sizeof(value), "%s DEG", sweepCount(count, s, s.bearing.arcDeg));
    c.text(right - int(std::strlen(value)) * 6, 166, value, ink);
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
        Since age;
        std::snprintf(text, sizeof(text), "CH%u  %s", unsigned(s.target.channel), since(age, s.targetAgeMs));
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
    drawSweepTotals(c, s);
}

// The field is titled for its source only where a page has two of them to tell apart.
Drawn drawSpatial(Canvas& c, const Layer& layer, bool radar, bool reducedMotion,
                  const Layer* also = nullptr, const char* fieldTitle = "RF FIELD") {
    const auto& p = c.palette();
    if (radar) return drawRad(c, layer, also, reducedMotion);
    c.fillRect(PlotX, PlotY, PlotW, PlotH, p.background);
    Drawn drawn;
    {
        Clipped clip(c, PlotX + 1, PlotY + 1, PlotW - 2, PlotH - 2);
        drawn = drawThru(c, layer, also, fieldTitle);
    }
    c.drawRect(PlotX, PlotY, PlotW, PlotH, p.edge);
    return drawn;
}

// The caption names the evidence for the lock and points to an off-screen mark.
// Reflections can put the direction of stronger reception away from the transmitter.
using Cue = char[64];
const char* orientationCue(Cue& out, const signal::DirectionPlot& s, const Drawn& drawn) {
    if (s.locked && s.bearing.walking) {
        if (drawn.lock)
            std::snprintf(out, sizeof(out), "WALK / TOWARD STRONGER SIGNAL / SPREAD %d DEG",
                          int(std::lround(s.bearing.sigmaDeg)));
        else {
            const int off = int(std::lround(std::remainder(s.bearing.deg - s.pose.yawDeg, 360.f)));
            std::snprintf(out, sizeof(out), "WALK / STRONGER SIGNAL %d DEG %s", std::abs(off),
                          off < 0 ? "LEFT" : "RIGHT");
        }
        return out;
    }
    if (s.locked && drawn.lock) {
        std::snprintf(out, sizeof(out), "CROSS = STRONGEST HEADING, FITTED / SPREAD %d DEG",
                      int(std::lround(s.bearing.sigmaDeg)));
        return out;
    }
    if (s.locked) {
        const int off = int(std::lround(std::remainder(s.bearing.deg - s.pose.yawDeg, 360.f)));
        if (std::abs(off) <= 45) return "STRONGEST HEADING IS ABOVE OR BELOW / CHANGE TILT";
        std::snprintf(out, sizeof(out), "STRONGEST HEADING %d DEG %s / TURN TO FACE IT", std::abs(off),
                      off < 0 ? "LEFT" : "RIGHT");
        return out;
    }
    if (s.pose.position.usable()) return "TURN IN PLACE OR WALK FORWARD THEN SIDESTEP";
    if (!s.sampleCount || !s.bearing.arcDeg) return "TURN, OR PAUSE THEN WALK STRAIGHT AHEAD";
    if (!drawn.readings) return "READINGS OUT OF VIEW / TURN OR CHANGE TILT";
    if (s.bearing.arcDeg >= signal::BearingFit::LockArcDeg) return "NO STEADY HEADING YET / KEEP SWEEPING";
    std::snprintf(out, sizeof(out), "KEEP TURNING / THE FIT NEEDS %u DEG OF ARC", signal::BearingFit::LockArcDeg);
    return out;
}

void drawPlotFooter(Canvas& c, bool radar, bool automatic) {
    const auto& p = c.palette();
    c.text(8, 193, radar ? "RELATIVE YAW / STRONGER PLOTS CLOSER" : "RELATIVE YAW / TILT CHANGE", p.secondary);
    // The key the heat is read against, a block for each step above the floor.
    const auto& heat = heatColors(c);
    c.text(KeyX - 15, 193, "LO", p.secondary);
    for (int step = 1; step < int(heat.size()); ++step)
        c.fillRect(KeyX + (step - 1) * KeyStep, 193, KeyStep, 7, heat[step]);
    c.text(KeyX + 15 * KeyStep + 3, 193, "HI", p.secondary);
    // The selected plot tab names the action a second tap will take.
    const char* action = automatic ? "TAP TO HOLD" : "TAP FOR AUTO";
    const theme::RailItem rail[] = {{0, "TARGETS"}, {RailThru, "THRU", !radar, true, action},
                                    {RailRad, "RAD", radar, true, action}};
    theme::drawRail(c, Footer, rail, 3);
}

void drawPlots(Canvas& c, const signal::Snapshot& s, bool radar, bool rawAvailable, const char* notice, bool reducedMotion) {
    const auto& p = c.palette();
    theme::drawHeading(c, radar ? "RAD" : "THRU");
    if (s.hasTarget) {
        theme::drawText(c, NameX, 26, name(s.target), rawAvailable ? NameCells : LoneNameCells, p.text);
        char address[18];
        formatBssid(address, s.target.bssid);
        c.text(NameX, 37, address, p.secondary);
    }
    if (rawAvailable) {
        // The instrument image plots this network with the raw power of its channel.
        theme::drawButton(c, RawX, RawY, RawW, RawH, "ADD RAW I/Q", true, false, true);
    }
    const Drawn drawn = drawSpatial(c, {s, Survey}, radar, reducedMotion);
    drawEvidence(c, s);
    Cue cue;
    const char* state = !s.hasTarget ? "PICK A NETWORK IN TARGETS" :
        !s.poseFresh ? "HOLD STILL / FIRST ZERO FLAT, SCREEN UP FOR 1 SEC" :
        orientationCue(cue, s, drawn);
    if (notice && *notice) theme::drawMessage(c, 178, notice);
    else c.text(8, 180, state, p.text);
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
        // A burst is read in milliseconds while it is under a second old.
        Since age;
        if (s.ageMs < 1000) std::snprintf(label, sizeof(label), "%ums AGO", unsigned(s.ageMs));
        else std::snprintf(label, sizeof(label), "%s", since(age, s.ageMs));
        c.text(212, 87, label, p.secondary);
    }
    c.fillRect(212, 100, 94, 1, p.edge);
    c.text(212, 104, "BURST FFT", p.secondary);
    c.text(282, 104, "dBFS", p.secondary);
    // Each column covers the same bandwidth. Digital silence and a missing
    // burst are distinguishable: the latter has no trace at all.
    constexpr int left = 234, right = 304, top = 116, bottom = 136;
    static_assert(right - left + 1 >= signal::RawFftColumns);
    c.text(224, top - 3, "0", p.secondary);
    c.text(212, bottom - 3, "-90", p.secondary);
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
    }
    if (s.hasBurst) std::snprintf(label, sizeof(label), "PEAK %.0f dBFS", double(s.peakDbfs));
    c.text(212, 144, s.hasBurst ? label : "PEAK -- dBFS", ink);
    drawSweepTotals(c, s);
}

// Both readings of the one Vision, the network's above the raw one. An accent bar stands
// beside the reading that is plotted, and the sweep totals under them are that reading's.
void drawBothEvidence(Canvas& c, const signal::RawSnapshot& raw, const signal::BeaconSnapshot& net,
                      bool networkPlotted) {
    const auto& p = c.palette();
    constexpr int left = 213, right = 304;
    c.fillRect(206, PlotY, 106, PlotH, p.panel);
    c.fillRect(207, networkPlotted ? 55 : 101, 3, 38, p.accent);
    char text[40];
    c.text(left, 56, net.heard && !net.fresh ? "NETWORK / OLD" : "NETWORK", p.secondary);
    if (net.heard) std::snprintf(text, sizeof(text), "%d dBm", net.levelDbm);
    else std::snprintf(text, sizeof(text), "-- dBm");
    theme::drawLabel(c, left, 66, text, net.fresh ? p.text : p.muted);
    // Heard: how many beacons a second make up that level. Lost: how long ago the last one came.
    const unsigned channel = unsigned(net.network.channel);
    Since age;
    if (!net.heard) std::snprintf(text, sizeof(text), "CH%u NO BEACON", channel);
    else if (net.fresh) std::snprintf(text, sizeof(text), "CH%u %u BCN/S", channel, net.perSecond);
    else std::snprintf(text, sizeof(text), "CH%u %s", channel, since(age, net.ageMs));
    c.text(left, 85, text, p.secondary);
    c.fillRect(left, 97, right - left + 1, 1, p.edge);
    c.text(left, 102, raw.hasBurst && !raw.fresh ? "RAW I/Q / OLD" : "RAW I/Q", p.secondary);
    if (raw.hasBurst) std::snprintf(text, sizeof(text), "%.0f dBFS", double(raw.acDbfs));
    else std::snprintf(text, sizeof(text), "-- dBFS");
    theme::drawLabel(c, left, 112, text, raw.fresh ? p.text : p.muted);
    if (raw.hasBurst) std::snprintf(text, sizeof(text), "%d MHz GAIN %u", raw.rateMHz, unsigned(raw.gainIndex));
    else std::snprintf(text, sizeof(text), "%d MHz SPAN", raw.rateMHz);
    c.text(left, 131, text, p.secondary);
    c.fillRect(left, 143, right - left + 1, 1, p.edge);
    const signal::DirectionPlot& plotted = networkPlotted ? static_cast<const signal::DirectionPlot&>(net) : raw;
    drawSweepTotals(c, plotted);
}

void topRail(Canvas& c, const signal::DirectionPlot& s, bool targets, bool automatic) {
    const auto& p = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, 17, p.panel);
    c.text(8, 5, targets ? "WARDRIVE / VISION" :
           automatic ? "VISION / AUTO TILT" : "VISION / MANUAL VIEW", p.secondary);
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
    sortDue_ = true;
    lastPlot_ = View::Rad;
    automatic_ = true;
    candidate_ = View::Closed;
    selectionError_ = nullptr;
    launchPending_ = false;
    shownChannel_ = requestedChannel_ = 0;
    question_.close();
    modes_.close();
    chosenMode_.reset();
}

void SignalViews::setModes(const ModeRow* rows, bool spectrumAsks) {
    for (unsigned i = 0; i < ModeCount; ++i) modeRows_[i] = rows[i];
    spectrumAsks_ = spectrumAsks;
}

std::optional<Mode> SignalViews::takeMode() {
    const auto chosen = chosenMode_;
    chosenMode_.reset();
    return chosen;
}

void SignalViews::openRaw() {
    open();
    view_ = lastPlot_;
    plotNetwork_ = true;
    bothShown_ = false;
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

void SignalViews::selectionResult(signal::TargetPick result) {
    if (!wantsTargets()) return;
    switch (result) {
        case signal::TargetPick::Selected: selectionError_ = nullptr; view_ = lastPlot_; break;
        case signal::TargetPick::Expired: selectionError_ = "TARGET EXPIRED / CHOOSE ANOTHER"; break;
        case signal::TargetPick::Unavailable: selectionError_ = "CHANNEL UNAVAILABLE / CHOOSE ANOTHER"; break;
    }
}

void SignalViews::arrange(const signal::TargetList& list) {
    const unsigned count = std::min<unsigned>(list.count, list.rows.size());
    std::array<bool, signal::MaxTargets> placed{};
    // The networks still listed keep their order, and one that has left gives its row up.
    unsigned kept = 0;
    for (unsigned i = 0; i < ordered_; ++i) {
        for (unsigned j = 0; j < count; ++j) {
            if (placed[j] || list.rows[j].bssid != order_[i]) continue;
            placed[j] = true;
            order_[kept] = order_[i];
            slot_[kept++] = uint8_t(j);
            break;
        }
    }
    ordered_ = kept;
    // One heard for the first time goes above the first row that is weaker than it.
    for (unsigned j = 0; j < count; ++j) {
        if (placed[j]) continue;
        unsigned at = 0;
        while (at < ordered_ && list.rows[slot_[at]].rssi >= list.rows[j].rssi) ++at;
        std::move_backward(order_.begin() + at, order_.begin() + ordered_, order_.begin() + ordered_ + 1);
        std::move_backward(slot_.begin() + at, slot_.begin() + ordered_, slot_.begin() + ordered_ + 1);
        order_[at] = list.rows[j].bssid;
        slot_[at] = uint8_t(j);
        ++ordered_;
    }
    if (!sortDue_) return;
    sortDue_ = false;
    // Strongest first. Equal levels keep the order they stood in.
    for (unsigned i = 1; i < ordered_; ++i) {
        const auto id = order_[i];
        const auto slot = slot_[i];
        unsigned at = i;
        for (; at && list.rows[slot_[at - 1]].rssi < list.rows[slot].rssi; --at) {
            order_[at] = order_[at - 1];
            slot_[at] = slot_[at - 1];
        }
        order_[at] = id;
        slot_[at] = slot;
    }
}

void SignalViews::drawTargets(Canvas& c, const ScanObservation* current, const signal::TargetList& list,
                              const char* notice, bool instrument) {
    const auto& p = c.palette();
    theme::drawHeading(c, "TARGETS");
    arrange(list);
    const unsigned count = ordered_;
    pages_ = (count + PageSize - 1) / PageSize;
    page_ = pages_ ? std::min(page_, pages_ - 1) : 0;
    rows_ = std::min(PageSize, count - page_ * PageSize);
    char text[40];
    if (pages_) {
        std::snprintf(text, sizeof(text), "PAGE %u/%u", page_ + 1, pages_);
        c.text(ModeMenu::BesideKey - int(std::strlen(text)) * 6, 30, text, p.secondary);
    }
    for (unsigned row = 0; row < rows_; ++row) {
        const unsigned index = slot_[page_ * PageSize + row];
        const auto& ap = list.rows[index];
        const bool available = !instrument || instrumentTarget(ap);
        const int y = ListY + int(row) * RowStep;
        shown_[row] = ap;
        if (launchPending_) c.fillRect(8, y, 304, RowHeight, p.panel);
        else theme::drawControlSurface(c, 8, y, 304, RowHeight, available, false);
        if (current && ap.bssid == current->bssid) c.fillRect(10, y + 4, 3, RowHeight - 8, p.accent);
        theme::drawText(c, 16, y + 5, name(ap), 34, available ? p.text : p.muted);
        char address[18];
        formatBssid(address, ap.bssid);
        std::snprintf(text, sizeof(text), "%s  CH%u%s", address, unsigned(ap.channel), available ? "" : " UNAVAILABLE");
        c.text(16, y + 19, text, available ? p.secondary : p.muted);
        std::snprintf(text, sizeof(text), "%d dBm", int(ap.rssi));
        c.text(288 - int(std::strlen(text)) * 6, y + 5, text, p.text);
        Since age;
        since(age, list.agesMs[index]);
        c.text(288 - int(std::strlen(age)) * 6, y + 19, age, p.secondary);
        if (!launchPending_ && available) theme::drawChevron(c, 297, y + 12, p.secondary);
    }
    if (!rows_) {
        c.fillRect(8, ListY, 304, 124, p.panel);
        theme::drawLabel(c, 16, 85, "NO RECENT NETWORKS", p.text);
        c.text(16, 111, "NETWORKS HEARD IN THE LAST 2 MIN APPEAR HERE.", p.secondary);
    }
    if (launchPending_) return;
    // A pick that could not be taken says so first. Otherwise the owner's word on the
    // one that was: opening, or why it did not.
    if (selectionError_) theme::drawMessage(c, 189, selectionError_);
    else if (notice && *notice) theme::drawMessage(c, 189, notice);
    else if (current) {
        // The picked network keeps its mark wherever it stands, and the list opens on its
        // first page, strongest first. With the mark on another page the line under the
        // rows says which, lettered where a notice is: nothing else would show that the
        // pick is still held, and no row moves to say it.
        for (unsigned i = 0; i < count; ++i) {
            if (order_[i] != current->bssid) continue;
            if (i / PageSize != page_) {
                std::snprintf(text, sizeof(text), "PICKED NETWORK IS ON PAGE %u", i / PageSize + 1);
                c.text(8, 191, text, p.secondary);
            }
            break;
        }
    }
    if (view_ == View::TargetsFromPlot) {
        const theme::RailItem rail[] = {{0, "PLOT"}, {RailThru, "PREV", false, page_ > 0},
                                        {RailRad, "NEXT", false, page_ + 1 < pages_}};
        theme::drawRail(c, Footer, rail, 3);
    } else {
        const theme::RailItem rail[] = {{0, "PREV", false, page_ > 0}, {RailNext, "NEXT", false, page_ + 1 < pages_}};
        theme::drawRail(c, Footer, rail, 2);
    }
}

void SignalViews::render(Canvas& c, const signal::Snapshot& s, const signal::TargetList& list,
                         bool rawAvailable, const char* notice, std::optional<Mode> opening) {
    if (!active()) return;
    launchPending_ = opening.has_value();
    if (!launchPending_) updatePosture(s);
    topRail(c, s, wantsTargets(), automatic_);
    shownChannel_ = !wantsTargets() && !launchPending_ && rawAvailable && s.hasTarget ? s.target.channel : 0;
    if (shownChannel_) plotted_ = s.target;
    if (wantsTargets()) drawTargets(c, s.hasTarget ? &s.target : nullptr, list, notice, false);
    else {
        const bool radar = view_ == View::Rad;
        drawPlots(c, s, radar, shownChannel_ != 0, launchPending_ ? nullptr : notice, reducedMotion_);
        if (!launchPending_) drawPlotFooter(c, radar, automatic_);
    }
    if (opening) {
        const auto& p = c.palette();
        c.fillRect(0, Footer, Width, Height - Footer, p.panel);
        c.fillRect(0, Footer, 3, Height - Footer, p.accent);
        char label[32];
        std::snprintf(label, sizeof(label), "OPENING %s", ModeMenu::name(*opening));
        theme::drawLabel(c, 12, Footer + 3, label, p.text);
        c.text(12, Footer + 23, "RESTART REQUESTED", p.secondary);
        return;
    }
    modes_.drawKey(c);
    // The list and the plot go on under a sheet: the survey runs until the answer.
    modes_.render(c, Mode::Vision, modeRows_);
    question_.render(c, canHandOff(), activity_);
}

void SignalViews::ask(const ScanObservation& network, bool fromPlot) {
    asked_ = network;
    askedOf_ = fromPlot ? Asked::Plot : Asked::Row;
    // The sheet names the network as its row does. The name is display data.
    char subject[48];
    const auto ssid = name(network);
    std::snprintf(subject, sizeof(subject), "%.*s  CH%u", int(ssid.size()), ssid.data(),
                  unsigned(network.channel));
    question_.ask(questions::OpenVision, subject);
}

// The way to the Spectrum image can close while the sheet is up, as when an export starts.
bool SignalViews::canHandOff() const {
    switch (askedOf_) {
        case Asked::Plot: return shownChannel_ != 0 && shownChannel_ == asked_.channel;
        case Asked::Spectrum: return modeRows_[unsigned(Mode::Spectrum)].open;
        case Asked::Fpv: return modeRows_[unsigned(Mode::Fpv)].open;
        case Asked::Row: break;
    }
    return handoff_;
}

void SignalViews::renderRaw(Canvas& c, const signal::RawSnapshot& s, const char* captureError,
                            const signal::BeaconSnapshot* network) {
    if (!active() || wantsTargets()) return;
    updatePosture(s);
    const bool radar = view_ == View::Rad;
    const auto& p = c.palette();
    bothShown_ = network && network->watching;
    const bool networkPlotted = bothShown_ && plotNetwork_;
    topRail(c, s, false, automatic_);
    theme::drawHeading(c, radar ? "RAD" : "THRU");
    char label[64];
    Drawn drawn;
    if (bothShown_) {
        // The network keeps the place it has beside the heading in Recon, and the button
        // says which reading a tap would plot.
        theme::drawText(c, NameX, 26, name(network->network), NameCells, p.text);
        char address[18];
        formatBssid(address, network->network.bssid);
        c.text(NameX, 37, address, p.secondary);
        theme::drawButton(c, RawX, RawY, RawW, RawH, networkPlotted ? "PLOT RAW I/Q" : "PLOT NETWORK",
                          true, false, true);
        const Layer beacons{*network, Beacons}, power{s, Raw};
        drawn = networkPlotted ? drawSpatial(c, beacons, radar, reducedMotion_, &power, "NETWORK FIELD")
                               : drawSpatial(c, power, radar, reducedMotion_, &beacons, "RAW I/Q FIELD");
        drawBothEvidence(c, s, *network, networkPlotted);
    } else {
        std::snprintf(label, sizeof(label), "RAW I/Q   %d MHz", s.centerMHz);
        c.text(NameX, 26, label, p.text);
        if (s.hasBurst) std::snprintf(label, sizeof(label), "%d MHz SPAN   GAIN %u", s.rateMHz, unsigned(s.gainIndex));
        else std::snprintf(label, sizeof(label), "%d MHz SPAN", s.rateMHz);
        c.text(NameX, 37, label, p.secondary);
        drawn = drawSpatial(c, {s, Raw}, radar, reducedMotion_);
        drawRawEvidence(c, s);
    }
    // The caption speaks for the reading that is plotted. With both locks on the plot it
    // says which mark is whose.
    const signal::DirectionPlot& plotted = networkPlotted ? static_cast<const signal::DirectionPlot&>(*network) : s;
    Cue fitted;
    const char* sweepCue = drawn.companion && plotted.locked && drawn.lock ?
        (networkPlotted ? "CROSS = NETWORK LOCK / BOX = RAW I/Q LOCK" : "CROSS = RAW I/Q LOCK / BOX = NETWORK LOCK") :
        orientationCue(fitted, plotted, drawn);
    const char* cue = networkPlotted ? (
        !network->heard ? "NO BEACON FROM THIS NETWORK YET" :
        !network->fresh ? "BEACONS STOPPED / LAST LEVEL HELD" :
        !network->poseFresh ? "HOLD STILL / FIRST ZERO FLAT, SCREEN UP FOR 1 SEC" : sweepCue) :
        !s.hasBurst ? "WAITING FOR FIRST RAW I/Q BURST" :
        !s.fresh ? "LAST BURST HELD / WAITING FOR NEW I/Q" :
        s.clipped ? "CLIPPED BURST / SPATIAL SAMPLE SKIPPED" :
        s.gainChanged ? "GAIN CHANGED IN BURST / SPATIAL SAMPLE SKIPPED" :
        !s.poseFresh ? "HOLD STILL / FIRST ZERO FLAT, SCREEN UP FOR 1 SEC" : sweepCue;
    if (captureError && *captureError) theme::drawMessage(c, 178, captureError);
    else c.text(8, 180, cue, p.text);
    drawPlotFooter(c, radar, automatic_);
    std::snprintf(traceLine_, sizeof(traceLine_), "TRACE THE BAND AT %d MHz", s.centerMHz);
    drawRawModes(c);
}

void SignalViews::renderRawTargets(Canvas& c, const signal::TargetList& list, const ScanObservation* current,
                                   const char* notice) {
    if (!wantsTargets()) return;
    const auto& p = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, 17, p.panel);
    c.text(8, 5, "VISION / PASSIVE SCAN", p.secondary);
    drawTargets(c, current, list, notice, true);
    drawRawModes(c);
}

void SignalViews::rawModeRows(ModeRow* rows) const {
    rows[unsigned(Mode::Wardrive)] = {"RESTART INTO THE SURVEY"};
    rows[unsigned(Mode::Vision)] = {"PLOTS ONE SIGNAL AS YOU MOVE"};
    rows[unsigned(Mode::Spectrum)] = {traceLine_};
    rows[unsigned(Mode::Fpv)] = modeRows_[unsigned(Mode::Fpv)];
}

void SignalViews::drawRawModes(Canvas& c) {
    modes_.drawKey(c);
    ModeRow rows[ModeCount];
    rawModeRows(rows);
    modes_.render(c, Mode::Vision, rows);
}

void SignalViews::choosePlot(View chosen) {
    automatic_ = !automatic_ && chosen == view_;
    view_ = lastPlot_ = chosen;
    candidate_ = View::Closed;
}

RawAction SignalViews::touchRaw(int x, int y, ScanObservation* selected) {
    if (!active() || x < 0 || x >= Width || y < 0 || y >= Height) return RawAction::None;
    ModeRow open[ModeCount];
    rawModeRows(open);
    switch (modes_.touch(x, y, Mode::Vision, open)) {
        case ModeMenu::Pick::None: break;
        // The plot stays up until the unit restarts, so a restart that fails can say so.
        case ModeMenu::Pick::Wardrive: return RawAction::Recon;
        case ModeMenu::Pick::Fpv: return RawAction::Fpv;
        case ModeMenu::Pick::Spectrum:
            view_ = View::Closed;
            return RawAction::Spectrum;
        default: return RawAction::None;
    }
    if (wantsTargets()) {
        if (y >= Footer) {
            if (touchTargetRail(x)) return RawAction::Plot;
        } else if (const auto* ap = targetAt(x, y); selected && ap && instrumentTarget(*ap)) {
            *selected = *ap;
            return RawAction::Select;
        }
        return RawAction::None;
    }
    if (y < Footer) {
        // The button is there to tap only on a page that drew it.
        if (bothShown_ && x >= RawX && x < RawX + RawW && y >= RawY && y < RawY + RawH)
            plotNetwork_ = !plotNetwork_;
        return RawAction::None;
    }
    if (x < RailThru) {
        view_ = View::TargetsFromPlot;
        page_ = rows_ = 0;
        sortDue_ = true;
        selectionError_ = nullptr;
        return RawAction::Targets;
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
    if (!active() || launchPending_ || x < 0 || x >= Width || y < 0 || y >= Height) return false;
    if (question_.active()) {
        if (question_.touch(x, y, canHandOff()) != Modal::Answer::Proceed) return false;
        selectionError_ = nullptr;
        switch (askedOf_) {
            case Asked::Spectrum: chosenMode_ = Mode::Spectrum; return false;
            case Asked::Fpv: chosenMode_ = Mode::Fpv; return false;
            case Asked::Plot: requestedChannel_ = asked_.channel; return false;
            case Asked::Row: break;
        }
        selected = asked_.bssid;
        return true;
    }
    const auto pick = modes_.touch(x, y, Mode::Vision, modeRows_);
    switch (pick) {
        case ModeMenu::Pick::None: break;
        case ModeMenu::Pick::Wardrive:
            view_ = View::Closed;
            return false;
        case ModeMenu::Pick::Spectrum:
        case ModeMenu::Pick::Fpv:
            // A paused or stopped survey has nothing to lose to the instrument.
            selectionError_ = nullptr;
            if (!spectrumAsks_) chosenMode_ = pick == ModeMenu::Pick::Fpv ? Mode::Fpv : Mode::Spectrum;
            else {
                askedOf_ = pick == ModeMenu::Pick::Fpv ? Asked::Fpv : Asked::Spectrum;
                question_.ask(askedOf_ == Asked::Fpv ? questions::OpenFpv : questions::OpenSpectrum);
            }
            return false;
        default: return false;
    }
    if (wantsTargets()) {
        if (y >= Footer) {
            touchTargetRail(x);
        } else if (const auto* ap = targetAt(x, y)) {
            if (handoff_ && ap->channel != 14) {
                ask(*ap, false);
                return false;
            }
            selected = ap->bssid;
            return true;
        }
    } else if (y >= Footer) {
        if (x < RailThru) { view_ = View::TargetsFromPlot; rows_ = 0; sortDue_ = true; }
        else choosePlot(x < RailRad ? View::Thru : View::Rad);
    } else if (x >= RawX && x < RawX + RawW && y >= RawY && y < RawY + RawH) {
        // The button is drawn only while the Spectrum image can take the plot.
        if (shownChannel_) ask(plotted_, true);
    }
    return false;
}

const ScanObservation* SignalViews::targetAt(int x, int y) const {
    if (x < 8 || x >= 312 || y < ListY || (y - ListY) % RowStep >= RowHeight) return nullptr;
    const unsigned row = unsigned(y - ListY) / RowStep;
    return row < rows_ ? &shown_[row] : nullptr;
}

bool SignalViews::touchTargetRail(int x) {
    const bool fromPlot = view_ == View::TargetsFromPlot;
    if (fromPlot && x < RailThru) {
        view_ = lastPlot_;
        selectionError_ = nullptr;
        return true;
    }
    const bool next = x >= (fromPlot ? RailRad : RailNext);
    if (next ? page_ + 1 >= pages_ : page_ == 0) return false;
    if (next) ++page_;
    else --page_;
    rows_ = 0;
    selectionError_ = nullptr;
    sortDue_ = true;
    return false;
}
} // namespace warhog::ui
