#include "warhog/ui.hpp"
#include "sarge_internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

// The companion's window: sky, a far skyline, props, rolling ground, the pig, what flies off him
// and his balloon. Layers scroll at different rates, so walking reads as going somewhere.
namespace warhog::ui {
namespace sarge {
namespace {
// '#', '+' and '*' take the three inks a stamp is given. A dot cuts out the layer behind the
// stamp in the window background. Spaces let the layer show through.
struct Art {
    uint8_t width, height;
    const char* cells;
    bool blink;
};
template <int Width, size_t Size>
constexpr Art art(const char (&cells)[Size], bool blink = false) {
    static_assert((Size - 1) % Width == 0, "every row of the art has the same width");
    return {static_cast<uint8_t>(Width), static_cast<uint8_t>((Size - 1) / Width), cells, blink};
}
// Draws with the left edge and the bottom row given. Runs of one ink become one rectangle.
void stamp(Canvas& canvas, const Art& art, int left, int bottom, int cell, const uint16_t inks[3], bool lit = true) {
    const int top = bottom - art.height * cell;
    for (int row = 0; row < art.height; ++row) {
        const char* line = art.cells + row * art.width;
        for (int column = 0; column < art.width;) {
            const char kind = line[column];
            int run = 1;
            while (column + run < art.width && line[column + run] == kind) ++run;
            const int ink = kind == '#' ? 0 : kind == '+' ? 1 : kind == '*' && lit ? 2 : -1;
            if (ink >= 0) canvas.fillRect(left + column * cell, top + row * cell, run * cell, cell, inks[ink]);
            else if (kind == '.') canvas.fillRect(left + column * cell, top + row * cell, run * cell, cell,
                                                  canvas.palette().background);
            column += run;
        }
    }
}

// Inside the device.
constexpr Art Capacitor = art<7>(
    " ##### "
    "#     #"
    "#######"
    "#++   #"
    "#++   #"
    "#++   #"
    "#++   #"
    "#++   #"
    "#######"
    " #   # "
    " #   # ");
constexpr Art Chip = art<13>(
    " ########### "
    " #*        # "
    " #         # "
    " ########### "
    "# # # # # # #"
    "# # # # # # #");
constexpr Art Led = art<5>(
    " *** "
    "*   *"
    "*   *"
    "*   *"
    "#####"
    " # # "
    " # # "
    " # # ", true);
constexpr Art Antenna = art<11>(
    "********** "
    "*          "
    "* ******** "
    "* *        "
    "* * ****** "
    "* * *      "
    "* * *      "
    "* * *      "
    "* * *      ");
constexpr Art Crystal = art<9>(
    " ####### "
    "#       #"
    "#  +++  #"
    "#########"
    " #     # ");
// Open country.
constexpr Art Tree = art<11>(
    "   #####   "
    "  #     #  "
    " #  +    # "
    "#      +  #"
    "#   +     #"
    "#        +#"
    " #  +    # "
    "  #     #  "
    "   #####   "
    "     #     "
    "     #     "
    "     #     "
    "     #     "
    "    ###    ");
constexpr Art Fence = art<16>(
    " #     #     #  "
    "################"
    " #     #     #  "
    "################"
    " #     #     #  "
    " #     #     #  ");
constexpr Art Bush = art<9>(
    "  #####  "
    " #  +  # "
    "#  +   +#"
    "# +   + #"
    "#########");
constexpr Art Signpost = art<7>(
    "#####  "
    "#   ## "
    "#####  "
    "  #    "
    "  #    "
    "  #    "
    "  #    "
    "  #    "
    "  #    ");
// Town and road.
constexpr Art Lamp = art<7>(
    "  #####"
    " #   **"
    " #   **"
    " #     "
    " #     "
    " #     "
    " #     "
    " #     "
    " #     "
    " #     "
    " #     "
    " #     "
    " #     "
    " #     "
    "###    ");
constexpr Art RoadSign = art<7>(
    "  ###  "
    " #   # "
    "#  +  #"
    "#  +  #"
    " #   # "
    "  ###  "
    "   #   "
    "   #   "
    "   #   "
    "   #   "
    "   #   ");
constexpr Art Block = art<13>(
    "#############"
    "#  *   +   *#"
    "#           #"
    "#  +   *   +#"
    "#           #"
    "#  *   +   *#"
    "#           #"
    "#  +   +   +#"
    "#           #"
    "#    ###    #"
    "#    # #    #"
    "#    # #    #");
// Where no network lives.
constexpr Art Cactus = art<9>(
    "    ++   "
    "    ++   "
    " +  ++   "
    " +  ++ + "
    " +  ++ + "
    " +++++ + "
    "    ++++ "
    "    ++   "
    "    ++   "
    "    ++   "
    "    ++   "
    "    ++   ");
constexpr Art DeadRouter = art<13>(
    " #         # "
    " #         # "
    "  #       #  "
    "#############"
    "#  +  +  +  #"
    "#############"
    " ##       ## ");
constexpr Art Skull = art<9>(
    "#       #"
    "##     ##"
    " ####### "
    " # ### # "
    " ####### "
    "  ## ##  "
    "   ###   ");
constexpr Art Rock = art<8>(
    "  ####  "
    " #    # "
    "#   +  #"
    "########");
constexpr Art TumbleweedA = art<7>(
    " ## ## "
    "#  #  #"
    " # # # "
    "## # ##"
    " # # # "
    "#  #  #"
    " ## ## ");
constexpr Art TumbleweedB = art<7>(
    "  ###  "
    " # # # "
    "## # ##"
    "#  #  #"
    "## # ##"
    " # # # "
    "  ###  ");

// Ground, sixteen blocks to a tile. The top row is the surface he stands on.
constexpr Art BoardGroundA = art<16>(
    "****************"
    "                "
    "++++++   +++++++"
    "      + +       "
    "       +        ");
constexpr Art BoardGroundB = art<16>(
    "****************"
    "       ##       "
    "+++++++##+++++++"
    "                "
    "   ++++++++     ");
constexpr Art MeadowGroundA = art<16>(
    "++++++++++++++++"
    " #        #     "
    "      #        #"
    "  #        #    "
    "         #      ");
constexpr Art MeadowGroundB = art<16>(
    "++++++++++++++++"
    "     #      #   "
    " #        #     "
    "       #       #"
    "   #            ");
constexpr Art RoadGround = art<16>(
    "################"
    "                "
    "********        "
    "                "
    "################");
constexpr Art WasteGroundA = art<16>(
    "****************"
    "    ##      #   "
    "                "
    " #       ##     "
    "             #  ");
constexpr Art WasteGroundB = art<16>(
    "****************"
    "  #        ##   "
    "        #       "
    "   ##           "
    "            #   ");

// Small things standing on the surface.
constexpr Art Tuft = art<3>("+ +" " + ");
constexpr Art Flower = art<3>(" * " "***" " + " " + ");
constexpr Art Resistor = art<6>("*####*" "*####*");
constexpr Art Pad = art<3>("***" "* *" "***");
constexpr Art Cone = art<3>(" * " " * " "***");
constexpr Art Pebble = art<2>("##");
constexpr Art DryGrass = art<3>("# #" "# #" " # ");
// Close to the glass. These pass in front of him.
constexpr Art NearGrass = art<5>("+   +" "+ + +" "+++++");
constexpr Art NearPin = art<2>("**" "**" "##" "##");
constexpr Art NearPost = art<2>("**" "##" "##" "##" "##");
constexpr Art NearRock = art<5>(" ### " "#####");
constexpr Art CableLoop = art<12>(
    "   ######   "
    " ##......#  "
    "##.######.# "
    "#.#      #.#"
    "#.#       ##");
constexpr Art Reeds = art<8>(
    "     ## "
    "  #  ## "
    " ##  #  "
    " ##  # #"
    "  # # # "
    "# # # # "
    " # ###  ");
constexpr Art Guardrail = art<15>(
    " ############# "
    "***************"
    "  ##       ##  "
    "  ##       ##  ");
constexpr Art RibBones = art<10>(
    "  ##      "
    " #   ##   "
    " #  #   # "
    " #  #  #  "
    "  ######  ");
// Sky.
constexpr Art CloudA = art<16>(
    "     ####       "
    "   ##    ##     "
    "  #        ###  "
    " #            # "
    "  ############  ");
constexpr Art CloudB = art<10>(
    "   ###    "
    "  #   ##  "
    " #      # "
    "  ######  ");
constexpr Art Moon = art<5>(" *** " "**   " "**   " "**   " " *** ");

struct ArtSet {
    const Art* const* items;
    uint8_t count;
};
constexpr const Art* BoardMid[] = {&Capacitor, &Chip, &Led, &Antenna, &Crystal};
constexpr const Art* MeadowMid[] = {&Tree, &Fence, &Bush, &Signpost, &Tree};
constexpr const Art* RoadMid[] = {&Lamp, &RoadSign, &Block, &Lamp, &Block};
constexpr const Art* WasteMid[] = {&Cactus, &DeadRouter, &Skull, &Rock, &Cactus};
constexpr ArtSet Mid[] = {{BoardMid, 5}, {MeadowMid, 5}, {RoadMid, 5}, {WasteMid, 5}};
constexpr const Art* BoardGround[] = {&BoardGroundA, &BoardGroundB};
constexpr const Art* MeadowGround[] = {&MeadowGroundA, &MeadowGroundB};
constexpr const Art* RoadGrounds[] = {&RoadGround, &RoadGround};
constexpr const Art* WasteGround[] = {&WasteGroundA, &WasteGroundB};
constexpr ArtSet Ground[] = {{BoardGround, 2}, {MeadowGround, 2}, {RoadGrounds, 2}, {WasteGround, 2}};
constexpr const Art* BoardSmall[] = {&Resistor, &Pad};
constexpr const Art* MeadowSmall[] = {&Tuft, &Flower};
constexpr const Art* RoadSmall[] = {&Cone, &Pebble};
constexpr const Art* WasteSmall[] = {&Pebble, &DryGrass};
constexpr ArtSet Small[] = {{BoardSmall, 2}, {MeadowSmall, 2}, {RoadSmall, 2}, {WasteSmall, 2}};
constexpr const Art* Near[] = {&NearPin, &NearGrass, &NearPost, &NearRock};
constexpr const Art* NearWide[] = {&CableLoop, &Reeds, &Guardrail, &RibBones};

uint16_t shade(const SceneView& scene, int eighth) {
    return windowShade(scene.canvas.palette(), scene.ink, eighth);
}
// Outline, fill and a highlight. Same steps for both themes; the biome only changes which step.
void inksFor(const SceneView& scene, uint8_t biome, bool ground, uint16_t inks[3]) {
    int outline = WindowFrame, fill = WindowFar, spark = WindowSpark;
    if (!ground) {
        switch (static_cast<Biome>(biome)) {
            case Biome::Meadow: fill = WindowForm; break;
            case Biome::Road: outline = WindowForm; fill = WindowCloud; break;
            case Biome::Waste: outline = WindowForm; fill = WindowCloud; spark = WindowFrame; break;
            default: break;
        }
    }
    inks[0] = shade(scene, outline);
    inks[1] = shade(scene, fill);
    inks[2] = shade(scene, spark);
}
uint8_t biomeAt(const SceneView& scene, int worldX) {
    const int offset = floorDiv(worldX, SegmentLength) - scene.segment + 2;
    if (offset >= 0 && offset < 5) return scene.biomes[offset];
    return static_cast<uint8_t>(hash(offset + scene.segment, 77) % static_cast<uint32_t>(Biome::Count));
}
// Smooth value noise, 0 to 255.
int noise(int x, int period, uint32_t seed) {
    const int cell = floorDiv(x, period);
    const int t = (x - cell * period) * 256 / period;
    const int blend = t * t * (768 - 2 * t) / 65536;
    const int a = static_cast<int>(hash(cell, seed) & 255u), b = static_cast<int>(hash(cell + 1, seed) & 255u);
    return a + (b - a) * blend / 256;
}
// The skyline's height at one column of the far layer.
int farHeight(uint8_t biome, int x) {
    switch (static_cast<Biome>(biome)) {
        case Biome::Meadow: return 3 + noise(x, 61, 11) * 15 / 255 + noise(x, 17, 12) * 3 / 255;
        case Biome::Road: {
            const int block = floorDiv(x, 13), local = x - block * 13;
            const uint32_t r = hash(block, 9);
            if (r % 6u == 0 || local == 12) return 1;
            int height = 6 + static_cast<int>((r >> 3) % 20u);
            if ((r >> 9) % 4u == 0 && local == 4) height += 5; // A mast on the roof.
            return height;
        }
        case Biome::Board: {
            const int block = floorDiv(x, 26), local = x - block * 26;
            switch (hash(block, 21) % 4u) {
                case 0: return local >= 3 && local <= 22 ? (local % 4 == 0 ? 8 : 7) : 1;
                case 1: return local >= 9 && local <= 16 ? (local == 9 || local == 16 ? 13 : 15) : 1;
                case 2: return local % 5 < 2 ? 6 : 2;
                default: return 1;
            }
        }
        default: {
            const int mesa = noise(x, 83, 5);
            if (mesa > 170) return 13 + noise(x, 7, 6) * 2 / 255;
            if (mesa > 140) return 2 + (mesa - 140) * 11 / 30;
            return 2 + noise(x, 29, 8) * 4 / 255;
        }
    }
}

// These pieces sit halfway in depth between the skyline and the two-pixel props. Each one
// has a fixed foundation in the world and a moving part with its own silhouette.
struct Offset { int8_t x, y; };
constexpr Offset QuarterTurn[] = {
    {0, -14}, {3, -14}, {5, -13}, {8, -12}, {10, -10}, {12, -8}, {13, -5}, {14, -3},
};
constexpr Art MillTower = art<15>(
    "      ###      "
    "     #...#     "
    "    #.....#    "
    "   #########   "
    "    #.....#    "
    "    #..*..#    "
    "    #.....#    "
    "   #......+#   "
    "   #......+#   "
    "   #......+#   "
    "  #........+#  "
    "  #..###...+#  "
    "  #..#..#..+#  "
    " #...#..#...+# "
    "###############");
void windmill(Canvas& canvas, int x, int base, uint32_t beat, const uint16_t inks[3]) {
    stamp(canvas, MillTower, x - 7, base, 1, inks);
    const int hub = base - 13;
    auto [dx, dy] = QuarterTurn[beat % 8];
    for (int blade = 0; blade < 4; ++blade) {
        const int tipX = x + dx, tipY = hub + dy;
        const int hemX = -dy / 4, hemY = dx / 4;
        canvas.drawLine(x, hub, tipX, tipY, inks[0]);
        // Three battens and the hem of a cloth sail. The gap at the hub stays open.
        for (int rib = 2; rib <= 4; ++rib) {
            const int bx = x + dx * rib / 4, by = hub + dy * rib / 4;
            canvas.drawLine(bx, by, bx + hemX, by + hemY, inks[2]);
        }
        canvas.drawLine(tipX + hemX, tipY + hemY, x + dx / 2 + hemX, hub + dy / 2 + hemY, inks[0]);
        const int8_t nextX = -dy;
        dy = dx;
        dx = nextX;
    }
    canvas.fillRect(x - 1, hub - 1, 3, 3, inks[0]);
}

void coolingFan(Canvas& canvas, int x, int base, uint32_t beat, const uint16_t inks[3]) {
    const int hub = base - 14;
    canvas.fillRect(x - 10, hub - 10, 21, 21, canvas.palette().background);
    canvas.drawRect(x - 11, hub - 11, 23, 23, inks[2]);
    canvas.drawRect(x - 10, hub - 10, 21, 21, inks[1]);
    for (int side : {-1, 1}) {
        canvas.drawPixel(x + 9 * side, hub - 9, inks[0]);
        canvas.drawPixel(x + 9 * side, hub + 9, inks[0]);
        canvas.fillRect(x + 8 * side - 1, base - 2, 3, 2, inks[2]);
    }
    auto [dx, dy] = QuarterTurn[beat % 8];
    for (int blade = 0; blade < 4; ++blade) {
        // Each broad paddle sweeps back from its spoke as it approaches the casing.
        canvas.drawLine(x, hub, x + dx / 3, hub + dy / 3, inks[2]);
        canvas.fillRect(x + dx / 3 - 1, hub + dy / 3 - 1, 3, 3, inks[0]);
        canvas.fillRect(x + dx / 2 + dy / 8 - 1, hub + dy / 2 - dx / 8 - 1, 3, 3, inks[0]);
        canvas.fillRect(x + dx / 2 + dy / 4 - 1, hub + dy / 2 - dx / 4 - 1, 3, 3, inks[2]);
        const int8_t nextX = -dy;
        dy = dx;
        dx = nextX;
    }
    canvas.fillRect(x - 1, hub - 1, 3, 3, inks[0]);
}

constexpr Art Gondola = art<13>(
    "  #########  "
    " #.........# "
    "#.***.***...#"
    "#.***.***...#"
    "#.......++..#"
    " ########### ");
void cableCar(Canvas& canvas, int x, int base, uint32_t beat, const uint16_t inks[3]) {
    constexpr int Span = 56;
    const int left = x - Span / 2, top = base - 25;
    for (int post : {left, left + Span}) {
        canvas.fillRect(post - 1, top, 2, 25, inks[2]);
        canvas.fillRect(post - 3, top, 6, 2, inks[0]);
        canvas.fillRect(post - 3, base - 2, 6, 2, inks[1]);
    }
    // Three shallow steps put the cable under tension. The hanger rides the same pixels.
    constexpr int Sag[] = {0, 1, 2, 3, 2, 1, 0};
    for (int span = 0; span < 7; ++span)
        canvas.fillRect(left + span * 8, top + Sag[span], 8, 1, inks[2]);
    const int phase = static_cast<int>(beat % 112u);
    const int along = std::clamp(std::min(phase, 112 - phase) - 4, 0, 48) + 4;
    const int carX = left + along, hanger = top + Sag[along / 8];
    canvas.drawLine(carX - 2, hanger, carX, hanger + 4, inks[0]);
    stamp(canvas, Gondola, carX - Gondola.width / 2, hanger + 4 + Gondola.height, 1, inks);
}

void pumpjack(Canvas& canvas, int x, int base, uint32_t beat, const uint16_t inks[3]) {
    constexpr Offset Crank[] = {
        {4, 0}, {4, 2}, {3, 3}, {2, 4}, {0, 4}, {-2, 4}, {-3, 3}, {-4, 2},
        {-4, 0}, {-4, -2}, {-3, -3}, {-2, -4}, {0, -4}, {2, -4}, {3, -3}, {4, -2},
    };
    const auto [dx, dy] = Crank[beat % 16];
    const int pivot = base - 18, wheelX = x - 12, wheelY = base - 6;
    canvas.drawLine(x - 7, base - 1, x, pivot, inks[2]);
    canvas.drawLine(x + 6, base - 1, x, pivot, inks[0]);
    canvas.fillRect(x - 4, base - 7, 8, 1, inks[2]);
    canvas.drawRect(wheelX - 4, wheelY - 3, 9, 7, inks[1]);
    canvas.drawLine(wheelX, wheelY, wheelX + dx, wheelY + dy, inks[0]);
    canvas.drawLine(wheelX + dx, wheelY + dy, x - 11, pivot + dy, inks[2]);
    // Walking beam, horsehead and the vertical polished rod going into the well.
    canvas.drawLine(x - 12, pivot + dy, x + 14, pivot - dy, inks[0]);
    canvas.drawLine(x - 12, pivot + dy - 1, x + 14, pivot - dy - 1, inks[2]);
    canvas.fillRect(x + 13, pivot - dy - 2, 3, 5, inks[0]);
    canvas.fillRect(x + 15, pivot - dy + 1, 2, 4, inks[0]);
    canvas.fillRect(x + 16, pivot - dy + 5, 1, base - (pivot - dy + 5), inks[2]);
    canvas.fillRect(x + 14, base - 3, 5, 3, inks[1]);
    canvas.fillRect(x - 17, base - 1, 25, 1, inks[2]);
}
} // namespace

void drawSky(const SceneView& scene) {
    auto& canvas = scene.canvas;
    const int sky = scene.horizon - scene.y;
    // Specks: stars on the dark scheme, dust on the light one.
    const int count = scene.width / 14;
    const int drift = floorDiv(scene.camera, 48);
    for (int i = 0; i < count; ++i) {
        const uint32_t r = hash(i, 0xA11CE);
        const int span = scene.width + 16;
        int sx = (static_cast<int>(r % static_cast<uint32_t>(span)) - drift % span) % span;
        if (sx < 0) sx += span;
        const int sy = static_cast<int>((r >> 10) % static_cast<uint32_t>(std::max(8, sky - 24)));
        if (!scene.still && hash(i, scene.nowMs / 1100u) % 7u == 0) continue; // Twinkle.
        canvas.fillRect(scene.x + sx - 8, scene.y + 2 + sy, 1, 1,
                        (r >> 20) % 3u ? shade(scene, WindowForm) : shade(scene, WindowSpark));
    }
    const uint16_t moon = shade(scene, WindowSpark);
    const uint16_t moonInks[3] = {moon, moon, moon};
    stamp(canvas, Moon, scene.x + scene.width - 20, scene.y + 16, 2, moonInks);
    const uint16_t cloud = shade(scene, WindowCloud);
    const uint16_t cloudInks[3] = {cloud, cloud, cloud};
    const Art* clouds[2] = {&CloudA, &CloudB};
    for (int i = 0; i < 2; ++i) {
        const int span = scene.width + 60;
        // Clouds drift on their own, a little faster than the world turns under them.
        int cx = i * (span / 2) + 17 + static_cast<int>(scene.nowMs / (i ? 260u : 420u)) - floorDiv(scene.camera, 16);
        cx = cx % span;
        if (cx < 0) cx += span;
        stamp(canvas, *clouds[i], scene.x + cx - 30, scene.y + 12 + i * 13, 2, cloudInks);
    }
}

void drawFar(const SceneView& scene) {
    auto& canvas = scene.canvas;
    const uint16_t ridge = shade(scene, WindowFar), light = shade(scene, WindowSpark);
    // The far layer moves 4 pixels for every 25 of his.
    const int scroll = floorDiv(scene.camera * 4, 25);
    int previous = -1;
    for (int column = 0; column < scene.width; ++column) {
        const int layerX = scroll + column - scene.width / 2;
        const uint8_t biome = biomeAt(scene, layerX * 25 / 4);
        const int height = farHeight(biome, layerX);
        if (previous < 0) previous = height;
        const int top = std::max(height, previous);
        canvas.fillRect(scene.x + column, scene.horizon - top, 1, std::abs(height - previous) + 1,
                        ridge);
        previous = height;
        if (static_cast<Biome>(biome) == Biome::Road && height > 9) {
            // Lit windows.
            const int block = floorDiv(layerX, 13), local = layerX - block * 13;
            if (local == 3 || local == 8) {
                for (int row = 3; row < height - 2; row += 4)
                    if (hash(block * 31 + row, 5) % 3u)
                        canvas.fillRect(scene.x + column, scene.horizon - height + row, 2, 2, light);
            }
        }
    }
    // Radio masts on the hills, each with a beacon lamp.
    constexpr int Slot = 170;
    for (int k = floorDiv(scroll - scene.width / 2, Slot); k <= floorDiv(scroll + scene.width / 2, Slot); ++k) {
        const uint32_t r = hash(k, 0x3A57);
        const int layerX = k * Slot + static_cast<int>(r % 90u);
        if (static_cast<Biome>(biomeAt(scene, layerX * 25 / 4)) != Biome::Meadow || (r >> 8) % 2u) continue;
        const int sx = scene.x + scene.width / 2 + layerX - scroll;
        const int base = scene.horizon - farHeight(static_cast<uint8_t>(Biome::Meadow), layerX);
        canvas.fillRect(sx, base - 17, 1, 17, ridge);
        canvas.fillRect(sx - 2, base - 11, 5, 1, ridge);
        if (scene.still || ((scene.nowMs / 700u + static_cast<uint32_t>(k)) & 1u))
            canvas.fillRect(sx - 1, base - 19, 3, 2, light);
    }
}

void drawLandmarks(const SceneView& scene) {
    constexpr int Pitch = 199, HalfFootprint = 32;
    const int scroll = floorDiv(scene.camera, 3);
    const int left = scroll - scene.width / 2, right = left + scene.width - 1;
    const uint16_t inks[] = {shade(scene, WindowForm), shade(scene, WindowCloud), shade(scene, WindowFar)};
    const uint32_t clock = scene.still ? 0u : scene.nowMs;
    for (int slot = floorDiv(left - HalfFootprint, Pitch); slot <= floorDiv(right + HalfFootprint, Pitch); ++slot) {
        const uint32_t seed = hash(slot, 0xC06u);
        const int anchor = slot * Pitch + 20 + static_cast<int>(seed % 98u);
        if (anchor + HalfFootprint < left || anchor - HalfFootprint > right) continue;
        const int x = scene.x + anchor - left, base = scene.horizon - 3;
        const uint32_t phase = (seed >> 12) % 112u;
        switch (static_cast<Biome>(biomeAt(scene, anchor * 3))) {
            case Biome::Board: coolingFan(scene.canvas, x, base, clock / 80u + phase, inks); break;
            case Biome::Meadow: windmill(scene.canvas, x, base, clock / 180u + phase, inks); break;
            case Biome::Road: cableCar(scene.canvas, x, base, clock / 82u + phase, inks); break;
            case Biome::Waste: pumpjack(scene.canvas, x, base, clock / 160u + phase, inks); break;
            case Biome::Count: break;
        }
    }
}

void drawMid(const SceneView& scene) {
    auto& canvas = scene.canvas;
    // Props stand on the horizon and move at half his pace.
    constexpr int Slot = 64;
    const int scroll = floorDiv(scene.camera, 2);
    const int centerX = scene.x + scene.width / 2;
    for (int k = floorDiv(scroll - scene.width / 2 - 40, Slot); k <= floorDiv(scroll + scene.width / 2 + 40, Slot); ++k) {
        const uint32_t r = hash(k, 0x51ED);
        if ((r >> 8) % 5u < 2) continue;
        const int layerX = k * Slot + static_cast<int>(r % 24u);
        const uint8_t biome = biomeAt(scene, layerX * 2);
        const ArtSet& set = Mid[biome % 4u];
        const Art& prop = *set.items[(r >> 12) % set.count];
        uint16_t inks[3];
        inksFor(scene, biome, false, inks);
        const bool lit = !prop.blink || scene.still || ((scene.nowMs / 600u + static_cast<uint32_t>(k)) & 1u);
        stamp(canvas, prop, centerX + layerX - scroll - prop.width, scene.horizon, 2, inks, lit);
    }
    // A tumbleweed rolls through the waste on its own schedule.
    constexpr int Lap = 420;
    const int roll = scene.still ? 0 : static_cast<int>((scene.nowMs / 36u) % static_cast<uint32_t>(Lap));
    for (int k = floorDiv(scroll - scene.width / 2 - Lap, Lap); k <= floorDiv(scroll + scene.width / 2 + Lap, Lap); ++k) {
        const int layerX = k * Lap + roll;
        if (static_cast<Biome>(biomeAt(scene, layerX * 2)) != Biome::Waste) continue;
        uint16_t inks[3];
        inksFor(scene, static_cast<uint8_t>(Biome::Waste), false, inks);
        const uint32_t beat = scene.nowMs / 150u;
        const int bounce = scene.still ? 0 : static_cast<int>(beat % 4u == 1 ? 3 : beat % 4u == 2 ? 4 : beat % 4u == 3 ? 2 : 0);
        stamp(canvas, beat & 1u ? TumbleweedA : TumbleweedB, centerX + layerX - scroll, scene.horizon - bounce, 2, inks);
    }
}

void drawGround(const SceneView& scene) {
    auto& canvas = scene.canvas;
    const int centerX = scene.x + scene.width / 2;
    constexpr int Tile = 32;
    for (int k = floorDiv(scene.camera - scene.width / 2, Tile); k <= floorDiv(scene.camera + scene.width / 2, Tile); ++k) {
        const uint8_t biome = biomeAt(scene, k * Tile + Tile / 2);
        const ArtSet& set = Ground[biome % 4u];
        uint16_t inks[3];
        inksFor(scene, biome, true, inks);
        stamp(canvas, *set.items[hash(k, 3) % set.count], centerX + k * Tile - scene.camera, scene.horizon + GroundHeight, 2, inks);
    }
    constexpr int Slot = 26;
    for (int k = floorDiv(scene.camera - scene.width / 2 - Slot, Slot); k <= floorDiv(scene.camera + scene.width / 2, Slot); ++k) {
        const uint32_t r = hash(k, 0xD37A);
        if (r % 5u >= 2) continue;
        const int worldX = k * Slot + static_cast<int>((r >> 4) % 16u);
        const uint8_t biome = biomeAt(scene, worldX);
        const ArtSet& set = Small[biome % 4u];
        uint16_t inks[3];
        inksFor(scene, biome, false, inks);
        stamp(canvas, *set.items[(r >> 9) % set.count], centerX + worldX - scene.camera, scene.horizon, 2, inks);
    }
}

void drawNear(const SceneView& scene) {
    auto& canvas = scene.canvas;
    // The foreground overtakes him: 17 pixels for every 10 of his.
    constexpr int Slot = 210;
    const int scroll = floorDiv(scene.camera * 17, 10);
    const int centerX = scene.x + scene.width / 2;
    for (int k = floorDiv(scroll - scene.width / 2 - 45, Slot); k <= floorDiv(scroll + scene.width / 2, Slot); ++k) {
        const uint32_t r = hash(k, 0xF00D);
        if (r % 5u >= 3) continue;
        const int layerX = k * Slot + static_cast<int>((r >> 4) % 110u);
        const uint8_t biome = biomeAt(scene, layerX * 10 / 17);
        uint16_t inks[3];
        inksFor(scene, biome, false, inks);
        const Art& prop = *((r & 0x10000u) ? NearWide : Near)[biome % 4u];
        stamp(canvas, prop, centerX + layerX - scroll, scene.y + scene.height, 3, inks);
    }
}
} // namespace sarge
using namespace sarge;

void Sarge::drawMotes(Canvas& canvas, int centerX, int horizon) const {
    const auto& p = canvas.palette();
    const uint16_t fg = restyle(p);
    for (const auto& mote : motes_) {
        if (!mote.lifeMs) continue;
        int eighth = WindowFar;
        switch (mote.ink) {
            case InkText: eighth = WindowFrame; break;
            case InkGold: case InkAccent: eighth = WindowSpark; break;
            case InkIce: eighth = WindowForm; break;
            case InkPig: eighth = WindowSpark; break;
            default: break;
        }
        // Fade toward the background, still short of the balloon's own step.
        if (static_cast<uint32_t>(mote.ageMs) * 4u > static_cast<uint32_t>(mote.lifeMs) * 3u) eighth = WindowCloud;
        const uint16_t ink = windowShade(p, fg, eighth);
        const int width = static_cast<int>(std::strlen(mote.glyph)) * 6 - 1;
        canvas.text(centerX + static_cast<int>(std::lround(mote.x)) - width / 2,
                    horizon - static_cast<int>(std::lround(mote.y)) - 7, mote.glyph, ink);
    }
}

// Sizes the balloon to the beat, sets it above the head and points its tail at him.
void Sarge::drawBalloon(Canvas& canvas, int x, int y, int width, int height, const PigSprite& pig) const {
    if (!speaking_ || !beatLength_) return;
    const auto& p = canvas.palette();
    Wrap block;
    int scale = 1;
    // A short shout is lettered at double size.
    if (voice_ == Voice::Shout && wrap(beat_, beatLength_, (width - 16) / 12, block) && block.rows <= 2) scale = 2;
    else if (!wrap(beat_, beatLength_, std::clamp((width - 12) / 6, 8, 26), block)) return;
    const int advance = 6 * scale, pitch = 9 * scale;
    const int w = block.columns * advance - scale + 8, h = block.rows * pitch - 2 * scale + 6;

    const int toSnout = pig.faceRight ? 1 : -1;
    const int headX = pig.x + toSnout * 8 * pig.cell;
    const int headTop = pig.y - (63 + pig.legs) * pig.cell * pig.stretch / 768;
    const int bx = std::clamp(headX - w / 2, x + 2, std::max(x + 2, x + width - 2 - w));
    const int by = std::clamp(headTop - 6 - h, y + 2, std::max(y + 2, y + height - GroundHeight - h));
    const int bottom = by + h;
    // Fill is the first step off the background. The outline and the letters are the restyle.
    const uint16_t ink = restyle(p);
    const uint16_t paper = windowShade(p, ink, WindowSheet);

    // A thought has a dotted edge and a mutter a dashed one. The gaps are cut into the sheet as
    // well, because the outline alone does not show on the dark scheme.
    const auto mark = [&](int px, int py, int inX, int inY, int index) {
        const bool on = voice_ == Voice::Think ? index % 2 == 0 : voice_ == Voice::Mutter ? index % 5 < 3 : true;
        if (on) canvas.drawPixel(px, py, ink);
        else canvas.drawPixel(px + inX, py + inY, p.background);
    };
    canvas.fillRect(bx + 1, by + 1, w - 2, h - 2, paper);
    for (int i = 2; i < w - 2; ++i) { mark(bx + i, by, 0, 1, i); mark(bx + i, bottom - 1, 0, -1, i); }
    for (int i = 2; i < h - 2; ++i) { mark(bx, by + i, 1, 0, i); mark(bx + w - 1, by + i, -1, 0, i); }
    canvas.drawPixel(bx + 1, by + 1, ink); canvas.drawPixel(bx + w - 2, by + 1, ink);
    canvas.drawPixel(bx + 1, bottom - 2, ink); canvas.drawPixel(bx + w - 2, bottom - 2, ink);
    if (voice_ == Voice::Shout) {
        // A heavier edge for a raised voice.
        canvas.drawRect(bx + 1, by + 1, w - 2, h - 2, ink);
        canvas.drawPixel(bx + 2, by + 2, ink); canvas.drawPixel(bx + w - 3, by + 2, ink);
        canvas.drawPixel(bx + 2, bottom - 3, ink); canvas.drawPixel(bx + w - 3, bottom - 3, ink);
    }

    const int base = std::clamp(headX, bx + 7, std::max(bx + 7, bx + w - 8));
    const int tipX = std::clamp(headX + toSnout * 3, x + 1, x + width - 2);
    const int tail = std::clamp(headTop - 1 - bottom, 3, 6);
    if (voice_ == Voice::Think) {
        // Bubbles drifting up from the dreamer.
        const int midX = (base + tipX) / 2;
        canvas.fillRect(base - 2, bottom + 1, 4, 3, paper);
        canvas.drawRect(base - 2, bottom + 1, 4, 3, ink);
        canvas.fillRect(midX, bottom + 5, 2, 2, ink);
    } else {
        for (int row = 0; row < tail; ++row) {
            const int left = base - 3 + (tipX - base + 3) * row / tail;
            const int right = base + 3 + (tipX - base - 3) * row / tail;
            canvas.fillRect(left, bottom - 1 + row, right - left + 1, 1, paper);
            canvas.drawPixel(left, bottom - 1 + row, ink);
            canvas.drawPixel(right, bottom - 1 + row, ink);
        }
        canvas.drawPixel(tipX, bottom - 1 + tail, ink);
    }

    // Lettering is centred, and each row keeps its place while the characters arrive.
    for (int row = 0; row < block.rows; ++row) {
        const int length = block.length[row];
        const int visible = std::clamp(static_cast<int>(shown_) - static_cast<int>(block.start[row]), 0, length);
        if (!visible) continue;
        char text[32];
        std::memcpy(text, beat_ + block.start[row], static_cast<size_t>(visible));
        text[visible] = 0;
        canvas.text(bx + (w - (length * advance - scale)) / 2, by + 3 + row * pitch, text, ink, scale);
    }
}

void Sarge::draw(Canvas& canvas, int x, int y, int width, int height) const {
    const Clipped clip(canvas, x, y, width, height);
    canvas.fillRect(x, y, width, height, canvas.palette().background);
    const int horizon = y + height - GroundHeight;
    const uint32_t hueMs = still_ ? 0u : nowMs_;
    const SceneView scene{canvas, x, y, width, height, horizon, static_cast<int>(std::floor(camera_)),
                          segment_, biomes_, hueMs, still_, restyleInk(canvas.palette().pig, cosmetic_, hueMs)};
    const PigSprite pig = sprite(x + width / 2, horizon);
    drawSky(scene);
    drawFar(scene);
    drawLandmarks(scene);
    // Out by the horizon he walks behind the props.
    if (pig.cell < 2) drawPigSprite(canvas, pig, hueMs);
    drawMid(scene);
    drawGround(scene);
    drawFooting(canvas, x + width / 2, horizon, pig);
    if (pig.cell >= 2) drawPigSprite(canvas, pig, hueMs);
    drawMotes(canvas, x + width / 2, horizon);
    drawNear(scene);
    drawBalloon(canvas, x, y, width, height, pig);
}
} // namespace warhog::ui
