/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "demod_dsp.h"
#include "fpv_pixels.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

enum { Words = 8192, Width = 128, MaxLines = 12, Rate = 20000000 };
static uint32_t samples[Words], circle[1000];
static int16_t bins[Words / 4 + 4];
static vf_run_t runs[384];
static uint8_t records[MaxLines * (VF_REC + Width)];

// Negative quadrature matches the C5 raw diagnostic dump before Spectrum's
// frequency-axis correction. Upper status bits must not affect phase recovery.
static void make_circle(void) {
    for (unsigned i = 0; i < 1000; ++i) {
        double angle = 6.283185307179586 * i / 1000;
        uint32_t in_phase = (uint32_t)lround(256 * cos(angle)) & 1023;
        uint32_t quadrature = (uint32_t)lround(-256 * sin(angle)) & 1023;
        circle[i] = in_phase | (quadrature << 10) | (52u << 20);
    }
}

// Each tick is 1/9 sample at 20 MS/s, which represents both standard line
// lengths exactly. Return the FM phase increment in thousandths of a turn.
static int video_step(unsigned sample, bool ntsc) {
    unsigned line_ticks = ntsc ? 11440 : 11520;
    unsigned half_ticks = line_ticks / 2;
    unsigned tick = sample * 9;
    unsigned half = tick / half_ticks;
    unsigned field_halves = ntsc ? 525 : 625;
    unsigned broad = ntsc ? 6 : 5;
    unsigned field_half = (half + field_halves - (ntsc ? 6 : 0)) % field_halves;
    unsigned in_half = tick % half_ticks;
    unsigned in_line = tick % line_ticks;
    if (field_half < broad)
        return in_half < half_ticks - 846 ? -90 : 0;  // broad sync, 4.7 us gap
    if (field_half < 2 * broad || field_half >= field_halves - broad)
        return in_half < 423 ? -90 : 0;               // half-line equalizing pulse
    if (in_line < 846) return -90;
    unsigned active = ntsc ? 1692 : 1890;
    if (in_line < active || in_line >= active + 9360) return 0;
    // Reverse the bars in the lower part of each field. A decoder which
    // wraps field 2 at the wrong line now puts bright pixels on the wrong side.
    unsigned line = (tick / line_ticks) % field_halves + 1;
    unsigned field2_start = ntsc ? 285 : 336;
    unsigned first = line >= field2_start ? field2_start : (ntsc ? 22 : 23);
    bool lower = line >= first + 125;
    bool right = in_line >= active + 4680;
    return right != lower ? 155 : 20;
}

enum Source { Noise, Carrier, Pal, Ntsc };
static void check_source(enum Source source) {
    vf_t decoder = {.fin = Rate, .D = 2, .px = Width, .sel = VF_SEL_NOVBI, .dump_hot = 1};
    assert(vf_init(&decoder));
    decoder.tab = vf_atan_tab;
    decoder.bins = bins;
    decoder.runs = runs;
    decoder.maxruns = sizeof(runs) / sizeof(*runs);
    // Drop a known number of samples between blocks as the board does.
    unsigned gap = 4300, rows = 0, correct_bars = 0, represented = 0;
    bool seen[288] = {false};
    uint32_t random = 17;
    int phase = 0;
    for (unsigned start = 0; start < Rate / 5; start += Words + gap) {
        for (unsigned i = 0; i < Words; ++i) {
            if (source == Noise) {
                random = 1664525u * random + 1013904223u;
                samples[i] = random >> 6;
            } else {
                int step = source == Carrier ? 50 : video_step(start + i, source == Ntsc);
                phase = (phase + (source == Ntsc ? -step : step) + 1000) % 1000;
                samples[i] = circle[phase];
            }
        }
        unsigned count = vf_block(&decoder, samples, Words, start ? gap : 0,
                                  start / 20, records, MaxLines);
        for (unsigned i = 0; i < count; ++i) {
            const uint8_t *record = records + i * (VF_REC + Width);
            int row = fpv_row(record[0] | ((unsigned)record[1] << 8), record[2]);
            if (row < 0) continue;
            assert((unsigned)row < (source == Ntsc ? 240u : 288u));
            if (!seen[row]) { seen[row] = true; ++represented; }
            ++rows;
            const uint8_t *pixels = record + VF_REC;
            int contrast = fpv_luma(pixels[3 * Width / 4]) - fpv_luma(pixels[Width / 4]);
            if (row >= 125 ? contrast < -75 : contrast > 75)
                ++correct_bars;
        }
    }
    if (source == Noise || source == Carrier) {
        assert(!decoder.vlocked && rows == 0);
    } else {
        assert(decoder.locked && decoder.vlocked && decoder.std == (source == Ntsc ? 2 : 1));
        assert(represented > 160 && correct_bars * 10 > rows * 9);
        // Turning the VTX off must withdraw the field lock on the same tuned
        // receiver. Resetting the decoder before this check would hide a stale lock.
        memset(samples, 0, sizeof(samples));
        for (unsigned i = 0; i < 75; ++i)
            vf_block(&decoder, samples, Words, gap, 201000 + (int64_t)i * (Words + gap) / 20,
                     records, MaxLines);
        assert(!decoder.vlocked);
    }
}

int main(void) {
    make_circle();
    check_source(Noise);
    check_source(Pal);
    check_source(Carrier);
    check_source(Ntsc);
    puts("PAL and NTSC picture rows recovered; noise and an unmodulated carrier rejected");
    return 0;
}
