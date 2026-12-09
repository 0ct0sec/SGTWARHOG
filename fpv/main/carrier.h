/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <math.h>
#include <stdint.h>

// Where a picture really is. The decoder takes frequency from the phase between every
// second sample, which cannot tell a frequency from one 10 MHz away: with the receiver
// 7 MHz above a transmitter, the picture reads as if it began on the receiver's own
// frequency. The phase between a sample and the next tells frequencies apart over the
// whole 20 MHz a capture holds.

// The sum of s[n+1] * conj(s[n]) over pairs of neighbouring raw samples, with s = I - jQ
// as the decoder takes a word: ten bits of I, then ten of Q. Room for 4,000 pairs.
typedef struct {
    int32_t re, im;
} fpv_turn_t;

static inline void fpv_turn_add(fpv_turn_t *sum, uint32_t word, uint32_t next) {
    const int32_t i0 = (int32_t)(word << 22) >> 22, q0 = (int32_t)(word << 12) >> 22;
    const int32_t i1 = (int32_t)(next << 22) >> 22, q1 = (int32_t)(next << 12) >> 22;
    sum->re += i1 * i0 + q1 * q0;
    sum->im += i1 * q0 - q1 * i0;
}

// The mean frequency of those samples from the receiver's own, in kHz: -10000 up to
// 10000 at 20 MS/s. 0 for no samples.
static inline int fpv_turn_khz(fpv_turn_t sum) {
    if (!sum.re && !sum.im) return 0;
    return (int)lroundf(atan2f((float)sum.im, (float)sum.re) * (20000.0f / 6.2831853f));
}
