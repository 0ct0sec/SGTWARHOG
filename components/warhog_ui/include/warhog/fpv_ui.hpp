#pragma once
#include "warhog/canvas.hpp"
#include "warhog/mode_menu.hpp"
#include "warhog_battery.h"
#include <cstdint>

namespace warhog::ui {
// The 40 channels an analog 5.8 GHz transmitter can be set to: five bands of eight. A
// channel's index is its band's place here times eight, plus its number less one.
struct FpvChannels {
    static constexpr unsigned Bands = 5, PerBand = 8, Count = Bands * PerBand;
    static constexpr char Letters[Bands + 1] = "RFABE";
    static constexpr uint16_t Mhz[Bands][PerBand] = {
        {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917},
        {5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880},
        {5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725},
        {5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866},
        {5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945},
    };
    static constexpr char letter(unsigned index) { return Letters[index / PerBand]; }
    static constexpr unsigned number(unsigned index) { return index % PerBand + 1; }
    static constexpr uint16_t mhz(unsigned index) { return Mhz[index / PerBand][index % PerBand]; }
};

// Wardrive, Vision and Spectrum come from the mode sheet: each restarts the unit.
enum class FpvAction : uint8_t { None, Wardrive, Vision, Spectrum, Previous, Next, Find, Tune };

// What the receiver is tuned to and what it hears there.
struct FpvStatus {
    uint8_t channel = 11;  // An index into FpvChannels. F4, 5800 MHz.
    uint8_t standard = 0;  // 0 while no field is in sync, 1 for PAL, 2 for NTSC.
    bool searching = false;
    // A search listens to each frequency in turn: which one it is at, of how many, in
    // which pass since FIND. 12 of 39 in pass 1.
    uint8_t searchAt = 0, searchOf = 0;
    uint16_t pass = 0;
    // The channels the last search heard a transmitter on, a bit for each index.
    uint64_t heard = 0;
    // Of the lines the receiver captured in the last second, the share it placed by their
    // own sync pulse and not by the count from the lines before, in percent. -1 while it
    // follows no lines, and until it has been on the channel that long.
    int8_t sync = -1;
    // The largest sample of the receiver's last level check, in dB under the converter's
    // full scale, and the gain index it was taken at. Unknown until the first checks on
    // a channel have settled the gain.
    bool level = false;
    int8_t dbfs = 0;
    uint8_t gain = 0;
    warhog_battery_status_t battery = WARHOG_BATTERY_UNKNOWN;
    bool usbHost = false;
    // A capital line for a receiver that cannot go on. It closes the tuning rail.
    const char* fault = nullptr;
    // A capital line for something that failed and left the receiver as it was, such as a
    // restart into another mode. It stands in the header until the next key.
    const char* notice = nullptr;
};
// Two statuses the page draws alike.
inline bool operator==(const FpvStatus& a, const FpvStatus& b) {
    return a.channel == b.channel && a.standard == b.standard && a.searching == b.searching &&
           a.searchAt == b.searchAt && a.searchOf == b.searchOf && a.pass == b.pass && a.heard == b.heard &&
           a.sync == b.sync && a.level == b.level && a.dbfs == b.dbfs && a.gain == b.gain &&
           a.battery.millivolts == b.battery.millivolts && a.battery.percent == b.battery.percent &&
           a.battery.trend == b.battery.trend && a.battery.minutes_remaining == b.battery.minutes_remaining &&
           a.usbHost == b.usbHost && a.fault == b.fault && a.notice == b.notice;
}

// The FPV Video image's one page. A header names the channel, reads out the battery and
// how much of the picture's line sync the receiver finds, and holds the MODE key in the
// corner it has on every other page. A rail tunes. Between them is the picture, or a table
// of every channel that tunes to the one tapped. The table stands there whenever there
// is no picture to show, and BANDS in the rail puts it over a picture and away again.
// A tap on the picture puts the header and the rail away and a second tap brings them back.
// A picture that is lost brings them back with the table. When it returns they go away
// again, unless the page was tapped while it was gone.
class FpvUi {
public:
    static constexpr int PictureColumns = 128;
    // One picture row across the panel: 320 pixels from 128 brightness levels, 0 black to
    // 255 white. A null row is black.
    static void spreadRow(uint16_t* out, const uint8_t* levels);
    // The same row drawn into a frame.
    static void drawRow(Canvas& c, int y, const uint8_t* levels);
    // The rows the caller's picture shows in, from `first` up to `end`. The rest are the
    // page's. Both are 0 while the page shows no picture: without one, with the table up
    // or after a fault. The mode sheet leaves a picture the rows between the header and
    // itself, and the caller shades them as the sheet shades the page above it.
    struct Rows { int first, end; };
    Rows pictureRows(const FpvStatus& status) const;
    bool shadesPicture() const { return modes_.active(); }
    // The other modes this unit can restart into. Vision is the survey image's list of
    // networks, open where that image takes a request to start on it.
    void setModes(bool wardrive, bool vision, bool spectrum) {
        wardrive_ = wardrive;
        vision_ = vision;
        spectrum_ = spectrum;
    }
    // The mode sheet is up over the page, and takes every tap.
    bool choosingMode() const { return modes_.active(); }
    // Draw the page's own rows. A picture's rows are the caller's to send.
    void render(Canvas& c, const FpvStatus& status);
    // Tune means the channel tuneTo() names.
    FpvAction touch(int x, int y, const FpvStatus& status);
    uint8_t tuneTo() const { return picked_; }
    bool controlsVisible(const FpvStatus& status) const { return controls_ || !showsPicture(status); }
    bool tableVisible(const FpvStatus& status) const {
        return !status.fault && (!status.standard || status.searching || table_);
    }
    // The cell of a channel in the table, as it is painted and as it takes a tap.
    struct Cell { int x, y, width, height; };
    static Cell tableCell(unsigned channel);

private:
    bool showsPicture(const FpvStatus& status) const {
        return status.standard && !status.fault && !tableVisible(status);
    }
    void modeRows(ModeRow* rows) const;
    bool controls_ = true, table_ = false;
    uint8_t picked_ = 0;
    ModeMenu modes_{ModeMenu::Place::Header};
    bool wardrive_ = false, vision_ = false, spectrum_ = false;
};

// Picture rows for a panel that is sent them directly: the pixels spreadRow gives, each
// with its high byte first, from samples as a decoder hands them over. `brightness` gives
// the level of each sample value. Every blend of two levels is looked up, so a row costs
// a few loads a pixel on a processor the receiver leaves little of.
class FpvPanelRows {
public:
    // Where the columns of a picture of another width fall among the samples: how many
    // begin at each, and in fifths every column's share of the sample after.
    struct Columns {
        static constexpr int Most = 480;
        explicit Columns(int width);
        int width;
        uint8_t count[FpvUi::PictureColumns]{}, fifths[Most];
    };
    explicit FpvPanelRows(uint8_t (*brightness)(uint8_t));
    // A null row is black.
    void spread(uint16_t* out, const uint8_t* samples) const;
    // The same in that many columns.
    void spread(uint16_t* out, const uint8_t* samples, const Columns& columns) const;
    // The mode sheet's shade over row y of what spread made: every other pixel in the
    // palette's page color, where Canvas::shade puts it.
    static void shade(uint16_t* out, int y, uint16_t page);

private:
    uint8_t level_[256];
    uint16_t shade_[5 * 255 + 1]; // The panel's word for a fifth of each sum of five levels.
};
} // namespace warhog::ui
