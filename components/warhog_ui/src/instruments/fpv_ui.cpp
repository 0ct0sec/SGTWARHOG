#include "warhog/fpv_ui.hpp"
#include "warhog/mode_menu.hpp"
#include "graphics/theme.hpp"
#include <array>
#include <cstdio>

namespace warhog::ui {
namespace {
// The instrument's header and rail, so the channel and the keys stand where
// Spectrum's frequency and tools do.
constexpr int HeaderH = 36, KeyY = 4, KeyH = 27, RailY = 200, CellW = Width / 4;
constexpr int MessageY = 106, HintY = 124;
constexpr FpvAction RailActions[] = {FpvAction::Band, FpvAction::Previous, FpvAction::Next, FpvAction::Find};

constexpr std::array<uint16_t, 256> grayRamp() {
    std::array<uint16_t, 256> ramp{};
    for (unsigned v = 0; v < ramp.size(); ++v)
        ramp[v] = uint16_t(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
    return ramp;
}
constexpr auto Gray = grayRamp();
static_assert(FpvUi::PictureColumns * 5 == Width * 2);
} // namespace

void FpvUi::drawRow(Canvas& c, int y, const uint8_t* levels) {
    if (y < 0 || y >= c.height() || c.width() != Width) return;
    spreadRow(static_cast<uint16_t*>(c.getBuffer()) + y * Width, levels);
}

bool FpvUi::coversRow(int y, const FpvStatus& s) const {
    return controlsVisible(s) && (y < HeaderH || (y >= RailY && !s.fault));
}

void FpvUi::spreadRow(uint16_t* out, const uint8_t* levels) {
    if (!levels) {
        for (int x = 0; x < Width; ++x) out[x] = Gray[0];
        return;
    }
    // Five panel columns for every two samples. Each column takes the two samples
    // either side of it by distance, so an edge keeps its place across the line.
    for (int i = 0; i < PictureColumns; i += 2) {
        const int a = levels[i], b = levels[i + 1];
        const int next = i + 2 < PictureColumns ? levels[i + 2] : b;
        *out++ = Gray[a];
        *out++ = Gray[(3 * a + 2 * b + 2) / 5];
        *out++ = Gray[(a + 4 * b + 2) / 5];
        *out++ = Gray[(4 * b + next + 2) / 5];
        *out++ = Gray[(2 * b + 3 * next + 2) / 5];
    }
}

void FpvUi::render(Canvas& c, const FpvStatus& s) {
    const auto& p = c.palette();
    const bool picture = s.standard != 0;
    if (!picture) {
        controls_ = true;
        c.clear();
        theme::drawMessage(c, MessageY, s.fault ? s.fault : s.searching ? "SEARCHING FOR ANALOG VIDEO"
                                                                         : "WAITING FOR VIDEO SYNC");
        c.text(15, HintY, s.fault ? "BACK RETURNS TO THE MODE YOU CAME FROM."
                          : s.searching ? "STOP KEEPS THIS CHANNEL."
                                        : "FIND SEARCHES ALL 40 CHANNELS.", p.secondary);
    } else if (!controls_) {
        return;
    }
    c.fillRect(0, 0, Width, HeaderH, p.panel);
    c.fillRect(0, HeaderH - 1, Width, 1, p.edge);
    c.text(theme::Margin, 5, "ANALOG FPV  5.8 GHz", p.muted);
    char title[24];
    std::snprintf(title, sizeof(title), "%c%u  %u MHz", s.band, unsigned(s.channel), unsigned(s.mhz));
    theme::drawHeading(c, title, 18);
    if (picture) theme::drawBadge(c, ModeMenu::BesideKey, 20, s.standard == 2 ? "NTSC" : "PAL");
    theme::drawButton(c, ModeMenu::KeyX, KeyY, ModeMenu::KeyWidth, KeyH, "BACK", true, false, true);
    if (s.fault) return;
    const theme::RailItem rail[] = {{0, "BAND"}, {CellW, "CH -"}, {2 * CellW, "CH +"},
                                    {3 * CellW, s.searching ? "STOP" : "FIND", s.searching}};
    theme::drawRail(c, RailY, rail, 4);
}

FpvAction FpvUi::touch(int x, int y, const FpvStatus& s) {
    if (x < 0 || y < 0 || x >= Width || y >= Height) return FpvAction::None;
    const bool picture = s.standard != 0;
    if (controlsVisible(s)) {
        if (x >= ModeMenu::KeyX && x < ModeMenu::KeyX + ModeMenu::KeyWidth && y >= KeyY && y < KeyY + KeyH)
            return FpvAction::Back;
        if (y >= RailY && !s.fault) return RailActions[x / CellW];
        // The rest of the header is a readout, and so is the page while there is no picture.
        if (y < HeaderH || !picture) return FpvAction::None;
    }
    controls_ = !controls_;
    return FpvAction::None;
}
} // namespace warhog::ui
