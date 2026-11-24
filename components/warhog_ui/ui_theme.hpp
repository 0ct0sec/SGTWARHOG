#pragma once
#include "warhog/ui.hpp"

namespace warhog::ui::theme {
// RGB565 supporting tones for the native P1NK display.
constexpr uint16_t Soft = 0xE2EF;
constexpr uint16_t Muted = 0xBAED;
constexpr uint16_t Dim = 0x8128;
constexpr uint16_t Panel = 0x3023;

void drawButton(Canvas& c, int x, int y, int w, int h, const char* label, bool enabled, bool primary);
}
