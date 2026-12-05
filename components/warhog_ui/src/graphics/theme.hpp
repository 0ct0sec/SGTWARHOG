#pragma once
#include "warhog/canvas.hpp"
#include "warhog_battery.h"
#include <string_view>

// Shared chrome for the survey pages, settings editor, keyboard and instrument.
// Selection, focus and availability have distinct silhouettes in either scheme.
namespace warhog::ui::theme {
constexpr int MessageHeight = 12;

constexpr int Margin = 8;
// The survey rail's battery readout starts at the first column and a known clock at the
// second. A tap between them opens the battery page.
constexpr int RailBatteryX = 78, RailClockX = 234;
void drawHeading(Canvas& c, const char* title, int y = 26);
enum class ActivityMark { Running, Paused, Idle };
// Seven pixels square, aligned beside the acquisition state in both modes.
void drawActivityMark(Canvas& c, int x, int y, ActivityMark mark, uint16_t ink);
// The survey rail uses one row with a gauge. The instrument fits the same
// readings on two rows beside its frequency or setup title.
void drawBattery(Canvas& c, const warhog_battery_status_t& battery, bool usbHost,
                 int x, int y, bool stacked);
// Double-size glyphs with a one-pixel letter gap and narrow spaces.
int labelWidth(const char* label);
void drawLabel(Canvas& c, int x, int y, const char* label, uint16_t ink);
// Read one panel character and advance the byte offset. An unsupported UTF-8
// code point or a single malformed byte occupies one replacement cell.
char nextPanelGlyph(std::string_view text, size_t& at);
// Fit the text to maxChars display cells, with a trailing ".." on truncation.
// The destination must have room for maxChars cells and a terminator.
void fitPanelText(char* line, size_t maxChars, std::string_view text);
void drawText(Canvas& c, int x, int y, std::string_view text, int maxChars, uint16_t ink);
// Primary controls have a solid face; secondary controls have an outline.
void drawControlSurface(Canvas& c, int x, int y, int w, int h, bool enabled, bool primary);
void drawButton(Canvas& c, int x, int y, int w, int h, const char* label,
                bool enabled, bool primary, bool compact = false);
// A cell in the bottom rail, from its x to the next cell's. An inset inverse tab marks the
// current page or an active setting, and a cell that is not enabled gets a broken outline.
struct RailItem {
    int x;
    const char* label;
    bool active = false, enabled = true;
    const char* activeHint = nullptr; // A second line on the selected tab.
};
// The whole bottom rail from y down. A cell with a tab stands alone: the dividers on
// either side of it are left out.
void drawRail(Canvas& c, int y, const RailItem* items, int count);
// A large line and a small line in one control. captionFirst puts the small
// line on top, as a caption for the value beneath it.
void drawStackedButton(Canvas& c, int x, int y, int w, int h, const char* large,
                       const char* small, bool enabled, bool primary, bool captionFirst);
// Marks a control that opens another screen. Five pixels wide, nine tall.
void drawChevron(Canvas& c, int x, int y, uint16_t ink);
// A notice, fault or result that needs attention: a panel strip with an accent bar.
void drawMessage(Canvas& c, int y, std::string_view text);
// Inverse tag, eleven pixels tall, ending at `right`. Its text starts two rows below y.
void drawBadge(Canvas& c, int right, int y, const char* label);
// Six-pixel progress track. An unknown value leaves the track empty.
void drawMeter(Canvas& c, int x, int y, int w, unsigned percent, bool known);
}
