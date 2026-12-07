#pragma once
#include <cstdint>

namespace warhog::ui {
class Canvas;

// The survey and instrument images share this menu. FPV Video has its own boot image.
enum class Mode : uint8_t { Wardrive, Vision, Spectrum, Fpv };
constexpr unsigned ModeCount = 4;

// The small line under a mode's name: what a tap on the row does from this page, or why
// the way is closed. A closed row takes no tap.
struct ModeRow {
    const char* line = "";
    bool open = true;
};
inline ModeRow fpvModeRow(bool installed) {
    return {installed ? "VIEW ANALOG 5.8 GHz VIDEO" : "NOT INSTALLED ON THIS UNIT", installed};
}

// The MODE key stands in the same corner of each survey and instrument
// main page. A tap on it raises a sheet over the lower part of the page
// with a row for each mode, in the same order everywhere. The row of the mode the page
// belongs to is filled. A tap on it or on CLOSE puts the sheet away. The page stays
// in view above the sheet, shaded, and takes no tap.
class ModeMenu {
public:
    // Where the key stands: in the heading row of a page, or in the instrument's header.
    enum class Place : uint8_t { Page, Header };
    static constexpr int KeyX = 272, KeyWidth = 40;
    // A reading beside the key ends here, eight columns short of it.
    static constexpr int BesideKey = KeyX - 8;
    // The sheet's first row of pixels. The key is always above it.
    static constexpr int Top = 64;
    static constexpr int LineCells = 46;
    static const char* name(Mode mode);

    explicit constexpr ModeMenu(Place place = Place::Page) : place_(place) {}
    bool active() const { return open_; }
    void close() { open_ = false; }
    // The key as the page shows it. Draw it with the page's own chrome.
    void drawKey(Canvas& canvas) const;
    // The sheet, when it is up, over a page that is already drawn. rows holds one entry
    // for each mode, in Mode order.
    void render(Canvas& canvas, Mode here, const ModeRow* rows) const;
    // None means the tap was not the menu's and the page may have it. Taken means the
    // menu used it: the key, the sheet going away, or a tap the sheet swallowed. A mode
    // means its open row was tapped. The sheet is away by then.
    enum class Pick : uint8_t { None, Taken, Wardrive, Vision, Spectrum, Fpv };
    Pick touch(int x, int y, Mode here, const ModeRow* rows);

private:
    Place place_;
    bool open_ = false;
};
} // namespace warhog::ui
