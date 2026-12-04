#pragma once
#include "warhog/canvas.hpp"
#include "warhog/sarge.hpp"

// Shared between the companion's simulation and the code that draws his window.
namespace warhog::ui::sarge {
constexpr float PigWidth = 74.0f; // In his usual plane, tucked tail included.
constexpr float SeatedCompression = 0.12f;
enum Effect : int {
    Dust, Bang, Heart, Note, Stars, Zed, Waves, Dots, Curse, Achoo, Sweat, Streak, Spinner, Query,
    Dirt, Gem, Hear, Meteor, Crumbs
};
void fillDiscoveryFacts(Facts& facts, const Discovery& found);

constexpr int GroundHeight = 10;    // Rows of ground under the horizon.
constexpr int SegmentLength = 2400; // World pixels that share one biome.
// Rows the feet stand below the horizon for each block size. A nearer pig stands lower.
constexpr int8_t FeetBelowHorizon[7] = {0, 1, 4, 9, 18, 30, 44};

// MoteSpin holds still above his head and turns through | / - \ like a terminal spinner.
// MoteGlide keeps its speed across, starts level and falls away faster and faster, which is
// how a shooting star crosses the sky.
enum MoteKind : uint8_t { MoteRise, MotePop, MoteBurst, MoteStreak, MoteSpin, MoteGlide };
enum MoteInk : uint8_t { InkMuted, InkText, InkGold, InkAccent, InkIce, InkPig };

uint32_t hash(int32_t a, uint32_t b);
// Division that rounds toward negative infinity. The divisor is positive.
int floorDiv(int a, int b);

// The normal plane of the pig is two LCD pixels per authored block. World positions
// stay in LCD pixels for physics and parallax; scenery is rasterized in whole blocks.
constexpr int SceneCell = 2;
struct SceneGrid {
    Canvas& target;
    int left, horizon;
    int column(int x) const { return floorDiv(x - left, SceneCell); }
    int row(int y) const { return floorDiv(y - horizon, SceneCell); }
    int screenX(int col) const { return left + col * SceneCell; }
    int screenY(int row) const { return horizon + row * SceneCell; }
    void fillRect(int x, int y, int w, int h, uint16_t ink) const {
        target.fillRect(screenX(x), screenY(y), w * SceneCell, h * SceneCell, ink);
    }
    void drawRect(int x, int y, int w, int h, uint16_t ink) const;
    void drawLine(int x0, int y0, int x1, int y1, uint16_t ink) const;
};

// What the scenery needs to know about the world.
struct SceneView {
    Canvas& canvas;
    int x, y, width, height, horizon;
    int camera;            // World pixel at the middle of the window.
    int32_t segment;       // Segment that biomes[2] belongs to.
    const uint8_t* biomes; // The five segments around the camera.
    uint32_t nowMs;        // Zero holds every animated detail still.
    bool still;
    uint16_t ink;          // Restyle foreground. Every other window color is a step toward it.
    SceneGrid grid() const { return {canvas, x, horizon}; }
};
void drawSky(const SceneView& scene);
void drawFar(const SceneView& scene);
void drawLandmarks(const SceneView& scene);
void drawMid(const SceneView& scene);
void drawGround(const SceneView& scene);
void drawNear(const SceneView& scene);
} // namespace warhog::ui::sarge
