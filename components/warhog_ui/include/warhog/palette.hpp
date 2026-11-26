#pragma once
#include <cstdint>

namespace warhog::ui {
constexpr uint16_t Pink = 0xF92A; // Original M5PORKCHOP sprite ink.
constexpr uint16_t Black = 0x0000;

struct PigColors {
    uint16_t body, rose, ice, gold, green, violet;
};

struct Palette {
    uint16_t background, panel, text, secondary, muted, edge, accent, onAccent;
    PigColors pig;
    // The sergeant's speech balloon is a light sheet with dark lettering in both schemes.
    uint16_t paper, paperInk;
};

// Native RGB565. Keep small labels and control outlines legible on both surfaces.
inline constexpr Palette Classic{
    Black, 0x10C4, 0xEF9E, 0xC67B, 0xA578, 0x6BB1, 0xFC55, 0x1863,
    {Pink, 0xFC30, 0x6E5F, 0xFEA0, 0x77EC, 0xC39F},
    0xEF9E, Black
};
inline constexpr Palette Daylight{
    0xF7BE, 0xDF3D, 0x1147, 0x2A2B, 0x326B, 0x63D1, 0x122D, 0xFFDF,
    {0x912A, 0xA1AA, 0x0B0E, 0x7281, 0x32E7, 0x6211},
    0xFFDF, 0x1147
};
} // namespace warhog::ui
