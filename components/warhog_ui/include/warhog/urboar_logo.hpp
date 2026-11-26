#pragma once
#include <cstdint>

namespace warhog::ui {
class Canvas;
inline constexpr unsigned UrboarLogoFrameCount = 5;
inline constexpr int UrboarLogoSize = 64;

// Each chew pose shares a pivot at the center of the sprite. Frame wraps every
// five poses. Angle is clockwise in 1/65536 turns (16384 is a quarter turn).
// Clear pixels in the mask leave the existing canvas untouched.
void drawUrboarLogo(Canvas& canvas, int centerX, int centerY, unsigned frame,
                    uint16_t angle, uint16_t foreground);
} // namespace warhog::ui
