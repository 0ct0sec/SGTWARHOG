#include "warhog/mode_menu.hpp"
#include "warhog/canvas.hpp"
#include "graphics/theme.hpp"
#include <cstring>

namespace warhog::ui {
namespace {
struct Key { int y, height; };
constexpr Key keyAt(ModeMenu::Place place) {
    return place == ModeMenu::Place::Page ? Key{19, 29} : Key{4, 27};
}
// Three bars, sixteen pixels wide and two tall, five rows apart.
constexpr int BarWidth = 16, BarHeight = 2, BarStep = 5, BarsHeight = 2 * BarStep + BarHeight;
// The rows stand as the target list's do. The heading keeps the question sheet's place
// above its card: 22 rows above the first row, under a rule and nine clear rows.
constexpr int RowX = 8, RowWidth = 304, RowHeight = 33, RowStep = 35, FirstRow = 131;
constexpr int Heading = FirstRow - 22;
static_assert(Heading - 10 == ModeMenu::Top);
static_assert(FirstRow + int(ModeCount - 1) * RowStep + RowHeight <= Height - 6);
constexpr int TextX = 18, NameY = 4, LineY = 22, TagRight = 302, ChevronX = 297;

int rowY(unsigned row) { return FirstRow + int(row) * RowStep; }
void bars(Canvas& c, int x, int y, int height, uint16_t ink) {
    const int left = x + (ModeMenu::KeyWidth - BarWidth) / 2, top = y + (height - BarsHeight) / 2;
    for (int bar = 0; bar < 3; ++bar) c.fillRect(left, top + bar * BarStep, BarWidth, BarHeight, ink);
}
} // namespace

const char* ModeMenu::name(Mode mode) {
    switch (mode) {
        case Mode::Wardrive: return "WARDRIVE";
        case Mode::Vision: return "VISION";
        case Mode::Spectrum: return "SPECTRUM";
    }
    return "";
}

void ModeMenu::drawKey(Canvas& c) const {
    const auto& p = c.palette();
    const Key key = keyAt(place_);
    // Filled while its sheet is up: a tap on it changes nothing but the sheet.
    theme::drawControlSurface(c, KeyX, key.y, KeyWidth, key.height, true, open_);
    bars(c, KeyX, key.y, key.height, open_ ? p.onAccent : p.text);
}

void ModeMenu::render(Canvas& c, Mode here, const ModeRow* rows) const {
    if (!open_) return;
    const auto& p = c.palette();
    c.shade(0, 0, Width, Top, p.background);
    c.fillRect(0, Top, Width, Height - Top, p.background);
    c.fillRect(0, Top, Width, 1, p.edge);
    // The key stays whole above the shade. It is one of the two ways to put the sheet away.
    drawKey(c);
    theme::drawHeading(c, "MODE", Heading);
    for (unsigned i = 0; i < ModeCount; ++i) {
        const ModeRow& row = rows[i];
        const bool current = static_cast<Mode>(i) == here;
        // The page's own mode is always there to tap, whatever its row was given.
        const bool open = current || row.open;
        const int y = rowY(i);
        theme::drawControlSurface(c, RowX, y, RowWidth, RowHeight, open, current);
        const uint16_t strong = !open ? p.muted : current ? p.onAccent : p.text;
        const uint16_t quiet = !open ? p.muted : current ? p.onAccent : p.secondary;
        theme::drawLabel(c, TextX, y + NameY, name(static_cast<Mode>(i)), strong);
        theme::drawText(c, TextX, y + LineY, row.line ? row.line : "", LineCells, quiet);
        if (current) c.text(TagRight - 4 * 6, y + 13, "HERE", p.onAccent);
        else if (open) theme::drawChevron(c, ChevronX, y + 12, p.accent);
    }
}

ModeMenu::Pick ModeMenu::touch(int x, int y, Mode here, const ModeRow* rows) {
    const Key key = keyAt(place_);
    const bool onKey = x >= KeyX && x < KeyX + KeyWidth && y >= key.y && y < key.y + key.height;
    if (!open_) {
        if (!onKey) return Pick::None;
        open_ = true;
        return Pick::Taken;
    }
    if (onKey) {
        open_ = false;
        return Pick::Taken;
    }
    if (x < RowX || x >= RowX + RowWidth || y < FirstRow || (y - FirstRow) % RowStep >= RowHeight)
        return Pick::Taken;
    const unsigned row = unsigned(y - FirstRow) / RowStep;
    if (row >= ModeCount) return Pick::Taken;
    const Mode mode = static_cast<Mode>(row);
    if (mode == here) {
        open_ = false;
        return Pick::Taken;
    }
    if (!rows[row].open) return Pick::Taken;
    open_ = false;
    switch (mode) {
        case Mode::Wardrive: return Pick::Wardrive;
        case Mode::Vision: return Pick::Vision;
        case Mode::Spectrum: return Pick::Spectrum;
    }
    return Pick::Taken;
}
} // namespace warhog::ui
