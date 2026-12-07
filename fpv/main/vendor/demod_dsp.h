/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 ESPsoup contributors / Peter Holzhauser
 *
 * On-device demodulators for the ESP32-C5 continuous engine (ESPsoup).
 * Included by c5_demod.h and compiled unchanged on the host by test/demod
 * (needs only <stdint.h>/<string.h>): integer arithmetic only, so the host
 * build is bit-exact with the device.  Input: raw dump words (I = bits 0-9,
 * Q = bits 10-19, signed, device orientation = the host negates Q).
 *
 * VFM  - FM video (analog FPV, PAL/NTSC composite): table-arctangent phase
 *        discriminator -> 0.2 us frequency bins -> sync detection, line
 *        flywheel, vertical sync / line numbering -> per line px luminance
 *        bytes over the active picture.  Output: line records (see vf_block).
 * WARHOG 2026-12-07: grayscale dump-word path only.  Line lock is given up when lines
 *        without a pulse of H sync length outnumber lines with one (h_credit).
 * WARHOG 2026-12-08: an NTSC line is sliced from bins weighed 16, 7, 16 in threes, which
 *        takes the colour subcarrier out of the brightness (vf_slice).
 */
#pragma once
#include <stdint.h>
#include <string.h>
#include "demod_tab.h"
#ifndef DM_ATTR
#define DM_ATTR
#endif
#ifndef DM_CYC
#define DM_CYC() 0u
#endif
#define DM_INLINE static inline __attribute__((always_inline))
#ifndef VF_DUMP_ATTR
#define VF_DUMP_ATTR
#endif
#ifndef VFP_ATTR
#define VFP_ATTR          /* device: IRAM for the PARLIO discriminator (40 MS/s hot loop) */
#endif

/* =================================================================== VFM */
#define VF_REC 8u                 /* line record header: u16 line, u8 flags, u8 field count, u32 t (1/16 us) */
#define VF_F_SYNC 1u              /* sync pulse measured on this line (else flywheel) */
#define VF_F_FIELD2 2u
#define VF_F_VBI 4u               /* vertical blanking line (valid with VF_F_VLOCK) */
#define VF_F_VLOCK 8u             /* line number valid */
#define VF_F_VSYNC 16u            /* first broad pulse of a field on this line */
#define VF_F_NTSC 32u
#define VF_F_FULL 64u             /* pixels span sync edge .. next sync edge */
#define VF_SEL_NOVBI 1u
#define VF_SEL_FULL 2u
#define VF_BPU 5                  /* bins per microsecond (0.2 us bins) */
#define VF_H_CREDIT 48u           /* WARHOG: lines without an H sync pulse that a line lock outlasts (vf_lines) */

typedef struct { int32_t e8; int32_t len; } vf_run_t;  /* leading edge (Q8 bins, block-local); length in bins (< 0: open at block end) */
typedef struct {
    /* configuration */
    unsigned fin, D, px, std_force, pol_force, sel, rate_Bps;   /* pol_force: 0 auto, else device-domain +1/-1 as 1/2 */
    unsigned dump_hot;    /* optional bit-identical 20 MS/s D2 discriminator in IRAM */
    /* derived by vf_init */
    unsigned B, nd, shl;
    /* caller-provided buffers */
    const uint8_t *tab; int16_t *bins; vf_run_t *runs; unsigned maxruns;
    /* state */
    unsigned qs;
    int locked, vlocked, pol, std;                  /* z = pol * v, sync tip = low z; std 1 PAL, 2 NTSC */
    int32_t tip16, blank16, T16;                    /* z levels (Q4), line period (Q16 bins) */
    int64_t blk0, pred, last_meas, line_ctr, last_meas_line;
    unsigned lineno, since_vs, miss_run, vs_bad, vs_off, acq_wait; int prev_seen, prev_broad;
    unsigned h_credit;                              /* WARHOG: lines with an H sync pulse less lines without, 0..VF_H_CREDIT */
    /* a source that is not interlaced (FPV_Intercept): vs_prog = lines in its field (0: interlaced), vs_base = first
     * line number of that field; vs_at / vs_ln = line counter and line number of the last vertical sync pattern,
     * taken or not; vs_pc / vs_pf = that pattern came one field after one of its own kind, and the field length */
    unsigned vs_prog, vs_base, vs_ln, vs_pc, vs_pf; int64_t vs_at;
    uint8_t fieldcnt; int have_blk; unsigned prev_n;
    int32_t bucket;
    /* statistics */
    uint32_t blocks, lines, l_sync, l_fly, l_out, l_drop_rate, l_drop_cut, l_vbi, vsyncs, relocks, acq;
    uint64_t cyc_disc, cyc_sync, cyc_slice, cyc_color, samples;
} vf_t;

static const int32_t VF_T16[3] = {0, 320 << 16, 20826457};            /* PAL 64 us, NTSC 63.5556 us (Q16 bins) */
static const int32_t VF_ACT0[3] = {0, 3440640, 3080192};              /* active start 10.5 / 9.4 us (Q16 bins) */
static const int32_t VF_ACTL[3] = {0, 260 << 16, 17235968};           /* active length 52 / 52.6 us */

/* returns 0 on bad configuration */
static int vf_init(vf_t *s) {
    if (s->fin != 20000000u && s->fin != 10000000u) return 0;
    s->B = s->fin / 5000000u;
    if (!s->D) s->D = s->B == 4 ? 2 : 1;                 /* 20 MS/s: phase of every 2nd sample (|f| < 5 MHz) */
    if (s->D > s->B || (s->D & (s->D - 1))) return 0;
    s->nd = s->B / s->D;
    s->shl = s->B == 4 ? 0 : 1;
    if (s->px < 16 || s->px > 256) return 0;
    s->locked = s->vlocked = 0; s->have_blk = 0; s->bucket = 4096; s->fieldcnt = 0; s->lineno = 0;
    s->vs_prog = s->vs_ln = s->vs_pc = 0;
    return 1;
}

/* Phase discriminator: per 0.2 us bin the mean wrapped phase step per
 * sample in 2*pi/1024 units (f = v * fin / 1024, device orientation).  The
 * phase of every used sample comes from a 64x64 arctangent table indexed by
 * the 6-bit fields [qs, qs+5] of I and Q (qs from the block amplitude). */
#define VF_IX(x) ((((x) >> s1) & 63u) | (((x) >> s2) & 0xfc0u))
/* Phase of every D-th sample, wrapped lag-D differences phi[n] - phi[n-D]
 * summed per bin: the sum telescopes, so the noise of a bin depends on its
 * end-point phases only (not on D), D only limits the range to |f| < fs/2D. */
DM_INLINE void vf_disc_t(const uint32_t *restrict w, unsigned nb, const uint8_t *restrict tab, unsigned s1, int16_t *restrict v,
                         const unsigned B, const unsigned D, const unsigned shl) {
    const unsigned s2 = s1 + 4, nd = B / D;
    unsigned p = tab[VF_IX(w[0])];
    for (unsigned b = 0; b < nb; b++, w += B) {
        int32_t acc = 0;
        for (unsigned j = 0; j < nd; j++) { unsigned c = tab[VF_IX(w[j * D])]; acc += (int32_t)((c - p + 128u) & 255u); p = c; }
        v[b] = (int16_t)((acc - 128 * (int32_t)nd) * (1 << shl));
    }
}
static void __attribute__((noinline)) DM_ATTR vf_disc_41(const uint32_t *w, unsigned nb, const uint8_t *t, unsigned s, int16_t *v) { vf_disc_t(w, nb, t, s, v, 4, 1, 0); }
static void __attribute__((noinline)) DM_ATTR vf_disc_42(const uint32_t *w, unsigned nb, const uint8_t *t, unsigned s, int16_t *v) { vf_disc_t(w, nb, t, s, v, 4, 2, 0); }
/* The flash control and RAM candidate instantiate the same integer algorithm. */
static void __attribute__((noinline)) VF_DUMP_ATTR vf_disc_42_hot(const uint32_t *w, unsigned nb, const uint8_t *t, unsigned s, int16_t *v) { vf_disc_t(w, nb, t, s, v, 4, 2, 0); }
static void __attribute__((noinline)) DM_ATTR vf_disc_44(const uint32_t *w, unsigned nb, const uint8_t *t, unsigned s, int16_t *v) { vf_disc_t(w, nb, t, s, v, 4, 4, 0); }
static void __attribute__((noinline)) DM_ATTR vf_disc_21(const uint32_t *w, unsigned nb, const uint8_t *t, unsigned s, int16_t *v) { vf_disc_t(w, nb, t, s, v, 2, 1, 1); }
static void __attribute__((noinline)) DM_ATTR vf_disc_22(const uint32_t *w, unsigned nb, const uint8_t *t, unsigned s, int16_t *v) { vf_disc_t(w, nb, t, s, v, 2, 2, 1); }
static void vf_disc(const vf_t *s, const uint32_t *w, unsigned nb, int16_t *v) {
    switch (s->B * 8 + s->D) {
    case 33: vf_disc_41(w, nb, s->tab, s->qs, v); break;
    case 34:
        if (s->dump_hot) vf_disc_42_hot(w, nb, s->tab, s->qs, v);
        else vf_disc_42(w, nb, s->tab, s->qs, v);
        break;
    case 36: vf_disc_44(w, nb, s->tab, s->qs, v); break;
    case 17: vf_disc_21(w, nb, s->tab, s->qs, v); break;
    default: vf_disc_22(w, nb, s->tab, s->qs, v); break;
    }
}
/* quantisation shift: the 6-bit field [qs, qs+5] must hold the constant FM
 * envelope A with margin: mean(|I|+|Q|) ~ 1.27 A <= 34 * 2^qs */
static unsigned vf_qshift(const uint32_t *w, unsigned n) {
    uint32_t sum = 0, cnt = 0;
    for (unsigned j = 0; j < n; j += 61, cnt++) {
        int32_t I = ((int32_t)(w[j] << 22)) >> 22, Q = ((int32_t)(w[j] << 12)) >> 22;
        sum += (uint32_t)(I < 0 ? -I : I) + (uint32_t)(Q < 0 ? -Q : Q);
    }
    uint32_t m = cnt ? sum / cnt : 0; unsigned q = 0;
    while (q < 4 && m > (34u << q)) q++;
    return q;
}

/* Runs of z = pol*v (smoothed [1 2 1]/4) below thr (gaps <= 2 bins merged).
 * e8 = interpolated crossing (Q8 bins, bin b spans [b, b+1), value at its centre). */
static unsigned DM_ATTR vf_find_runs(const int16_t *v, unsigned nb, int pol, int32_t thr, vf_run_t *runs, unsigned maxr) {
    unsigned nr = 0, first = 0, last = 0, gapc = 0; int in = 0, headless = 0; int32_t e8 = 0;
    if (nb < 4) return 0;
    const int32_t t4 = 4 * thr;                                        /* z below is 4x the smoothed value */
    int32_t zp = pol * (v[0] + 2 * v[1] + v[2]);
    if (zp < t4) { in = 1; headless = 1; first = last = 1; }
    for (unsigned b = 2; b + 1 < nb; b++) {
        int32_t z = pol * (v[b - 1] + 2 * v[b] + v[b + 1]);
        if (z < t4) {
            if (!in) {
                int32_t num = zp - t4, den = zp - z;
                e8 = ((int32_t)b << 8) - 128 + (den > 0 ? (num << 8) / den : 0);
                first = b; in = 1; headless = 0;
            }
            last = b; gapc = 0;
        } else if (in && ++gapc > 2) {
            if (!headless && nr < maxr) { runs[nr].e8 = e8; runs[nr].len = (int32_t)(last - first + 1); nr++; }
            in = 0;
        }
        zp = z;
    }
    if (in && !headless && nr < maxr) { runs[nr].e8 = e8; runs[nr].len = -(int32_t)(last - first + 1); nr++; }
    return nr;
}

/* Locked mode: first run (same rules as vf_find_runs, z scaled by 4) whose start edge
 * lies in bins [b0, b1] and whose length is >= minlen (or open at the block end);
 * the length is measured by walking on.  Cost ~ window + run length instead of nb. */
static int vf_run_in(const int16_t *v, unsigned nb, int pol, int32_t t4, int32_t b0, int32_t b1, int32_t minlen, int32_t *e8, int32_t *len) {
    if (b0 < 2) b0 = 2;
    if (b1 > (int32_t)nb - 2) b1 = (int32_t)nb - 2;
    int32_t zp = b0 <= b1 ? pol * (v[b0 - 2] + 2 * v[b0 - 1] + v[b0]) : 0;
    for (int32_t b = b0; b <= b1; b++) {
        int32_t z = pol * (v[b - 1] + 2 * v[b] + v[b + 1]);
        if (z < t4 && zp >= t4) {
            int32_t den = zp - z, e = (b << 8) - 128 + (den > 0 ? ((zp - t4) << 8) / den : 0);
            int32_t last = b, gapc = 0, q = b + 1;
            for (; q + 1 < (int32_t)nb; q++) {
                int32_t zq = pol * (v[q - 1] + 2 * v[q] + v[q + 1]);
                if (zq < t4) { last = q; gapc = 0; } else if (++gapc > 2) break;
            }
            int32_t L = last - b + 1;
            if (q + 1 >= (int32_t)nb) L = -L;                         /* open at the block end */
            if (L >= minlen || L < 0) { *e8 = e; *len = L; return 1; }
            b = last; z = t4;                                         /* skip this short run */
        }
        zp = z;
    }
    return 0;
}

/* Broad (vertical sync) pulse starting at bin b: >= 70 % of the bins 2..25 us later at sync level
 * (a normal or equalising pulse covers < 25 %).  -1: not in block.
 * FPV_Intercept: every third bin is taken with its two neighbours, [1 2 1], as the run finders do, so that
 * every bin counts once.  Taking single bins three apart read a real broad pulse as 0 % when the source's
 * frequency rippled with a period of three bins (a sample-and-hold transmitter's copy, 1 Dec 2026). */
static int vf_broad(const int16_t *v, unsigned nb, int pol, int32_t thr, int32_t b) {
    if (b + 10 < 1 || b + 125 >= (int32_t)nb) return -1;
    unsigned n = 0, k = 0;
    const int32_t t4 = 4 * thr;
    for (int32_t q = b + 10; q < b + 125; q += 3, k++) n += pol * (v[q - 1] + 2 * v[q] + v[q + 1]) < t4;
    return n * 10 >= k * 7;
}

/* Acquisition on one block: for each polarity a threshold half-way between
 * the 3 % (sync tip) and 12 % (blanking) quantiles, then H-sync-like runs
 * (3-7 us) spaced by one PAL/NTSC line.  Returns the first good edge (Q16,
 * local) or -1. */
static int64_t vf_acquire(vf_t *s, unsigned nb) {
    uint16_t h[128]; memset(h, 0, sizeof(h));
    const int16_t *v = s->bins;
    for (unsigned b = 0; b < nb; b++) h[(v[b] + 512) >> 3]++;
    /* Both polarities may show periodic 3.4-6 us runs (sync tips, or e.g. a white bar); among
     * the candidates with enough line-spaced pairs take the one whose tip lies furthest from the
     * median (sync tip -0.3 vs. picture mean, white only +0.7 - mean). */
    unsigned need = nb / 320 / 3; if (need < 3) need = 3;
    int bpol = 0, bstd = 1, bgood = 0; int32_t btip = 0, bblank = 0, bext = -1; int64_t bfirst = -1;
    for (int pass = 0; pass < 2; pass++) {
        int pol = pass ? -1 : 1;
        if (s->pol_force && pol != (s->pol_force == 1 ? 1 : -1)) continue;
        unsigned c3 = nb * 3 / 100, c12 = nb * 12 / 100, c50 = nb / 2, acc = 0; int32_t q3 = 0, q12 = 0, q50 = 0; int g3 = 0, g12 = 0;
        for (int k = 0; k < 128; k++) {
            int bk = pol > 0 ? k : 127 - k;
            acc += h[bk];
            int32_t zc = pol * ((bk << 3) - 512 + 4);
            if (!g3 && acc > c3) { q3 = zc; g3 = 1; }
            if (!g12 && acc > c12) { q12 = zc; g12 = 1; }
            if (acc > c50) { q50 = zc; break; }
        }
        if (q12 - q3 < 16) continue;
        int32_t thr = (q3 + q12) / 2;
        unsigned nr0 = vf_find_runs(v, nb, pol, thr, s->runs, s->maxruns), nr = 0;
        /* keep only sync-length (or open) runs: the pair test below needs both ends in that class,
         * and noise produces hundreds of short runs (same result, far fewer pair candidates) */
        for (unsigned j = 0; j < nr0; j++)
            if ((s->runs[j].len >= 17 && s->runs[j].len <= 30) || s->runs[j].len < 0) s->runs[nr++] = s->runs[j];
        int good = 0; int64_t first = -1, sp_sum = 0; int sp_n = 0;
        for (unsigned j = 0; j + 1 < nr; j++) {
            const vf_run_t *a = &s->runs[j];
            if (a->len < 17 || a->len > 30) continue;
            for (unsigned m = j + 1; m < nr && s->runs[m].e8 - a->e8 < 330 * 256; m++) {
                const vf_run_t *c = &s->runs[m];
                int32_t sp = c->e8 - a->e8;
                if ((c->len >= 17 && c->len <= 30) || c->len < 0) {
                    if (sp > 314 * 256 && sp < 323 * 256) {
                        good++; sp_sum += sp; sp_n++;
                        if (first < 0) first = (int64_t)a->e8 << 8;
                    }
                }
            }
        }
        if (good < (int)need) continue;
        int32_t ext = q50 - q3;
        if (ext > bext) {
            bext = ext; bgood = good; bpol = pol; bfirst = first; btip = q3; bblank = q12;
            bstd = sp_n && sp_sum < (int64_t)sp_n * 81637 ? 2 : 1;   /* mean spacing < 318.9 bins -> NTSC */
        }
    }
    if (!bgood) return -1;
    s->pol = bpol; s->std = s->std_force ? (int)s->std_force : bstd;
    s->T16 = VF_T16[s->std]; s->tip16 = btip * 16; s->blank16 = bblank * 16;
    s->locked = 1; s->vlocked = 0; s->miss_run = 0; s->since_vs = 1000; s->last_meas = INT64_MIN; s->acq++;
    s->h_credit = VF_H_CREDIT;
    s->prev_seen = 0; s->prev_broad = 0; s->vs_bad = 0;
    s->vs_ln = 0; s->vs_pc = 0;                          /* vs_prog stays: the same source is back at once */
    return bfirst;
}

/* VBI / field of a line number */
static int vf_is_vbi(int std, unsigned ln) {
    if (std == 1) return ln <= 22 || (ln >= 311 && ln <= 335) || ln >= 624;
    return ln <= 21 || (ln >= 264 && ln <= 283);
}
static int vf_field2(int std, unsigned ln) { return std == 1 ? ln >= 313 : ln >= 263; }
/* The next line number. An interlaced frame counts 625 or 525 lines. A source that is not interlaced repeats one
 * field of vs_prog lines, numbered from vs_base. */
static void vf_count(vf_t *s, unsigned nlines) {
    if (!s->vlocked) return;
    if (s->vs_prog && s->lineno >= s->vs_base) {
        unsigned k = s->lineno - s->vs_base + 1;
        s->lineno = s->vs_base + (k >= s->vs_prog ? 0 : k);
    } else s->lineno = s->lineno % nlines + 1;
}

/* Slice one line: px pixels between a0 and a0+L (Q16 bins, local), each the
 * exact box average of the instantaneous frequency (prefix sums of the bins,
 * linear inside a bin), mapped to bytes: 0 = sync tip, 64 = blanking,
 * 213 = white (64 + 64 * 0.7/0.3). */
static void VFP_ATTR vf_slice(const vf_t *s, unsigned nb, int64_t a0l, int64_t L, uint8_t *o) {   /* IRAM on the device (hot with colour on) */
    (void)nb; const int16_t *v = s->bins; const unsigned px = s->px;    /* v[nb] = 0 (padding, set by vf_block) */
    const int32_t a0 = (int32_t)a0l, step = (int32_t)L / (int32_t)px;   /* Q16 bins, < 2^29: 32 bit is exact */
    int32_t den = s->blank16 - s->tip16; if (den < 16) den = 16;
    int32_t wq8 = step >> 8; if (wq8 < 1) wq8 = 1;
    /* 32-bit pixel mapping: r = pol*dU - (blanking level over one pixel), clamped so that
     * byte = 64 + K*r (K in Q22) stays inside 0..255 without a second clamp.  No 64-bit
     * division (ROM __divdi3 is slow): a = wq8*den < 2^27, K = floor(2^32 / a) exactly. */
    /* WARHOG: a bin is the phase gained over 0.2 us, so the NTSC colour subcarrier, 3.58 MHz, comes
     * through it at a third of its size and folded to 1.42 MHz, inside the picture: a checker of light
     * and dark samples over anything coloured, stepping 100 degrees from line to line.  Bins weighed
     * 16, 7, 16 in threes have nothing at 1.4255 MHz and pass 78 % at 0.6 MHz.  The sums below are over
     * 16 v[k-1] + 7 v[k] + 16 v[k+1], taken from the same running sum.  PAL's subcarrier folds to
     * 0.57 MHz, where three bins cannot take it out: its lines are sliced as before. */
    const int32_t n3 = s->std == 2 ? 1 : 0, w3 = n3 ? 39 : 1;
    const uint32_t a = (uint32_t)w3 * (uint32_t)wq8 * (uint32_t)den;
    const int32_t bq = w3 * (s->blank16 * wq8 / 16);
    const int32_t K = (int32_t)(0xffffffffu / a + ((0u - a) % a == 0));
    const int32_t lo = -(int32_t)(a / 16), hi = (int32_t)(191 * (a / 1024) + (191 * (a % 1024)) / 1024);
    const int32_t sm = s->pol > 0 ? 0 : -1;                             /* (d ^ sm) - sm = pol * d */
    unsigned jb = (unsigned)(a0 >> 16); int32_t acc = 0;
    int32_t Up = ((a0 >> 8) & 255) * v[jb], x = a0;
    if (n3) {                                            /* WARHOG: in a loop of its own: a test inside the other loop cost 9 us a block more */
        Up = 4096 * (v[jb] - v[jb - 1]) + ((a0 >> 8) & 255) * (16 * (v[jb - 1] + v[jb + 1]) + 7 * v[jb]);
        for (unsigned p = 0; p < px; p++) {
            x += step;
            unsigned fl = (unsigned)(x >> 16);
            while (jb < fl) acc += v[jb++];
            const int32_t e = v[fl - 1], c = v[fl], g = v[fl + 1];
            int32_t U = 9984 * acc + 4096 * (c - e) + ((x >> 8) & 255) * (16 * (e + g) + 7 * c);
            int32_t r = (((U - Up) ^ sm) - sm) - bq; Up = U;
            r = r < lo ? lo : r; r = r > hi ? hi : r;
            o[p] = (uint8_t)(64 + ((K * r + (1 << 21)) >> 22));
        }
        return;
    }
    for (unsigned p = 0; p < px; p++) {
        x += step;
        unsigned fl = (unsigned)(x >> 16);
        while (jb < fl) acc += v[jb++];
        int32_t U = acc * 256 + ((x >> 8) & 255) * v[fl];
        int32_t r = (((U - Up) ^ sm) - sm) - bq; Up = U;
        r = r < lo ? lo : r; r = r > hi ? hi : r;
        o[p] = (uint8_t)(64 + ((K * r + (1 << 21)) >> 22));
    }
}
static int32_t vf_mean_z(const vf_t *s, int32_t b0, int32_t b1) {      /* Q4 mean of z over bins [b0, b1) */
    int32_t a = 0; for (int32_t b = b0; b < b1; b++) a += s->bins[b];
    return s->pol * a * 16 / (b1 - b0);
}


/* One block of n raw words (n multiple of B): gap_in = input samples missing
 * since the previous block (exact, from the engine), t0_us = time of sample 0.
 * Appends line records (VF_REC + px bytes each) to out; returns the number
 * of lines written. */
static unsigned DM_ATTR vf_lines(vf_t *s, unsigned nb, int64_t t0_16, uint8_t *out, unsigned max_lines, int64_t defer, uint32_t c1);
static unsigned DM_ATTR vf_block(vf_t *s, const uint32_t *w, unsigned n, uint32_t gap_in, int64_t t0_us, uint8_t *out, unsigned max_lines) {
    const unsigned nb = n / s->B;
    uint32_t c0 = DM_CYC();
    if (s->have_blk) s->blk0 += ((int64_t)s->prev_n + gap_in) * 65536 / s->B;
    else { s->blk0 = 0; s->have_blk = 1; }
    s->prev_n = n; s->blocks++; s->samples += n;
    if (s->rate_Bps) {
        s->bucket += (int32_t)(((uint64_t)(n + gap_in) * s->rate_Bps) / s->fin);
        if (s->bucket > 8192) s->bucket = 8192;
    }
    if (!s->locked && s->acq_wait) { s->acq_wait--; return 0; }   /* searching: try every 4th block only (CPU) */
    s->qs = vf_qshift(w, n);
    vf_disc(s, w, nb, s->bins);
    s->bins[nb] = s->bins[nb + 1] = 0;                   /* padding read by vf_slice at the block end (WARHOG: two) */
    uint32_t c1 = DM_CYC(); s->cyc_disc += c1 - c0;
    return vf_lines(s, nb, t0_us * 16, out, max_lines, 3 << 16, c1);
}

/* Line logic on the bins of one window (nb bins, bin 0 at s->blk0, t0_16 = its time in 1/16 us).  Lines whose
 * edge search would need bins beyond nb16 - defer are left for the next window (engine blocks: lost in the gap;
 * PARLIO windows: the next window starts with the tail of this one).  c1 = cycle stamp after the discriminator. */
static unsigned DM_ATTR vf_lines(vf_t *s, unsigned nb, int64_t t0_16, uint8_t *out, unsigned max_lines, int64_t defer, uint32_t c1) {
    const int64_t nb16 = (int64_t)nb << 16;
    unsigned nl = 0; uint32_t slice_cyc = 0;
    if (!s->locked) {
        int64_t f = vf_acquire(s, nb);
        if (f < 0) { s->acq_wait = 3; s->cyc_sync += DM_CYC() - c1; return 0; }
        s->pred = s->blk0 + f;
    
    }
    const unsigned nlines = s->std == 1 ? 625 : 525;
    const int64_t W = 3 << 16, T = s->T16;
    const int64_t act0 = (s->sel & VF_SEL_FULL) ? 0 : VF_ACT0[s->std], actL = (s->sel & VF_SEL_FULL) ? T : VF_ACTL[s->std];
    const int32_t t4 = (s->tip16 + s->blank16) / 8;      /* threshold half-way, z scaled by 4 */
    for (;;) {
        int64_t pl = s->pred - s->blk0;
        if (pl + defer >= nb16) break;                   /* edge search needs the next block / window */
        if (pl < -act0) {                                  /* line fell into the gap */
            s->pred += T; s->line_ctr++; s->lines++; s->prev_seen = 0;
            vf_count(s, nlines);
            s->since_vs++; continue;
        }
        int32_t re8 = 0, rlen = 0, pb = (int32_t)(pl >> 16);   /* first run >= 1.6 us (or open) starting inside +-W */
        int found = vf_run_in(s->bins, nb, s->pol, t4, pb - 3, pb + 4, 8, &re8, &rlen);
        if (found && (((int64_t)re8 << 8) < pl - W || ((int64_t)re8 << 8) > pl + W)) found = 0;
        /* line reference: flywheel + 1/4 of the measured edge error (PLL; noisy edges at low CNR) */
        int64_t emeas = found ? (int64_t)re8 << 8 : pl, e = pl + (emeas - pl) / 4;
        unsigned flags = s->std == 2 ? VF_F_NTSC : 0;
        if (found) {
            flags |= VF_F_SYNC; s->miss_run = 0; s->l_sync++;
            int64_t ea = s->blk0 + emeas, k = s->line_ctr - s->last_meas_line;
            if (s->last_meas != INT64_MIN && k >= 1 && k <= 8) {
                int64_t per = (int32_t)(ea - s->last_meas) / (int32_t)k, nom = VF_T16[s->std];   /* < 2^28: 32-bit division */
                s->T16 += (int32_t)((per - s->T16) / 16);
                if (s->T16 > nom + nom / 200) s->T16 = (int32_t)(nom + nom / 200);
                if (s->T16 < nom - nom / 200) s->T16 = (int32_t)(nom - nom / 200);
            }
            s->last_meas = ea; s->last_meas_line = s->line_ctr;
            int32_t len = rlen, eb = (int32_t)(e >> 16);
            if (len >= 17 && len <= 30 && eb + 5 >= 0 && eb + 46 <= (int32_t)nb) {   /* H sync: track tip/blank */
                s->tip16 += (vf_mean_z(s, eb + 5, eb + 18) - s->tip16) / 16;
                s->blank16 += (vf_mean_z(s, eb + 40, eb + 46) - s->blank16) / 16;
                if (s->blank16 - s->tip16 < 64) s->blank16 = s->tip16 + 64;
            }
        } else { s->l_fly++; s->miss_run++; }
        /* WARHOG: a lock on nothing.  When a source dies away the levels follow it down into the receiver's
         * noise, which then crosses the threshold on half the lines.  Each crossing passed for a pulse, so
         * miss_run never reached its limit: the flywheel ran on for good and took a field from the noise a few
         * times in five seconds.  One line in six of that noise has a pulse as long as an H sync, 3.4 to 6 us.
         * Nine in ten have one in the weakest picture that holds lock.  A line with one adds to the lock's
         * credit and a line without one takes from it, and a lock with none left is given up below. */
        if (found && rlen >= 17 && rlen <= 30) { if (s->h_credit < VF_H_CREDIT) s->h_credit++; }
        else if (s->h_credit) s->h_credit--;
        /* vertical sync: broad pulses (> 15 us) at the line start (h0) / half a line later (h1).
         * PAL: (E,B) = 313, (B,E) = 3, (B,B) after a seen line without broad pulse = 1.
         * NTSC: (E,B) = 266, (B,E) = 269, (B,B) after such a line = 4.  The first match of a field wins. */
        int h0 = vf_broad(s->bins, nb, s->pol, t4 / 4, (int32_t)(e >> 16));
        int h1 = vf_broad(s->bins, nb, s->pol, t4 / 4, (int32_t)((e + T / 2) >> 16));
        if (s->since_vs > 100 && (h0 > 0 || h1 > 0)) {
            unsigned ln = 0;
            if (h0 == 0 && h1 > 0) ln = s->std == 1 ? 313 : 266;
            else if (h0 > 0 && h1 == 0) ln = s->std == 1 ? 3 : 269;
            else if (h0 > 0 && h1 > 0 && s->prev_seen && !s->prev_broad) ln = s->std == 1 ? 1 : 4;
            /* Not interlaced (FPV_Intercept): a sync of the same field as the one before it, one to four fields
             * of 300 to 320 (PAL) or 250 to 270 (NTSC) lines later. Interlaced fields alternate, and two syncs
             * of one field are a whole frame of 625 or 525 lines apart, which no such field length divides. So
             * this never happens there. Three times running with the same field length sets vs_prog, and the line
             * count then follows that field; a sync of the other field ends it. */
            int take = 0;
            if (ln) {
                const int64_t d = s->line_ctr - s->vs_at;
                const int same = s->vs_ln && vf_field2(s->std, ln) == vf_field2(s->std, s->vs_ln);
                int32_t f = 0;
                if (same && d < 1400) {
                    const int32_t dd = (int32_t)d - ((int32_t)ln - (int32_t)s->vs_ln), lo = s->std == 1 ? 300 : 250;
                    for (int32_t k = 1; k <= 4 && !f; k++) if (dd % k == 0 && dd / k >= lo && dd / k <= lo + 20) f = dd / k;
                }
                if (f) {                                 /* three times running with the same length: a misread sync does not do it */
                    s->vs_pc = (unsigned)f == s->vs_pf ? s->vs_pc + 1 : 1; s->vs_pf = (unsigned)f;
                    if (s->vs_pc >= 3 && s->vlocked) { s->vs_prog = (unsigned)f; take = 1; }
                } else { if (s->vs_ln && !same) s->vs_prog = 0; s->vs_pc = 0; }
                s->vs_at = s->line_ctr; s->vs_ln = ln;
            }
            /* locked: a vertical sync that contradicts the line count must repeat (same offset) before it is taken */
            if (take) s->vs_bad = 0;
            else if (ln && s->vlocked && ln != s->lineno) {
                unsigned off = (ln + nlines - s->lineno) % nlines;
                if (s->vs_bad && off == s->vs_off) s->vs_bad = 0; else { s->vs_bad = 1; s->vs_off = off; ln = 0; }
            } else if (ln) s->vs_bad = 0;
            if (ln) {
                s->lineno = ln; s->vlocked = 1; s->since_vs = 0; s->vsyncs++; s->fieldcnt++; flags |= VF_F_VSYNC;
                if (s->vs_prog) s->vs_base = vf_field2(s->std, ln) ? (s->std == 1 ? 313u : 263u) : 1u;
            }
        }
        s->prev_seen = h0 >= 0 && h1 >= 0; s->prev_broad = h0 > 0 || h1 > 0;
        if (s->vlocked) {
            flags |= VF_F_VLOCK;
            if (vf_field2(s->std, s->lineno)) flags |= VF_F_FIELD2;
            if (vf_is_vbi(s->std, s->lineno)) flags |= VF_F_VBI;
        }
        if (s->sel & VF_SEL_FULL) flags |= VF_F_FULL;
        s->lines++;
        int64_t a0 = e + act0;
        if (a0 < (1 << 16) || a0 + actL > nb16) s->l_drop_cut++;   /* WARHOG: vf_slice reads the bin before */
        else if ((s->sel & VF_SEL_NOVBI) && (flags & VF_F_VBI)) s->l_vbi++;
        else if (s->rate_Bps && s->bucket < (int32_t)(VF_REC + s->px)) s->l_drop_rate++;
        else if (nl < max_lines) {
            uint32_t q0 = DM_CYC();
            if (s->rate_Bps) s->bucket -= (int32_t)(VF_REC + s->px);
            uint8_t *o = out + nl * (VF_REC + s->px);
            /* bins are 0.2 us: 1/16 us = 3.2 bins/65536 per Q16 unit -> multiply by round(3.2 * 2^16) / 2^32 */
            uint32_t t16 = (uint32_t)(t0_16 + ((e * 209715) >> 32));
            o[0] = (uint8_t)(s->vlocked ? s->lineno : 0); o[1] = (uint8_t)((s->vlocked ? s->lineno : 0) >> 8);
            o[2] = (uint8_t)flags; o[3] = s->fieldcnt;
            o[4] = (uint8_t)t16; o[5] = (uint8_t)(t16 >> 8); o[6] = (uint8_t)(t16 >> 16); o[7] = (uint8_t)(t16 >> 24);
            vf_slice(s, nb, a0, actL, o + VF_REC);
            nl++; s->l_out++;
            slice_cyc += DM_CYC() - q0;
        } else s->l_drop_rate++;
        s->pred = s->blk0 + e + T; s->line_ctr++;
        vf_count(s, nlines);
        s->since_vs++;
        if (s->miss_run > 48 || !s->h_credit) { s->locked = 0; s->vlocked = 0; s->relocks++; break; }
    }
    uint32_t c2 = DM_CYC();
    s->cyc_slice += slice_cyc; s->cyc_sync += (c2 - c1) - slice_cyc;

    return nl;
}
