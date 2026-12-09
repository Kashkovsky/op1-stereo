/* The new plate's block kernels in C: the build for every target but the Blackfin, and the reference kern_check.py
 * holds newplate_kern.S to on bcore (compiled there with -DNP_KERN_REF, the names np_ref_*). Each is the assembly's
 * arithmetic step for step: 16-bit halves sign-extended, "sat16" where the assembly saturates (a (S) shift or an (IS)
 * extract), 32-bit wrap where it adds without saturation, the multiply-accumulates in 64 bits (40-bit accumulators
 * that never saturate here). Pointers marked "down" walk down from the one given (W[P--]).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "newplate_dsp.h"
#if !defined(__bfin__) || defined(NP_KERN_REF)
#ifdef NP_KERN_REF
#define K(name) np_ref_##name
#else
#define K(name) np_##name
#endif

static inline int32_t sat16(int64_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : (int32_t)x; }
static inline int32_t add32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
static inline int32_t lo16(int32_t x) { return (int16_t)(uint16_t)(uint32_t)x; }
/* the two-tap interpolation of the modulated reads: frac's bits 1..15 weigh b, the rest (1..0x8000, unsigned) a */
static inline int32_t lerp2(int32_t a, int32_t b, uint32_t frac)
{
    const int32_t f = (int32_t)((frac & 0xffff) >> 1), w = 0x8000 - f;
    return sat16(((int64_t)a * w + (int64_t)b * f) >> 15);
}

/* allpass, coefficient g: in down, out down, acc up (in place: the input, then the allpass's output) */
void K(allpass)(const int16_t *in, int16_t *out, int32_t *acc, int n, int g)
{
    const int32_t gg = lo16(g);
    for (int k = 0; k < n; k++) {
        const int32_t x = in[-k];
        const int32_t v = sat16(add32((x * gg) >> 15, acc[k]));
        out[-k] = (int16_t)v;
        acc[k] = add32(x, -((v * gg) >> 15));
    }
}

/* seven taps (each read down) at 1229 / 1024 with the signs + + - + - - -, saturated, mixed with io (up) by
 * mix's halves (low: the dry's gain, high: the wet's) */
void K(tap_mix)(const int16_t *const *taps, int16_t *io, int n, uint32_t mix)
{
    static const int sign[7] = { 1, 1, -1, 1, -1, -1, -1 };
    const int32_t dry = lo16((int32_t)mix), wet = lo16((int32_t)(mix >> 16));
    for (int k = 0; k < n; k++) {
        int64_t a = 0;
        for (int j = 0; j < 7; j++) a += (int64_t)sign[j] * taps[j][-k] * 0x4cd;
        const int32_t w = sat16(a >> 10);
        io[k] = (int16_t)sat16(((int64_t)io[k] * dry + (int64_t)w * wet) >> 15);
    }
}

/* the modulated allpass (coefficient -0.7): the line read between a and b (down) at frac, frac += step a sample;
 * out down, acc up in place */
void K(mod_allpass)(const int16_t *a, const int16_t *b, int16_t *out, int32_t *acc, int n, uint32_t frac, int step)
{
    for (int k = 0; k < n; k++) {
        const int32_t d = lerp2(a[-k], b[-k], frac);
        const int32_t v = sat16(add32((d * -22938) >> 15, acc[k]));
        out[-k] = (int16_t)v;
        acc[k] = add32(d, -((v * -22938) >> 15));
        frac += (uint32_t)step;
    }
}

/* a modulated read: a and b down, out down (dir 0) or up */
void K(lerp)(const int16_t *a, const int16_t *b, int16_t *out, int n, uint32_t frac, int step, int dir)
{
    for (int k = 0; k < n; k++) {
        const int32_t v = lerp2(a[-k], b[-k], frac);
        if (dir) out[k] = (int16_t)v;
        else out[-k] = (int16_t)v;
        frac += (uint32_t)step;
    }
}

/* 64 samples of a modulated read with no wrap: sample k between src[e] and src[e + 1], e = (pos_k >> 16) -
 * (pos >> 16) - k, pos_k = pos + k step; out down (dir 0) or up */
void K(lerp_fast)(const int16_t *src, int16_t *out, int pos, int step, int dir)
{
    const int32_t d0 = pos >> 16;
    uint32_t p = (uint32_t)pos;
    for (int k = 0; k < 64; k++) {
        const int32_t e = ((int32_t)p >> 16) - d0 - k;
        const int32_t v = lerp2(src[e], src[e + 1], p);
        if (dir) out[k] = (int16_t)v;
        else out[-k] = (int16_t)v;
        p += (uint32_t)step;
    }
}

/* a damped delay's write: dst (down) gets acc saturated, acc (up) the low-pass of src (down): lp = src c + lp (1 - c);
 * -> the low-pass's state */
int K(lowpass_write)(const int16_t *src, int16_t *dst, int32_t *acc, int n, int lp, int c)
{
    const int32_t cc = lo16(c), cs = lo16(0x8000 - c);
    for (int k = 0; k < n; k++) {
        dst[-k] = (int16_t)sat16(acc[k]);
        lp = sat16(((int64_t)lo16(lp) * cs + (int64_t)src[-k] * cc) >> 15);
        acc[k] = lp;
    }
    return lp;
}

/* the half allpass: w1 (down) = sat(src / 2 + acc), w2 (down) = sat(src - w1 / 2); src down, acc up (read only) */
void K(allpass_half)(const int16_t *src, int16_t *w1, int16_t *w2, const int32_t *acc, int n)
{
    for (int k = 0; k < n; k++) {
        const int32_t x = src[-k];
        const int32_t v = sat16(add32(x >> 1, acc[k]));
        w1[-k] = (int16_t)v;
        w2[-k] = (int16_t)sat16(x - (v >> 1));
    }
}

/* the pre-delay's input (in up, with in2 the mean of the two, halved) into dst (down); acc (up) the low-pass of src
 * (down), coefficient c; -> (the input's peak << 16) | the low-pass's state */
uint32_t K(input_lowpass)(const int16_t *in, const int16_t *in2, int16_t *dst, const int16_t *src, int32_t *acc, int n,
                          int lp, int c)
{
    const int32_t cc = lo16(c), cs = lo16(0x8000 - c);
    int32_t peak = 0;
    for (int k = 0; k < n; k++) {
        const int32_t x = in2 ? ((in[k] + in2[k]) >> 1) >> 1 : in[k] >> 1;
        dst[-k] = (int16_t)x;
        const int32_t ax = x < 0 ? -x : x;
        if (ax > peak) peak = ax;
        lp = sat16(((int64_t)lo16(lp) * cs + (int64_t)src[-k] * cc) >> 15);
        acc[k] = lp;
    }
    return (uint32_t)peak << 16 | ((uint32_t)lp & 0xffff);
}

/* dst[k] = s[k] x g + a[k], 64 samples, all up */
void K(scale_add)(const int32_t *a, const int16_t *s, int32_t *dst, int g)
{
    const int32_t gg = lo16(g);
    for (int k = 0; k < 64; k++) dst[k] = add32((s[k] * gg) >> 15, a[k]);
}
#endif
