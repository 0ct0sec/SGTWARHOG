#pragma once
#include <cstdint>

namespace warhog::ui {
constexpr uint16_t Pink = 0xF92A; // Original M5PORKCHOP sprite ink.
constexpr uint16_t Black = 0x0000;

struct Palette {
    uint16_t background, panel, text, secondary, muted, edge, accent, onAccent;
};

// Native RGB565. Keep small labels and control outlines legible on both surfaces.
inline constexpr Palette Classic{
    Black, 0x10C4, 0xEF9E, 0xC67B, 0xA578, 0x6BB1, 0xFC55, 0x1863
};
inline constexpr Palette Daylight{
    0xF7BE, 0xDF3D, 0x1147, 0x2A2B, 0x326B, 0x63D1, 0x122D, 0xFFDF
};
} // namespace warhog::ui
