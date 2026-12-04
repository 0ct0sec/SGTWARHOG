#pragma once
#include "warhog/canvas.hpp"
#include "warhog/sarge.hpp"
#include "warhog/ui_model.hpp"

namespace warhog::ui::wardrive {

void topRail(Canvas& c, const Model& model);
void chrome(Canvas& c, const Model& model, Page page, const ModeMenu& modes);
void survey(Canvas& c, const Model& model, const Sarge& sarge);
void avatar(Canvas& c, const Model& model, const Sarge& sarge);
void journal(Canvas& c, const Model& model);
void comms(Canvas& c, const Model& model);
Action journalCommsTouch(Page page, int x, int y, const Model& model);
} // namespace warhog::ui::wardrive
