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
    Black, 0x18C3, 0xEF9D, 0xC638, 0xAD55, 0x73AE, 0xF516, 0x20C3,
    {Pink, 0xFC30, 0x6E5F, 0xFEA0, 0x77EC, 0xC39F},
    0xEF9E, Black
};
inline constexpr Palette Daylight{
    0xF7BE, 0xE73C, 0x1146, 0x3229, 0x3A6A, 0x6BD0, 0x1A2C, 0xFFDE,
    {0x912A, 0xA1AA, 0x0B0E, 0x7281, 0x32E7, 0x6211},
    0xFFDF, 0x1147
};

// The scene uses eighths. The spectrum uses fifteenths for its 16-level key.
template<int Steps = 8>
inline constexpr uint16_t lerp565(uint16_t from, uint16_t to, int step) {
    static_assert(Steps > 0);
    if (step < 0) step = 0;
    if (step > Steps) step = Steps;
    const int fr = (from >> 11) & 31, fg = (from >> 5) & 63, fb = from & 31;
    const int tr = (to >> 11) & 31, tg = (to >> 5) & 63, tb = to & 31;
    const int r = fr + (tr - fr) * step / Steps;
    const int g = fg + (tg - fg) * step / Steps;
    const int b = fb + (tb - fb) * step / Steps;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

// The ink RESTYLE is showing. HYPE walks the six inks; every other look is one of them.
inline uint16_t restyleInk(const PigColors& pig, uint8_t cosmetic, uint32_t hueMs) {
    switch (cosmetic) {
        case 1: return pig.rose;
        case 2: return pig.ice;
        case 3: return pig.gold;
        case 5: {
            const uint16_t hues[6] = {pig.body, pig.rose, pig.gold, pig.green, pig.ice, pig.violet};
            return hues[(hueMs / 360u) % 6u];
        }
        default: return pig.body;
    }
}

// Steps from the theme background up to the restyle. 8 is the restyle itself.
// The first step is only the balloon fill, so the sheet can be counted on its own.
constexpr int WindowSheet = 1;
constexpr int WindowCloud = 3;
constexpr int WindowFar = 4;
constexpr int WindowForm = 5;
constexpr int WindowFrame = 6;
constexpr int WindowSpark = 7;
inline constexpr uint16_t windowShade(const Palette& palette, uint16_t ink, int eighths) {
    return lerp565(palette.background, ink, eighths);
}
} // namespace warhog::ui
