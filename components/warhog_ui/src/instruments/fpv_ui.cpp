#include "warhog/fpv_ui.hpp"
#include "graphics/theme.hpp"
#include <array>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
// The instrument's header and rail, so the channel and the keys stand where
// Spectrum's frequency and tools do.
constexpr int HeaderH = 36, RailY = 200, CellW = Width / 4;
constexpr int MessageY = 106, HintY = 124;
// The battery stands after the longest channel name, as it does after Spectrum's
// frequency, and the sync reading over the standard, both ending short of the key.
constexpr int BatteryX = 138, SyncX = 210;
// The table's state row stands where the instrument's acquisition state does. Under it
// are the channel numbers, a row of cells for each band and a line that says what a tap
// and a bar mean.
constexpr int StateY = 37, StateH = 11, StateEnd = 156, DetailX = 158, DetailEnd = Width - theme::Margin;
constexpr int NumbersY = 53, GridX = 33, GridY = 64, ColumnStep = 35, ColumnW = 34, RowStep = 25, RowH = 24;
constexpr int LetterX = 12, CaptionY = 190;
static_assert(GridX + int(FpvChannels::PerBand - 1) * ColumnStep + ColumnW == Width - theme::Margin);
static_assert(GridY + int(FpvChannels::Bands - 1) * RowStep + RowH + 2 <= CaptionY && CaptionY + 8 + 2 <= RailY);
// The mode sheet's edge falls where the cells begin: above it the state row and the
// channel numbers stay in view, and no cell is cut by it.
static_assert(GridY == ModeMenu::Top);

constexpr std::array<uint16_t, 256> grayRamp() {
    std::array<uint16_t, 256> ramp{};
    for (unsigned v = 0; v < ramp.size(); ++v)
        ramp[v] = uint16_t(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
    return ramp;
}
constexpr auto Gray = grayRamp();
static_assert(FpvUi::PictureColumns * 5 == Width * 2);

int cellAt(int x, int y) {
    if (x < GridX || y < GridY) return -1;
    const int column = (x - GridX) / ColumnStep, row = (y - GridY) / RowStep;
    if (column >= int(FpvChannels::PerBand) || row >= int(FpvChannels::Bands)) return -1;
    if ((x - GridX) % ColumnStep >= ColumnW || (y - GridY) % RowStep >= RowH) return -1;
    return row * int(FpvChannels::PerBand) + column;
}

void drawState(Canvas& c, const FpvStatus& s) {
    const auto& p = c.palette();
    c.fillRect(theme::Margin, StateY, StateEnd - theme::Margin, StateH, p.panel);
    c.fillRect(DetailX, StateY, DetailEnd - DetailX, StateH, p.panel);
    const char* state = s.searching ? "SEARCHING" : s.standard == 2 ? "RECEIVING NTSC"
                      : s.standard ? "RECEIVING PAL" : "WAITING FOR VIDEO SYNC";
    theme::drawActivityMark(c, theme::Margin + 2, StateY + 2,
                            s.searching || s.standard ? theme::ActivityMark::Running : theme::ActivityMark::Idle,
                            p.secondary);
    c.text(theme::Margin + 12, StateY + 2, state, p.text);
    if (!s.searching) {
        // What reaches the converter here, with or without a picture in it.
        char level[32] = "LEVEL -- dBFS  GAIN --";
        if (s.level) std::snprintf(level, sizeof(level), "LEVEL %d dBFS  GAIN %u", int(s.dbfs), unsigned(s.gain));
        c.text(DetailX + 4, StateY + 2, level, s.level ? p.secondary : p.muted);
        return;
    }
    // The pass and how far round it the search is, as the sweep shows its dwells.
    char label[16];
    std::snprintf(label, sizeof(label), "PASS %u", unsigned(s.pass));
    c.text(DetailX + 4, StateY + 2, label, p.text);
    const int countX = DetailX + 4 + (int(std::strlen(label)) + 1) * 6;
    std::snprintf(label, sizeof(label), "%u/%u", unsigned(s.searchAt), unsigned(s.searchOf));
    c.text(countX, StateY + 2, label, p.secondary);
    const int meterX = countX + 6 * 6 + 2; // Space for 40/40.
    if (s.searchOf)
        theme::drawMeter(c, meterX, StateY + 3, DetailEnd - 4 - meterX, 100u * s.searchAt / s.searchOf, true);
}

void drawTable(Canvas& c, const FpvStatus& s) {
    const auto& p = c.palette();
    c.fillRect(0, HeaderH, Width, RailY - HeaderH, p.background);
    drawState(c, s);
    c.text(LetterX - 2, NumbersY, "CH", p.muted);
    for (unsigned number = 0; number < FpvChannels::PerBand; ++number) {
        const char digit[] = {char('1' + number), 0};
        c.text(GridX + int(number) * ColumnStep + (ColumnW - 5) / 2, NumbersY, digit, p.secondary);
    }
    for (unsigned band = 0; band < FpvChannels::Bands; ++band) {
        const char letter[] = {FpvChannels::Letters[band], 0};
        theme::drawLabel(c, LetterX, GridY + int(band) * RowStep + (RowH - 14) / 2, letter, p.text);
    }
    for (unsigned channel = 0; channel < FpvChannels::Count; ++channel) {
        const auto cell = FpvUi::tableCell(channel);
        const bool tuned = channel == s.channel;
        theme::drawControlSurface(c, cell.x, cell.y, cell.width, cell.height, true, tuned);
        char mhz[8];
        std::snprintf(mhz, sizeof(mhz), "%u", unsigned(FpvChannels::mhz(channel)));
        c.text(cell.x + (cell.width - 4 * 6 + 1) / 2, cell.y + (cell.height - 8) / 2, mhz, tuned ? p.onAccent : p.text);
        // A channel the last search heard a transmitter on: a bar under its frequency.
        if (s.heard >> channel & 1)
            c.fillRect(cell.x + 5, cell.y + cell.height - 6, cell.width - 10, 2, tuned ? p.onAccent : p.accent);
    }
    const bool marks = (s.heard & ((uint64_t(1) << FpvChannels::Count) - 1)) != 0;
    const char* caption = s.searching ? (marks ? "STOP KEEPS THIS CHANNEL / BAR = VIDEO HEARD" : "STOP KEEPS THIS CHANNEL")
                        : marks ? "TAP A CHANNEL TO TUNE / BAR = VIDEO HEARD BY FIND"
                        : s.standard ? "TAP A CHANNEL TO TUNE / BANDS SHOWS THE PICTURE"
                                     : "TAP A CHANNEL TO TUNE / FIND SEARCHES ALL 40";
    c.text(theme::Margin, CaptionY, caption, p.secondary);
}
} // namespace

void FpvUi::drawRow(Canvas& c, int y, const uint8_t* levels) {
    if (y < 0 || y >= c.height() || c.width() != Width) return;
    spreadRow(static_cast<uint16_t*>(c.getBuffer()) + y * Width, levels);
}

FpvUi::Cell FpvUi::tableCell(unsigned channel) {
    return {GridX + int(channel % FpvChannels::PerBand) * ColumnStep,
            GridY + int(channel / FpvChannels::PerBand) * RowStep, ColumnW, RowH};
}

FpvUi::Rows FpvUi::pictureRows(const FpvStatus& s) const {
    if (!showsPicture(s)) return {0, 0};
    if (!controls_) return {0, Height};
    return {HeaderH, modes_.active() ? ModeMenu::Top : RailY};
}

// Leaving this mode loses nothing, so no row names a cost.
void FpvUi::modeRows(ModeRow* rows) const {
    static constexpr char absent[] = "NOT INSTALLED ON THIS UNIT";
    rows[unsigned(Mode::Wardrive)] = {wardrive_ ? "RESTART INTO THE SURVEY" : absent, wardrive_};
    rows[unsigned(Mode::Vision)] = {vision_ ? "PICK A NETWORK TO PLOT AS YOU MOVE"
                                    : wardrive_ ? "OPEN IT FROM WARDRIVE" : absent, vision_};
    rows[unsigned(Mode::Spectrum)] = {spectrum_ ? "SWEEP AND TRACE THE BAND" : absent, spectrum_};
    rows[unsigned(Mode::Fpv)] = {"SHOWS ANALOG 5.8 GHz VIDEO", true};
}

void FpvUi::spreadRow(uint16_t* out, const uint8_t* levels) {
    if (!levels) {
        for (int x = 0; x < Width; ++x) out[x] = Gray[0];
        return;
    }
    // Five panel columns for every two samples. Each column takes the two samples
    // either side of it by distance, so an edge keeps its place across the line.
    for (int i = 0; i < PictureColumns; i += 2) {
        const int a = levels[i], b = levels[i + 1];
        const int next = i + 2 < PictureColumns ? levels[i + 2] : b;
        *out++ = Gray[a];
        *out++ = Gray[(3 * a + 2 * b + 2) / 5];
        *out++ = Gray[(a + 4 * b + 2) / 5];
        *out++ = Gray[(4 * b + next + 2) / 5];
        *out++ = Gray[(2 * b + 3 * next + 2) / 5];
    }
}

FpvPanelRows::FpvPanelRows(uint8_t (*brightness)(uint8_t)) {
    for (unsigned value = 0; value < 256; ++value) level_[value] = brightness(uint8_t(value));
    for (unsigned sum = 0; sum < sizeof(shade_) / sizeof(shade_[0]); ++sum) {
        const uint16_t shade = Gray[(sum + 2) / 5];
        shade_[sum] = uint16_t((shade << 8) | (shade >> 8));
    }
}

FpvPanelRows::Columns::Columns(int columns) : width(columns < Most ? columns : Most) {
    // To the nearest fifth. The last sample has none after it and goes on alone.
    for (int x = 0; x < width; ++x) {
        const int at = (2 * 5 * FpvUi::PictureColumns * x + width) / (2 * width);
        const int sample = at / 5 < FpvUi::PictureColumns ? at / 5 : FpvUi::PictureColumns - 1;
        ++count[sample];
        fifths[x] = sample + 1 < FpvUi::PictureColumns ? uint8_t(at % 5) : 0;
    }
}

void FpvPanelRows::spread(uint16_t* out, const uint8_t* samples) const {
    if (!samples) {
        for (int x = 0; x < Width; ++x) out[x] = shade_[0];
        return;
    }
    // spreadRow's five columns for every two samples, each from the sum its blend divides.
    unsigned a = level_[samples[0]];
    for (int i = 0; i < FpvUi::PictureColumns; i += 2) {
        const unsigned b = level_[samples[i + 1]];
        const unsigned next = i + 2 < FpvUi::PictureColumns ? level_[samples[i + 2]] : b;
        out[0] = shade_[5 * a];
        out[1] = shade_[3 * a + 2 * b];
        out[2] = shade_[a + 4 * b];
        out[3] = shade_[4 * b + next];
        out[4] = shade_[2 * b + 3 * next];
        out += 5;
        a = next;
    }
}

void FpvPanelRows::spread(uint16_t* out, const uint8_t* samples, const Columns& columns) const {
    if (!samples) {
        for (int x = 0; x < columns.width; ++x) out[x] = shade_[0];
        return;
    }
    const uint8_t* share = columns.fifths;
    int level = level_[samples[0]];
    for (int i = 0; i < FpvUi::PictureColumns; ++i) {
        const int next = i + 1 < FpvUi::PictureColumns ? level_[samples[i + 1]] : level;
        const uint16_t* const word = shade_ + 5 * level;
        const int step = next - level;
        for (int left = columns.count[i]; left; --left) *out++ = word[*share++ * step];
        level = next;
    }
}

void FpvPanelRows::shade(uint16_t* out, int y, uint16_t page) {
    const uint16_t word = uint16_t((page << 8) | (page >> 8));
    for (int x = y & 1; x < Width; x += 2) out[x] = word;
}

void FpvUi::render(Canvas& c, const FpvStatus& s) {
    const auto& p = c.palette();
    const bool picture = showsPicture(s);
    // Put away over a picture, the header and the rail still stand with whatever takes
    // its place, and are away again when the picture is back.
    if (picture && !controls_) return;
    if (s.fault) {
        c.clear();
        theme::drawMessage(c, MessageY, s.fault);
        c.text(15, HintY, "MODE OPENS THE OTHER MODES.", p.secondary);
    } else if (!picture) {
        drawTable(c, s);
    }
    c.fillRect(0, 0, Width, HeaderH, p.panel);
    c.fillRect(0, HeaderH - 1, Width, 1, p.edge);
    // A notice takes the line that names the instrument, in the ink of a reading.
    if (s.notice) theme::drawText(c, theme::Margin, 5, s.notice, (SyncX - 6 - theme::Margin) / 6, p.text);
    else c.text(theme::Margin, 5, "ANALOG FPV  5.8 GHz", p.muted);
    char title[24];
    std::snprintf(title, sizeof(title), "%c%u  %u MHz", FpvChannels::letter(s.channel),
                  FpvChannels::number(s.channel), unsigned(FpvChannels::mhz(s.channel)));
    theme::drawHeading(c, title, 18);
    theme::drawBattery(c, s.battery, s.usbHost, BatteryX, 16, true);
    if (!s.fault) {
        if (s.standard) theme::drawBadge(c, ModeMenu::BesideKey, 20, s.standard == 2 ? "NTSC" : "PAL");
        c.text(SyncX, 5, "SYNC", p.secondary);
        char share[8] = "--%";
        if (s.sync >= 0) std::snprintf(share, sizeof(share), "%d%%", s.sync < 100 ? int(s.sync) : 100);
        // The reading ends on the column the standard's tag ends on.
        c.text(ModeMenu::BesideKey - int(std::strlen(share)) * 6 + 1, 5, share, s.sync >= 0 ? p.text : p.muted);
    }
    modes_.drawKey(c);
    if (!s.fault) {
        const theme::RailItem rail[] = {{0, "BANDS", !picture}, {CellW, "CH -"}, {2 * CellW, "CH +"},
                                        {3 * CellW, s.searching ? "STOP" : "FIND", s.searching}};
        theme::drawRail(c, RailY, rail, 4);
    }
    // The receiver goes on under the sheet: the unit shows what it hears until it restarts.
    ModeRow rows[ModeCount];
    modeRows(rows);
    modes_.render(c, Mode::Fpv, rows);
}

FpvAction FpvUi::touch(int x, int y, const FpvStatus& s) {
    if (x < 0 || y < 0 || x >= Width || y >= Height) return FpvAction::None;
    if (!controlsVisible(s)) {
        // The whole panel is picture. A tap anywhere only brings the header and rail back.
        controls_ = true;
        return FpvAction::None;
    }
    // A tap on what took a lost picture's place is use of the header and rail: they
    // stay when the picture returns. A break in the picture alone does not bring them.
    controls_ = true;
    ModeRow rows[ModeCount];
    modeRows(rows);
    switch (modes_.touch(x, y, Mode::Fpv, rows)) {
        case ModeMenu::Pick::None: break;
        case ModeMenu::Pick::Wardrive: return FpvAction::Wardrive;
        case ModeMenu::Pick::Vision: return FpvAction::Vision;
        case ModeMenu::Pick::Spectrum: return FpvAction::Spectrum;
        default: return FpvAction::None;
    }
    // The rest of the header is a readout, and so is a page that cannot tune.
    if (y < HeaderH || s.fault) return FpvAction::None;
    if (y >= RailY) {
        switch (x / CellW) {
            case 0:
                // Over a picture the table comes and goes. Without one it is the page.
                if (s.standard && !s.searching) table_ = !table_;
                return FpvAction::None;
            case 1: table_ = false; return FpvAction::Previous;
            case 2: table_ = false; return FpvAction::Next;
            default: table_ = false; return FpvAction::Find;
        }
    }
    if (tableVisible(s)) {
        const int cell = cellAt(x, y);
        if (cell < 0) return FpvAction::None;
        // Tuning is a request for what is there: the picture, as soon as there is one.
        picked_ = uint8_t(cell);
        table_ = false;
        return FpvAction::Tune;
    }
    controls_ = false;
    return FpvAction::None;
}
} // namespace warhog::ui
