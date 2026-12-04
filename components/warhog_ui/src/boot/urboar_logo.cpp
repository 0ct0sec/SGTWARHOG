#include "warhog/urboar_logo.hpp"
#include "warhog/canvas.hpp"
#include "urboar_logo_masks.hpp"
#include <algorithm>
#include <cmath>

namespace warhog::ui {
static_assert(urboar_art::FrameCount == UrboarLogoFrameCount);
static_assert(urboar_art::Size * UrboarLogoPixelSize == UrboarLogoSize);

void drawUrboarLogo(Canvas& canvas, int centerX, int centerY, unsigned frame,
                    uint16_t angle, uint16_t foreground) {
    constexpr int unit = 1 << 14;
    constexpr int pixelUnit = 2 * unit;
    constexpr int size = urboar_art::Size;
    constexpr int cell = UrboarLogoPixelSize;
    constexpr int reach = urboar_art::InkRadius;
    constexpr int extent = reach * cell;
    // Clip in coordinates relative to the pivot. Even a pivot at INT_MIN or
    // INT_MAX can be rejected before adding a screen coordinate to it.
    const auto relative = [](int edge, int center) {
        return int(std::clamp<int64_t>(int64_t{edge} - center, -extent, extent));
    };
    const auto clip = canvas.clip();
    const int left = relative(clip.x0, centerX), right = relative(clip.x1, centerX);
    const int top = relative(clip.y0, centerY), bottom = relative(clip.y1, centerY);
    if (left >= right || top >= bottom) return;

    constexpr float radiansPerAngle = 6.28318530718f / 65536;
    const float radians = angle * radiansPerAngle;
    const int cosine = std::lround(std::cos(radians) * unit);
    const int sine = std::lround(std::sin(radians) * unit);
    const auto& rows = urboar_art::FrameRows[frame % UrboarLogoFrameCount];

    // Inverse-map the center of each screen-aligned block, including partial
    // blocks at a clip edge. Rotation never shears a block into single pixels.
    const auto gridIndex = [](int offset) { return (offset + extent) / cell - reach; };
    const int firstCol = gridIndex(left), lastCol = gridIndex(right - 1);
    const int firstRow = gridIndex(top), lastRow = gridIndex(bottom - 1);
    const int dx = 2 * firstCol + 1;
    for (int row = firstRow; row <= lastRow; ++row) {
        const int dy = 2 * row + 1;
        int sourceX = size * unit + dx * cosine + dy * sine;
        int sourceY = size * unit - dx * sine + dy * cosine;
        const int y = std::max(row * cell, top);
        const int height = std::min((row + 1) * cell, bottom) - y;
        for (int col = firstCol; col <= lastCol; ++col) {
            if (unsigned(sourceX) < size * pixelUnit && unsigned(sourceY) < size * pixelUnit) {
                const int sx = sourceX / pixelUnit;
                const int sy = sourceY / pixelUnit;
                if (urboar_art::Rows[rows[sy]][sx / 8] & (0x80u >> (sx % 8))) {
                    const int x = std::max(col * cell, left);
                    const int width = std::min((col + 1) * cell, right) - x;
                    canvas.fillRect(centerX + x, centerY + y, width, height, foreground);
                }
            }
            sourceX += 2 * cosine;
            sourceY -= 2 * sine;
        }
    }
}
} // namespace warhog::ui
