/* Tape width: the tape strip's stereo stage (op1-stereo), after the strip on a track, on cores with stereo tape tracks
 * (op1_bus.h op1_tape_stereo). It makes a mono track stereo with Lauridsen's complementary comb:
 *   L = x + w d,  R = x - w d,  d = the track D samples ago
 * so (L + R) / 2 = x: the mono fold-down is the dry track, and the track's level stays where it was. w is the width
 * (word 7 OP1_TAPE_WIDTH, 0..127 to 0..0.75), D the time (word 7 OP1_TAPE_TIME: 1 .. 40 ms, 20 ms at 0).
 * Cost per running track and block: one 64-sample pass (a delay read, a delay write, one multiply, two saturated adds
 * a sample) and 4 KB of delay line, cleared once when the stage starts (ts_block starts one a block).
 * Glides: w moves to its target by at most TW_STEP a block (0 to full in 12 blocks, 17 ms), linear per sample. A new
 * time fades w to 0, moves D at rest (the side is silent there, so the jump is not heard) and fades back in. The stage
 * stops at w 0 with its target 0; the track is mono again from the next block.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifndef TW_DSP_H
#define TW_DSP_H
#include <stdint.h>
#include "../../op1_bus.h"

#define TW_LEN 2048                     /* the delay line, a power of two above the longest time + a block */
#define TW_WQ 193                       /* width step: 127 x 193 = 24511, 0.75 in Q15 */
#define TW_STEP 2048                    /* the width's glide a block (Q15) */
typedef struct {
    union { int16_t d[TW_LEN]; uint32_t d32[TW_LEN / 2]; };   /* d32: the start's clear, a word at a time */
    uint16_t wp;                        /* the next write: a multiple of 64, so a block's writes never wrap */
    uint16_t dl;                        /* the delay now (samples) */
    int16_t w;                          /* the width reached at the end of the last block (Q15) */
    uint8_t run;
} tw_state;

/* word 7's fields: the width to reach (Q15) and the time in samples. The time field holds the knob position (0..63)
 * with its top bit flipped, so a field of 0 (old rows, a fresh track) is the middle of the range: 20.6 ms */
static inline int32_t tw_width(uint16_t w7) { return (int32_t)((w7 & OP1_TAPE_WIDTH) >> OP1_TAPE_WIDTH_SH) * TW_WQ; }
static inline int32_t tw_pos(uint16_t w7) { return (int32_t)(((w7 & OP1_TAPE_TIME) >> OP1_TAPE_TIME_SH) ^ 32); }
static inline int32_t tw_delay(int32_t pos) { return 44 + 27 * pos; }   /* 1.0 .. 39.6 ms at 44.1 kHz */

static inline void tw_reset(tw_state *s) { s->run = 0; }
#if defined(__bfin__)                                     /* saturated 16-bit add / subtract, one instruction */
static inline int16_t tw_add(int16_t a, int16_t b) { return __builtin_bfin_add_fr1x16(a, b); }
static inline int16_t tw_sub(int16_t a, int16_t b) { return __builtin_bfin_sub_fr1x16(a, b); }
#else
static inline int16_t tw_sat(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
static inline int16_t tw_add(int16_t a, int16_t b) { return tw_sat((int32_t)a + b); }
static inline int16_t tw_sub(int16_t a, int16_t b) { return tw_sat((int32_t)a - b); }
#endif
/* n samples: the delayed ones from rd, the input written to wr (rd may read what this block wrote: delays under 64) */
static inline void tw_span(int16_t *x, int16_t *r, const int16_t *rd, int16_t *wr, int n, int32_t *wq, int32_t dw)
{
    int32_t q = *wq;
    for (int i = 0; i < n; i++) {
        q += dw;
        const int16_t xi = x[i], m = (int16_t)(((int32_t)rd[i] * (int16_t)(q >> 6)) >> 15);   /* 16 x 16 */
        wr[i] = xi;
        x[i] = tw_add(xi, m); r[i] = tw_sub(xi, m);
    }
    *wq = q;
}
/* one block: x in (the track) and out (L), r out (R). wt: the width to reach (0: off), dt: the delay to reach.
 * Returns 1 when it wrote L and R (the track is stereo this block), 0 when it left x alone (mono). */
static __attribute__((noinline)) int tw_block(tw_state *s, int16_t *x, int16_t *r, int32_t wt, int32_t dt)   /* -O2, not
                                                             * ts_block's -Os */
{
    if (!s->run) {
        if (!wt) return 0;
        for (int i = 0; i < TW_LEN / 2; i++) s->d32[i] = 0;   /* a start: the line from silence, the time at once */
        s->wp = 0; s->dl = (uint16_t)dt; s->w = 0; s->run = 1;
    }
    if (s->dl != dt && !s->w) s->dl = (uint16_t)dt;        /* a new time, at rest: move */
    if (!wt && !s->w) { s->run = 0; return 0; }
    const int32_t tgt = s->dl != dt ? 0 : wt, w0 = s->w;
    const int32_t w1 = tgt > w0 + TW_STEP ? w0 + TW_STEP : tgt < w0 - TW_STEP ? w0 - TW_STEP : tgt;
    int32_t wq = w0 << 6;                                  /* w0 + (w1 - w0) (i + 1) / 64, floored */
    const uint32_t wp = s->wp, rp = (wp - s->dl) & (TW_LEN - 1), n1 = TW_LEN - rp < 64 ? TW_LEN - rp : 64;
    tw_span(x, r, s->d + rp, s->d + wp, (int)n1, &wq, w1 - w0);   /* the read wraps at most once */
    if (n1 < 64) tw_span(x + n1, r + n1, s->d, s->d + wp + n1, (int)(64 - n1), &wq, w1 - w0);
    s->wp = (uint16_t)((wp + 64) & (TW_LEN - 1)); s->w = (int16_t)w1;
    return 1;
}
#endif
