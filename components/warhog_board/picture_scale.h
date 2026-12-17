#pragma once

#include <stdint.h>

/* The interface is drawn at 320x240 and shown at 480x320. Two columns become three
 * and three rows become four, so every 2x3 block of drawn pixels has a 3x4 block of
 * the glass to itself. Each shown pixel is the average of the area it covers, which
 * keeps the strokes of the small font even. */
enum { SCALE_COLUMNS_IN = 2, SCALE_COLUMNS_OUT = 3, SCALE_ROWS_IN = 3, SCALE_ROWS_OUT = 4 };

/* RGB565 with a gap above each channel, so a weighted sum stays apart. */
static inline uint32_t scale_spread(uint16_t c) { return (c | (uint32_t)c << 16) & UINT32_C(0x07E0F81F); }
static inline uint32_t scale_half(uint32_t a, uint32_t b) { return (a + b) >> 1 & UINT32_C(0x07E0F81F); }
static inline uint32_t scale_third(uint32_t a, uint32_t b) { return (a * 11 + b * 21) >> 5 & UINT32_C(0x07E0F81F); }
static inline uint16_t scale_panel_order(uint16_t c) { return (uint16_t)(c << 8 | c >> 8); }
static inline uint16_t scale_pack(uint32_t c) { return scale_panel_order((uint16_t)(c | c >> 16)); }

/* `rows` are three rows of the block in native order. `out` is in the panel's, with
 * `stride` pixels from one shown row to the next. */
static inline void scale_block(const uint16_t *const rows[SCALE_ROWS_IN], unsigned column,
                               uint16_t *out, unsigned stride)
{
    const uint16_t first = rows[0][column];
    if (rows[0][column + 1] == first && rows[1][column] == first && rows[1][column + 1] == first &&
        rows[2][column] == first && rows[2][column + 1] == first) {
        const uint16_t flat = scale_panel_order(first);
        for (unsigned y = 0; y < SCALE_ROWS_OUT; ++y)
            for (unsigned x = 0; x < SCALE_COLUMNS_OUT; ++x) out[y * stride + x] = flat;
        return;
    }
    uint32_t wide[SCALE_ROWS_IN][SCALE_COLUMNS_OUT];
    for (unsigned y = 0; y < SCALE_ROWS_IN; ++y) {
        wide[y][0] = scale_spread(rows[y][column]);
        wide[y][2] = scale_spread(rows[y][column + 1]);
        wide[y][1] = scale_half(wide[y][0], wide[y][2]);
    }
    for (unsigned x = 0; x < SCALE_COLUMNS_OUT; ++x) {
        out[x] = scale_pack(wide[0][x]);
        out[stride + x] = scale_pack(scale_third(wide[0][x], wide[1][x]));
        out[2 * stride + x] = scale_pack(scale_third(wide[2][x], wide[1][x]));
        out[3 * stride + x] = scale_pack(wide[2][x]);
    }
}
