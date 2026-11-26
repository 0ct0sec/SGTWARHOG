#include "warhog/urboar_logo.hpp"
#include "warhog/ui.hpp"
#include "urboar_logo_masks.hpp"
#include <algorithm>
#include <cmath>

namespace warhog::ui {
static_assert(urboar_art::FrameCount == UrboarLogoFrameCount);
static_assert(urboar_art::Size == UrboarLogoSize);

void drawUrboarLogo(Canvas& canvas, int centerX, int centerY, unsigned frame,
                    uint16_t angle, uint16_t foreground) {
    constexpr int unit = 1 << 14;
    constexpr int pixelUnit = 2 * unit;
    constexpr int size = UrboarLogoSize;
    constexpr float radiansPerAngle = 6.28318530718f / 65536;
    const float radians = angle * radiansPerAngle;
    const int cosine = std::lround(std::cos(radians) * unit);
    const int sine = std::lround(std::sin(radians) * unit);
    const auto& rows = urboar_art::FrameRows[frame % UrboarLogoFrameCount];

    // The disk enclosing every inked pixel remains valid at any rotation.
    // Inverse-map destination pixel centers within its bounding square so
    // diagonal edges stay filled. Each step across a row uses integer addition.
    constexpr int reach = urboar_art::InkRadius;
    const auto clip = canvas.clip();
    const int left = std::max<int64_t>(int64_t{centerX} - reach, clip.x0);
    const int right = std::min<int64_t>(int64_t{centerX} + reach, clip.x1);
    const int top = std::max<int64_t>(int64_t{centerY} - reach, clip.y0);
    const int bottom = std::min<int64_t>(int64_t{centerY} + reach, clip.y1);
    if (left >= right || top >= bottom) return;
    const int dx = 2 * (left - centerX) + 1;
    for (int y = top; y < bottom; ++y) {
        const int dy = 2 * (y - centerY) + 1;
        int sourceX = size * unit + dx * cosine + dy * sine;
        int sourceY = size * unit - dx * sine + dy * cosine;
        for (int x = left; x < right; ++x) {
            if (unsigned(sourceX) < size * pixelUnit && unsigned(sourceY) < size * pixelUnit) {
                const int sx = sourceX / pixelUnit;
                const int sy = sourceY / pixelUnit;
                if (urboar_art::Rows[rows[sy]][sx / 8] & (0x80u >> (sx % 8))) {
                    canvas.drawPixel(x, y, foreground);
                }
            }
            sourceX += 2 * cosine;
            sourceY -= 2 * sine;
        }
    }
}
} // namespace warhog::ui
