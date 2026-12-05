#pragma once
#include "warhog/canvas.hpp"
#include "warhog/sarge.hpp"
#include "warhog/ui_model.hpp"
#include <string_view>

namespace warhog::ui::wardrive {
// A page caption and a message strip share one text row above the actions.
constexpr int NavY = 204, ActionY = 164, CaptionY = 151, NoticeY = CaptionY - 2;
constexpr int TabCount = 4, TabWidth = Width / TabCount;
struct Rect {
    int x, y, w, h;
    bool contains(int px, int py) const { return px >= x && px < x+w && py >= y && py < y+h; }
};
constexpr Rect Pause{232, ActionY, 80, 32};
constexpr Rect Left{8, ActionY, 148, 32}, Right{164, ActionY, 148, 32};
constexpr Rect ActionLeft{8, ActionY, 96, 32}, ActionCenter{112, ActionY, 96, 32}, ActionRight{216, ActionY, 96, 32};
constexpr Rect CareEntry{108, 18, 80, 30};
// The sergeant's windows. The frame is one pixel and the companion page adds a nameplate.
constexpr Rect ReconWindow{168, 52, 144, 85}, HogWindow{8, 50, 304, 96};
constexpr int Nameplate = 12;
constexpr Rect sceneIn(Rect frame, int plate) {
    return {frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2 - plate};
}

// What a page says about itself when no timed notice is showing.
struct Caption {
    const char* text;
    size_t capacity;
    bool fault;
};

void sargeWindow(Canvas& c, Rect frame, int plate, const Sarge& sarge);
void textRight(Canvas& c, int right, int y, const char* text, uint16_t color);
std::string_view bounded(const char* text, size_t capacity);
void boundedText(Canvas& c, int x, int y, const char* text, size_t capacity, int maxChars, uint16_t color);
void button(Canvas& c, Rect rect, const char* label, bool enabled = true, bool primary = false);
void companionButton(Canvas& c, Rect rect, const char* label, const char* detail, bool enabled, bool primary = false);
const char* fixLabel(const Model& model);
const char* gpsLinkLabel(GpsLink link);
void number(char* out, size_t size, uint64_t value);
int countWidth(std::string_view digits, int scale);
void drawCount(Canvas& c, int x, int y, std::string_view digits, int scale, uint16_t ink);
bool surveyScanning(const Model& model);
Caption state(const char* literal);
Caption fault(const char* literal);
Caption storageFault(const Model& model);
bool loading(const Model& model);
Caption loadCaption(const Model& model);
void caption(Canvas& c, const Model& model, Caption fallback);
} // namespace warhog::ui::wardrive
