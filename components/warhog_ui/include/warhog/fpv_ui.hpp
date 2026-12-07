#pragma once
#include "warhog/canvas.hpp"
#include <cstdint>

namespace warhog::ui {
enum class FpvAction : uint8_t { None, Back, Band, Previous, Next, Find };

// What the receiver is tuned to and what it hears there.
struct FpvStatus {
    char band = 'F';
    uint8_t channel = 4;   // 1 to 8 within the band.
    uint16_t mhz = 5800;
    uint8_t standard = 0;  // 0 while no field is in sync, 1 for PAL, 2 for NTSC.
    bool searching = false;
    // A capital line for a receiver that cannot go on. It closes the tuning rail.
    const char* fault = nullptr;
};

// The FPV Video image's one page. The picture fills the panel. A header names the
// channel and holds BACK in the corner the MODE key has elsewhere, and a rail tunes.
// A tap on the picture puts both away and a second tap brings them back. Without a
// picture they stay, over a line that says what the receiver is waiting for.
class FpvUi {
public:
    static constexpr int PictureColumns = 128;
    // One picture row across the panel: 320 pixels from 128 brightness levels, 0 black to
    // 255 white. A null row is black.
    static void spreadRow(uint16_t* out, const uint8_t* levels);
    // The same row drawn into a frame.
    static void drawRow(Canvas& c, int y, const uint8_t* levels);
    // The rows the picture shows in, from `first` up to `end`. The header and the rail
    // stand over the rest while they are shown, and those rows are the page's.
    struct Rows { int first, end; };
    Rows pictureRows(const FpvStatus& status) const;
    bool coversRow(int y, const FpvStatus& status) const;
    // Draw over the picture's rows, which the caller has drawn when status.standard is set.
    void render(Canvas& c, const FpvStatus& status);
    FpvAction touch(int x, int y, const FpvStatus& status);
    bool controlsVisible(const FpvStatus& status) const { return controls_ || !status.standard; }

private:
    bool controls_ = true;
};

// Picture rows for a panel that is sent them directly: the pixels spreadRow gives, each
// with its high byte first, from samples as a decoder hands them over. `brightness` gives
// the level of each sample value. Every blend of two levels is looked up, so a row costs
// a few loads a pixel on a processor the receiver leaves little of.
class FpvPanelRows {
public:
    explicit FpvPanelRows(uint8_t (*brightness)(uint8_t));
    // A null row is black.
    void spread(uint16_t* out, const uint8_t* samples) const;

private:
    uint8_t level_[256];
    uint16_t shade_[5 * 255 + 1]; // The panel's word for a fifth of each sum of five levels.
};
} // namespace warhog::ui
