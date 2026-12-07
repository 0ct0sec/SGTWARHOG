#include "warhog/canvas.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace warhog::ui {
namespace {
#include "glcdfont.h"

// Headings and controls use 2x2 pixels per font dot. Once the glyph fits, both
// common sizes can write their dots directly to the framebuffer.
template<int Scale>
void drawVisibleGlyph(uint16_t* origin, int stride, const uint8_t* glyph, uint16_t color) {
    for (int col = 0; col < 5; ++col) {
        uint8_t bits = glyph[col];
        for (int offset = col * Scale; bits; offset += stride * Scale, bits >>= 1) {
            if (bits & 1) {
                origin[offset] = color;
                if constexpr (Scale == 2) {
                    origin[offset + 1] = color;
                    origin[offset + stride] = color;
                    origin[offset + stride + 1] = color;
                }
            }
        }
    }
}
} // namespace

uint8_t fontColumn(unsigned char glyph, int column) {
    return column >= 0 && column < 5 ? font[glyph * 5 + column] : 0;
}

uint16_t Canvas::readPixel(int x, int y) const {
    if (!pixels_ || x < 0 || y < 0 || x >= width_ || y >= height_) return 0;
    return pixels_[y * width_ + x];
}
void Canvas::setClip(const Clip& clip) {
    clip_ = {std::max(clip.x0, 0), std::max(clip.y0, 0), std::min(clip.x1, width_), std::min(clip.y1, height_)};
}
void Canvas::intersectClip(int x, int y, int w, int h) {
    clip_ = {std::max(clip_.x0, x), std::max(clip_.y0, y), std::min(clip_.x1, x + w), std::min(clip_.y1, y + h)};
}
void Canvas::drawPixel(int x, int y, uint16_t color) {
    if (pixels_ && x >= clip_.x0 && y >= clip_.y0 && x < clip_.x1 && y < clip_.y1) pixels_[y * width_ + x] = color;
}
void Canvas::fillRect(int x, int y, int w, int h, uint16_t color) {
    if (!pixels_ || w <= 0 || h <= 0) return;
    const int x0 = std::max(x, clip_.x0), y0 = std::max(y, clip_.y0);
    const int x1 = std::min(x + w, clip_.x1), y1 = std::min(y + h, clip_.y1);
    if (x0 >= x1 || y0 >= y1) return;
    if (x0 == 0 && x1 == width_) {
        auto* first = pixels_ + y0 * width_;
        const auto count = size_t(y1 - y0) * width_;
        if (uint8_t(color) == (color >> 8))
            std::memset(first, uint8_t(color), count * sizeof(*first));
        else
            std::fill_n(first, count, color);
        return;
    }
    for (int py = y0; py < y1; ++py) {
        auto* row = pixels_ + py * width_;
        for (int px = x0; px < x1; ++px) row[px] = color;
    }
}
void Canvas::shade(int x, int y, int w, int h, uint16_t color) {
    if (!pixels_ || w <= 0 || h <= 0) return;
    const int x0 = std::max(x, clip_.x0), y0 = std::max(y, clip_.y0);
    const int x1 = std::min(x + w, clip_.x1), y1 = std::min(y + h, clip_.y1);
    for (int py = y0; py < y1; ++py)
        for (int px = x0 + ((x0 + py) & 1); px < x1; px += 2) pixels_[py * width_ + px] = color;
}
void Canvas::drawRect(int x, int y, int w, int h, uint16_t color) {
    fillRect(x, y, w, 1, color); fillRect(x, y + h - 1, w, 1, color);
    fillRect(x, y, 1, h, color); fillRect(x + w - 1, y, 1, h, color);
}
void Canvas::drawLine(int x0, int y0, int x1, int y1, uint16_t color) {
    const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        drawPixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        const int e = err * 2;
        if (e >= dy) { err += dy; x0 += sx; }
        if (e <= dx) { err += dx; y0 += sy; }
    }
}
void Canvas::text(int x, int y, const char* value, uint16_t color, int scale) {
    if (!pixels_ || !value || scale < 1 || scale > 5) return;
    if (y >= clip_.y1 || y <= clip_.y0 - 8 * scale) return;
    const bool rowsVisible = y >= clip_.y0 && y <= clip_.y1 - 8 * scale;
    for (size_t i = 0; i < 80 && x < clip_.x1 && value[i]; ++i, x += 6 * scale) {
        const auto* glyph = font + static_cast<unsigned char>(value[i]) * 5;
        if (scale <= 2 && rowsVisible && x >= clip_.x0 && x <= clip_.x1 - 5 * scale) {
            auto* origin = pixels_ + y * width_ + x;
            if (scale == 1) drawVisibleGlyph<1>(origin, width_, glyph, color);
            else drawVisibleGlyph<2>(origin, width_, glyph, color);
            continue;
        }
        for (int col = 0; col < 5; ++col) {
            uint8_t bits = glyph[col];
            const int left = x + col * scale;
            for (int top = y; bits; top += scale, bits >>= 1)
                if (bits & 1) fillRect(left, top, scale, scale, color);
        }
    }
}
} // namespace warhog::ui
