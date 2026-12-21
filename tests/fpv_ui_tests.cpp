#include "warhog/fpv_ui.hpp"
#include "warhog/mode_menu.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

using namespace warhog::ui;
using Frame = std::array<uint16_t, Width * Height>;

namespace {
// Neither palette nor the gray ramp holds this color.
constexpr uint16_t Beneath = 0x1234;
constexpr int HeaderH = 36, RailY = 200, KeyX = 292, KeyY = 17;
// The table: a state row, the channel numbers, five rows of eight cells and a caption.
constexpr int StateY = 37, StateEnd = 156, DetailX = 158, NumbersY = 53, CaptionY = 190;
constexpr int GridX = 33, GridY = 64, ColumnStep = 35, ColumnW = 34, RowStep = 25, RowH = 24;
constexpr int Bands = 40, Previous = 120, Next = 200, Find = 280, RailTap = 220;
// The header's readings: the battery after the channel's name, the sync share over the standard.
constexpr int BatteryX = 138, SyncX = 210;
constexpr warhog_battery_status_t Pack{3900, 65, WARHOG_BATTERY_TREND_FALLING, 90};

uint16_t at(const Frame& f, int x, int y) { return f[y * Width + x]; }
bool sameRegion(const Frame& a, const Frame& b, int x, int y, int w, int h) {
    for (int py = y; py < y + h; ++py)
        for (int px = x; px < x + w; ++px)
            if (at(a, px, py) != at(b, px, py)) return false;
    return true;
}
bool gray(uint16_t c) { return (c >> 11) == (c & 31) && ((c >> 5) & 63) >> 1 == (c & 31); }
uint8_t channel(char band, unsigned number) {
    return uint8_t((std::strchr(FpvChannels::Letters, band) - FpvChannels::Letters) * FpvChannels::PerBand + number - 1);
}
uint64_t bit(uint8_t index) { return uint64_t{1} << index; }
bool same(FpvUi::Rows rows, int first, int end) { return rows.first == first && rows.end == end; }

// A picture no page element resembles: a ramp across, stepped down the panel.
void drawPicture(Canvas& c) {
    uint8_t row[FpvUi::PictureColumns];
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = uint8_t((x * 2 + y) & 255);
        FpvUi::drawRow(c, y, row);
    }
}

void checkRows() {
    // Guard words either side of the panel catch a row drawn outside it.
    std::vector<uint16_t> memory(Width * Height + 2 * Width, Beneath);
    Canvas c(memory.data() + Width);
    const auto pixel = [&](int x, int y) { return memory[Width + y * Width + x]; };
    uint8_t row[FpvUi::PictureColumns];
    for (const int y : {0, 117, Height - 1}) {
        std::fill(memory.begin(), memory.end(), Beneath);
        std::memset(row, 255, sizeof(row));
        FpvUi::drawRow(c, y, row);
        for (int x = 0; x < Width; ++x) assert(pixel(x, y) == 0xFFFF);
        std::memset(row, 0, sizeof(row));
        FpvUi::drawRow(c, y, row);
        for (int x = 0; x < Width; ++x) assert(pixel(x, y) == 0);
        std::memset(row, 255, sizeof(row));
        FpvUi::drawRow(c, y, row);
        FpvUi::drawRow(c, y, nullptr);
        for (int x = 0; x < Width; ++x) assert(pixel(x, y) == 0);
        // Nothing but that row was written.
        for (int other = -1; other <= Height; ++other)
            if (other != y)
                for (int x = 0; x < Width; ++x) assert(memory[Width + other * Width + x] == Beneath);
    }
    std::fill(memory.begin(), memory.end(), Beneath);
    FpvUi::drawRow(c, -1, row);
    FpvUi::drawRow(c, Height, row);
    for (const uint16_t word : memory) assert(word == Beneath);

    // A row spread for the panel is the row a frame gets.
    for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = uint8_t(x * 37 + 11);
    uint16_t spread[Width + 2] = {Beneath};
    spread[Width + 1] = Beneath;
    FpvUi::spreadRow(spread + 1, row);
    FpvUi::drawRow(c, 9, row);
    for (int x = 0; x < Width; ++x) assert(spread[x + 1] == pixel(x, 9));
    FpvUi::spreadRow(spread + 1, nullptr);
    for (int x = 0; x < Width; ++x) assert(spread[x + 1] == 0);
    assert(spread[0] == Beneath && spread[Width + 1] == Beneath);
    // A row sent straight to the panel is that row with each pixel's bytes exchanged, for
    // any brightness curve: every pair of levels in every blend, then rows of noise.
    using Curve = uint8_t (*)(uint8_t);
    const Curve curves[] = {[](uint8_t v) { return v; },
                            [](uint8_t v) { return uint8_t(v < 64 ? 0 : v > 213 ? 255 : (v - 64) * 255 / 149); },
                            [](uint8_t v) { return uint8_t(255 - v); }};
    uint32_t noise = 12345;
    for (const Curve curve : curves) {
        const FpvPanelRows panel(curve);
        uint8_t samples[FpvUi::PictureColumns], levels[FpvUi::PictureColumns];
        const auto check = [&] {
            for (int x = 0; x < FpvUi::PictureColumns; ++x) levels[x] = curve(samples[x]);
            uint16_t sent[Width + 2] = {Beneath}, drawn[Width];
            sent[Width + 1] = Beneath;
            panel.spread(sent + 1, samples);
            FpvUi::spreadRow(drawn, levels);
            for (int x = 0; x < Width; ++x) assert(sent[x + 1] == uint16_t((drawn[x] << 8) | (drawn[x] >> 8)));
            assert(sent[0] == Beneath && sent[Width + 1] == Beneath);
        };
        for (int a = 0; a < 256; ++a) {
            for (int first = 0; first < 256; first += FpvUi::PictureColumns / 2) {
                for (int x = 0; x < FpvUi::PictureColumns; ++x) samples[x] = uint8_t(x & 1 ? first + x / 2 : a);
                check();
            }
        }
        for (int row = 0; row < 64; ++row) {
            for (auto& sample : samples) sample = uint8_t((noise = noise * 1664525u + 1013904223u) >> 24);
            check();
        }
        uint16_t sent[Width + 2] = {Beneath};
        sent[Width + 1] = Beneath;
        panel.spread(sent + 1, nullptr);
        for (int x = 0; x < Width; ++x) assert(sent[x + 1] == 0);
        assert(sent[0] == Beneath && sent[Width + 1] == Beneath);
    }
    // A picture in another number of columns: each takes the two samples it falls between.
    for (const int width : {284, 426, 480}) {
        const FpvPanelRows panel(curves[0]);
        const FpvPanelRows::Columns columns(width);
        uint8_t samples[FpvUi::PictureColumns];
        std::vector<uint16_t> sent(size_t(width) + 2, Beneath);
        const auto level = [&](int x) { return int(uint8_t(sent[x + 1]) >> 3); };
        for (int pass = 0; pass < 64; ++pass) {
            for (auto& sample : samples) sample = uint8_t((noise = noise * 1664525u + 1013904223u) >> 24);
            panel.spread(sent.data() + 1, samples, columns);
            for (int x = 0; x < width; ++x) {
                const double at = double(x) * FpvUi::PictureColumns / width;
                const int from = int(at), next = std::min(from + 1, FpvUi::PictureColumns - 1);
                // A column is at most a tenth of a sample from where it belongs.
                const double want = samples[from] + (at - from) * (samples[next] - samples[from]);
                assert(std::abs(level(x) * 8 + 4 - want) <= 4 + 1 + 25.5);
            }
        }
        std::memset(samples, 255, sizeof(samples));
        panel.spread(sent.data() + 1, samples, columns);
        for (int x = 0; x < width; ++x) assert(sent[x + 1] == 0xFFFF);
        for (int x = 0; x < FpvUi::PictureColumns; ++x) samples[x] = uint8_t(x * 2);
        panel.spread(sent.data() + 1, samples, columns);
        for (int x = 1; x < width; ++x) assert(level(x) >= level(x - 1));
        assert(level(0) == 0 && level(width - 1) == 254 >> 3);
        panel.spread(sent.data() + 1, nullptr, columns);
        for (int x = 0; x < width; ++x) assert(sent[x + 1] == 0);
        assert(sent[0] == Beneath && sent[width + 1] == Beneath);
    }
    {
        // In the panel's own width it is the row the other call gives.
        const FpvPanelRows panel(curves[1]);
        const FpvPanelRows::Columns columns(Width);
        uint8_t samples[FpvUi::PictureColumns];
        uint16_t one[Width], other[Width];
        for (auto& sample : samples) sample = uint8_t((noise = noise * 1664525u + 1013904223u) >> 24);
        panel.spread(one, samples);
        panel.spread(other, samples, columns);
        assert(!std::memcmp(one, other, sizeof(one)));
    }
    // A rising line stays rising across the panel, in grays, from its first level to its last.
    for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = uint8_t(x * 2);
    FpvUi::drawRow(c, 9, row);
    assert(pixel(0, 9) == 0 && (pixel(Width - 1, 9) & 31) == (254 >> 3));
    for (int x = 0; x < Width; ++x) {
        assert(gray(pixel(x, 9)));
        if (x) assert((pixel(x, 9) & 31) >= (pixel(x - 1, 9) & 31));
    }
    // A column between two samples takes both by its distance from each: five columns
    // for every two samples, at 0, 0.4, 0.8, 1.2 and 1.6 samples from the first.
    for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = x & 1 ? 250 : 0;
    FpvUi::drawRow(c, 9, row);
    const auto shade = [](unsigned v) { return uint16_t(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3)); };
    for (int x = 0; x + 5 < Width; x += 5) {
        assert(pixel(x, 9) == shade(0) && pixel(x + 1, 9) == shade(100) && pixel(x + 2, 9) == shade(200));
        assert(pixel(x + 3, 9) == shade(200) && pixel(x + 4, 9) == shade(100));
    }
    // An edge between two samples lands where the samples are: 2.5 columns each.
    for (const int edge : {1, 2, 63, 64, 126, 127}) {
        for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = x < edge ? 0 : 255;
        FpvUi::drawRow(c, 9, row);
        const int column = edge * 5 / 2;
        for (int x = 0; x < Width; ++x) {
            if (x < column - 3) assert(pixel(x, 9) == 0);
            if (x > column + 2) assert(pixel(x, 9) == 0xFFFF);
            if (x) assert(pixel(x, 9) >= pixel(x - 1, 9));
        }
    }
}

// The plan every analog 5.8 GHz transmitter and receiver shares.
void checkChannels() {
    assert(FpvChannels::Count == 40 && std::strlen(FpvChannels::Letters) == FpvChannels::Bands);
    assert(FpvChannels::mhz(channel('R', 1)) == 5658 && FpvChannels::mhz(channel('R', 8)) == 5917);
    assert(FpvChannels::mhz(channel('F', 4)) == 5800 && FpvChannels::mhz(channel('A', 1)) == 5865);
    assert(FpvChannels::mhz(channel('B', 8)) == 5866 && FpvChannels::mhz(channel('E', 3)) == 5665);
    assert(FpvChannels::mhz(channel('E', 4)) == 5645 && FpvChannels::mhz(channel('E', 8)) == 5945);
    unsigned shared = 0;
    for (unsigned i = 0; i < FpvChannels::Count; ++i) {
        assert(FpvChannels::letter(i) == FpvChannels::Letters[i / 8] && FpvChannels::number(i) == i % 8 + 1);
        assert(FpvChannels::mhz(i) >= 5645 && FpvChannels::mhz(i) <= 5945);
        for (unsigned j = i + 1; j < FpvChannels::Count; ++j) shared += FpvChannels::mhz(i) == FpvChannels::mhz(j);
    }
    // F8 and R7 are one frequency. Every other channel has its own.
    assert(shared == 1 && FpvChannels::mhz(channel('F', 8)) == FpvChannels::mhz(channel('R', 7)));
    // The receiver starts where the page's first status says: F4.
    assert(FpvStatus{}.channel == channel('F', 4));

    // The cells tile the table: eight to a band, a pixel apart, from the content edge's
    // inset on the right back to the band letters, and clear of the caption under them.
    for (unsigned i = 0; i < FpvChannels::Count; ++i) {
        const auto cell = FpvUi::tableCell(i);
        assert(cell.x == GridX + int(i % 8) * ColumnStep && cell.y == GridY + int(i / 8) * RowStep);
        assert(cell.width == ColumnW && cell.height == RowH);
    }
    const auto last = FpvUi::tableCell(FpvChannels::Count - 1);
    assert(last.x + last.width == Width - theme::Margin && last.y + last.height < CaptionY - 1);
    // The first row begins where the mode sheet does, so the sheet cuts no cell.
    assert(FpvUi::tableCell(0).y == ModeMenu::Top);
}

// Two statuses that differ in anything the page draws are not the same to it.
void checkStatus() {
    const FpvStatus plain;
    assert(plain == FpvStatus{});
    FpvStatus other;
    other.channel = 12; assert(!(plain == other)); other = {};
    other.standard = 1; assert(!(plain == other)); other = {};
    other.searching = true; assert(!(plain == other)); other = {};
    other.searchAt = 1; assert(!(plain == other)); other = {};
    other.searchOf = 39; assert(!(plain == other)); other = {};
    other.pass = 1; assert(!(plain == other)); other = {};
    other.heard = bit(39); assert(!(plain == other)); other = {};
    other.sync = 0; assert(!(plain == other)); other = {};
    other.level = true; assert(!(plain == other)); other = {};
    other.dbfs = -1; assert(!(plain == other)); other = {};
    other.gain = 1; assert(!(plain == other)); other = {};
    other.battery.millivolts = 3900; assert(!(plain == other)); other = {};
    other.battery.percent = 65; assert(!(plain == other)); other = {};
    other.battery.trend = WARHOG_BATTERY_TREND_FALLING; assert(!(plain == other)); other = {};
    other.battery.minutes_remaining = 90; assert(!(plain == other)); other = {};
    other.usbHost = true; assert(!(plain == other)); other = {};
    other.fault = "RECEIVER INIT FAILED"; assert(!(plain == other)); other = {};
    other.notice = "WARDRIVE BOOT FAILED"; assert(!(plain == other));
}

void drawHeader(Canvas& reference, const FpvStatus& s) {
    const auto& p = reference.palette();
    reference.fillRect(0, 0, Width, HeaderH, p.panel);
    reference.fillRect(0, HeaderH - 1, Width, 1, p.edge);
    if (s.notice) theme::drawText(reference, theme::Margin, 5, s.notice, 32, p.text);
    else reference.text(theme::Margin, 5, "ANALOG FPV  5.8 GHz", p.muted);
    char title[24];
    std::snprintf(title, sizeof(title), "%c%u  %u MHz", FpvChannels::letter(s.channel),
                  FpvChannels::number(s.channel), unsigned(FpvChannels::mhz(s.channel)));
    theme::drawHeading(reference, title, 18);
    theme::drawBattery(reference, s.battery, s.usbHost, BatteryX, 16, true);
    if (!s.fault) {
        if (s.standard) theme::drawBadge(reference, ModeMenu::BesideKey, 20, s.standard == 2 ? "NTSC" : "PAL");
        reference.text(SyncX, 5, "SYNC", p.secondary);
        char share[8] = "--%";
        if (s.sync >= 0) std::snprintf(share, sizeof(share), "%d%%", int(s.sync));
        reference.text(ModeMenu::BesideKey - int(std::strlen(share)) * 6 + 1, 5, share, s.sync >= 0 ? p.text : p.muted);
    }
    ModeMenu(ModeMenu::Place::Header).drawKey(reference);
}

void drawRail(Canvas& reference, bool table, bool searching) {
    const theme::RailItem rail[] = {{0, "BANDS", table}, {80, "CH -"}, {160, "CH +"},
                                    {240, searching ? "STOP" : "FIND", searching}};
    theme::drawRail(reference, RailY, rail, 4);
}

struct TablePage {
    FpvStatus status;
    const char* state;
    theme::ActivityMark mark;
    const char* caption;
};

void checkTable(bool daylight) {
    Frame frame, expected;
    Canvas c(frame.data()), reference(expected.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    FpvStatus waiting, searching, heard, heardSearching, receiving, receivingHeard;
    searching.searching = true;
    searching.pass = 1; searching.searchAt = 14; searching.searchOf = 39;
    searching.channel = channel('B', 2);
    heard.channel = channel('E', 3);
    heard.heard = bit(channel('E', 3)) | bit(channel('R', 5));
    // Nothing on the air: the converter's own noise at the top of the gain table.
    heard.level = true; heard.dbfs = -42; heard.gain = 50;
    heard.battery = Pack;
    heardSearching = searching;
    // The last listen of the longest pass number: a full meter beside the widest count.
    heardSearching.pass = 65535; heardSearching.searchAt = heardSearching.searchOf = 39;
    heardSearching.channel = channel('R', 8);
    heardSearching.standard = 1; // A search that is listening to a transmitter still shows the table.
    heardSearching.heard = bit(channel('R', 8));
    receiving.standard = 2;
    receiving.channel = channel('E', 8);
    receiving.sync = 97;
    receiving.level = true; receiving.dbfs = -8; receiving.gain = 46;
    receiving.battery = Pack;
    receivingHeard = receiving;
    receivingHeard.standard = 1;
    receivingHeard.heard = bit(channel('A', 1));
    // The longest level line: nothing at all at the converter.
    receivingHeard.sync = 100; receivingHeard.dbfs = -60; receivingHeard.gain = 50;
    receivingHeard.usbHost = true;
    const TablePage pages[] = {
        {waiting, "WAITING FOR VIDEO SYNC", theme::ActivityMark::Idle, "TAP A CHANNEL TO TUNE / FIND SEARCHES ALL 40"},
        {searching, "SEARCHING", theme::ActivityMark::Running, "STOP KEEPS THIS CHANNEL"},
        {heard, "WAITING FOR VIDEO SYNC", theme::ActivityMark::Idle, "TAP A CHANNEL TO TUNE / BAR = VIDEO HEARD BY FIND"},
        {heardSearching, "SEARCHING", theme::ActivityMark::Running, "STOP KEEPS THIS CHANNEL / BAR = VIDEO HEARD"},
        {receiving, "RECEIVING NTSC", theme::ActivityMark::Running, "TAP A CHANNEL TO TUNE / BANDS SHOWS THE PICTURE"},
        {receivingHeard, "RECEIVING PAL", theme::ActivityMark::Running, "TAP A CHANNEL TO TUNE / BAR = VIDEO HEARD BY FIND"},
    };
    for (const auto& page : pages) {
        const FpvStatus& s = page.status;
        FpvUi ui;
        // Without a picture the table is the page. Over one, BANDS brings it.
        const bool overPicture = s.standard && !s.searching;
        if (overPicture) {
            assert(!ui.tableVisible(s) && same(ui.pictureRows(s), HeaderH, RailY));
            assert(ui.touch(Bands, RailTap, s) == FpvAction::None);
        }
        assert(ui.tableVisible(s) && ui.controlsVisible(s) && same(ui.pictureRows(s), 0, 0));
        frame.fill(Beneath);
        ui.render(c, s);
        // The page is whole: nothing of what was on the panel before shows through.
        for (const uint16_t word : frame) assert(word != Beneath);

        expected.fill(p.background);
        drawHeader(reference, s);
        assert(sameRegion(frame, expected, 0, 0, Width, HeaderH));
        drawRail(reference, true, s.searching);
        assert(sameRegion(frame, expected, 0, RailY, Width, Height - RailY));
        // BANDS and a running search each have a filled tab.
        assert(at(frame, Bands, RailY + 8) == p.accent && (at(frame, Find, RailY + 8) == p.accent) == s.searching);

        // The state row: what the receiver is doing, and how far round a search is.
        reference.fillRect(theme::Margin, StateY, StateEnd - theme::Margin, 11, p.panel);
        reference.fillRect(DetailX, StateY, Width - theme::Margin - DetailX, 11, p.panel);
        theme::drawActivityMark(reference, theme::Margin + 2, StateY + 2, page.mark, p.secondary);
        reference.text(theme::Margin + 12, StateY + 2, page.state, p.text);
        if (s.searching) {
            char label[16];
            std::snprintf(label, sizeof(label), "PASS %u", unsigned(s.pass));
            reference.text(DetailX + 4, StateY + 2, label, p.text);
            const int countX = DetailX + 4 + (int(std::strlen(label)) + 1) * 6;
            std::snprintf(label, sizeof(label), "%u/%u", unsigned(s.searchAt), unsigned(s.searchOf));
            reference.text(countX, StateY + 2, label, p.secondary);
            // The count ends short of the meter, and the meter ends inside the strip.
            const int meterX = countX + 38, meterEnd = Width - theme::Margin - 4;
            assert(countX + int(std::strlen(label)) * 6 <= meterX && meterEnd - meterX >= 40);
            theme::drawMeter(reference, meterX, StateY + 3, meterEnd - meterX, 100u * s.searchAt / s.searchOf, true);
            assert(at(frame, meterX, StateY + 5) == p.edge && at(frame, meterEnd - 1, StateY + 5) == p.edge);
            // A meter that is part filled shows both its fill and its empty track, and the
            // last listen of a pass fills it.
            assert(at(frame, meterX + 2, StateY + 5) == p.accent);
            assert(at(frame, meterEnd - 3, StateY + 5) == (s.searchAt < s.searchOf ? p.panel : p.accent));
        } else {
            // What reaches the converter, picture or not, and the gain it was read at.
            char level[32] = "LEVEL -- dBFS  GAIN --";
            if (s.level) std::snprintf(level, sizeof(level), "LEVEL %d dBFS  GAIN %u", int(s.dbfs), unsigned(s.gain));
            reference.text(DetailX + 4, StateY + 2, level, s.level ? p.secondary : p.muted);
            // The line ends inside its strip.
            assert(DetailX + 4 + int(std::strlen(level)) * 6 <= Width - theme::Margin - 4);
        }
        // The channel numbers over the columns and the band letters beside the rows.
        reference.text(10, NumbersY, "CH", p.muted);
        for (int number = 0; number < 8; ++number) {
            const char digit[] = {char('1' + number), 0};
            reference.text(GridX + number * ColumnStep + 14, NumbersY, digit, p.secondary);
        }
        for (int band = 0; band < 5; ++band) {
            const char letter[] = {FpvChannels::Letters[band], 0};
            theme::drawLabel(reference, 12, GridY + band * RowStep + 5, letter, p.text);
        }
        unsigned tunedCells = 0;
        for (unsigned i = 0; i < FpvChannels::Count; ++i) {
            const auto cell = FpvUi::tableCell(i);
            const bool tuned = i == s.channel, bar = s.heard >> i & 1;
            theme::drawControlSurface(reference, cell.x, cell.y, cell.width, cell.height, true, tuned);
            char mhz[8];
            std::snprintf(mhz, sizeof(mhz), "%u", unsigned(FpvChannels::mhz(i)));
            reference.text(cell.x + 5, cell.y + 8, mhz, tuned ? p.onAccent : p.text);
            if (bar) reference.fillRect(cell.x + 5, cell.y + 18, 24, 2, tuned ? p.onAccent : p.accent);
            // The tuned channel is the one filled cell. A bar is under a heard channel's
            // frequency and nowhere else, a clear row below the digits.
            const uint16_t face = tuned ? p.accent : p.panel;
            tunedCells += at(frame, cell.x + 2, cell.y + 12) == p.accent;
            assert(at(frame, cell.x + 2, cell.y + 12) == face);
            for (int x = cell.x + 5; x < cell.x + 29; ++x) {
                assert(at(frame, x, cell.y + 16) == face && at(frame, x, cell.y + 17) == face);
                assert(at(frame, x, cell.y + 18) == (!bar ? face : tuned ? p.onAccent : p.accent));
                assert(at(frame, x, cell.y + 19) == at(frame, x, cell.y + 18) && at(frame, x, cell.y + 20) == face);
            }
        }
        assert(tunedCells == 1);
        reference.text(theme::Margin, CaptionY, page.caption, p.secondary);
        // A caption's last glyph ends inside the content edge.
        assert(theme::Margin + int(std::strlen(page.caption)) * 6 - 1 <= Width - theme::Margin);
        assert(sameRegion(frame, expected, 0, HeaderH, Width, RailY - HeaderH));

        // Every pixel between the header and the rail: a cell tunes to its channel, and
        // the gaps, the letters, the state row and the caption take nothing.
        for (int y = HeaderH; y < RailY; ++y) {
            for (int x = 0; x < Width; ++x) {
                int wanted = -1;
                for (unsigned i = 0; i < FpvChannels::Count && wanted < 0; ++i) {
                    const auto cell = FpvUi::tableCell(i);
                    if (x >= cell.x && x < cell.x + cell.width && y >= cell.y && y < cell.y + cell.height) wanted = int(i);
                }
                FpvUi probe = ui;
                const FpvAction action = probe.touch(x, y, s);
                assert(action == (wanted < 0 ? FpvAction::None : FpvAction::Tune));
                if (wanted >= 0) assert(probe.tuneTo() == wanted);
                // A tuned channel shows its picture when there is one: the table goes away.
                // A tap that tuned nothing leaves the table up.
                assert(probe.tableVisible(s) == (wanted < 0 || !overPicture));
                assert(probe.controlsVisible(s));
            }
        }
        // The gaps are a pixel wide and are nobody's.
        const auto first = FpvUi::tableCell(0);
        assert(ui.touch(first.x + first.width, first.y + 5, s) == FpvAction::None);
        assert(ui.touch(first.x + 5, first.y + first.height, s) == FpvAction::None);
        assert(ui.touch(first.x - 1, first.y + 5, s) == FpvAction::None);
        // The header's readout takes no tap either, and the table stays.
        assert(ui.touch(100, 10, s) == FpvAction::None && ui.tableVisible(s));

        // The rail under the table. BANDS is the table's own tab: over a picture it puts
        // the table away, and without one, or during a search, the table is the page.
        FpvUi rail = ui;
        assert(rail.touch(Bands, RailTap, s) == FpvAction::None);
        assert(rail.tableVisible(s) == !overPicture);
        if (overPicture) assert(same(rail.pictureRows(s), HeaderH, RailY));
        const std::pair<int, FpvAction> keys[] = {{Previous, FpvAction::Previous}, {Next, FpvAction::Next}, {Find, FpvAction::Find}};
        for (const auto& [x, wanted] : keys) {
            FpvUi tuning = ui;
            assert(tuning.touch(x, RailTap, s) == wanted);
            // Tuning any way asks for what is there, so the picture comes back with it.
            assert(tuning.tableVisible(s) == !overPicture);
        }
    }
}

void checkFaultPage(bool daylight) {
    Frame frame, expected;
    Canvas c(frame.data()), reference(expected.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    FpvStatus s;
    s.fault = "RECEIVER INIT FAILED";
    // A receiver that stopped with a search or a picture still on its status shows the fault.
    for (const int state : {0, 1, 2}) {
        s.searching = state == 1;
        s.standard = state == 2 ? 1 : 0;
        FpvUi ui;
        frame.fill(Beneath);
        ui.render(c, s);
        for (const uint16_t word : frame) assert(word != Beneath);
        assert(ui.controlsVisible(s) && !ui.tableVisible(s) && same(ui.pictureRows(s), 0, 0));
        expected.fill(p.background);
        theme::drawMessage(reference, 106, "RECEIVER INIT FAILED");
        reference.text(15, 124, "MODE OPENS THE OTHER MODES.", p.secondary);
        // The header names the channel beside the MODE key and shows no standard, and
        // there is no rail.
        drawHeader(reference, s);
        assert(frame == expected);
        // The MODE key is the one key. Where the rail and the table would be takes nothing.
        for (int y = 0; y < Height; ++y) {
            for (int x = 0; x < Width; ++x) {
                const bool key = x >= ModeMenu::KeyX && x < ModeMenu::KeyX + ModeMenu::KeyWidth && y >= 4 && y < 31;
                FpvUi probe = ui;
                assert(probe.touch(x, y, s) == FpvAction::None && probe.choosingMode() == key);
            }
        }
        assert(ui.controlsVisible(s) && !ui.tableVisible(s) && !ui.choosingMode());
    }
}

void checkPicturePage(bool daylight) {
    Frame frame, picture, expected;
    Canvas c(frame.data()), reference(expected.data()), plain(picture.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    drawPicture(plain);
    for (const uint8_t standard : {uint8_t(1), uint8_t(2)}) {
        FpvStatus s;
        s.standard = standard;
        FpvUi ui;
        assert(!ui.tableVisible(s));
        frame = picture;
        ui.render(c, s);
        // The picture shows between the header and the rail, untouched.
        assert(sameRegion(frame, picture, 0, HeaderH, Width, RailY - HeaderH));
        expected = picture;
        drawHeader(reference, s);
        drawRail(reference, false, false);
        assert(frame == expected);
        // No picture row shows through the header or the rail.
        for (int y = 0; y < Height; ++y)
            if (y < HeaderH || y >= RailY)
                for (int x = 0; x < Width; ++x) assert(!gray(at(frame, x, y)) || at(frame, x, y) == p.background);

        // The rows under the header and the rail are the page's. The rest are the picture's.
        assert(same(ui.pictureRows(s), HeaderH, RailY));
        // The header's readout takes no tap. A tap on the picture puts the header and rail away.
        assert(ui.touch(100, 10, s) == FpvAction::None && ui.controlsVisible(s));
        assert(ui.touch(160, 120, s) == FpvAction::None && !ui.controlsVisible(s));
        frame = picture;
        ui.render(c, s);
        assert(frame == picture);
        assert(same(ui.pictureRows(s), 0, Height));
        // With them away the whole panel is picture: a tap where a key or a cell was only
        // brings them back.
        assert(ui.touch(KeyX, KeyY, s) == FpvAction::None && ui.controlsVisible(s) && !ui.choosingMode());
        ui.touch(160, 120, s);
        assert(ui.touch(Bands, RailTap, s) == FpvAction::None && ui.controlsVisible(s) && !ui.tableVisible(s));
        ui.touch(160, 120, s);
        const auto cell = FpvUi::tableCell(channel('R', 1));
        assert(ui.touch(cell.x + 5, cell.y + 5, s) == FpvAction::None && ui.controlsVisible(s) && !ui.tableVisible(s));
        // Shown again, the keys act.
        assert(ui.touch(KeyX, KeyY, s) == FpvAction::None && ui.choosingMode());
        assert(ui.touch(KeyX, KeyY, s) == FpvAction::None && !ui.choosingMode());
        assert(ui.touch(Previous, RailTap, s) == FpvAction::Previous && ui.touch(Next, RailTap, s) == FpvAction::Next);
        assert(ui.touch(Find, RailTap, s) == FpvAction::Find);
        assert(ui.controlsVisible(s) && !ui.tableVisible(s));

        // BANDS puts the table over the picture and takes it away again. The picture's
        // rows are the page's while it is up.
        assert(ui.touch(Bands, RailTap, s) == FpvAction::None && ui.tableVisible(s));
        assert(same(ui.pictureRows(s), 0, 0));
        frame = picture;
        ui.render(c, s);
        for (int y = HeaderH; y < RailY; ++y)
            for (int x = 0; x < Width; ++x) assert(!gray(at(frame, x, y)) || at(frame, x, y) == p.background);
        assert(at(frame, Bands, RailY + 8) == p.accent);
        // A tap between the cells is not a tap on the picture: the header and rail stay.
        assert(ui.touch(4, 100, s) == FpvAction::None && ui.controlsVisible(s) && ui.tableVisible(s));
        assert(ui.touch(Bands, RailTap, s) == FpvAction::None && !ui.tableVisible(s));
        frame = picture;
        ui.render(c, s);
        assert(frame == expected);

        // A cell tunes and hands the panel back to the picture, with the header and rail.
        ui.touch(Bands, RailTap, s);
        assert(ui.touch(cell.x + 5, cell.y + 5, s) == FpvAction::Tune && ui.tuneTo() == channel('R', 1));
        assert(!ui.tableVisible(s) && ui.controlsVisible(s) && same(ui.pictureRows(s), HeaderH, RailY));

        // A picture that is lost while the header and rail were away brings them back
        // with the table.
        ui.touch(160, 120, s);
        assert(!ui.controlsVisible(s));
        FpvStatus lost = s;
        lost.standard = 0;
        assert(ui.controlsVisible(lost) && ui.tableVisible(lost) && same(ui.pictureRows(lost), 0, 0));
        frame.fill(Beneath);
        ui.render(c, lost);
        for (const uint16_t word : frame) assert(word != Beneath);
        // A break in the picture does not undo the choice: when the picture returns with
        // nothing tapped, the whole panel is picture again and the page draws nothing.
        assert(!ui.controlsVisible(s) && !ui.tableVisible(s) && same(ui.pictureRows(s), 0, Height));
        frame = picture;
        ui.render(c, s);
        assert(frame == picture);
        // It holds through a second break, and one tap still brings the header and rail.
        ui.render(c, lost);
        assert(!ui.controlsVisible(s));
        {
            FpvUi probe = ui;
            assert(probe.touch(160, 120, s) == FpvAction::None && probe.controlsVisible(s));
        }
        // A tap on the page that stood in for the picture is use of the header and rail.
        // They stay when the picture returns, whatever the tap was on: the mode key, a
        // key of the rail, a cell, or nothing at all.
        struct Tap { int x, y; FpvAction action; };
        const Tap taps[] = {{KeyX, KeyY, FpvAction::None}, {Bands, RailTap, FpvAction::None},
                            {Previous, RailTap, FpvAction::Previous}, {Next, RailTap, FpvAction::Next},
                            {Find, RailTap, FpvAction::Find}, {cell.x + 5, cell.y + 5, FpvAction::Tune},
                            {4, 100, FpvAction::None}, {100, 10, FpvAction::None}};
        for (const Tap& tap : taps) {
            FpvUi probe = ui;
            assert(probe.touch(tap.x, tap.y, lost) == tap.action);
            assert(probe.controlsVisible(s) && !probe.tableVisible(s));
            if (!probe.choosingMode()) assert(same(probe.pictureRows(s), HeaderH, RailY));
        }
        assert(ui.touch(KeyX, KeyY, lost) == FpvAction::None && ui.choosingMode());
        ui.touch(KeyX, KeyY, lost);
        assert(ui.controlsVisible(s) && !ui.tableVisible(s));
        // A search over a picture shows the table until it settles, and then the picture.
        FpvStatus hunting = s;
        hunting.searching = true;
        assert(ui.tableVisible(hunting) && same(ui.pictureRows(hunting), 0, 0));
        assert(ui.touch(Bands, RailTap, hunting) == FpvAction::None && ui.tableVisible(hunting));
        assert(!ui.tableVisible(s) && same(ui.pictureRows(s), HeaderH, RailY));
    }
}

// The MODE key raises the mode sheet over whatever the page shows, and the sheet takes
// every tap until it is put away or a row restarts the unit.
void checkModes(bool daylight) {
    Frame frame, expected, picture;
    Canvas c(frame.data()), reference(expected.data()), plain(picture.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    drawPicture(plain);
    struct Unit {
        bool wardrive, vision, spectrum;
        ModeRow rows[ModeCount];
    };
    const Unit units[] = {
        {true, true, true, {{"RESTART INTO THE SURVEY", true}, {"PICK A NETWORK TO PLOT AS YOU MOVE", true},
                            {"SWEEP AND TRACE THE BAND", true}, {"SHOWS ANALOG 5.8 GHz VIDEO", true}}},
        // A survey image that does not take the request for its list: Vision is opened there.
        {true, false, true, {{"RESTART INTO THE SURVEY", true}, {"OPEN IT FROM WARDRIVE", false},
                             {"SWEEP AND TRACE THE BAND", true}, {"SHOWS ANALOG 5.8 GHz VIDEO", true}}},
        {false, false, false, {{"NOT INSTALLED ON THIS UNIT", false}, {"NOT INSTALLED ON THIS UNIT", false},
                               {"NOT INSTALLED ON THIS UNIT", false}, {"SHOWS ANALOG 5.8 GHz VIDEO", true}}},
        // Vision is the survey image's page. Without that image there is no way to it.
        {false, true, true, {{"NOT INSTALLED ON THIS UNIT", false}, {"PICK A NETWORK TO PLOT AS YOU MOVE", true},
                             {"SWEEP AND TRACE THE BAND", true}, {"SHOWS ANALOG 5.8 GHz VIDEO", true}}},
    };
    FpvStatus waiting, searching, receiving, fault;
    searching.searching = true;
    searching.pass = 2; searching.searchAt = 30; searching.searchOf = 39;
    receiving.standard = 2;
    receiving.sync = 96;
    receiving.battery = Pack;
    fault.fault = "RADIO CAPTURE TIMED OUT";
    struct Under { FpvStatus status; bool table; };
    const Under pages[] = {{waiting, false}, {searching, false}, {receiving, false}, {receiving, true}, {fault, false}};
    for (const auto& unit : units) {
        for (const auto& row : unit.rows) assert(std::strlen(row.line) <= size_t(ModeMenu::LineCells));
        for (const auto& under : pages) {
            const FpvStatus& s = under.status;
            FpvUi ui;
            ui.setModes(unit.wardrive, unit.vision, unit.spectrum);
            if (under.table) ui.touch(Bands, RailTap, s);
            const bool showsPicture = s.standard && !under.table;
            // The page as it stands, then the same page under the sheet.
            assert(!ui.choosingMode() && !ui.shadesPicture());
            expected = picture;
            ui.render(reference, s);
            assert(ui.touch(KeyX, KeyY, s) == FpvAction::None && ui.choosingMode() && ui.shadesPicture());
            ModeMenu menu(ModeMenu::Place::Header);
            assert(menu.touch(KeyX, KeyY, Mode::Fpv, unit.rows) == ModeMenu::Pick::Taken);
            menu.render(reference, Mode::Fpv, unit.rows);
            frame = picture;
            ui.render(c, s);
            assert(frame == expected);
            // The key reads CLOSE on a filled face, and FPV VIDEO is the filled row.
            assert(at(frame, ModeMenu::KeyX + 3, 17) == p.accent && at(frame, 12, 96 + 3 * 35 + 16) == p.accent);
            // A picture keeps the rows between the header and the sheet, for the caller
            // to send shaded. Under anything else the whole panel is the page's.
            if (showsPicture) assert(same(ui.pictureRows(s), HeaderH, ModeMenu::Top));
            else assert(same(ui.pictureRows(s), 0, 0));

            // Every pixel of the panel: the key and the filled row put the sheet away, an
            // open row restarts the unit, and nothing reaches the page under the sheet.
            for (int y = 0; y < Height; ++y) {
                for (int x = 0; x < Width; ++x) {
                    FpvUi probe = ui;
                    ModeMenu sheet = menu;
                    const auto pick = sheet.touch(x, y, Mode::Fpv, unit.rows);
                    const FpvAction wanted = pick == ModeMenu::Pick::Wardrive ? FpvAction::Wardrive
                                           : pick == ModeMenu::Pick::Vision ? FpvAction::Vision
                                           : pick == ModeMenu::Pick::Spectrum ? FpvAction::Spectrum : FpvAction::None;
                    assert(probe.touch(x, y, s) == wanted);
                    assert(probe.choosingMode() == sheet.active() && probe.shadesPicture() == sheet.active());
                    assert(probe.controlsVisible(s) && probe.tableVisible(s) == ui.tableVisible(s));
                }
            }
            // Each row where the sheet draws it. A closed way takes no tap and stays up.
            const FpvAction ways[] = {FpvAction::Wardrive, FpvAction::Vision, FpvAction::Spectrum};
            for (int row = 0; row < 3; ++row) {
                FpvUi probe = ui;
                assert(probe.touch(160, 96 + row * 35 + 16, s) == (unit.rows[row].open ? ways[row] : FpvAction::None));
                assert(probe.choosingMode() == !unit.rows[row].open);
            }
            FpvUi here = ui;
            assert(here.touch(160, 96 + 3 * 35 + 16, s) == FpvAction::None && !here.choosingMode());
            // Put away, the page is as it was and takes its taps again.
            assert(ui.touch(KeyX, KeyY, s) == FpvAction::None && !ui.choosingMode() && !ui.shadesPicture());
            if (showsPicture) assert(same(ui.pictureRows(s), HeaderH, RailY));
            if (!s.fault) assert(ui.touch(Find, RailTap, s) == FpvAction::Find);
        }
    }
    // A picture that is lost under the sheet leaves the sheet up over the table.
    FpvUi ui;
    ui.setModes(true, true, true);
    ui.touch(KeyX, KeyY, receiving);
    assert(ui.choosingMode() && ui.tableVisible(waiting) && same(ui.pictureRows(waiting), 0, 0));
    frame.fill(Beneath);
    ui.render(c, waiting);
    for (const uint16_t word : frame) assert(word != Beneath);
    assert(ui.choosingMode() && ui.touch(160, 96 + 16, waiting) == FpvAction::Wardrive);

    // The shade the caller lays over a picture row it sends is the shade the sheet lays
    // over the page: the same pixels, in the scheme's page color, high byte first.
    const FpvPanelRows panel([](uint8_t v) { return v; });
    uint8_t levels[FpvUi::PictureColumns];
    for (int x = 0; x < FpvUi::PictureColumns; ++x) levels[x] = uint8_t(40 + x);
    for (const int y : {0, 1, HeaderH, HeaderH + 1, ModeMenu::Top - 1}) {
        frame.fill(Beneath);
        FpvUi::drawRow(c, y, levels);
        c.shade(0, y, Width, 1, p.background);
        uint16_t sent[Width + 2] = {Beneath};
        sent[Width + 1] = Beneath;
        panel.spread(sent + 1, levels);
        FpvPanelRows::shade(sent + 1, y, p.background);
        unsigned shaded = 0;
        for (int x = 0; x < Width; ++x) {
            assert(sent[x + 1] == uint16_t((at(frame, x, y) << 8) | (at(frame, x, y) >> 8)));
            shaded += at(frame, x, y) == p.background;
        }
        assert(shaded == Width / 2 && sent[0] == Beneath && sent[Width + 1] == Beneath);
    }
}

// A notice takes the header's first line until the next key, and ends short of the readings.
void checkNotice(bool daylight) {
    Frame frame, expected;
    Canvas c(frame.data()), reference(expected.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    for (const char* notice : {"WARDRIVE BOOT FAILED", "SPECTRUM BOOT FAILED", "VISION BOOT FAILED",
                               "A NOTICE THAT RUNS ON PAST THE ROOM THE HEADER HAS FOR IT"}) {
        for (const uint8_t standard : {uint8_t(0), uint8_t(2)}) {
            FpvStatus s;
            s.standard = standard;
            s.notice = notice;
            FpvUi ui;
            frame.fill(Beneath);
            ui.render(c, s);
            expected.fill(Beneath);
            drawHeader(reference, s);
            assert(sameRegion(frame, expected, 0, 0, Width, HeaderH));
            // It is lettered in the ink of a reading, where the instrument's name was.
            bool lettered = false;
            for (int x = theme::Margin; x < 60; ++x)
                for (int y = 5; y < 13; ++y) {
                    lettered |= at(frame, x, y) == p.text;
                    assert(at(frame, x, y) != p.muted);
                }
            assert(lettered);
            for (int x = SyncX - 6; x < SyncX; ++x)
                for (int y = 0; y < HeaderH - 1; ++y) assert(at(frame, x, y) == p.panel);
        }
    }
}

// Every channel's name ends six columns short of the battery.
void checkTitles() {
    for (unsigned i = 0; i < FpvChannels::Count; ++i) {
        char title[24];
        const int length = std::snprintf(title, sizeof(title), "%c%u  %u MHz", FpvChannels::letter(i),
                                         FpvChannels::number(i), unsigned(FpvChannels::mhz(i)));
        assert(length > 0 && length < int(sizeof(title)));
        assert(theme::Margin + 10 + theme::labelWidth(title) + 6 <= BatteryX);
    }
}

// The header's readings at their longest stand apart: the channel, the battery, the sync
// share over the standard, and the key. A column between each pair holds no ink.
void checkHeader(bool daylight) {
    Frame frame, expected;
    Canvas c(frame.data()), reference(expected.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    const warhog_battery_status_t packs[] = {
        {4200, 100, WARHOG_BATTERY_TREND_FALLING, 599}, // ~9h59 LEFT
        {4200, 100, WARHOG_BATTERY_TREND_STEADY, -1},   // USB V FLAT, with a host
        {4200, 100, WARHOG_BATTERY_TREND_NO_SAMPLE, -1},
        {0, -1, WARHOG_BATTERY_TREND_NO_SAMPLE, -1},    // USB / NO V
        WARHOG_BATTERY_UNKNOWN,
    };
    for (const auto& pack : packs) {
        for (const bool host : {false, true}) {
            for (const int sync : {-1, 0, 7, 100}) {
                FpvStatus s;
                s.channel = channel('R', 8);
                s.standard = 2;
                s.sync = int8_t(sync);
                s.battery = pack;
                s.usbHost = host;
                FpvUi ui;
                frame.fill(Beneath);
                ui.render(c, s);
                expected.fill(Beneath);
                drawHeader(reference, s);
                assert(sameRegion(frame, expected, 0, 0, Width, HeaderH));
                const auto clear = [&](int x0, int x1) {
                    for (int x = x0; x < x1; ++x)
                        for (int y = 0; y < HeaderH - 1; ++y) assert(at(frame, x, y) == p.panel);
                };
                clear(theme::Margin + 10 + theme::labelWidth("R8  5917 MHz"), BatteryX);
                clear(SyncX - 3, SyncX);
                clear(ModeMenu::BesideKey, ModeMenu::KeyX);
                // A share that is known is in text ink and one that is not is muted: the
                // last column of the reading is the percent sign's.
                bool ink = false;
                for (int y = 5; y < 13; ++y) ink |= at(frame, ModeMenu::BesideKey - 2, y) == (sync >= 0 ? p.text : p.muted);
                assert(ink);
            }
        }
    }
    // A share over the top reads as the top.
    FpvStatus over, full;
    over.sync = 127;
    full.sync = 100;
    Frame other;
    Canvas d(other.data());
    d.setDaylight(daylight);
    FpvUi().render(c, over);
    FpvUi().render(d, full);
    assert(frame == other);
    // After a fault the receiver reads nothing out, and the battery is still read.
    FpvStatus fault;
    fault.fault = "RADIO CAPTURE TIMED OUT";
    fault.sync = 50;
    fault.battery = Pack;
    FpvUi().render(c, fault);
    for (int x = SyncX; x < ModeMenu::BesideKey; ++x)
        for (int y = 0; y < HeaderH - 1; ++y) assert(at(frame, x, y) == p.panel);
    bool battery = false;
    for (int x = BatteryX; x < SyncX - 3; ++x)
        for (int y = 16; y < 33; ++y) battery |= at(frame, x, y) != p.panel;
    assert(battery);
}

// Off the panel is nobody's, whatever the page shows.
void checkEdges() {
    FpvStatus waiting, picture, fault;
    picture.standard = 1;
    fault.fault = "RADIO CAPTURE TIMED OUT";
    for (const FpvStatus& s : {waiting, picture, fault}) {
        FpvUi ui;
        for (const auto [x, y] : {std::pair{-1, 210}, {Width, 210}, {292, -1}, {40, Height}, {-1, 100}, {Width, 100}})
            assert(ui.touch(x, y, s) == FpvAction::None);
        assert(ui.controlsVisible(s) && ui.tableVisible(s) == (!s.standard && !s.fault));
    }
}
} // namespace

int main() {
    checkRows();
    checkChannels();
    checkStatus();
    checkTitles();
    checkEdges();
    for (const bool daylight : {false, true}) {
        checkHeader(daylight);
        checkNotice(daylight);
        checkModes(daylight);
        checkTable(daylight);
        checkFaultPage(daylight);
        checkPicturePage(daylight);
    }
    std::cout << "fpv ui tests passed\n";
}
