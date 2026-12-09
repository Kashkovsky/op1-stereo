/* Channel strip DSP: HPF, LPF, one EQ band, drive and level on R246's 64-sample bus block at 44.1 kHz.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 *
 * Integers only, no division, no libc. Our own code; the filters are the textbook trapezoidal state-variable filter
 * (Zavalishin's TPT SVF in the form Cytomic publishes: v3 = v0 - ic2, v1 = a1 ic1 + a2 v3, v2 = ic2 + g v1,
 * ic1 = 2 v1 - ic1, ic2 = 2 v2 - ic2; a1 = 1 / (1 + g (g + k)), a2 = g a1), chosen because it stays put when its
 * coefficients move every few samples (LFO modulation) and places a 20 Hz pole with 32-bit state.
 *   HPF  k = sqrt 2, y = v0 - k v1 - v2        LPF  k = sqrt 2, y = v2
 *   EQ   k = 1 / (Q A), y = v0 + k (A^2 - 1) v1 = v0 + (1 / Q)(A - 1 / A) v1   (A = 10^(dB / 40); 0 dB: y = v0)
 * Order: HPF, LPF, EQ in one pass per sample (Q8 above the 16-bit bus in between, one rounding at the end), then DRIVE
 * and LEVEL.
 *
 * Controls: seven words P 0..32767 (cs_tables.h has the laws). cs_block takes the words to reach (knob + LFO, clamped);
 * each moves to its target by a quarter of the way a block (a step under 4 lands). The coefficients are worked out
 * once a block, for the words at its end, and only when they moved: HPF and LPF straight from tables of a1, a2 and g
 * (no division), the EQ band with one seeded reciprocal; inside the block the filters glide to them in four steps of
 * 16 samples and the EQ's output mix per sample, so a knob turn or a fast LFO never steps. A stage at its neutral word
 * costs nothing: HPF at 0, LPF at 32767, EQ at 0 dB, DRIVE at 0, LEVEL at 0 dB, and with every stage neutral (or the
 * strip off) the block is not touched. A filter or the drive that starts or stops fades in or out over one block (its
 * state starts at rest); the EQ and level are exactly the input at neutral, so they need no fade. ON / OFF fades the
 * whole strip over one block (then the stages don't fade on their own).
 *
 * Fixed point: cs_mul(a, b) = floor(a b / 2^31) (the Blackfin's 32 x 32 fractional multiply; the host computes it in
 * 64 bits) and cs_dot2 (two products in one accumulator pair, as cs_chain.S's dual MACs); the sample loop is Blackfin
 * assembly (cs_chain.S), cs_chain_c is its C reference, bit for bit (harness/strip_check.py on bcore). a1, a2 Q31,
 * g in a per-filter format (HP and LP Q28 against 8 v1, so g reaches 6.8 at 20 kHz with Q31's step and a 20 Hz corner
 * parks within a few LSBs of its input; EQ Q30), table g and k Q27, the output mix k Q28 against 8 v1 (HPF) or
 * k (A^2 - 1) Q27 (EQ). |v1| < 2^28 for 8 v1: the HP / LP's v1 stays near the input's 2^23. Signal Q8 above the int16 bus: full scale 2^23; the EQ's v1 reaches Q A x the input (19 x at Q 8, +15 dB),
 * 2^27.3, inside the multiply's operand bounds.
 */
#ifndef CS_DSP_H
#define CS_DSP_H
#include <stdint.h>
#include "cs_tables.h"

enum { CS_HPF, CS_LPF, CS_FREQ, CS_GAIN, CS_Q, CS_DRIVE, CS_LEVEL, CS_NP };
#define CS_N 64
#define CS_SEG 32
#define CS_SH 8
/* the neutral words; the defaults (FREQ 1 kHz, Q 0.707) are neutral too because GAIN is 0 dB */
#define CS_P_HPF_OFF 0
#define CS_P_LPF_OFF 32767
#define CS_P_MID 16384
#define CS_P_FREQ_DEF 17920                                   /* 1.0 kHz, on a table entry */
#define CS_P_Q_DEF 8576                                       /* Q 0.71, on a table entry */
static const uint16_t cs_defaults[CS_NP] = { 0, 32767, CS_P_FREQ_DEF, CS_P_MID, CS_P_Q_DEF, 0, CS_P_MID };

#if defined(__bfin__)
static inline int32_t cs_mul(int32_t a, int32_t b) { return __builtin_bfin_mult_fr1x32x32(a, b); }
#else
static inline int32_t cs_mul(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 31); }
#endif
/* table value at word p: linear between the entries (the step's fraction through the multiply: no overflow on the
 * steep end of the LPF's tan) */
static inline __attribute__((always_inline)) int32_t cs_lerp_s(const int32_t *t, int32_t p, int stride)
{
    const int32_t i = (p >> 7) * stride, f = p & 127;
    return f ? t[i] + cs_mul(t[i + stride] - t[i], f << 24) : t[i];
}
#define cs_lerp(t, p) cs_lerp_s((t), (p), 1)
/* 2^55 / d (a1 in Q31) for d in Q24, 1 <= d < 128: normalise, seed, two Newton steps */
static inline __attribute__((always_inline)) int32_t cs_recip(int32_t d)
{
    int s = 0;
    while (d < 0x40000000) { d <<= 1; s++; }              /* s <= 6 */
    int32_t r = cs_rcp[(d - 0x40000000) >> 24];
    for (int k = 0; k < 2; k++) {
        int32_t e = cs_mul(d, r);                          /* ~2^30 */
        r = (int32_t)((uint32_t)cs_mul(r, (int32_t)(0x80000000u - (uint32_t)e)) << 1);
        if (r < 0) r = 0x7FFFFFFF;
    }
    return r >> (6 - s);
}

/* a1 ic1 + a2 v3 as the Blackfin's dual MAC does it in one accumulator pair (cs_chain.S): the low x low products summed
 * and shifted down 16, the four cross products (signed x unsigned) added, >>> 15, plus the high x high products
 * doubled (fractional), saturated to 32 bits. Within a few units of floor((a b + c d) / 2^31); exact as specified. */
static inline int32_t cs_dot2(int32_t a, int32_t b, int32_t c, int32_t d)
{
    const uint32_t al = (uint16_t)a, bl = (uint16_t)b, cl = (uint16_t)c, dl = (uint16_t)d;
    const int32_t ah = a >> 16, bh = b >> 16, ch = c >> 16, dh = d >> 16;
    int64_t a1 = (int64_t)(((uint64_t)al * bl + (uint64_t)cl * dl) >> 16);
    a1 += (int64_t)ah * bl + (int64_t)ch * dl + (int64_t)bh * al + (int64_t)dh * cl;
    a1 >>= 15;
    const int64_t r = 2 * ((int64_t)ah * bh + (int64_t)ch * dh) + a1;
    return r > 0x7FFFFFFF ? 0x7FFFFFFF : r < -0x7FFFFFFF - 1 ? -0x7FFFFFFF - 1 : (int32_t)r;
}

/* one filter of the chain (cs_chain.S reads it by these offsets) */
typedef struct { int32_t a1, a2, gq, m, dm, ic1, ic2, w, dw, da1, da2, dgq; } cs_stage;   /* 48 bytes */
enum { CS_F_HP = 1, CS_F_LP = 2, CS_F_EQ = 4, CS_F_FADE = 8 };
#define CS_K2_Q28 379625062                                /* sqrt 2, against 8 v1 */

/* the int16 the chain writes back: v << 8 saturated to 32 bits, then its high half rounded (half up) and saturated:
 * sat16((v + 128) >> 8) wherever v << 8 fits (the asm's (S) shift and (RND) extraction) */
static inline int16_t cs_out16(int32_t y)
{
    const int64_t w = (int64_t)y * 256;
    const int32_t v = w > 0x7FFFFFFF ? 0x7FFFFFFF : w < -0x7FFFFFFF - 1 ? -0x7FFFFFFF - 1 : (int32_t)w;
    const int32_t r = (int32_t)(((int64_t)v + 0x8000) >> 16);
    return (int16_t)(r > 32767 ? 32767 : r);
}
/* n samples through the stages in mask (HP, LP, EQ in that order), in place on 16 bits: the C reference of cs_chain.S,
 * bit for bit */
static __attribute__((unused)) void cs_chain_c(int16_t *x, int n, cs_stage *st, int mask)
{
    if (!(mask & (CS_F_HP | CS_F_LP))) mask &= ~CS_F_FADE;
    for (int i = 0; i < n; i++) {
        if (!(i % (n / 4)))                                /* a quarter: the glide's step */
            for (int f = 0; f < 3; f++)
                if (mask & (1 << f)) { st[f].a1 += st[f].da1; st[f].a2 += st[f].da2; st[f].gq += st[f].dgq; }
        int32_t v = x[i] * 256;
        for (int f = 0; f < 3; f++) {
            if (!(mask & (1 << f))) continue;
            cs_stage *s = &st[f];
            const int32_t v3 = v - s->ic2, v1 = cs_dot2(s->a1, s->ic1, s->a2, v3), v8 = (int32_t)((uint32_t)v1 << 3),
                          gv = cs_mul(f < 2 ? v8 : v1, s->gq);   /* v8: the asm's shift (wraps alike) */
            const int32_t v2 = s->ic2 + (f == 2 ? gv * 2 : gv);   /* HP, LP: g Q28 against 8 v1, Q31's step */
            s->ic1 = 2 * v1 - s->ic1; s->ic2 = 2 * v2 - s->ic2;
            int32_t y;
            if (f == 0) y = v - (cs_mul(v8, s->m) + v2);
            else if (f == 1) y = v2;
            else { s->m += s->dm; y = v + cs_mul(v1, s->m) * 16; }
            if ((mask & CS_F_FADE) && f < 2) { s->w += s->dw; y = v + cs_mul(y - v, s->w); }
            v = y;
        }
        x[i] = cs_out16(v);
    }
}
#if defined(__bfin__) && !defined(CS_C_KERNEL)
void cs_chain_asm(int16_t *x, int n, cs_stage *st, int mask);
#define cs_chain cs_chain_asm
#else
#define cs_chain cs_chain_c
#endif

#ifndef CS_NOINLINE
#define CS_NOINLINE __attribute__((noinline))
#endif
/* the per-block control code is small rather than fast (it runs once a block, its cache lines cost more than its
 * instructions: harness/strip_check.py's cold cycles) */
#if defined(__bfin__)
#define CS_SMALL __attribute__((noinline, optimize("Os", "no-tree-loop-distribute-patterns")))
#else
#define CS_SMALL CS_NOINLINE
#endif
/* filter f's coefficients (a1, a2, gq, m) at words pa (pb, pc: the EQ's GAIN and Q) */
static inline __attribute__((always_inline)) void cs_coef(int32_t *c, int f, int32_t pa, int32_t pb, int32_t pc)
{
    if (f < 2) {
        const int32_t *t = f ? cs_lp_c : cs_hp_c;
        c[0] = cs_lerp_s(t, pa, 3); c[1] = cs_lerp_s(t + 1, pa, 3); c[2] = cs_lerp_s(t + 2, pa, 3);
        c[3] = f ? 0 : CS_K2_Q28;
        return;
    }
    const int32_t kq = cs_lerp(cs_kq, pc), g = cs_lerp(cs_g_eq, pa), k = cs_mul(kq, cs_lerp_s(cs_eq_ga, pb, 2)) * 16;
    int32_t a1 = cs_recip((1 << 24) + cs_mul(g, g + k) * 2);   /* 1 / (1 + g (g + k)), Q24 in */
    if (a1 < 0) a1 = 0x7FFFFFFF;
    c[0] = a1;
    c[1] = cs_mul(a1, g * 8) * 2;                          /* a2 = a1 g < 0.5: g in Q30 (it passes 1 above 11,025 Hz,
                                                              so g x 16 in Q31 would wrap), the product doubled */
    c[2] = g * 8;                                          /* Q30 */
    c[3] = cs_mul(kq, cs_lerp_s(cs_eq_ga + 1, pb, 2)) * 16;   /* Q27, |m| < 6.5 */
}

typedef struct {
    uint16_t sp[CS_NP];                 /* the words the strip has reached */
    uint16_t cw[3][3];                  /* the words of each filter's target coefficients (cache) */
    uint16_t wd, wl;                    /* the DRIVE and LEVEL words of dgt / dct / lvt (cache) */
    uint8_t live[5];                    /* HPF, LPF, EQ, DRIVE, LEVEL run */
    uint8_t on, run, valid, rr;         /* ON, the strip ran last block, sp valid, the next filter to update */
    uint8_t left[3];                    /* each filter's glide: blocks left (2, 1) */
    uint8_t steady, cmask, cpost;       /* running with its stages as they are: the chain mask and post (cs_block) */
    uint8_t fadein;                     /* the next common block fades the strip in */
    uint8_t tick, pend;                 /* common blocks: filters / post in turn; a turn still owed after the words stop */
    uint8_t eqhalf;                     /* the EQ's new targets are half made (cs_target_eq1 / eq2): eqs */
    uint8_t hold;                       /* the caller's: no coefficient turn this common block (owed, pend) */
    int32_t eqs[5];
    cs_stage st[3];
    int32_t tc[3][4];                   /* each filter's target coefficients (a1, a2, gq, m) */
    int32_t dg, dc0, lv;                /* drive pre-gain Q9, compensation Q14, level Q13 reached */
    int32_t dgt, dct, lvt;              /* ... and their table values at wd / wl */
} cs_state;

static void cs_reset(cs_state *s)
{
    uint8_t *b = (uint8_t *)s;
    for (unsigned i = 0; i < sizeof *s; i++) b[i] = 0;
}
static inline int cs_neutral(int k, int32_t p)
{
    return k == CS_HPF ? p <= 0 : k == CS_LPF ? p >= 32767 : k == CS_GAIN || k == CS_LEVEL ? p == CS_P_MID : k == CS_DRIVE ? p <= 0 : 1;
}
static inline int32_t cs_clampw(int32_t v) { return v < 0 ? 0 : v > 32767 ? 32767 : v; }
static inline int16_t cs_sat16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static CS_NOINLINE void cs_fade(int16_t *y, const int16_t *dry, int dir)
{
    for (int i = 0; i < CS_N; i++) {
        const int32_t w = dir ? i + 1 : CS_N - 1 - i;        /* of 64 */
        y[i] = (int16_t)(dry[i] + (((int32_t)y[i] - dry[i]) * w >> 6));
    }
}
/* the drive's curve on |z| (Q15 full scale): the identity to half scale, then a cubic with slope 1 at the knee that
 * flattens out at 1.25 x full scale: y = 0.5 + 0.5 (s - s^3 / 6.75), s = 2 (u - 0.5) up to 1.5 (gen_tables.py knee) */
static inline int32_t cs_knee(int32_t a)
{
    if (a <= 16384) return a;
    if (a >= 40960) return 32767;
    const uint32_t h = (uint32_t)(a - 16384), h2 = (h * h) >> 15, h3 = (h2 * h) >> 15;   /* h = s / 2 */
    return 16384 + (int32_t)((2 * h - ((h3 * 38836u) >> 15)) >> 1);                       /* 38836 = 8 / 6.75 Q15 */
}
/* the post stage over n samples, r = { g, dg, c, dc }: mode 1 the drive (g += dg, c += dc a sample; y = sat16(sign(z)
 * (knee(|z|) c >> 14)), z = x g >> 9 (g Q9, < 2^15); c is the compensation times the level), mode 2 the level alone (c += dc;
 * y = sat16(x c >> 13)); g and c written back. The C reference of cs_chain.S's cs_post_asm, bit for bit. */
static __attribute__((unused)) void cs_post_c(int16_t *x, int n, int32_t *r, int mode)
{
    int32_t g = r[0], c = r[2];
    for (int i = 0; i < n; i++) {
        c += r[3];
        if (mode == 1) {
            g += r[1];
            const int32_t z = (x[i] * g) >> 9, t = (int32_t)(((uint32_t)cs_knee(z < 0 ? -z : z) * (uint32_t)c) >> 14);
            x[i] = cs_sat16(z < 0 ? -t : t);
        } else x[i] = cs_sat16((x[i] * c) >> 13);
    }
    r[0] = g; r[2] = c;
}
#if defined(__bfin__) && !defined(CS_C_KERNEL)
void cs_post_asm(int16_t *x, int n, int32_t *r, int mode);
#define cs_post_run cs_post_asm
#else
#define cs_post_run cs_post_c
#endif
/* DRIVE (when on) then LEVEL, each gain gliding over the block to its table value. With both, the level folds into
 * the drive's compensation (one multiply, one saturation). */
/* the drive's and the level's table values at their words (when they moved) */
static CS_SMALL int cs_post_targets(cs_state *s)
{
    int r = 0;
    if (s->wl != s->sp[CS_LEVEL]) { s->wl = s->sp[CS_LEVEL]; s->lvt = cs_lerp(cs_lvl, s->wl); r = 1; }
    if (s->wd != s->sp[CS_DRIVE]) { s->wd = s->sp[CS_DRIVE]; s->dgt = cs_lerp(cs_drv_g, s->wd); s->dct = cs_lerp(cs_drv_c, s->wd); r = 1; }
    return r;
}
static CS_SMALL void cs_post(cs_state *s, int16_t *x, int drive, int level)
{
    int32_t r[4];
    if (!drive) {                                          /* level alone */
        r[2] = s->lv; r[3] = ((s->lvt - s->lv) * 4) >> 8;  /* per sample: 1/64 of the way */
        cs_post_run(x, CS_N, r, 2);
        s->lv = s->lvt;
        return;
    }
    const int32_t c1 = level ? (s->dct * s->lvt) >> 13 : s->dct;   /* Q14 x level, < 2^16 */
    r[0] = s->dg; r[1] = ((s->dgt - s->dg) * 4) >> 8;
    r[2] = level ? (s->dc0 * s->lv) >> 13 : s->dc0; r[3] = ((c1 - r[2]) * 4) >> 8;
    cs_post_run(x, CS_N, r, 1);
    s->dg = s->dgt; s->dc0 = s->dct;
    if (level) s->lv = s->lvt;
}
/* the words filter f's coefficients follow (HPF never below its lowest corner while fading, LPF never at off) */
static inline __attribute__((always_inline)) void cs_fwords(const cs_state *s, int f, int32_t *w)
{
    w[0] = s->sp[f == 0 ? CS_HPF : f == 1 ? CS_LPF : CS_FREQ]; w[1] = f == 2 ? s->sp[CS_GAIN] : 0; w[2] = f == 2 ? s->sp[CS_Q] : 0;
    if (f == 0 && w[0] < 1) w[0] = 1;
    if (f == 1 && w[0] > 32766) w[0] = 32766;
}
/* new target coefficients for filter f at its words, reached in two blocks (eight quarters: cs_chain steps the
 * glide); start: at once (the EQ's mix from 0, over the two blocks) */
static inline __attribute__((always_inline)) void cs_target(cs_state *s, int f, int start)
{
    int32_t w[3];
    cs_fwords(s, f, w);
    s->cw[f][0] = (uint16_t)w[0]; s->cw[f][1] = (uint16_t)w[1]; s->cw[f][2] = (uint16_t)w[2];
    int32_t *t = s->tc[f];
    cs_coef(t, f, w[0], w[1], w[2]);
    cs_stage *g = &s->st[f];
    if (start) {
        g->a1 = t[0]; g->a2 = t[1]; g->gq = t[2]; g->m = f == 2 ? 0 : t[3];
        g->ic1 = g->ic2 = 0;
        g->da1 = g->da2 = g->dgq = 0;
        g->dm = f == 2 ? t[3] >> 7 : 0;                    /* the EQ comes in from 0 dB over two blocks */
        s->left[f] = f == 2 ? 2 : 0;
        if (start == 2) { g->m = t[3]; g->dm = 0; s->left[f] = 0; }   /* the strip fades in: no glide of its own */
       
        if (f == 2) s->eqhalf = 0;
        return;
    }
    g->da1 = (t[0] - g->a1) >> 3; g->da2 = (t[1] - g->a2) >> 3; g->dgq = (t[2] - g->gq) >> 3;
    g->dm = f == 2 ? (t[3] - g->m) >> 7 : 0;               /* per sample over the two blocks */
    s->left[f] = 2;
    if (f == 2) s->eqhalf = 0;
}

/* one block in place. tgt: the seven words to reach (knob + modulation, 0..32767); on: the strip's ON switch.
 * Returns 1 if the block was processed (0: untouched, nothing to do).
 * Coefficients: a filter whose words moved gets new targets, at most one filter a block (in turn), and glides to
 * them over two blocks in steps of 16 samples; a starting filter gets them at once. When the strip starts (after a
 * rest, or ON), the first block only sets up the coefficients and leaves the bus alone; the next one fades in. */
static CS_SMALL int cs_block_full(cs_state *s, int16_t *bus, const uint16_t *tgt, int on);
static int16_t cs_orig[CS_N], cs_dry[CS_N];                /* dry copies, only on fade blocks */
/* copy the bus to a dry buffer: a read of each of its cache lines first, so the stores hit (no write allocation) */
static CS_SMALL void cs_keep(int16_t *d, const int16_t *x)
{
    volatile int16_t sink = 0;
    for (int i = 0; i < CS_N; i += 16) sink += d[i];
    (void)sink;
    for (int i = 0; i < CS_N; i++) d[i] = x[i];
}
/* the filter whose words moved gets new targets (one a block, in turn) */
/* cs_target(s, f, 0) for the HPF / LPF (tables only) and the EQ (one reciprocal), each as small as it goes: the same
 * numbers (cs_dsp_test compares them) */
static CS_SMALL void cs_target_lin(cs_state *s, int f)
{
    int32_t p = s->sp[f ? CS_LPF : CS_HPF];
    if (p < 1) p = 1;
    if (p > 32766) p = 32766;
    s->cw[f][0] = (uint16_t)p;
    const int32_t *t = (f ? cs_lp_c : cs_hp_c) + (p >> 7) * 3, fr = (p & 127) << 24;
    cs_stage *g = &s->st[f];
    int32_t *c = s->tc[f], *a = &g->a1, *d = &g->da1;
    for (int k = 0; k < 3; k++) {
        c[k] = t[k] + cs_mul(t[k + 3] - t[k], fr);
        d[k] = (c[k] - a[k]) >> 3;
    }
    s->left[f] = 2;
}
/* the EQ in two turns (each block does one filter turn at most): first the tables (g, k, the mix), then the
 * reciprocal and the glide */
/* the EQ's coefficient maths in two halves (cs_chain.S has them in assembly; these are the C references, bit for
 * bit): eq1 from the words w = { FREQ, GAIN, Q } to { d (Q24, a1 = 1 / d), gq (Q30), m (Q27) } in two halves (the
 * first leaves kq and g in out[3], out[4]); eq2 from d and gq to { a1, a2 } (Q31; a2 = 2 cs_mul(a1, gq): g passes 1 above
 * 11,025 Hz, fs / 4, so a Q31 g would wrap and a2 turn negative, the filter blowing up to the rails). Two turns */
static const int32_t *const cs_eq_tabs[3] = { cs_kq, cs_g_eq, cs_eq_ga };
static __attribute__((unused)) void cs_eq1_c(int32_t *out, const int32_t *w, const int32_t *const *tab, int half)
{
    if (!half) { out[3] = cs_lerp(tab[0], w[2]); out[4] = cs_lerp(tab[1], w[0]); return; }   /* kq, g */
    const int32_t kq = out[3], g = out[4], k = cs_mul(kq, cs_lerp_s(tab[2], w[1], 2)) * 16;
    out[0] = (1 << 24) + cs_mul(g, g + k) * 2;
    out[1] = g * 8;
    out[2] = cs_mul(kq, cs_lerp_s(tab[2] + 1, w[1], 2)) * 16;
}
static __attribute__((unused)) void cs_eq2_c(int32_t *out, int32_t d, int32_t gq, const int32_t *rcp)
{
    int s = 0;
    while (d < 0x40000000) { d <<= 1; s++; }
    int32_t r = rcp[(d - 0x40000000) >> 24];
    for (int k = 0; k < 2; k++) {
        const int32_t e = cs_mul(d, r);
        r = (int32_t)((uint32_t)cs_mul(r, (int32_t)(0x80000000u - (uint32_t)e)) << 1);
        if (r < 0) r = 0x7FFFFFFF;
    }
    out[0] = r >> (6 - s);
    out[1] = cs_mul(out[0], gq) * 2;                        /* gq Q30 (g up to 1.15 at 12 kHz: 2 gq would wrap) */
}
#if defined(__bfin__) && !defined(CS_C_KERNEL)
void cs_eq1_asm(int32_t *out, const int32_t *w, const int32_t *const *tab, int half);
void cs_eq2_asm(int32_t *out, int32_t d, int32_t gq, const int32_t *rcp);
#define cs_eq1 cs_eq1_asm
#define cs_eq2 cs_eq2_asm
#else
#define cs_eq1 cs_eq1_c
#define cs_eq2 cs_eq2_c
#endif
static CS_SMALL void cs_target_eq1(cs_state *s)
{
    int32_t w[3];
    cs_fwords(s, 2, w);
    s->cw[2][0] = (uint16_t)w[0]; s->cw[2][1] = (uint16_t)w[1]; s->cw[2][2] = (uint16_t)w[2];
    cs_eq1(s->eqs, w, cs_eq_tabs, 0);                      /* kq, g */
    cs_eq1(s->eqs, w, cs_eq_tabs, 1);                      /* d (a1 = 1 / d in the second turn), gq, m */
    s->eqhalf = 1;
}
static CS_SMALL void cs_target_eq2(cs_state *s)
{
    int32_t *t = s->tc[2];
    cs_eq2(t, s->eqs[0], s->eqs[1], cs_rcp);               /* a1, a2 = a1 g */
    t[2] = s->eqs[1]; t[3] = s->eqs[2];
    cs_stage *g = &s->st[2];
    g->da1 = (t[0] - g->a1) >> 3; g->da2 = (t[1] - g->a2) >> 3; g->dgq = (t[2] - g->gq) >> 3;
    g->dm = (t[3] - g->m) >> 7;
    s->left[2] = 2;
    s->eqhalf = 0;
}
static CS_SMALL int cs_retarget(cs_state *s, const uint8_t *live)
{
    if (s->eqhalf) { cs_target_eq2(s); return 2; }
    for (int k = 0; k < 3; k++) {
        const int f = s->rr + k < 3 ? s->rr + k : s->rr + k - 3;
        if (!live[f]) continue;
        int32_t w[3];
        cs_fwords(s, f, w);
        if (s->cw[f][0] != w[0] || s->cw[f][1] != w[1] || s->cw[f][2] != w[2]) {
            if (f == 2) cs_target_eq1(s); else cs_target_lin(s, f);
            s->rr = (uint8_t)(f + 1 == 3 ? 0 : f + 1);
            return f;
        }
    }
    return -1;
}
/* glides: eight steps of an eighth over two blocks (cs_chain, at its quarters), then exactly the targets; the EQ's mix
 * ramps per sample over the same two blocks */
static CS_SMALL void cs_land(cs_state *s)
{
    for (int f = 0; f < 3; f++)
        if (s->left[f] && !--s->left[f]) {                 /* the glide's second block: exactly on the targets */
            cs_stage *g = &s->st[f];
            g->a1 = s->tc[f][0]; g->a2 = s->tc[f][1]; g->gq = s->tc[f][2]; g->m = s->tc[f][3];
            g->da1 = g->da2 = g->dgq = g->dm = 0;
        }
}
/* the chain over the block (cs_chain steps the glides at its quarters), then the glides that end land */
static inline void cs_run(cs_state *s, int16_t *x, int mask)
{
    cs_chain(x, CS_N, s->st, mask);
    if (s->left[0] | s->left[1] | s->left[2]) cs_land(s);
}
/* the common block: the strip runs and its stages stay as they are (the words may move: one filter's coefficients
 * or the post's gains follow, in turn); anything else (a stage starting or ending, ON / OFF, silence at rest) is
 * cs_block_full's (-1) */
static CS_SMALL int cs_block_common(cs_state *s, int16_t *bus, const uint16_t *tgt)
{
    uint16_t np[CS_NP];
    int moved = 0;
    for (int k = 0; k < CS_NP; k++) {
        const int32_t d = (int32_t)tgt[k] - s->sp[k];
        np[k] = (uint16_t)(!d ? s->sp[k] : d > -4 && d < 4 ? tgt[k] : s->sp[k] + (d >> 2));
        moved |= d;
    }
    if ((np[CS_HPF] == 0) == s->live[0] || (np[CS_LPF] == 32767) == s->live[1] || (np[CS_GAIN] == CS_P_MID) == s->live[2] ||
        (np[CS_DRIVE] == 0) == s->live[3] || (np[CS_LEVEL] == CS_P_MID) == s->live[4]) return -1;
    if (!bus[0] && !bus[CS_N - 1])                         /* silence may be coming in: a state in its rest window */
    for (int f = 0; f < 3; f++) {                          /* rests in cs_block_full (sound in: never, so don't go) */
        const cs_stage *g = &s->st[f];
        const uint32_t r = f < 2 ? 2047u : 511u;            /* the rest window (cs_block_full) */
        if (s->live[f] && (g->ic1 | g->ic2) && (uint32_t)g->ic1 + r <= 2 * r && (uint32_t)g->ic2 + r <= 2 * r) return -1;
    }
    for (int k = 0; k < CS_NP; k++) s->sp[k] = np[k];
    if ((moved || s->pend) && s->hold) s->pend = 1;        /* the tape strips spread the turns over their tracks */
    else if (moved || s->pend) {                           /* words moved: the filters and the post take turns */
        int r = -1, q = 0;
        s->tick ^= 1;
        if (s->tick) { r = cs_retarget(s, s->live); if (r < 0) q = cs_post_targets(s); }
        else { q = cs_post_targets(s); if (!q) r = cs_retarget(s, s->live); }
        s->pend = (uint8_t)(moved || r >= 0 || q);          /* until a turn finds nothing left to follow */
    }
    if (s->fadein) cs_keep(cs_orig, bus);
    if (s->cmask) cs_run(s, bus, s->cmask);
    if (s->cpost) cs_post(s, bus, s->cpost & 1, s->cpost >> 1);
    if (s->fadein) { s->fadein = 0; cs_fade(bus, cs_orig, 1); }
    return 1;
}
/* OFF and resting (OFF last block too): what cs_block_full does then, in a few lines (its code is large: a cold block
 * fetched ~25 lines of it to do nothing) */
static CS_SMALL int cs_block_off(cs_state *s, const uint16_t *tgt)
{
    for (int k = 0; k < CS_NP; k++) {
        const int32_t d = (int32_t)tgt[k] - s->sp[k];
        if (d) s->sp[k] = (uint16_t)(d > -4 && d < 4 ? tgt[k] : s->sp[k] + (d >> 2));
    }
    s->steady = s->fadein = s->run = 0;
    for (int k = 0; k < 5; k++) s->live[k] = 0;
    return 0;
}
static inline int cs_block(cs_state *s, int16_t *bus, const uint16_t *tgt, int on)
{
    if (s->steady && on) {
        const int r = cs_block_common(s, bus, tgt);
        if (r >= 0) return r;
    } else if (!on && !s->on && s->valid) return cs_block_off(s, tgt);
    return cs_block_full(s, bus, tgt, on);
}
static CS_SMALL int cs_block_full(cs_state *s, int16_t *bus, const uint16_t *tgt, int on)
{
    uint16_t p0[CS_NP];
    s->steady = s->fadein = 0;
    if (!s->valid) { for (int k = 0; k < CS_NP; k++) s->sp[k] = tgt[k]; s->valid = 1; s->wd = s->wl = 0xFFFF; }
    for (int k = 0; k < CS_NP; k++) {
        p0[k] = s->sp[k];
        int32_t d = (int32_t)tgt[k] - s->sp[k];
        if (d) s->sp[k] = (uint16_t)(d > -4 && d < 4 ? tgt[k] : s->sp[k] + (d >> 2));
    }
    /* which stages run this block (with the ones that end now, faded out) */
    uint8_t want[5], end[5];
    static const uint8_t word[5] = { CS_HPF, CS_LPF, CS_GAIN, CS_DRIVE, CS_LEVEL };
    int any = 0;
    for (int k = 0; k < 5; k++) {
        end[k] = (uint8_t)cs_neutral(word[k], s->sp[word[k]]);
        want[k] = (uint8_t)(!end[k] || !cs_neutral(word[k], p0[word[k]]));
        any |= want[k];
    }
    if (!any || (!on && !s->on)) {                         /* nothing to do: the state rests */
        for (int k = 0; k < 5; k++) s->live[k] = 0;
        s->run = 0; s->on = (uint8_t)on;
        return 0;
    }
    if (!s->run) {                                         /* starting: set up only, the bus as it is */
        for (int f = 0; f < 3; f++) if ((s->live[f] = want[f])) cs_target(s, f, 2);
        cs_post_targets(s);
        if ((s->live[3] = want[3])) { s->dg = cs_lerp(cs_drv_g, s->sp[CS_DRIVE]); s->dc0 = cs_lerp(cs_drv_c, s->sp[CS_DRIVE]); }
        if ((s->live[4] = want[4])) s->lv = cs_lerp(cs_lvl, s->sp[CS_LEVEL]);
        s->run = 1; s->on = 1;                             /* the next block fades the strip in (cs_block) */
        int ev = 0;
        for (int k = 0; k < 5; k++) ev |= want[k] && end[k];
        if (!ev) {
            s->steady = s->fadein = 1;
            s->cmask = (uint8_t)(want[0] | want[1] << 1 | want[2] << 2); s->cpost = (uint8_t)(want[3] | want[4] << 1);
        } else s->on = 0;                                  /* a stage ending at once: the full block fades in */
        return 0;
    }
    const int strip_fade = on != s->on ? (on ? 1 : -1) : 0;   /* 1 in, -1 out, 0 steady */
    int16_t *const orig = cs_orig, *const st = cs_dry;
    int16_t *const x = bus;
    if (strip_fade) cs_keep(orig, bus);
    /* the filters */
    int mask = 0, fade = 0;
    uint8_t lv[3];
    for (int f = 0; f < 3; f++) lv[f] = (uint8_t)(want[f] && s->live[f]);
    const int upd = cs_retarget(s, lv);
    for (int f = 0; f < 3; f++) {
        if (!want[f]) { s->live[f] = 0; continue; }
        cs_stage *g = &s->st[f];
        const int start = !s->live[f];
        if (start) cs_target(s, f, 1);
        else if (f < 2 && end[f]) {                        /* fading out: at its last words, not where a turn left it */
            cs_target(s, f, 0);
            g->a1 = s->tc[f][0]; g->a2 = s->tc[f][1]; g->gq = s->tc[f][2]; s->left[f] = 0;
        }
        (void)upd;
        const int32_t rw = f < 2 ? 2048 : 512;             /* a 20 Hz HP / LP corner parks up to ~4 LSBs off */
        if ((g->ic1 | g->ic2) && g->ic1 > -rw && g->ic1 < rw && g->ic2 > -rw && g->ic2 < rw) {
            int32_t any_in = 0;                            /* silence in: a state down to the last LSBs rests at zero */
            for (int i = 0; i < CS_N; i++) any_in |= x[i];
            if (!any_in) g->ic1 = g->ic2 = 0;
        }
        mask |= 1 << f;
        const int sfade = f < 2 && !strip_fade && (start || end[f]);
        g->w = sfade ? (start && !end[f] ? 0 : 0x7FFFFFC0) : 0x7FFFFFFF;
        g->dw = sfade ? (start && !end[f] ? 0x01FFFFFF : -0x01FFFFFF) : 0;
        fade |= sfade;
    }
    if (mask) {
        if (fade) mask |= CS_F_FADE;
        cs_run(s, x, mask);
        for (int f = 0; f < 3; f++) if (want[f]) s->live[f] = (uint8_t)!end[f];
    }
    if (want[3] || want[4]) {
        cs_post_targets(s);
        const int dstart = want[3] && !s->live[3], dfade = want[3] && !strip_fade && (dstart || end[3]);
        if (dstart) { s->dg = cs_lerp(cs_drv_g, p0[CS_DRIVE]); s->dc0 = cs_lerp(cs_drv_c, p0[CS_DRIVE]); }
        if (want[4] && !s->live[4]) s->lv = cs_lerp(cs_lvl, p0[CS_LEVEL]);
        if (dfade) {                                       /* the drive fades alone, the level after it */
            cs_keep(st, x);
            cs_post(s, x, 1, 0);
            cs_fade(x, st, dstart && !end[3]);
            if (want[4]) cs_post(s, x, 0, 1);
        } else cs_post(s, x, want[3], want[4]);
        s->live[3] = (uint8_t)(want[3] && !end[3]);
        s->live[4] = (uint8_t)(want[4] && !end[4]);
    } else s->live[3] = s->live[4] = 0;
    /* the whole strip fading in or out (ON / OFF, or the block after the set-up) */
    if (strip_fade) cs_fade(x, orig, strip_fade > 0);
    s->on = (uint8_t)on;
    s->run = (uint8_t)on;                                  /* after a fade out the next block rests */
    if (!on) for (int k = 0; k < 5; k++) s->live[k] = 0;
    /* steady: on, no fade, every stage as it was wanted (none ended): the next blocks take the common path */
    int ev = strip_fade || fade || !on;
    for (int k = 0; k < 5; k++) ev |= want[k] != s->live[k];
    if (!ev) { s->steady = 1; s->cmask = (uint8_t)(mask & 7); s->cpost = (uint8_t)(want[3] | want[4] << 1); }
    return 1;
}
#endif
