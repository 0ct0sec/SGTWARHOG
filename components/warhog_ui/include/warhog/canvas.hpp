#pragma once
#include "warhog/palette.hpp"
#include <cstdint>

namespace warhog::ui {
constexpr int Width = 320;
constexpr int Height = 240;

// A single UI task owns this non-owning RGB565 target. Storage is caller owned.
class Canvas {
public:
    struct Clip { int x0, y0, x1, y1; };
    Canvas(uint16_t* pixels, int width = Width, int height = Height)
        : pixels_(pixels), width_(width), height_(height), clip_{0, 0, width, height} {}
    int width() const { return width_; }
    int height() const { return height_; }
    void setDaylight(bool enabled) { palette_ = enabled ? &Daylight : &Classic; }
    const Palette& palette() const { return *palette_; }
    void* getBuffer() { return pixels_; }
    uint16_t readPixel(int x, int y) const;
    void drawPixel(int x, int y, uint16_t color);
    void fillRect(int x, int y, int w, int h, uint16_t color);
    void drawRect(int x, int y, int w, int h, uint16_t color);
    // Every other pixel of a rectangle, in a checkerboard fixed to the panel. What was
    // drawn there shows through at half strength.
    void shade(int x, int y, int w, int h, uint16_t color);
    void drawLine(int x0, int y0, int x1, int y1, uint16_t color);
    void text(int x, int y, const char* value) { text(x, y, value, palette().text); }
    void text(int x, int y, const char* value, uint16_t color, int scale = 1);
    void clear() { clear(palette().background); }
    void clear(uint16_t color) { fillRect(0, 0, width_, height_, color); }
    // Drawing outside the clip is discarded. It starts as the whole target.
    Clip clip() const { return clip_; }
    void setClip(const Clip& clip);
    // Narrows the clip to its overlap with a rectangle.
    void intersectClip(int x, int y, int w, int h);
private:
    const Palette* palette_ = &Classic;
    uint16_t* pixels_;
    int width_, height_;
    Clip clip_;
};
// Confines drawing to a rectangle until the end of a scope.
class Clipped {
public:
    Clipped(Canvas& canvas, int x, int y, int w, int h) : canvas_(canvas), saved_(canvas.clip()) {
        canvas.intersectClip(x, y, w, h);
    }
    ~Clipped() { canvas_.setClip(saved_); }
    Clipped(const Clipped&) = delete;
    Clipped& operator=(const Clipped&) = delete;
private:
    Canvas& canvas_;
    Canvas::Clip saved_;
};
// Eight rows of one glyph column from the panel font, top row in bit 0. Columns run 0 to 4.
uint8_t fontColumn(unsigned char glyph, int column);
} // namespace warhog::ui
