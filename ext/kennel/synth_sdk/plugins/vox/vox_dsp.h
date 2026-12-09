/* VOX: a channel vocoder for kennel's input-engine slot. Original fixed-point design; no TE code or algorithm.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 *
 * One block = 64 samples at 44.1 kHz. The modulator is the OP-1's input, the carrier the engine's own voices
 * (decim_out_buf, the core's decimated voice sum), so chord / scale mode, MIDI, the ADSR and the T4 LFO all reach it.
 *
 *  input -> 2 x one-pole high-pass (~80 Hz) -> pre-emphasis (+6 dB/oct 1..8 kHz) -> gate + 4:1 levelling compressor
 *        -> modulator lane ----------------------------------------------------\
 *  carrier (decim_out_buf / 4) [+ noise in the top quarter of bands while unvoiced, AIR] -> carrier lane
 *  per band: two Chamberlin SVF band-pass stages on both lanes at once (vx_band: same coefficients), the modulator
 *  lane's mean |y| -> asymmetric follower -> FORMANT remap -> HOLD -> x carrier flattening x de-emphasis = gain,
 *  ramped across the block onto the carrier lane, summed. AIR adds the 5 kHz high-passed voice straight out.
 *
 * vx_bank_c is the reference of vox_kernel.S's vx_bank, bit for bit (vox_kern_cmp.py on bcore): every operation is
 * written as the Blackfin instruction the kernel uses (see the helpers). Everything else is plain C on both builds.
 * Integers only; divisions only once per band per block. */
#ifndef VOX_DSP_H
#define VOX_DSP_H
#include <stdint.h>
#include "vox_tables.h"

#define VX_BLOCK 64
#ifndef VX_PROF
#define VX_PROF(n)
#endif
#define VX_LIM 12287                                  /* both lanes enter the bank at <= -8.5 dBFS (SVF headroom) */

/* One band: lp / bp of both stages and both lanes (lane 0 the modulator = the low half of a packed word, lane 1 the
 * carrier = the high half), Q16 (the value in the high half, a fraction below it); coef = q << 16 | f (Q15, both below 1);
 * g: the gain, Q29 (its high half is the Q13 gain the kernel uses, up to 4x), dg: its step per sample. Offsets are fixed: the
 * kernel reads them (0 lp1m, 4 lp1c, 8 lp2m, 12 lp2c, 16 bp1m, 20 bp1c, 24 bp2m, 28 bp2c, 32 coef, 36 g, 40 dg). */
typedef struct { int32_t lp[2][2], bp[2][2]; uint32_t coef; int32_t g, dg; } vx_band;
typedef char vx_band_size[sizeof(vx_band) == 44 ? 1 : -1];

/* ---- the Blackfin operations, as C ---- */
static inline int32_t vx_sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static inline int32_t vx_sat32(int64_t v) { return v > 2147483647LL ? 2147483647 : v < -2147483648LL ? (int32_t)0x80000000u : (int32_t)v; }
static inline int64_t vx_sat40(int64_t v) { const int64_t m = (int64_t)1 << 39; return v >= m ? m - 1 : v < -m ? -m : v; }
static inline int16_t vx_hi(int32_t v) { return (int16_t)(v >> 16); }
/* fractional 16 x 16 -> 32 (R = Rx.H * Ry.L): 2ab, saturated (only -1 x -1) */
static inline int32_t vx_fm32(int32_t a, int32_t b) { return a == -32768 && b == -32768 ? 0x7FFFFFFF : 2 * a * b; }
/* fractional 16 x 16 -> 16, truncated (R.H = Rx.H * Ry.L (T)) */
static inline int32_t vx_fm16t(int32_t a, int32_t b) { return vx_sat16(vx_fm32(a, b) >> 16); }

/* The bank for one band over a block. x: 64 packed inputs (carrier << 16 | modulator); t: 64 words of scratch (the
 * first stage's output, then the second's); out: 64 sums the carrier lane x gain is added to; sums[0] / [1]: the
 * block's sum of |modulator| / |carrier| out of the band. */
static inline void vx_bank_c(vx_band *b, const uint32_t *x, uint32_t *t, int32_t *out, int32_t *sums)
{
    int32_t F = (int16_t)(b->coef & 0xFFFF), Q = (int16_t)(b->coef >> 16);
    for (int s = 0; s < 2; s++) {
        const uint32_t *in = s ? t : x;
        int64_t A0 = b->lp[s][0], A1 = b->lp[s][1];                       /* A0 = R, A1 = R: sign-extended */
        int32_t bm = b->bp[s][0], bc = b->bp[s][1];
        int32_t pm = vx_hi(bm), pc = vx_hi(bc);                           /* P = PACK(bc.H, bm.H) */
        for (int i = 0; i < 64; i++) {
            int32_t xm = (int16_t)(in[i] & 0xFFFF), xc = (int16_t)(in[i] >> 16);
            A0 = vx_sat40(A0 + vx_fm32(pm, F)); A1 = vx_sat40(A1 + vx_fm32(pc, F));
            int32_t lm = vx_sat16((int32_t)(A0 >> 16)), lc = vx_sat16((int32_t)(A1 >> 16));   /* (T) extract */
            int32_t hm = vx_sat16(xm - pm), hc = vx_sat16(xc - pc);
            hm = vx_fm16t(hm, Q); hc = vx_fm16t(hc, Q);
            hm = vx_sat16(hm - lm); hc = vx_sat16(hc - lc);
            bm = vx_sat32((int64_t)bm + vx_fm32(hm, F)); bc = vx_sat32((int64_t)bc + vx_fm32(hc, F));
            pm = vx_hi(bm); pc = vx_hi(bc);
            t[i] = (uint32_t)(uint16_t)pc << 16 | (uint16_t)pm;
        }
        b->lp[s][0] = vx_sat32(A0); b->lp[s][1] = vx_sat32(A1);              /* R = A0: saturated to 32 bits */
        b->bp[s][0] = bm; b->bp[s][1] = bc;
    }
    int64_t sm = 0, sc = 0;
    int32_t g = b->g;
    for (int i = 0; i < 64; i++) {
        int32_t ym = (int16_t)(t[i] & 0xFFFF), yc = (int16_t)(t[i] >> 16);
        sm += ym == -32768 ? 32767 : ym < 0 ? -ym : ym;                    /* ABS (V), then an (IS) MAC */
        sc += yc == -32768 ? 32767 : yc < 0 ? -yc : yc;
        out[i] += vx_fm32(yc, vx_hi(g)) >> 14;                             /* gain Q13 (up to 4x) */
        g += b->dg;
    }
    b->g = g;
    sums[0] = (int32_t)sm; sums[1] = (int32_t)sc;
}
#if defined(__bfin__) && !defined(VX_C_BANK)
void vx_bank(vx_band *b, const uint32_t *x, uint32_t *t, int32_t *out, int32_t *sums);   /* vox_kernel.S */
#else
#define vx_bank vx_bank_c
#endif

/* One saw of a carrier voice: 64 samples (phase p, increment d) times a gain ramp added into acc. g holds the gain in
 * its high half (Q15, |g >> 16| < 32768) and steps by dg after every sample (dg = (g1 - g0) << 10 lands exactly on g1
 * after the block: no step at the block's edge). At a wrap polyBLEP corrects this sample and the one before: x = p / d
 * (ri = 0xFFFFFFFF / (d >> 14); 0: below audio, no correction), -(2x - x^2 - 1) here, -x^2 before (skipped for the
 * block's first sample: it is already out), both at this sample's gain. Returns the phase. The reference of
 * vox_kernel.S's vx_saw_add (vox_kern_cmp.py). */
static inline uint32_t vx_saw_add_c(int32_t *acc, uint32_t p, uint32_t d, uint32_t ri, int32_t g, int32_t dg)
{
    for (int i = 0; i < 64; i++) {
        int32_t gq = g >> 16;
        p += d;
        acc[i] += (((int32_t)(p >> 16) - 32768) * gq) >> 15;
        if (p < d && ri) {
            int32_t x = (int32_t)(((p >> 14) * ri) >> 17), x2 = (x * x) >> 15;
            acc[i] -= ((2 * x - x2 - 32768) * gq) >> 15;
            if (i) acc[i - 1] -= (x2 * gq) >> 15;
        }
        g = (int32_t)((uint32_t)g + (uint32_t)dg);
    }
    return p;
}
#if defined(__bfin__) && !defined(VX_C_BANK)
uint32_t vx_saw_add(int32_t *acc, uint32_t p, uint32_t d, uint32_t ri, int32_t g, int32_t dg);   /* vox_kernel.S */
#else
#define vx_saw_add vx_saw_add_c
#endif

/* ---- the rest of the chain ---- */
/* a * b >> 15 for any int32 a and 0 <= b <= 32768, without a 64-bit product */
static inline int32_t vx_mul(int32_t a, int32_t b) { return (a >> 15) * b + (((a & 32767) * b) >> 15); }
/* leading zeros of v < 2^31 (SIGNBITS on the Blackfin: one instruction, not libgcc's loop) */
static inline int vx_clz(uint32_t v)
{
#ifdef __bfin__
    int32_t r; __asm__("%0.L = SIGNBITS %1; %0 = %0.L (X);" : "=d"(r) : "d"(v)); return v ? r + 1 : 32;
#else
    return v ? __builtin_clz(v) : 32;
#endif
}
/* log2(v) in Q8 (v >= 1), 5-bit mantissa */
static inline int32_t vx_log2q8(uint32_t v)
{
    if (!v) v = 1;
    int e = 31 - vx_clz(v);
    uint32_t m = e >= 5 ? (v >> (e - 5)) & 31 : (v << (5 - e)) & 31;
    return e * 256 + vx_log2[m];
}
/* 2^(l / 256) in Q12 (l in Q8; result clamped to 2^19) */
static inline int32_t vx_exp2q12(int32_t l)
{
    int32_t e = l >> 8, m = vx_exp2[(l & 255) >> 3];                  /* Q15 */
    if (e >= 7) return 1 << 19;
    if (e >= 3) return m << (e - 3);
    if (e <= -12) return 0;
    return m >> (3 - e);
}

/* a follower step per block: the block's sum of |y| (64 samples) -> its mean (Q8), one-pole up at `at`, down at `rl` (Q15) */
static inline int32_t vx_follow(int32_t e, int32_t sum, int32_t at, int32_t rl)
{
    int32_t t = (sum >> 6) << 8;
    return e + vx_mul(t - e, t > e ? at : rl);
}

/* page 2: blue BANDS (8..24), green HOLD. A fresh sound has 20 bands: plugin.json's page2_defaults sets word 5 to
 * VX_FRESH_WORD (step 3), and the core puts it in the synth_types row. An unset word (<= 0: no row value) is step 1,
 * 12 bands, where kn_step_turn (kn_coarse.h) starts an unset word (8192), so the first turn goes from the band count
 * the engine was playing. */
enum { VX_STEP_BANDS = 5, VX_STEP_HOLD = 2, VX_DEFAULT_BANDS = 1, VX_FRESH_BANDS = 3 };
#define VX_FRESH_WORD 22937                          /* (2 * 3 + 1) * 32768 / 10: the middle of step 3 */
static inline int vx_bands_step(int16_t w) { return w <= 0 ? VX_DEFAULT_BANDS : (w * VX_STEP_BANDS) >> 15; }
static inline int vx_hold_step(int16_t w) { return w <= 0 ? 0 : (w * VX_STEP_HOLD) >> 15; }
#define VX_SET_HYST 1024                             /* RESPONSE: a set changes 1024 words (3 %) past its boundary */
/* the response set of RESPONSE r (nearest of 3: boundaries at 8192 and 24576), staying on cur until r is past the
 * boundary by VX_SET_HYST, so a knob or an LFO resting on a boundary doesn't switch (a one-block dip) back and forth */
static inline int vx_set(int32_t r, int cur)
{
    r = r < 0 ? 0 : r;
    int s = (r + 8192) >> 14 > 2 ? 2 : (r + 8192) >> 14;
    if (s > cur && ((r - VX_SET_HYST + 8192) >> 14) <= cur) s = cur;
    if (s < cur && ((r + VX_SET_HYST + 8192) >> 14) >= cur) s = cur;
    return s;
}

#define VX_GATE 1900                                 /* log2 Q8 of the pre-emphasised peak: about -46 dBFS (a guess to tune by ear) */
#define VX_POST 1280                                 /* output make-up, Q8 (source-only level pass, vox_test.c) */
#define VX_QUIET 2000                                /* HOLD: the voice is quiet below this level (VX_GATE + 2.3 dB) */
#define VX_REOPEN 64                                 /* the gate re-opens at once this far over VX_GATE (1.5 dB) */

typedef struct {
    vx_band band[VX_MAXB];
    int32_t env[VX_MAXB], cenv[VX_MAXB], hold[VX_MAXB];   /* modulator follower (Q8), carrier follower (Q8), HOLD's copy */
    int32_t h1, h2, lp8, lvl, gl, gain, gprev, u1, u2, lo, ps, uv, air, carl, eh, adp;   /* adp: AIR's direct gain last block */
    uint32_t rng, rate;
    int16_t n, set, want_n, want_set;                /* band count index, response set; wanted after a fade */
    int16_t fade, quiet, frozen, gate;
} vx_state;
/* t has a guard word on each side (the kernel stores one sample behind and loads one ahead) */
typedef struct { uint32_t x[64], xa[64], tg0, t[64], tg1; int32_t out[64], hp[64]; } vx_scratch;

/* What a screen shows, written by vx_process each block (outside the L1 state). */
typedef struct {
    volatile uint8_t bar[VX_MAXB];                   /* output band level 0..255 */
    volatile uint8_t menv[VX_MAXB];                  /* the voice's own band envelopes before FORMANT, 0..255 */
    volatile uint8_t n, unvoiced, frozen, air;       /* band count, s/t flash 0..255, HOLD frozen, AIR 0..255 */
    volatile int32_t in_peak, out_peak;
} vx_view_t;

static inline void vx_load(vx_state *s, int reset)
{
    int n = vx_count[s->n], o = vx_off[s->n];
    for (int k = 0; k < n; k++) {
        vx_band *b = &s->band[k];
        if (reset) { for (int j = 0; j < 4; j++) b->lp[j >> 1][j & 1] = b->bp[j >> 1][j & 1] = 0; b->g = b->dg = 0; s->env[k] = s->cenv[k] = s->hold[k] = 0; }
        b->coef = vx_coef[s->set][o + k];
    }
}
static inline void vx_reset(vx_state *s, uint32_t rate)
{
    uint8_t *p = (uint8_t *)s;
    for (unsigned i = 0; i < sizeof *s; i++) p[i] = 0;
    s->rate = rate; s->rng = 0x2545F491u; s->gain = s->gprev = 4096;
    s->n = s->want_n = VX_FRESH_BANDS; s->set = s->want_set = 1;   /* a fresh sound's count: no fade on its first block */
    vx_load(s, 1);
}

/* keys: a key is down (HOLD); view may be 0. */
static inline void vx_process(vx_state *s, vx_scratch *w, const int16_t *in, const int16_t *car, int16_t *out,
                              const int16_t *p, int keys, vx_view_t *view)
{
    int32_t ip = 0, op = 0;
    if (s->rate != 44100) {                          /* emulator at the old 22.05 kHz pacing: a plain mix, no vocoder */
        for (int i = 0; i < 64; i++) {
            int32_t a = in[i] < 0 ? -in[i] : in[i]; if (a > ip) ip = a;
            out[i] = (int16_t)vx_sat16((car[i] >> 1) + (in[i] >> 1));
        }
        if (view) { view->in_peak = ip; view->out_peak = 0; }
        return;
    }
    /* knobs: green FORMANT -12..+12 st, white RESPONSE, red AIR; page 2 BANDS and HOLD; word 7 the preset trim */
    int32_t st = ((p[1] < 0 ? 0 : p[1]) - 16384) * 3 >> 4;              /* Q8 semitones, +-12 */
    int32_t r = p[2] < 0 ? 0 : p[2], air = p[3] < 0 ? 0 : p[3];
    int32_t trim = p[7] > 0 ? p[7] : 8192;
    int hold = vx_hold_step(p[6]);
    s->want_n = (int16_t)vx_bands_step(p[5]); s->want_set = (int16_t)vx_set(r, s->set);
    if (s->fade) {                                   /* the gains reached 0 last block: switch now, ramp in again */
        int count = s->want_n != s->n;
        s->n = s->want_n; s->set = s->want_set; vx_load(s, count); s->fade = 0;
    } else if (s->want_n != s->n || s->want_set != s->set) s->fade = 1;
    int n = vx_count[s->n], o = vx_off[s->n];

    VX_PROF(0);
    /* ---- front end, one pass: high-pass, pre-emphasis, the compressor's gain (decided last block, ramped), the 5 kHz
     * band and the low band for AIR and the voiced / unvoiced flag, the carrier lane ---- */
    int32_t g0 = s->gain, gstart = s->gprev, dgn = (s->gain - s->gprev) >> 6, gi = s->gprev, hs = 0, ls = 0, zc = 0, pk = 0, cs = 0;
    int32_t h1 = s->h1, h2 = s->h2, lp8 = s->lp8, u1 = s->u1, u2 = s->u2, lo = s->lo, ps = s->ps;
    for (int i = 0; i < 64; i++) {
        int32_t x = in[i];
        h1 += (x * 32768 - h1) >> 7;
        int32_t y = vx_sat16(x - (h1 >> 15));             /* full-scale LF swings reach +-65535: h2 stays as h1 */
        h2 += (y * 32768 - h2) >> 7;
        int32_t xh = vx_sat16(y - (h2 >> 15));
        lp8 += ((xh - lp8) * 11141) >> 14;                /* one-pole low-pass at 8 kHz */
        int32_t pe = xh + 7 * (xh - lp8);                 /* (1 + s/w1k) / (1 + s/w8k): +6 dB/oct 1..8 kHz */
        int32_t a = pe < 0 ? -pe : pe; pk = a > pk ? a : pk;
        u1 += ((xh - u1) * 8355) >> 14;                   /* two one-pole high-passes at 5 kHz */
        int32_t h = xh - u1;
        u2 += ((h - u2) * 8355) >> 14;
        h -= u2;
        lo += ((xh - lo) * 3150) >> 14;                   /* 1.5 kHz low-pass */
        hs += h < 0 ? -h : h; ls += lo < 0 ? -lo : lo;
        int32_t sg = xh >> 31; zc += (sg ^ ps) & 1; ps = sg;
        w->hp[i] = h;
        pe = pe > 131071 ? 131071 : pe < -131071 ? -131071 : pe;
        int32_t m = (pe * (gi >> 4)) >> 8; gi += dgn;     /* pe x gain (Q12) */
        m = m > VX_LIM ? VX_LIM : m < -VX_LIM ? -VX_LIM : m;
        int32_t c = (car[i] * 5) >> 3;                      /* six loud voices reach about 12,000 */
        c = c > VX_LIM ? VX_LIM : c < -VX_LIM ? -VX_LIM : c;
        cs += c < 0 ? -c : c;
        w->x[i] = (uint32_t)(uint16_t)c << 16 | (uint16_t)m;
        w->out[i] = 0;
        a = x < 0 ? -x : x; ip = a > ip ? a : ip;
    }
    s->h1 = h1; s->h2 = h2; s->lp8 = lp8; s->u1 = u1; s->u2 = u2; s->lo = lo; s->ps = ps;
    VX_PROF(1);
    /* gate + levelling compressor, once per block (log2 domain, Q8), for the next block: 4:1 towards 4,000 (-18 dBFS),
     * -12 .. +24 dB; below VX_GATE a 1:5 expander, without the make-up, after 30 quiet blocks (44 ms). The level: the
     * block's peak, instant up, down 1/64 a block (93 ms). */
    if ((pk << 4) > s->lvl) s->lvl = pk << 4; else s->lvl -= s->lvl >> 6;
    int32_t L = vx_log2q8((uint32_t)(s->lvl >> 4) + 1), T = 3064, gl = ((T - L) * 3) >> 2;
    if (gl > 24 * 256 / 6) gl = 24 * 256 / 6;
    if (gl < -2 * 256) gl = -2 * 256;
    if (L > VX_GATE) { s->gate = 30; } else if (s->gate) s->gate--;
    if (!s->gate && L < VX_GATE) gl = (gl < 0 ? gl : 0) - (VX_GATE - L) * 4;   /* closed: no make-up, 1:5 below */
    s->gl += (gl - s->gl) >> (gl < s->gl ? 1 : 4);
    /* re-opening: the expander took gl under the compressor's floor (-12 dB); a voice over the gate brings it at once
     * to 0 dB (or the compressor's cut), and the make-up comes at 1/16 a block as before */
    if (L > VX_GATE + VX_REOPEN && s->gl < -2 * 256) s->gl = gl < 0 ? gl : 0;
    s->gprev = g0; s->gain = vx_exp2q12(s->gl);
    VX_PROF(2);
    /* voiced / unvoiced (red AIR): high / low energy ratio -10..0 dB and zero crossings 5..12 per block */
    int32_t hm = hs >> 6, lm = ls >> 6, s1, s2, u;
    if (lm < 4) s1 = hm > 8 ? 32767 : 0;
    else { s1 = (hm * 32768 - lm * 10362) / ((lm * 22406) >> 15 | 1); }
    s1 = s1 < 0 ? 0 : s1 > 32767 ? 32767 : s1;
    s2 = zc * 4334 - 21845; s2 = s2 < 0 ? 0 : s2 > 32767 ? 32767 : s2;
    u = (((s1 + s2) >> 1) - 9830) * 5 >> 1; u = u < 0 ? 0 : u > 32767 ? 32767 : u;
    if (L < 1600) u = 0;
    s->uv += vx_mul(u - s->uv, u > s->uv ? 17000 : 4430);
    s->air += vx_mul((hm << 8) - s->air, hm << 8 > s->air ? 25000 : 1840);
    /* carrier level (mean |carrier lane|) and the noise that stands in for it in the top quarter while unvoiced */
    s->carl += ((cs >> 6) - s->carl) >> 2;
    int32_t ua = vx_mul(s->uv, air + (air >> 1) > 32768 ? 32768 : air + (air >> 1)), top = n - (n >> 2);
    if (ua > 64) {
        int32_t nl = 2 * s->carl;
        for (int i = 0; i < 64; i++) {
            s->rng = s->rng * 1664525u + 1013904223u;
            int32_t c = (int16_t)(w->x[i] >> 16), z = ((int32_t)s->rng >> 16) * nl >> 15;
            c = c + (((z - c) * ua) >> 15);
            c = c > VX_LIM ? VX_LIM : c < -VX_LIM ? -VX_LIM : c;
            w->xa[i] = (uint32_t)(uint16_t)c << 16 | (w->x[i] & 0xFFFF);
        }
    } else top = n;

    VX_PROF(3);
    /* ---- HOLD: the loudest recent voiced spectrum stays while a key is down and the voice is quiet. Quiet is the
     * level alone (a loud "s" is not quiet: it plays through, and the vowel holds again when the voice stops); the
     * held spectrum comes only from voiced blocks. Three quiet blocks (4.4 ms) before it freezes. ---- */
    int32_t E = 0;
    for (int k = 0; k < n; k++) E += s->env[k] >> 8;
    int quiet = L <= VX_QUIET;
    if (!hold || !keys) { s->eh = 0; s->frozen = 0; s->quiet = 0; }
    else if (!quiet) {
        s->quiet = 0; s->frozen = 0;
        if (s->uv < 16384) {                                   /* voiced */
            if (E >= s->eh) { s->eh = E; for (int k = 0; k < n; k++) s->hold[k] = s->env[k]; }
            else s->eh -= s->eh >> 6;
        }
    } else if (s->eh && ++s->quiet >= 3) { s->frozen = 1; s->quiet = 3; }
    const int32_t *src = s->frozen ? s->hold : s->env;

    /* ---- gains: FORMANT remap (output band k takes band k - d), carrier flattening, de-emphasis ---- */
    int32_t d = st * vx_semis[s->n] >> 8, cm = 0;              /* Q8 bands */
    for (int k = 0; k < n; k++) cm += s->cenv[k] >> 4;
    int32_t lcm = vx_log2q8((uint32_t)cm + 1) - vx_log2q8((uint32_t)n);   /* log2 of the mean carrier band (Q4) */
    for (int k = 0; k < n; k++) {
        int32_t pos = k * 256 - d, i = pos >> 8, f = pos & 255, e = 0;
        if (i >= 0 && i < n) e = src[i] * (256 - f) >> 8;
        if (i + 1 >= 0 && i + 1 < n) e += src[i + 1] * f >> 8;
        e >>= 8;                                               /* mean |y| */
        int32_t lb = lcm - vx_log2q8((uint32_t)(s->cenv[k] >> 4) + 1), boost = vx_exp2q12(lb > 512 ? 512 : lb);   /* Q12, <= 4x */
        int32_t gt = (e * vx_gain[s->set][o + k]) >> 12;
        gt = vx_mul(gt, boost) * 8;                            /* x boost (Q12) */
        gt = gt > 799 ? 32767 : gt * 41;                      /* Q13: a band at mean |y| 200 -> 1x */
        gt = gt > 32767 ? 32767 : gt;
        if (s->fade) gt = 0;
        vx_band *b = &s->band[k];
        b->dg = ((gt << 16) - b->g) >> 6;
        if (view) { int32_t v = gt >> 7, m = src[k] >> 11; view->bar[k] = (uint8_t)(v > 255 ? 255 : v); view->menv[k] = (uint8_t)(m > 255 ? 255 : m); }
    }
    VX_PROF(4);
    /* ---- the bank ---- */
    int32_t rr = r;
    for (int k = 0; k < n; k++) {
        int32_t sums[2];
        vx_bank(&s->band[k], k >= top ? w->xa : w->x, w->t, w->out, sums);
        int32_t at = vx_att[0][o + k] + (((vx_att[1][o + k] - vx_att[0][o + k]) * rr) >> 15);
        int32_t rl = vx_rel[0][o + k] + (((vx_rel[1][o + k] - vx_rel[0][o + k]) * rr) >> 15);
        s->env[k] = vx_follow(s->env[k], sums[0], at, rl);
        s->cenv[k] = vx_follow(s->cenv[k], sums[1], 4430, 938);   /* carrier: 10 ms up, 50 ms down */
    }
    VX_PROF(5);
    /* ---- output: make-up, AIR's direct 5 kHz voice, trim, soft clip ---- */
    int32_t post = (VX_POST * trim) >> 13, ad = (vx_mul(vx_mul(air, 19661), trim) * VX_AIR_DEEMPH) >> 10, g1 = gstart;   /* AIR x 0.6 */
    if (ad > 32768) ad = 32768;
    int32_t ai = s->adp << 6, dad = ad - s->adp;               /* AIR's gain ramps across the block (Q6) */
    s->adp = ad;
    for (int i = 0; i < 64; i++) {
        int32_t y = (w->out[i] * post) >> 8;
        int32_t h = (w->hp[i] * (g1 >> 4)) >> 8; g1 += dgn;
        y += vx_mul(h, ai >> 6); ai += dad;
        int32_t a = y < 0 ? -y : y;
        if (a > 16384) {                                       /* soft knee to full scale at 3x the knee */
            int32_t t = a - 16384; t = t > 32768 ? 32768 : t;
            a = 16384 + ((16383 * ((t * (65536 - t)) >> 16)) >> 14);
            y = y < 0 ? -a : a;
        }
        out[i] = (int16_t)vx_sat16(y);
        if (a > op) op = a;
    }
    VX_PROF(6);
    if (view) {
        view->n = (uint8_t)n; view->frozen = (uint8_t)s->frozen;
        view->unvoiced = (uint8_t)(s->uv >> 7); view->air = (uint8_t)(air >> 7);
        view->in_peak = ip; view->out_peak = op;
    }
}
#endif
