#pragma once
#include "warhog/ui.hpp"

namespace warhog::ui::theme {
void drawHeading(Canvas& c, const char* title);
void drawButton(Canvas& c, int x, int y, int w, int h, const char* label,
                bool enabled, bool primary, bool compact = false);
}
