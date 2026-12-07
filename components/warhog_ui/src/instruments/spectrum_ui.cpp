#include "warhog/spectrum_ui.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace warhog::ui {
namespace {
constexpr int X = 37, LastX = X + spectrum::Columns - 1;
constexpr int TraceTop = 51, TraceBottom = 108, WaterY = 114;
constexpr int IsoX = 35, IsoWidth = 216, IsoY = 144, IsoRows = 24;
// SWEEP ends a column short of the mode key, which has the header's corner.
constexpr int SweepX = 203, SweepEnd = ModeMenu::KeyX - 1, HeaderH = 36, FootY = 200;
constexpr int SweepBottom = 139, HighBandX = 84, PauseX = 160, TraceButtonX = 240;
constexpr int StatusY = 185, SetupStatusY = 38;
constexpr int ActivityX = 37, ActivityEnd = 116, LegendY = 37;
constexpr int HistoryStatusX = 207, StatusEnd = Width - theme::Margin;
constexpr int OlderX = 176, NewerX = 247;
// AUTO PK or LATEST fills the end of the readout strip, above the history steps.
constexpr int ReadoutButtonX = 258, ReadoutButtonY = 158, ReadoutButtonWidth = 58, ReadoutButtonHeight = 18;
constexpr int BrowseY = 179;
struct BandLimits { int minMHz, maxMHz; };
constexpr BandLimits bandLimits(int centerMHz) {
    return centerMHz < 3000 ? BandLimits{2400, 2483} : BandLimits{5150, 5895};
}
// Each pixel on the front ridge represents a half-open group of spectrum columns.
constexpr int isoColumnStart(int dx) { return dx * spectrum::Columns / (IsoWidth + 1); }
static_assert(IsoWidth + 1 <= spectrum::Columns);
const int8_t* isoPeakColumn(const int8_t* values, int dx) {
    return std::max_element(values + isoColumnStart(dx), values + isoColumnStart(dx + 1));
}
// Plot toolbar edges. Each label keeps the same clearance, so the widths follow the words.
constexpr int Tool[] = {0, 70, 140, 222, Width};
constexpr int ArmX = 271;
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
// Cool shadows, coral shoulders and a pale hot end. Daylight reverses lightness.
constexpr auto ClassicRamp = heatRamp(Classic.panel, 0x2392, 0xEBEF, 0xFF72);
constexpr auto DaylightRamp = heatRamp(Daylight.panel, 0x7D37, 0xA2F0, 0x5847);
const HeatRamp& heatColors(const Canvas& c) {
    return &c.palette() == &Daylight ? DaylightRamp : ClassicRamp;
}
// Paint horizontal spans in framebuffer order. A missing sweep column has its
// ridge below the plot, so it cannot join the spans on either side of a gap.
template<size_t N>
void fillSpectrum(Canvas& c, const std::array<uint8_t, N>& ridge, int left, int top, int bottom) {
    const auto& heat = heatColors(c);
    const int highest = *std::min_element(ridge.begin(), ridge.end());
    for (int y = bottom; y > highest; --y) {
        const auto ink = heat[(bottom - y) * 15 / (bottom - top)];
        for (size_t i = 0; i < N;) {
            while (i < N && ridge[i] >= y) ++i;
            const auto start = i;
            while (i < N && ridge[i] < y) ++i;
            if (i > start) c.fillRect(left + start, y, i - start, 1, ink);
        }
    }
}
bool heatInk(const Canvas& c, uint16_t pixel) {
    const auto& heat = heatColors(c);
    return std::find(heat.begin(), heat.end(), pixel) != heat.end();
}
// The contour is text ink, and the hot end of the key is nearly that same lightness:
// a line drawn on the fill disappears into a peak. Where text meets the fill, leave the
// page color between them. On the isometric view the same gap keeps the front ridge
// apart from the ridges behind it. The frame is left alone.
void liftContour(Canvas& c, int left, int top, int right, int bottom, bool ridges) {
    const auto ink = c.palette().text;
    const auto page = c.palette().background;
    uint16_t behind[IsoRows]{};
    int behindCount = 0;
    if (ridges) {
        const auto& p = c.palette();
        behind[behindCount++] = p.secondary;
        behind[behindCount++] = p.muted;
        for (int age = 1; age < IsoRows; ++age) {
            if (age % 4 == 0) continue;
            behind[behindCount++] = lerp565<IsoRows - 1>(p.muted, p.edge, age);
        }
    }
    // The status bar uses the same panel ink as the lowest heat step.
    const int look = std::max(LegendY + 11, top - 6);
    for (int y = look; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) {
            if (c.readPixel(x, y) != ink) continue;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = x + dx, ny = y + dy;
                    // A chevron and the top of a ridge sit just above the fill. Separate those
                    // too, without walking out into the labels beside the plot.
                    if (nx < left || nx > right || ny < look || ny > bottom) continue;
                    const auto pixel = c.readPixel(nx, ny);
                    if (heatInk(c, pixel)) {
                        c.drawPixel(nx, ny, page);
                        continue;
                    }
                    for (int i = 0; i < behindCount; ++i) {
                        if (pixel == behind[i]) {
                            c.drawPixel(nx, ny, page);
                            break;
                        }
                    }
                }
            }
        }
    }
}
void heatKey(Canvas& c, int y, int height) {
    const auto& heat = heatColors(c);
    for (int dy = 0; dy < height; ++dy)
        c.fillRect(300, y + dy, 6, 1, heat[(height - 1 - dy) * 15 / (height - 1)]);
    c.text(308, y, "HI", c.palette().secondary);
    c.text(308, y + height - 8, "LO", c.palette().secondary);
}
template<size_t N>
int cycle(int current, const int (&choices)[N]) {
    const auto it = std::find(std::begin(choices), std::end(choices), current);
    return it == std::end(choices) || it + 1 == std::end(choices) ? choices[0] : *(it + 1);
}
void headerButton(Canvas& c, int x, int width, const char* label) {
    const auto& p = c.palette();
    theme::drawControlSurface(c, x + 2, 4, width - 5, HeaderH - 9, true, false);
    const int labelWidth = int(std::strlen(label)) * 6;
    const int left = x + (width - labelWidth - 11) / 2;
    theme::drawChevron(c, left + labelWidth + 5, 13, p.secondary);
    c.text(left, 14, label, p.text);
}
// Values share a left edge with their captions within each setup group.
void setupValue(Canvas& c, int x, int y, const char* name, const char* value) {
    c.text(x, y, name, c.palette().secondary);
    theme::drawLabel(c, x, y + 11, value, c.palette().text);
}
void setupStep(Canvas& c, int x, int y, int width, const char* sign, bool enabled) {
    if (enabled) {
        theme::drawLabel(c, x + (width - theme::labelWidth(sign))/2, y + 8, sign, c.palette().text);
    } else {
        theme::drawButton(c, x + 2, y + 2, width - 4, 27, sign, false, false);
    }
}
void centered(Canvas& c, int x, int y, const char* label, uint16_t color) {
    c.text(x - int(std::strlen(label)) * 3, y, label, color);
}
// A narrow gutter groups the plot's two view controls or the sweep's two bands.
void plotRail(Canvas& c, const theme::RailItem* items, int count) {
    theme::drawRail(c, FootY, items, count);
    c.fillRect(items[2].x - 2, FootY, 4, Height - FootY, c.palette().background);
}
// The frequency ruler under every plot. Its ends and its middle carry a tick three rows
// long, and a label under each. A label starts one row below its tick and ends one row
// above the readout strip: drawn a row higher, its digits touched the tick.
constexpr int RulerY = 146, AxisLabelY = RulerY + 4;
void frequencyRuler(Canvas& c, int x, int width) {
    const auto& p = c.palette();
    c.fillRect(x, RulerY, width + 1, 1, p.edge);
    for (int division = 0; division <= 8; ++division) {
        const int tick = x + division * width / 8;
        c.fillRect(tick, RulerY, 1, division % 4 == 0 ? 3 : 2, p.secondary);
    }
}
void axis(Canvas& c, int x, int width, int center, int rate) {
    char value[12];
    const auto& p = c.palette();
    frequencyRuler(c, x, width);
    std::snprintf(value, sizeof(value), "%d", center - rate / 2);
    centered(c, x, AxisLabelY, value, p.secondary);
    std::snprintf(value, sizeof(value), "%d MHz", center);
    centered(c, x + width / 2, AxisLabelY, value, p.text);
    std::snprintf(value, sizeof(value), "%d", center + rate / 2);
    centered(c, x + width, AxisLabelY, value, p.secondary);
}
// A measurement takes one line of instrument space. The large numeric fields
// stay at fixed columns as the peak moves or a manual marker replaces it.
void readoutSurface(Canvas& c) {
    c.fillRect(4, 158, Width - 8, 18, c.palette().panel);
}
void measurement(Canvas& c, const char* source, double mhz, double dbfs, bool rounded) {
    const auto& p = c.palette();
    char frequency[16], level[16];
    std::snprintf(frequency, sizeof(frequency), "%.3f", mhz);
    std::snprintf(level, sizeof(level), rounded ? "%.0f" : "%.1f", dbfs);
    c.text(9, 164, source, p.accent);
    theme::drawLabel(c, 39, 160, frequency, p.text);
    c.text(39 + theme::labelWidth(frequency) + 3, 166, "MHz", p.secondary);
    c.fillRect(154, 161, 1, 12, p.edge);
    theme::drawLabel(c, 163, 160, level, p.text);
    c.text(163 + theme::labelWidth(level) + 3, 166, "dBFS", p.secondary);
}
void emptyMeasurement(Canvas& c, const char* label) {
    c.text(theme::Margin, 163, label, c.palette().secondary);
}
void burstComparison(Canvas& c, const spectrum::Frame& frame, int marker, int x, int differenceX, int differenceY) {
    char label[32];
    std::snprintf(label, sizeof(label), "MED %.1f dBFS", double(frame.medianDbfs));
    c.text(x, 177, label, c.palette().secondary);
    if (marker < 0 && !frame.hasPeak) return;
    const double level = marker >= 0 ? frame.dbfs[marker] : frame.peakDbfs;
    std::snprintf(label, sizeof(label), "%+.0f dB VS MED", level - frame.medianDbfs);
    c.text(differenceX, differenceY, label, c.palette().text);
}
void historyStep(Canvas& c, int left, int right, const char* label, bool enabled) {
    const auto& p = c.palette();
    theme::drawControlSurface(c, left + 1, BrowseY + 1, right - left - 2, FootY - BrowseY - 2, enabled, false);
    theme::drawLabel(c, (left + right - theme::labelWidth(label)) / 2,
                     BrowseY + (FootY - BrowseY - 14) / 2, label, enabled ? p.text : p.muted);
}
// The chevron over the strongest peak. A peak near full scale keeps it inside the plot
// frame, clear of the legend row above.
void marker(Canvas& c, int x, int y, uint16_t ink) {
    y = std::max(y, TraceTop + 5);
    c.drawLine(x - 3, y - 5, x, y - 2, ink);
    c.drawLine(x, y - 2, x + 3, y - 5, ink);
}
// Break horizontal runs so the maximum is recognizable beside the live trace.
// Draw every slope, including a peak confined to a single frequency column.
void holdSegment(Canvas& c, int x0, int y0, int x1, int y1) {
    if (y0 != y1 || (x1 & 7) < 4) c.drawLine(x0, y0, x1, y1, c.palette().secondary);
}
void grid(Canvas& c, int bottom, int floorDb) {
    const auto& p = c.palette();
    const uint16_t guide = lerp565(p.background, p.edge, 5);
    c.drawRect(X - 1, TraceTop - 1, spectrum::Columns + 2, bottom - TraceTop + 3, p.edge);
    for (int i = 0; i <= 3; ++i) {
        const int y = TraceTop + i * (bottom - TraceTop) / 3;
        char tick[16];
        std::snprintf(tick, sizeof(tick), "%d", i * floorDb / 3);
        c.text(X - 3 - int(std::strlen(tick)) * 6, y - 3, tick, p.secondary);
        c.drawLine(X - 2, y, X, y, p.edge);
        for (int x = X + 1; x <= LastX; x += 4) c.drawPixel(x, y, guide);
    }
    for (int i = 0; i <= 4; ++i) {
        const int x = X + i * (spectrum::Columns - 1) / 4;
        for (int y = TraceTop; y < bottom; y += (i == 2 ? 2 : 4)) c.drawPixel(x, y, guide);
    }
}
} // namespace

void SpectrumUi::setGainMax(int value) {
    gainMax_ = std::clamp(value, 0, 89);
    settings_.gainIndex = std::min(settings_.gainIndex, gainMax_);
}
void SpectrumUi::setTuneFailed() {
    setStatus("TUNE FAILED / CHANGE CENTRE FREQUENCY TO RETRY", SpectrumReceiver::TuneFailed);
}
void SpectrumUi::setNotice(const char* message) {
    std::snprintf(error_, sizeof(error_), "%s", message ? message : "");
    retryMessage_ = false;
}
void SpectrumUi::setStatus(const char* error, SpectrumReceiver receiver) {
    receiver_ = receiver;
    setNotice(error);
    retryMessage_ = receiver == SpectrumReceiver::Retrying;
    if (error_[0]) markGap();
}
void SpectrumUi::resetCapture() {
    next_ = rows_ = 0;
    marker_ = -1;
    historyAge_ = 0;
    capture_ = Capture::Live;
    gapPending_ = false;
}
bool SpectrumUi::supportsCenter(int centerMHz) {
    const auto limits = bandLimits(centerMHz);
    return centerMHz >= limits.minMHz && centerMHz <= limits.maxMHz;
}
bool SpectrumUi::setInitialCenter(int centerMHz) {
    if (!supportsCenter(centerMHz)) return false;
    settings_.centerMHz = centerMHz;
    if (centerMHz < 3000) lastLowMHz_ = centerMHz;
    else lastHighMHz_ = centerMHz;
    setup_ = sweeping_ = iso_ = false;
    resetCapture();
    setStatus(nullptr);
    return true;
}
SpectrumAction SpectrumUi::startSweep(bool highBand) {
    setup_ = false;
    sweeping_ = true;
    resetCapture();
    sweep_.reset(highBand);
    shownSweepMs_ = 0;
    // Each dwell tunes independently. A failed trace tune cannot stop a sweep,
    // but a receiver which never initialized cannot make the first dwell.
    if (receiver_ != SpectrumReceiver::Unavailable) setStatus(nullptr);
    return SpectrumAction::Reconfigure;
}
void SpectrumUi::finishSweepDwell(const spectrum::Sweep::Dwell* dwell, uint64_t passElapsedMs) {
    if (!sweeping_ || frozen()) return;
    sweep_.advance(dwell);
    shownSweepMs_ = passElapsedMs;
    if (dwell) setStatus(nullptr);
    else if (!error_[0]) setStatus("MISSED DWELL");
}
SpectrumAction SpectrumUi::openTrace(int peak) {
    if (settings_.centerMHz < 3000) lastLowMHz_ = settings_.centerMHz;
    else lastHighMHz_ = settings_.centerMHz;
    resetCapture();
    sweeping_ = iso_ = false;
    if (peak < 0) {
        settings_.centerMHz = sweep_.lowMHz() < 3000 ? lastLowMHz_ : lastHighMHz_;
    } else {
        const int khz = sweep_.column(peak).frequencyKHz;
        const int nearestMHz = (khz + 500) / 1000;
        // Leave room between the selected peak and the DC-removal notch, even at 4 MS/s.
        settings_.centerMHz = nearestMHz > sweep_.lowMHz() ? nearestMHz - 1 : nearestMHz + 1;
        marker_ = peakColumn((khz - settings_.centerMHz * 1000) * 1000.f);
    }
    return SpectrumAction::Reconfigure;
}
void SpectrumUi::ingest(const spectrum::Frame& frame) {
    if (sweeping_ || frozen()) return;
    history_[next_] = frame;
    gapBefore_[next_] = gapPending_;
    gapPending_ = false;
    if (hold_) {
        if (!rows_) std::copy_n(frame.dbfs, spectrum::Columns, maximum_.begin());
        else for (int i = 0; i < spectrum::Columns; ++i)
            maximum_[i] = std::max(maximum_[i], frame.dbfs[i]);
    }
    next_ = (next_ + 1) % Depth;
    rows_ = std::min(rows_ + 1, Depth);
    setStatus(nullptr);
    if (triggerArmed() && frame.hasPeak && frame.peakDbfs >= triggerDbfs_) {
        capture_ = Capture::Triggered;
        marker_ = -1;
        historyAge_ = 0;
        markGap();
    }
}
const spectrum::Frame& SpectrumUi::row(int age) const {
    return history_[(next_ + Depth - 1 - age) % Depth];
}
int SpectrumUi::peakColumn(float offsetHz) const {
    const float offset = offsetHz / (float(settings_.rateMHz) * 1e6f);
    // A peak just below +Fs/2 can belong to the first bin of the shifted FFT.
    const int fftBin = std::clamp(int(std::lround((0.5f + offset) * settings_.fftSize)),
                                  0, settings_.fftSize) % settings_.fftSize;
    return fftBin / (settings_.fftSize / spectrum::Columns);
}
int SpectrumUi::level(int db, int height) const {
    return (std::clamp(db, floorDb_, 0) - floorDb_) * height / -floorDb_;
}

void SpectrumUi::drawTrace(Canvas& c) const {
    const auto& p = c.palette();
    constexpr int h = TraceBottom - TraceTop;
    c.fillRect(X, TraceTop, spectrum::Columns, h + 1, lerp565(p.background, p.panel, 4));
    std::array<uint8_t, spectrum::Columns> ridge;
    if (rows_) {
        const auto& frame = row(historyAge_);
        for (int i = 0; i < spectrum::Columns; ++i)
            ridge[i] = TraceBottom - level(frame.dbfs[i], h);
        fillSpectrum(c, ridge, X, TraceTop, TraceBottom);
    }
    grid(c, TraceBottom, floorDb_);
    if (triggerDbfs_) {
        const int y = TraceBottom - level(triggerDbfs_, h);
        for (int x = X; x < LastX; x += 6) c.drawLine(x, y, x + 2, y, p.muted);
    }
    if (rows_) {
        const auto& frame = row(historyAge_);
        Clipped plot(c, X, TraceTop, spectrum::Columns, h + 1);
        if (hold_) {
            int previous = TraceBottom - level(maximum_[0], h);
            for (int i = 1; i < spectrum::Columns; ++i) {
                const int y = TraceBottom - level(maximum_[i], h);
                holdSegment(c, X + i - 1, previous, X + i, y);
                previous = y;
            }
        }
        for (int i = 1; i < spectrum::Columns; ++i)
            c.drawLine(X + i - 1, ridge[i - 1], X + i, ridge[i], p.text);
        if (frame.hasPeak) {
            const int peak = peakColumn(frame.peakOffsetHz);
            for (unsigned i = 0; i < std::min(frame.peakCount, unsigned(spectrum::MaxPeaks)); ++i) {
                const int other = peakColumn(frame.peaks[i].offsetHz);
                if (other == peak) {
                    marker(c, X + peak, TraceBottom - level(frame.dbfs[peak], h), p.text);
                    continue;
                }
                const int y = std::max(TraceBottom - level(frame.dbfs[other], h) - 2, TraceTop + 4);
                c.drawLine(X + other, y - 4, X + other, y, p.secondary);
                c.drawLine(X + other - 2, y - 4, X + other + 2, y - 4, p.secondary);
            }
        }
    }
    const auto& heat = heatColors(c);
    for (int age = 0; age < rows_; ++age) {
        const auto& values = row(age).dbfs;
        for (int i = 0; i < spectrum::Columns; ++i)
            c.drawPixel(X + i, WaterY + age, heat[level(values[i], 15)]);
        if (gapBefore_[(next_ + Depth - 1 - age) % Depth])
            c.fillRect(X - 6, WaterY + age, 5, 1, p.text);
    }
    if (rows_) c.text(6, WaterY, "NOW", p.secondary);
    if (rows_ >= 16) {
        char age[16];
        std::snprintf(age, sizeof(age), "-%d", rows_ - 1);
        c.text(6, WaterY + rows_ - 8, age, p.muted);
    }
    heatKey(c, WaterY, Depth);
    if (marker_ >= 0 && rows_) {
        const int x = X + marker_;
        {
            Clipped trace(c, X, TraceTop, spectrum::Columns, h + 1);
            for (int y = TraceTop; y <= TraceBottom; y += 4) c.drawPixel(x, y, p.text);
            c.drawRect(x - 2, ridge[marker_] - 2, 5, 5, p.text);
        }
        // Empty history rows and the frequency ruler stay clear of the cursor.
        Clipped history(c, X, WaterY, spectrum::Columns, rows_);
        for (int age = 0; age < rows_; age += 4) c.drawPixel(x, WaterY + age, p.text);
        if (frozen()) c.drawRect(x - 2, WaterY + historyAge_ - 2, 5, 5, p.text);
    }
    if (frozen() && rows_)
        c.fillRect(LastX + 2, WaterY + historyAge_, 5, 1, p.text);
    liftContour(c, X, TraceTop, LastX, TraceBottom, false);
    axis(c, X, spectrum::Columns - 1, settings_.centerMHz, settings_.rateMHz);
}

void SpectrumUi::drawHistory(Canvas& c) const {
    const auto& p = c.palette();
    constexpr int h = 40;
    // Front to back. Clipping older ridges against nearer silhouettes keeps
    // crossing traces legible without allocating an auxiliary framebuffer.
    std::array<int16_t, Width> horizon;
    horizon.fill(Height);
    c.drawLine(IsoX, IsoY, IsoX + IsoWidth, IsoY, p.edge);
    c.drawLine(IsoX, IsoY, IsoX + 2 * (IsoRows - 1), IsoY - 2 * (IsoRows - 1), p.edge);
    c.drawLine(IsoX + IsoWidth, IsoY, IsoX + IsoWidth + 2 * (IsoRows - 1),
               IsoY - 2 * (IsoRows - 1), p.edge);
    for (int age = 0; age < std::min(rows_, IsoRows); age += 4) {
        const int x = IsoX + IsoWidth + age * 2;
        c.fillRect(x + 1, IsoY - age * 2, 3, 1, p.secondary);
    }
    for (int age = 0; age < std::min(rows_, IsoRows); ++age) {
        const auto& values = row(age).dbfs;
        const int base = IsoY - age * 2;
        if (gapBefore_[(next_ + Depth - 1 - age) % Depth])
            c.fillRect(IsoX + IsoWidth + age * 2 + 2, base, 5, 1, p.text);
        std::array<uint8_t, IsoWidth + 1> ridge;
        for (int dx = 0; dx <= IsoWidth; ++dx) {
            // Preserve a one-column spike when compressing onto the front edge.
            ridge[dx] = base - level(*isoPeakColumn(values, dx), h);
        }
        if (age == 0) fillSpectrum(c, ridge, IsoX, IsoY - h, IsoY);
        const auto ridgeInk = age == 0 ? p.text : age % 4 == 0 ? p.secondary
            : lerp565<IsoRows - 1>(p.muted, p.edge, age);
        int previous = ridge.front();
        for (int dx = 0; dx <= IsoWidth; ++dx) {
            const int y = ridge[dx];
            const int x = IsoX + dx + age * 2;
            const int top = std::min(previous, y);
            const int bottom = std::min(std::max(previous, y), int(horizon[x]) - 1);
            if (top <= bottom)
                c.drawLine(x, top, x, bottom, ridgeInk);
            // A descending edge occupies this column all the way up to the previous height.
            horizon[x] = std::min(horizon[x], int16_t(top));
            previous = y;
        }
    }
    if (rows_) {
        const auto xFor = [](int bin) {
            return IsoX + ((bin + 1) * (IsoWidth + 1) - 1) / spectrum::Columns;
        };
        const auto& front = row(0);
        if (front.hasPeak && front.peakCount) {
            const int peak = peakColumn(front.peakOffsetHz);
            if (peakColumn(front.peaks[0].offsetHz) == peak) {
                Clipped frontColumns(c, IsoX, TraceTop, IsoWidth + 1, IsoY - TraceTop + 1);
                marker(c, xFor(peak), IsoY - level(front.dbfs[peak], h), p.text);
            }
        }
        if (marker_ >= 0) {
            Clipped frontRidge(c, IsoX, IsoY - h, IsoWidth + 1, h + 1);
            c.drawRect(xFor(marker_) - 2, IsoY - level(front.dbfs[marker_], h) - 2, 5, 5, p.text);
        }
        liftContour(c, IsoX, IsoY - h, IsoX + IsoWidth, IsoY, true);
        if (hold_) {
            // Hold uses the same columns as the front ridge. Paint it after the halo
            // so a one-pixel difference survives, keeping the live ridge and marks on top.
            int previous = IsoY - level(*isoPeakColumn(maximum_.data(), 0), h);
            for (int dx = 0; dx <= IsoWidth; ++dx) {
                const int x = IsoX + dx;
                const int y = IsoY - level(*isoPeakColumn(maximum_.data(), dx), h);
                if (previous != y || (x & 7) < 4) {
                    for (int py = std::min(previous, y); py <= std::max(previous, y); ++py) {
                        if (c.readPixel(x, py) != p.text) c.drawPixel(x, py, p.secondary);
                    }
                }
                previous = y;
            }
        }
    }
    c.text(theme::Margin, 51, "PAST", p.muted);
    c.text(theme::Margin, 136, "NOW", p.text);
    heatKey(c, 62, Depth);
    axis(c, IsoX, IsoWidth, settings_.centerMHz, settings_.rateMHz);
}

const char* SpectrumUi::readoutButtonLabel() const {
    if (!rows_) return nullptr;
    if (marker_ >= 0) return "AUTO PK";
    return historyAge_ ? "LATEST" : nullptr;
}

void SpectrumUi::drawReadouts(Canvas& c) const {
    char label[64];
    const auto& p = c.palette();
    const auto& frame = row(historyAge_);
    readoutSurface(c);
    if (!rows_) {
        const char* empty = "WAITING FOR FIRST I/Q BURST";
        if (receiver_ == SpectrumReceiver::Unavailable || receiver_ == SpectrumReceiver::TuneFailed)
            empty = "NO BURSTS CAPTURED";
        else if (frozen()) empty = "RESUME TO CAPTURE A BURST";
        emptyMeasurement(c, empty);
    } else if (marker_ >= 0) {
        // Read the bin that produced the displayed maximum in this burst.
        const int group = settings_.fftSize / spectrum::Columns;
        const int bin = marker_ * group + frame.binInColumn[marker_];
        const double mhz = settings_.centerMHz +
            settings_.rateMHz * (double(bin) / settings_.fftSize - 0.5);
        measurement(c, "MARK", mhz, frame.dbfs[marker_], true);
    } else if (frame.hasPeak) {
        measurement(c, "PEAK", settings_.centerMHz + frame.peakOffsetHz * 1e-6, frame.peakDbfs, false);
    } else emptyMeasurement(c, "NO MEASURABLE PEAK");

    if (const char* button = readoutButtonLabel())
        theme::drawButton(c, ReadoutButtonX + 1, ReadoutButtonY + 1, ReadoutButtonWidth - 2,
                          ReadoutButtonHeight - 2, button, true, false, true);

    const char* mode = settings_.autoGain ? "AGC" : "FIX";
    char gain[20];
    if (rows_) std::snprintf(gain, sizeof(gain), "%s G%u%s", mode, unsigned(frame.gainIndex),
                             frame.gainChanged ? " VAR" : "");
    else std::snprintf(gain, sizeof(gain), "%s", mode);
    // Stepping through a frozen history: the readouts keep to the left of the two steps.
    const bool browse = rows_ && frozen() && !iso_;
    if (browse) {
        char age[20] = "LATEST";
        if (historyAge_)
            std::snprintf(age, sizeof(age), "%d BURST%s AGO", historyAge_, historyAge_ == 1 ? "" : "S");
        constexpr int ComparisonX = 87;
        // The selected burst and its gain share a block. A fault takes the lower row.
        c.fillRect(4, 176, 82, error_[0] ? 9 : 22, p.panel);
        c.text(theme::Margin, 177, age, p.text);
        if (error_[0]) {
            c.text(ComparisonX, 177, gain, p.secondary);
            theme::drawMessage(c, StatusY, error_);
            return;
        }
        c.text(theme::Margin, 187, gain, p.secondary);
        burstComparison(c, frame, marker_, ComparisonX, ComparisonX, 187);
        historyStep(c, OlderX, NewerX, "OLDER", historyAge_ + 1 < rows_);
        historyStep(c, NewerX, Width, "NEWER", historyAge_ > 0);
        return;
    }
    constexpr int ReceiverX = 113, ScaleX = 222;
    const bool marked = marker_ >= 0 && rows_;
    const bool paired = rows_ && !error_[0];
    if (marked) {
        c.text(theme::Margin, 177, "LATEST", p.text);
        burstComparison(c, frame, marker_, ReceiverX, paired ? ReceiverX : ScaleX, paired ? 187 : 177);
    } else if (rows_) {
        std::snprintf(label, sizeof(label), "RBW %.1f kHz", frame.rbwHz / 1000.0);
        c.text(theme::Margin, 177, label, p.secondary);
        std::snprintf(label, sizeof(label), "BIN %.1f kHz", frame.binHz / 1000.0);
        c.text(paired ? theme::Margin : ReceiverX, paired ? 187 : 177, label, p.secondary);
        if (settings_.filterMHz)
            std::snprintf(label, sizeof(label), "IF ~%d MHz", settings_.filterMHz);
        else std::snprintf(label, sizeof(label), "IF AUTO");
        c.text(paired ? ReceiverX : ScaleX, 177, label, p.secondary);
    }
    if (error_[0]) theme::drawMessage(c, StatusY, error_);
    else {
        c.text(paired && !marked ? ReceiverX : theme::Margin, 187, gain, p.muted);
        std::snprintf(label, sizeof(label), "%d dB/DIV", -floorDb_ / 3);
        c.text(paired ? ScaleX : ReceiverX, paired ? 177 : 187, label, p.muted);
        c.text(ScaleX, 187, iso_ ? "1 BURST/RIDGE" : "1 BURST/ROW", p.muted);
    }
}

void SpectrumUi::drawSetup(Canvas& c) const {
    const auto& p = c.palette();
    char label[32];
    if (error_[0]) theme::drawMessage(c, SetupStatusY, error_);
    else {
        c.text(theme::Margin, LegendY + 2, "RX", p.secondary);
        drawAcquisitionStatus(c);
    }
    // The frequency, its limits, band and step belong to one tuning control.
    theme::drawControlSurface(c, 4, 52, 312, 70, true, false);
    c.fillRect(8, 86, 304, 1, p.edge);
    c.fillRect(72, 56, 1, 24, p.edge);
    c.fillRect(247, 56, 1, 24, p.edge);
    c.fillRect(160, 91, 1, 26, p.edge);
    const auto band = bandLimits(settings_.centerMHz);
    setupStep(c, 5, 54, 66, "-", settings_.centerMHz > band.minMHz);
    setupStep(c, 249, 54, 66, "+", settings_.centerMHz < band.maxMHz);
    centered(c, Width / 2, 54, "CENTRE FREQUENCY", p.secondary);
    std::snprintf(label, sizeof(label), "%d MHz", settings_.centerMHz);
    theme::drawLabel(c, (Width - theme::labelWidth(label)) / 2, 63, label, p.text);
    std::snprintf(label, sizeof(label), "%d", band.minMHz);
    c.text(80, 78, label, p.secondary);
    std::snprintf(label, sizeof(label), "%d", band.maxMHz);
    c.text(217, 78, label, p.secondary);
    constexpr int trackLeft = 109, trackSpan = 102;
    c.fillRect(trackLeft, 81, trackSpan + 1, 1, p.edge);
    const int position = (settings_.centerMHz - band.minMHz) * trackSpan / (band.maxMHz - band.minMHz);
    c.fillRect(trackLeft + position - 1, 78, 3, 7, p.accent);
    setupValue(c, 12, 92, "BAND", settings_.centerMHz < 3000 ? "2.4 GHz" : "5 GHz");
    std::snprintf(label, sizeof(label), "%d MHz", stepMHz_);
    setupValue(c, 168, 92, "TUNING STEP", label);

    theme::drawControlSurface(c, 4, 126, 312, 33, true, false);
    c.fillRect(106, 130, 1, 25, p.edge);
    c.fillRect(212, 130, 1, 25, p.edge);
    std::snprintf(label, sizeof(label), "%d MHz", settings_.rateMHz);
    setupValue(c, 12, 130, "SPAN", label);
    if (settings_.filterMHz) std::snprintf(label, sizeof(label), "~%d MHz", settings_.filterMHz);
    else std::snprintf(label, sizeof(label), "AUTO");
    setupValue(c, 114, 130, "IF BANDWIDTH", label);
    std::snprintf(label, sizeof(label), "%d", settings_.fftSize);
    setupValue(c, 220, 130, "FFT SIZE", label);

    theme::drawControlSurface(c, 4, 163, 312, 33, true, false);
    c.fillRect(160, 167, 1, 25, p.edge);
    c.fillRect(240, 167, 1, 25, p.edge);
    if (settings_.autoGain) std::snprintf(label, sizeof(label), "AUTO");
    else std::snprintf(label, sizeof(label), "FIXED %d", settings_.gainIndex);
    setupValue(c, 12, 167, "GAIN MODE", label);
    setupStep(c, 161, 164, 78, "-", !settings_.autoGain && settings_.gainIndex > 0);
    setupStep(c, 241, 164, 74, "+", !settings_.autoGain && settings_.gainIndex < gainMax_);

    theme::drawControlSurface(c, 4, FootY + 1, 206, 37, true, false);
    c.fillRect(106, FootY + 5, 1, 29, p.edge);
    std::snprintf(label, sizeof(label), "%d dB/DIV", -floorDb_ / 3);
    setupValue(c, 10, FootY + 6, "SCALE", label);
    if (triggerDbfs_) std::snprintf(label, sizeof(label), "%d dBFS", triggerDbfs_);
    else std::snprintf(label, sizeof(label), "OFF");
    setupValue(c, 114, FootY + 6, "TRIGGER", label);
    theme::drawStackedButton(c, 214, FootY + 1, 102, 37, "PLOT", "BACK TO", true, true, true);
}

void SpectrumUi::drawSweep(Canvas& c) const {
    const auto& p = c.palette();
    char label[64];
    theme::drawHeading(c, sweep_.lowMHz() < 3000 ? "2.4 GHz SWEEP" : "5 GHz SWEEP", 18);
    std::snprintf(label, sizeof(label), "%d MS/s  IF ~%d MHz  FFT %d  %s", spectrum::Sweep::RateMHz,
                  spectrum::Sweep::FilterMHz, spectrum::Sweep::FftSize, settings_.autoGain ? "AGC" : "FIXED");
    c.text(theme::Margin, 5, label, p.muted);
    c.text(theme::Margin, LegendY + 2, "dBFS", p.secondary);
    drawAcquisitionStatus(c);
    // The dwell and its meter describe the current pass, including while paused.
    constexpr int passX = 122;
    c.fillRect(ActivityEnd + 2, LegendY, StatusEnd - ActivityEnd - 2, 11, p.panel);
    std::snprintf(label, sizeof(label), "PASS %u", sweep_.passes() + 1);
    c.text(passX, LegendY + 2, label, p.text);
    const int dwellX = std::max(180, passX + (int(std::strlen(label)) + 1) * 6);
    std::snprintf(label, sizeof(label), "DWELL %d/%d", sweep_.dwellIndex() + 1, sweep_.dwellCount());
    c.text(dwellX, LegendY + 2, label, p.secondary);
    const int meterX = dwellX + 13 * 6 + 4; // Space for DWELL 124/124.
    theme::drawMeter(c, meterX, LegendY + 3, StatusEnd - 4 - meterX,
                     100 * sweep_.dwellIndex() / sweep_.dwellCount(), true);

    constexpr uint8_t missing = SweepBottom + 1;
    std::array<uint8_t, spectrum::Columns> ridge;
    bool hasTrace = false;
    const uint16_t plotFace = lerp565(p.background, p.panel, 4);
    c.fillRect(X, TraceTop, spectrum::Columns, SweepBottom - TraceTop + 1, plotFace);
    for (int i = 0; i < spectrum::Columns; ++i) {
        const auto& col = sweep_.column(i);
        ridge[i] = col.frequencyKHz ? SweepBottom - level(col.dbfs, SweepBottom - TraceTop) : missing;
        hasTrace = hasTrace || col.frequencyKHz != 0;
    }
    // The bright edge follows the last attempted receiver window. Lay its afterglow
    // behind the measured trace so the heat colors and peak heights stay readable.
    const int front = sweep_.scanFrontColumn();
    if (front >= 0 && !reducedMotion_ && !frozen()) {
        constexpr int trail = 16;
        const uint16_t glow = lerp565(plotFace, p.accent, 4);
        for (int col = std::max(0, front - trail + 1); col <= front; ++col) {
            if (ridge[col] == missing) continue;
            const int strength = trail - (front - col);
            const auto ink = lerp565<trail * trail>(plotFace, glow, strength * strength);
            c.fillRect(X + col, TraceTop, 1, ridge[col] - TraceTop, ink);
        }
        // A short cap still shows the tuned position when this dwell was missed.
        const int cap = std::min(front + 1, 5);
        c.fillRect(X + front + 1 - cap, TraceTop, cap, 1, p.accent);
        c.fillRect(X + front, TraceTop, 1, 3, p.accent);
    }
    fillSpectrum(c, ridge, X, TraceTop, SweepBottom);
    grid(c, SweepBottom, floorDb_);
    heatKey(c, TraceTop, SweepBottom - TraceTop + 1);
    // Measured coverage, one row clear of the plot frame and of the frequency ruler.
    // Against the ruler the two were one bar, so a gap in the sweep did not read as a gap.
    c.fillRect(X, SweepBottom + 3, spectrum::Columns, 3, p.edge);
    for (int i = 0; i < spectrum::Columns; ++i) {
        if (ridge[i] == missing) continue;
        if (i && ridge[i - 1] != missing) c.drawLine(X + i - 1, ridge[i - 1], X + i, ridge[i], p.text);
        else c.drawPixel(X + i, ridge[i], p.text);
        c.fillRect(X + i, SweepBottom + 3, 1, 3, p.secondary);
    }
    frequencyRuler(c, X, spectrum::Columns - 1);
    std::snprintf(label, sizeof(label), "%d", sweep_.lowMHz());
    centered(c, X, AxisLabelY, label, p.secondary);
    std::snprintf(label, sizeof(label), "%.1f MHz", (sweep_.lowMHz() + sweep_.highMHz()) * 0.5);
    centered(c, X + spectrum::Columns / 2, AxisLabelY, label, p.text);
    std::snprintf(label, sizeof(label), "%d", sweep_.highMHz());
    centered(c, LastX, AxisLabelY, label, p.secondary);
    const int strongest = sweep_.strongestColumn();
    const bool markedPeak = strongest >= 0 && sweep_.peakNear(strongest) == strongest;
    const int attempted = sweep_.attemptedDwells();
    const int measured = attempted - sweep_.missedDwells();
    readoutSurface(c);
    if (markedPeak) {
        const auto& peak = sweep_.column(strongest);
        {
            Clipped plot(c, X, TraceTop, spectrum::Columns, SweepBottom - TraceTop + 1);
            marker(c, X + strongest, SweepBottom - level(peak.dbfs, SweepBottom - TraceTop), p.text);
        }
        measurement(c, strongest > front ? "PREV" : "PEAK", peak.frequencyKHz / 1000.0, peak.dbfs, true);
    } else {
        const char* empty = "NO MEASURABLE PEAK";
        if (!hasTrace) {
            if (!attempted && !frozen() && receiver_ != SpectrumReceiver::Unavailable)
                empty = "WAITING FOR FIRST DWELL";
            else empty = "NO DWELLS CAPTURED";
        }
        emptyMeasurement(c, empty);
    }
    liftContour(c, X, TraceTop, LastX, SweepBottom, false);
    // Dwell totals and timing refer to the pass named here.
    constexpr int summaryY = 176, countDivider = 138, timeDivider = 232, right = Width - 8;
    c.fillRect(4, summaryY, Width - 8, 9, p.panel);
    c.fillRect(theme::Margin, summaryY - 1, right - theme::Margin, 1, p.edge);
    c.fillRect(countDivider, summaryY + 2, 1, 6, p.edge);
    c.fillRect(timeDivider, summaryY + 2, 1, 6, p.edge);
    const char* passLabel = attempted == sweep_.dwellCount() ? "SHOWN PASS" : "PARTIAL PASS";
    c.text(theme::Margin, summaryY + 1, passLabel, p.secondary);
    std::snprintf(label, sizeof(label), "%u", sweep_.visiblePass());
    c.text(theme::Margin + (int(std::strlen(passLabel)) + 1) * 6, summaryY + 1, label, p.text);
    c.text(countDivider + 6, summaryY + 1, "DWELLS", p.secondary);
    std::snprintf(label, sizeof(label), "%d/%d", measured, sweep_.dwellCount());
    c.text(timeDivider - 4 - int(std::strlen(label)) * 6, summaryY + 1, label, p.text);
    const double seconds = shownSweepMs_ / 1000.0;
    std::snprintf(label, sizeof(label), "%.2f s", seconds);
    if (int(std::strlen(label)) * 6 > right - timeDivider - 3)
        std::snprintf(label, sizeof(label), "%.5g s", seconds);
    c.text(right - int(std::strlen(label)) * 6, summaryY + 1, label, p.text);
    if (error_[0]) theme::drawMessage(c, StatusY, error_);
    else if (markedPeak) c.text(theme::Margin, 187, "TAP A PEAK TO OPEN ITS TRACE", p.muted);
    else if (frozen() && !hasTrace) c.text(theme::Margin, 187, "RESUME TO COLLECT DWELLS", p.muted);
    const bool high = sweep_.lowMHz() >= 3000;
    const theme::RailItem rail[] = {{0, "2.4 GHz", !high}, {HighBandX, "5 GHz", high},
                                    {PauseX, frozen() ? "RESUME" : "PAUSE", frozen()},
                                    {TraceButtonX, "TRACE"}};
    plotRail(c, rail, 4);
}

// Where Vision would plot from this view. A sweep has no one frequency, so it is the one
// TRACE would tune: the trace this sweep was opened from, or the last one in its band.
int SpectrumUi::visionMHz() const {
    if (!sweeping_) return settings_.centerMHz;
    const bool low = sweep_.lowMHz() < 3000;
    if ((settings_.centerMHz < 3000) == low) return settings_.centerMHz;
    return low ? lastLowMHz_ : lastHighMHz_;
}

void SpectrumUi::modeRows(ModeLines& lines) const {
    std::snprintf(lines.vision, sizeof(lines.vision), "PLOT %d MHz AS YOU MOVE", visionMHz());
    lines.rows[unsigned(Mode::Wardrive)] = {"RESTART INTO THE SURVEY", true};
    lines.rows[unsigned(Mode::Vision)] = {lines.vision, true};
    lines.rows[unsigned(Mode::Spectrum)] = {"SWEEPS AND TRACES THE BAND", true};
}

void SpectrumUi::render(Canvas& c) const {
    drawPage(c);
    // The view goes on under the sheet: the receiver measures until the unit restarts.
    ModeLines lines;
    modeRows(lines);
    modes_.render(c, Mode::Spectrum, lines.rows);
}

void SpectrumUi::drawAcquisitionStatus(Canvas& c) const {
    const auto& p = c.palette();
    const bool showTrigger = !sweeping_ && triggerDbfs_;
    const int right = showTrigger ? HistoryStatusX - 2 : ActivityEnd;
    c.fillRect(ActivityX, LegendY, right - ActivityX, 11, p.panel);
    const char* state;
    auto mark = theme::ActivityMark::Idle;
    const bool paused = frozen();
    if (paused) {
        state = sweeping_ ? "PAUSED" : (capture_ == Capture::Triggered ? "TRIGGERED" : "FROZEN");
        mark = theme::ActivityMark::Paused;
        c.fillRect(ActivityX, LegendY, ActivityEnd - ActivityX, 11, p.accent);
    } else if (receiver_ == SpectrumReceiver::Unavailable || receiver_ == SpectrumReceiver::TuneFailed)
        state = "RX STOPPED";
    else if (receiver_ == SpectrumReceiver::Retrying) state = "RETRYING";
    else if (!sweeping_ && !rows_) state = "WAITING";
    else {
        state = sweeping_ ? "SWEEPING" : "LIVE BURSTS";
        mark = theme::ActivityMark::Running;
    }
    theme::drawActivityMark(c, ActivityX + 2, LegendY + 2, mark, paused ? p.onAccent : p.secondary);
    c.text(ActivityX + 12, LegendY + 2, state, paused ? p.onAccent : p.text);
    if (showTrigger) {
        char threshold[20];
        std::snprintf(threshold, sizeof(threshold), "%s %d dBFS", triggerArmed() ? "ARMED" : "TRIG", triggerDbfs_);
        c.text(ActivityEnd + 4, LegendY + 2, threshold, triggerArmed() ? p.text : p.secondary);
    }
}

void SpectrumUi::drawPage(Canvas& c) const {
    const auto& p = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, HeaderH, p.panel);
    c.fillRect(0, HeaderH - 1, Width, 1, p.edge);
    // The way to Wardrive and Vision has the header's corner on every view.
    modes_.drawKey(c);
    theme::drawBattery(c, battery_, usbHost_, sweeping_ ? 174 : 108, 16, true);
    if (sweeping_) {
        drawSweep(c);
        return;
    }
    headerButton(c, SweepX, SweepEnd - SweepX, "SWEEP");
    char label[48];
    if (setup_) {
        std::snprintf(label, sizeof(label), "C5 I/Q   %.1f us/BURST",
                      double(settings_.fftSize) / settings_.rateMHz);
        c.text(theme::Margin, 5, label, p.muted);
        theme::drawHeading(c, "RF SETUP", 18);
        drawSetup(c);
        return;
    }
    std::snprintf(label, sizeof(label), "%d MS/s  FFT %d", settings_.rateMHz, settings_.fftSize);
    c.text(theme::Margin, 5, label, p.muted);
    if (hold_) {
        c.fillRect(120, 8, 4, 1, p.secondary);
        c.fillRect(128, 8, 4, 1, p.secondary);
        c.text(136, 5, "MAX HOLD", p.secondary);
    }
    std::snprintf(label, sizeof(label), "%d MHz", settings_.centerMHz);
    theme::drawHeading(c, label, 18);
    c.text(theme::Margin, LegendY + 2, "dBFS", p.secondary);
    drawAcquisitionStatus(c);
    c.fillRect(HistoryStatusX, LegendY, StatusEnd - HistoryStatusX, 11, p.panel);
    const int capacity = iso_ ? IsoRows : Depth;
    if (rows_ && !frozen() && receiver_ != SpectrumReceiver::Ready)
        std::snprintf(label, sizeof(label), "LAST BURST");
    else std::snprintf(label, sizeof(label), "%d/%d BURSTS", std::min(rows_, capacity), capacity);
    c.text(HistoryStatusX + 2, LegendY + 2, label, p.secondary);
    if (rows_ && row(historyAge_).clipped) theme::drawBadge(c, StatusEnd, LegendY, "CLIP");
    if (iso_) drawHistory(c); else drawTrace(c);
    drawReadouts(c);
    // A trigger level adds the arming control and shortens the hold label to make room.
    const theme::RailItem rail[] = {{Tool[0], "TUNE"}, {Tool[1], iso_ ? "TRACE" : "ISO"},
                                    {Tool[2], frozen() ? "RESUME" : "FREEZE", frozen()},
                                    {Tool[3], triggerDbfs_ ? "MAX" : "MAX HOLD", hold_},
                                    {ArmX, triggerArmed() ? "DISARM" : "ARM", triggerArmed(), rows_ != 0}};
    plotRail(c, rail, triggerDbfs_ ? 5 : 4);
}

SpectrumAction SpectrumUi::touch(int x, int y) {
    if (x < 0 || y < 0 || x >= Width || y >= Height) return SpectrumAction::None;
    ModeLines lines;
    modeRows(lines);
    switch (modes_.touch(x, y, Mode::Spectrum, lines.rows)) {
        case ModeMenu::Pick::None: break;
        case ModeMenu::Pick::Wardrive: return SpectrumAction::Exit;
        case ModeMenu::Pick::Vision:
            // Vision plots one frequency. From a sweep it is the one the sheet named.
            if (sweeping_) openTrace(-1);
            setup_ = false;
            return SpectrumAction::OpenRaw;
        default: return SpectrumAction::None;
    }
    if (sweeping_) {
        if (y >= FootY) {
            if (x < PauseX) {
                const bool highBand = x >= HighBandX;
                if (highBand != (sweep_.lowMHz() >= 3000)) return startSweep(highBand);
            } else if (x < TraceButtonX) {
                capture_ = frozen() ? Capture::Live : Capture::Frozen;
            } else return openTrace(-1);
        } else if (x >= X - 3 && x <= LastX + 3 && y >= TraceTop - 1 && y <= SweepBottom + 5) {
            const int peak = sweep_.peakNear(std::clamp(x - X, 0, spectrum::Columns - 1));
            if (peak >= 0) return openTrace(peak);
        }
        return SpectrumAction::None;
    }
    if (x >= SweepX && x < SweepEnd && y < HeaderH) return startSweep(settings_.centerMHz >= 3000);
    if (!setup_) {
        if (y >= FootY) {
            switch (int(std::upper_bound(std::begin(Tool), std::end(Tool), x) - std::begin(Tool)) - 1) {
            case 0: setup_ = true; break;
            case 1: iso_ = !iso_; historyAge_ = 0; break;
            case 2:
                capture_ = frozen() ? Capture::Live : Capture::Frozen;
                historyAge_ = 0;
                if (frozen()) {
                    markGap();
                    // A held receiver no longer retries. Leave independent notices
                    // and persistent receiver faults visible.
                    if (receiver_ == SpectrumReceiver::Retrying) {
                        receiver_ = SpectrumReceiver::Ready;
                        if (retryMessage_) setNotice(nullptr);
                    }
                }
                break;
            case 3:
                if (triggerDbfs_ && x >= ArmX) {
                    if (!rows_) break; // Wait for the receiver to deliver its first valid burst.
                    capture_ = triggerArmed() ? Capture::Live : Capture::Armed;
                    historyAge_ = 0;
                    marker_ = -1;
                    break;
                }
                hold_ = !hold_;
                if (hold_ && rows_) std::copy_n(row(0).dbfs, spectrum::Columns, maximum_.begin());
                break;
            }
        } else if (rows_ && y >= TraceTop && y < WaterY + Depth) {
            if (iso_ && y <= IsoY && x >= IsoX && x <= IsoX + IsoWidth) {
                const auto& values = row(0).dbfs;
                const int dx = x - IsoX;
                marker_ = int(isoPeakColumn(values, dx) - values);
            }
            if (!iso_ && x >= X && x <= LastX) {
                if (y >= WaterY) {
                    const int age = y - WaterY;
                    if (age >= rows_) return SpectrumAction::None;
                    if (frozen()) historyAge_ = age;
                } else if (y > TraceBottom) return SpectrumAction::None;
                marker_ = x - X;
            }
        } else if (rows_ && frozen() && !iso_ && !error_[0] &&
                   y >= BrowseY && x >= OlderX) {
            historyAge_ = std::clamp(historyAge_ + (x < NewerX ? 1 : -1), 0, rows_ - 1);
        } else if (readoutButtonLabel() && x >= ReadoutButtonX && x < ReadoutButtonX + ReadoutButtonWidth &&
                   y >= ReadoutButtonY && y < ReadoutButtonY + ReadoutButtonHeight) {
            marker_ = -1;
            historyAge_ = 0;
        }
        return SpectrumAction::None;
    }
    if (y >= FootY) {
        if (x < 106) {
            constexpr int floors[] = {-90, -120, -60};
            floorDb_ = cycle(floorDb_, floors);
        } else if (x < 212) {
            constexpr int thresholds[] = {0, -60, -50, -40, -30, -20, -10};
            triggerDbfs_ = cycle(triggerDbfs_, thresholds);
            capture_ = frozen() ? Capture::Frozen : Capture::Live;
        } else setup_ = false;
        return SpectrumAction::None;
    }
    const bool low = settings_.centerMHz < 3000;
    if (y >= 51 && y < 85 && (x < 72 || x >= 248)) {
        const auto band = bandLimits(settings_.centerMHz);
        const int mhz = std::clamp(settings_.centerMHz + (x < 72 ? -stepMHz_ : stepMHz_),
                                   band.minMHz, band.maxMHz);
        if (mhz == settings_.centerMHz) return SpectrumAction::None;
        settings_.centerMHz = mhz;
    } else if (y >= 88 && y < 123) {
        if (x < 160) {
            if (low) { lastLowMHz_ = settings_.centerMHz; settings_.centerMHz = lastHighMHz_; }
            else { lastHighMHz_ = settings_.centerMHz; settings_.centerMHz = lastLowMHz_; }
        } else {
            constexpr int steps[] = {1, 5, 20, 100};
            stepMHz_ = cycle(stepMHz_, steps);
            return SpectrumAction::None;
        }
    } else if (y >= 125 && y < 160) {
        if (x < 106) {
            constexpr int rates[] = {4, 8, 10, 20, 40, 80};
            settings_.rateMHz = cycle(settings_.rateMHz, rates);
        } else if (x < 212) {
            constexpr int filters[] = {0, 11, 20, 40, 48};
            settings_.filterMHz = cycle(settings_.filterMHz, filters);
        } else {
            constexpr int sizes[] = {256, 512, 1024};
            settings_.fftSize = cycle(settings_.fftSize, sizes);
        }
    } else if (y >= 162 && y < 197) {
        if (x < 160) {
            if (settings_.autoGain && rows_)
                settings_.gainIndex = std::min(int(row(0).gainIndex), gainMax_);
            settings_.autoGain = !settings_.autoGain;
        } else {
            if (settings_.autoGain) return SpectrumAction::None;
            const int gain = std::clamp(settings_.gainIndex + (x < 240 ? -1 : 1), 0, gainMax_);
            if (gain == settings_.gainIndex) return SpectrumAction::None;
            settings_.gainIndex = gain;
        }
    } else return SpectrumAction::None;
    resetCapture();
    return SpectrumAction::Reconfigure;
}
} // namespace warhog::ui
