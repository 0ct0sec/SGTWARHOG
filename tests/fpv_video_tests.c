/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "demod_dsp.h"
#include "fpv_pixels.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { Words = 8192, Width = 128, MaxLines = 12, Rate = 20000000 };
static uint32_t samples[Words], circle[1000];
static int16_t wave_i[1000], wave_q[1000];
static int8_t subcarrier[352];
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
        wave_i[i] = (int16_t)lround(256 * cos(angle));
        wave_q[i] = (int16_t)lround(-256 * sin(angle));
    }
    // NTSC colour, 315/88 MHz: 63 cycles in 352 samples. A fifth of the way from black to white.
    for (unsigned i = 0; i < 352; ++i)
        subcarrier[i] = (int8_t)lround(20 * sin(6.283185307179586 * 63 * i / 352));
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

// The bench as the board hears it. A BetaFPV Air65's sync tip lies on the tuned frequency
// with blanking 1.2 MHz from it, two thirds of the deviation of the sources above. With
// nothing on the air the receiver's samples are a few counts of noise round a steady
// offset: the largest |I| + |Q| in a block reads 6 to 8.
enum { Gap = 4300, Count = 256 };
typedef struct { int offset_i, offset_q, noise; } Residue;   // noise of -noise..noise counts
static const Residue Heard = {2, 2, 2}, Steadier = {3, 2, 1};
static Residue residue;
static uint32_t bench_random;
static int bench_phase;
static bool bench_colour;   // The picture carries the subcarrier, as a colour camera's does.

static int scaled(int wave, unsigned level) {
    const int product = wave * (int)level;
    return (product >= 0 ? product + 32768 : product - 32768) / 65536;
}

// One block. `level` is the transmitter's amplitude in 256ths of a count, 0 with it off.
static unsigned bench_block(vf_t *decoder, unsigned index, unsigned level) {
    const unsigned start = index * (Words + Gap), span = 2 * (unsigned)residue.noise + 1;
    for (unsigned i = 0; i < Words; ++i) {
        bench_random = 1664525u * bench_random + 1013904223u;
        int in_phase = residue.offset_i + (int)((bench_random >> 24) % span) - residue.noise;
        int quadrature = residue.offset_q + (int)(((bench_random >> 16) & 255) % span) - residue.noise;
        if (level) {
            int step = (video_step(start + i, true) + 90) * 2 / 3;
            if (bench_colour && step > 60) step += subcarrier[(start + i) % 352];
            bench_phase = (bench_phase + 1000 - step) % 1000;
            in_phase += scaled(wave_i[bench_phase], level);
            quadrature += scaled(wave_q[bench_phase], level);
        }
        samples[i] = ((uint32_t)in_phase & 1023) | (((uint32_t)quadrature & 1023) << 10) | (52u << 20);
    }
    return vf_block(decoder, samples, Words, index ? Gap : 0, start / 20, records, MaxLines);
}

// Picture rows among the lines of one block, and how many of them show the bars.
static unsigned bench_rows(unsigned count, unsigned *correct_bars) {
    unsigned rows = 0;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *record = records + i * (VF_REC + Width);
        int row = fpv_row(record[0] | ((unsigned)record[1] << 8), record[2]);
        if (row < 0) continue;
        ++rows;
        const uint8_t *pixels = record + VF_REC;
        int contrast = fpv_luma(pixels[3 * Width / 4]) - fpv_luma(pixels[Width / 4]);
        if (row >= 125 ? contrast < -75 : contrast > 75) ++*correct_bars;
    }
    return rows;
}

// A fifth of a second of the transmitter at 200 counts: found once, in field lock and
// never let go. Returns the next block.
static unsigned bench_start(vf_t *decoder, Residue heard) {
    *decoder = (vf_t){.fin = Rate, .D = 2, .px = Width, .sel = VF_SEL_NOVBI, .dump_hot = 1};
    assert(vf_init(decoder));
    decoder->tab = vf_atan_tab;
    decoder->bins = bins;
    decoder->runs = runs;
    decoder->maxruns = sizeof(runs) / sizeof(*runs);
    residue = heard;
    bench_random = 17;
    bench_phase = 0;
    unsigned block = 0, rows = 0, correct_bars = 0;
    for (; block < 320; ++block)
        rows += bench_rows(bench_block(decoder, block, 200 * Count), &correct_bars);
    assert(decoder->locked && decoder->vlocked && decoder->std == 2);
    assert(decoder->acq == 1 && !decoder->relocks);
    assert(rows > 1400 && correct_bars * 10 > rows * 9);
    return block;
}

// The transmitter is switched off. Its power takes tens of milliseconds to go, and the
// decoder follows it down into the receiver's noise. Silence crosses no threshold and
// ends the lock at once, as check_source finds. Noise round an offset crosses it on half
// the lines, and a decoder that takes each crossing for a sync pulse never lets go.
static void check_switch_off(Residue heard) {
    vf_t decoder;
    unsigned block = bench_start(&decoder, heard);
    // A 64th weaker with each block, a third of the amplitude after 44 ms, until it
    // rounds to nothing. The lines are let go before it is down to two counts: seven is
    // the weakest picture the decoder holds.
    unsigned let_go = 200 * Count;
    for (unsigned level = 200 * Count; level >= Count / 2; level = level * 63 / 64) {
        bench_block(&decoder, block++, level);
        if (decoder.locked) let_go = level;
    }
    assert(let_go >= 2 * Count);
    // Gone. In five seconds the noise yields no line and no field.
    const uint32_t fields = decoder.vsyncs;
    for (unsigned i = 0; i < 8000; ++i) {
        const unsigned count = bench_block(&decoder, block++, 0);
        assert(decoder.vsyncs == fields);
        assert(!decoder.locked && !decoder.vlocked && !count);
    }
}

// The same transmitter fallen to seven counts keeps its lock and every row for a second.
static void check_weak_picture(void) {
    vf_t decoder;
    unsigned block = bench_start(&decoder, Heard);
    unsigned rows = 0, correct_bars = 0;
    for (unsigned i = 0; i < 1600; ++i)
        rows += bench_rows(bench_block(&decoder, block++, 7 * Count), &correct_bars);
    assert(decoder.locked && decoder.vlocked && !decoder.relocks);
    assert(rows > 8000 && correct_bars * 10 > rows * 4);
}

// A lock has always been allowed 48 lines without a pulse. Five blocks without the
// transmitter are 33 lines, 3 ms, and the picture is there again as they end. Sixteen
// blocks end the lock, with under a quarter of a field of noise handed on.
static void check_dropout(void) {
    vf_t decoder;
    unsigned block = bench_start(&decoder, Heard);
    for (unsigned i = 0; i < 5; ++i) bench_block(&decoder, block++, 0);
    unsigned rows = 0, correct_bars = 0, lines = 0;
    for (unsigned i = 0; i < 160; ++i)
        rows += bench_rows(bench_block(&decoder, block++, 200 * Count), &correct_bars);
    assert(decoder.locked && decoder.vlocked && !decoder.relocks);
    assert(rows > 780 && correct_bars * 10 > rows * 9);
    for (unsigned i = 0; i < 16; ++i) lines += bench_block(&decoder, block++, 0);
    assert(!decoder.locked && lines < 60);
    const uint32_t fields = decoder.vsyncs;
    for (unsigned i = 0; i < 1600; ++i) {
        const unsigned count = bench_block(&decoder, block++, 0);
        assert(decoder.vsyncs == fields && !decoder.locked && !count);
    }
}

// How much of a run of samples alternates at 0.416 cycles a sample, where 0.2 us bins and
// 128 samples a line fold the subcarrier to.
static double folded(const uint8_t *pixels, unsigned count) {
    double mean = 0, in_phase = 0, quadrature = 0;
    for (unsigned x = 0; x < count; ++x) mean += pixels[x];
    mean /= count;
    for (unsigned x = 0; x < count; ++x) {
        in_phase += (pixels[x] - mean) * cos(6.283185307179586 * 0.416 * x);
        quadrature += (pixels[x] - mean) * sin(6.283185307179586 * 0.416 * x);
    }
    return 2 * sqrt(in_phase * in_phase + quadrature * quadrature) / count;
}

// A colour camera. The grey picture must not show its colour as a checker of light and
// dark samples: under half a level is left of the 21 put in. The bars still change sides
// within four samples and a row's last samples are its bar's. Its first sample takes in
// a bin from before the picture and may be up to 30 levels darker than a bright bar.
// The bars keep their levels: 78 and 174, with blanking at 64 and the sync tip at 0.
static void check_colour(void) {
    vf_t decoder;
    bench_colour = true;
    unsigned block = bench_start(&decoder, Heard);
    double checker = 0;
    unsigned rows = 0, sharp = 0, level = 0;
    for (unsigned i = 0; i < 320; ++i) {
        const unsigned count = bench_block(&decoder, block++, 200 * Count);
        for (unsigned k = 0; k < count; ++k) {
            const uint8_t *record = records + k * (VF_REC + Width);
            if (fpv_row(record[0] | ((unsigned)record[1] << 8), record[2]) < 0) continue;
            const uint8_t *pixels = record + VF_REC;
            checker += folded(pixels + 8, 48) + folded(pixels + 72, 48);
            const int swing = abs(pixels[96] - pixels[32]);
            const int dark = pixels[32] < pixels[96] ? pixels[32] : pixels[96];
            if (abs(dark - 78) <= 4 && abs(dark + swing - 174) <= 4) ++level;
            if (abs(pixels[66] - pixels[62]) * 10 > swing * 8 && abs(pixels[0] - pixels[32]) < 32 &&
                abs(pixels[1] - pixels[32]) < 8 && abs(pixels[124] - pixels[96]) < 8)
                ++sharp;
            ++rows;
        }
    }
    bench_colour = false;
    assert(rows > 1400 && checker / (2 * rows) < 0.5);
    assert(level == rows && sharp == rows);
}

int main(void) {
    make_circle();
    check_source(Noise);
    check_source(Pal);
    check_source(Carrier);
    check_source(Ntsc);
    check_weak_picture();
    check_dropout();
    check_switch_off(Heard);
    check_switch_off(Steadier);
    check_colour();
    puts("PAL and NTSC picture rows recovered; noise, an unmodulated carrier and a transmitter "
         "switched off rejected; a weak picture and a dropout ridden through; colour kept out of the grey");
    return 0;
}
