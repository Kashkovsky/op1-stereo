/* ludwig_voice.h: LUDWIG's voice, a spectral piano (included once, by ludwig.c). Integer only, no libc, no division.
 *
 * Every 128-sample block at 88.2 kHz a voice builds one wave table (256 points below C4, 128 above) from its key's
 * partials and plays it with DRIFT's oscillator (linear interpolation, the old table crossfaded into the new):
 *   1. magnitudes: each partial's code (1/16 octave steps) from the two nearest kept velocity layers, blended in the
 *      log domain, interpolated between keyframes over the read age A (the donor's time: r = f0 / f0_donor times the
 *      block count, SUSTAIN's rate after the attack), TONE's tilt added, through 2^(-c/16);
 *   2. phases: each partial sits at the slot round(h) of its ratio h = f_k / f0 (STRETCH scales h - n) and rotates
 *      by its offset (h - slot) x f0 x t, so the table plays inharmonic partials at their own frequencies; the phase is
 *      closed form, ph0 + dth x (age + 1);
 *   3. one real inverse FFT (128-point complex, packed);
 *   4. oscillator, DC blocker and the level ramp (log2 track -> mantissa and shift).
 * The note starts with the recorded attack (the donor layer's first 30-50 ms, BFPD8, resampled by r with a 4-tap
 * Catmull-Rom read) and a 10 ms power-normalised crossfade into the synth, each partial started at the excerpt's own
 * phase at the crossfade (ld_set_t ph, rotated to the played note's time in ld_partials); the synth is
 * pulled to the splice's level and relaxes over 100 ms (OP1-Emulator run/drift-piano-2026-11-14/keynet listen.py
 * wrap(), chrom5.py wrap_ts). Before the crossfade the synth does no work but advance its phase;
 * without an excerpt (ATTACK's synth onset) it plays from block 0, starting at its first table's sample nearest zero.
 * The Blackfin kernels (ludwig_kern.S) replace ld_stage_c, ld_osc_c, ld_dcl_c; the C here is their spec.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef LUDWIG_VOICE_H
#define LUDWIG_VOICE_H
#include <stdint.h>
#include "ludwig_dsp.h"
#include "ludwig_types.h"
#include "ludwig_tables.h"
extern const uint16_t ld_kb[LD_NKF]; extern const uint32_t ld_rcp[LD_NKF];   /* ludwig_data.h: the keyframes' blocks, 65536 / their spacing */

#define LD_BLK 128
#define LD_TLMAX 256

#ifdef LD_PROF
extern uint32_t ld_pt[8], ld_plast;
#define LD_T(n) do { uint32_t c_; __asm__ volatile ("%0 = CYCLES;" : "=d"(c_)); ld_pt[n] += c_ - ld_plast; ld_plast = c_; } while (0)
#define LD_T0() do { __asm__ volatile ("%0 = CYCLES;" : "=d"(ld_plast)); } while (0)
#else
#define LD_T(n) ((void)0)
#define LD_T0() ((void)0)
#endif

typedef struct {                        /* the L1 lease: the voices' last tables (state) then tables and scratch */
    int16_t tab[6][LD_TLMAX + 2];       /* state: each voice's previous table (3,096 B) */
    uint32_t pad_[2];                   /* to 32 bytes */
    uint32_t cs[257];                   /* ld_cs_u */
    uint32_t tw[128];                   /* ld_tw_u */
    int16_t e2[258];                    /* ld_e2 (+1 pad) */
    uint8_t br7[128];
    uint16_t lgn[130];
    int16_t X[LD_TLMAX] __attribute__((aligned(4)));        /* TL/2 complex */
    int16_t tn[LD_TLMAX + 2] __attribute__((aligned(4)));   /* this block's table */
    int16_t amp[LD_KMAX] __attribute__((aligned(4)));       /* this block's partial amplitudes */
    int16_t sbuf[80] __attribute__((aligned(4)));           /* the splice's decoded source span */
    uint32_t cw[256];                                        /* ld_cw_u */
} ld_l1_t;
#define LD_L1_STATE ((uint32_t)sizeof(((ld_l1_t *)0)->tab))
#define LD_L1_TABLES ((uint32_t)__builtin_offsetof(ld_l1_t, cs))

typedef struct {
    const ld_skey_t *sk;
    const ld_set_t *sa, *sb, *ss;       /* the layers (sb with weight wl), the splice's layer */
    int32_t wl;                         /* Q8, 0 .. 256 (0: sa alone) */
    uint32_t inc;                       /* the played increment (tuning, temperament in) */
    int32_t F;                          /* that over OP1_PITCH_INC at the start, Q30 (glide and bend follow it) */
    uint32_t A, dA, dA2;                /* read age (keyframe blocks, Q8); its step in the attack and after */
    uint32_t age;                       /* blocks since the start */
    uint32_t ph;                        /* oscillator phase */
    uint16_t ia, K;                     /* keyframe segment; partials */
    uint8_t lgTL, midi, damper, splice; /* table log2; MIDI key; has a damper; the splice plays */
    int32_t dcz;
    int32_t gm_prev, gs_prev;           /* last block's gain mantissa / shift */
    int32_t tilt;                       /* TONE: codes per octave, Q8 (as used now) */
    int32_t piv;                        /* log2 pivot partial Q8 */
    int32_t tcomp;                      /* TONE's level compensation, log2 Q11 */
    int32_t lgs;                        /* the splice's log2 gain, Q11 */
    int32_t pull_e;                     /* the pull's g - 1, Q15, relaxing after the splice */
    int32_t rel;                        /* the damper's level, log2 Q11 (<= 0) */
    int32_t lev;                        /* last block's level, log2 Q11 (the view and finished) */
    uint32_t sp, sstep;                 /* splice read position and step (44.1 kHz samples, Q16) */
    int32_t a0, a1, bs;                 /* crossfade window (88.2 kHz samples); first synth block */
    int32_t rho;                        /* Q15 */
    int32_t hmax;                       /* 20 kHz / f0, Q16: no partial above */
    int32_t lgr, dlg;                   /* log2 r (Q16); SUSTAIN's log2 rate dA2 was made with */
    int16_t s8;                         /* STRETCH, Q8 */
    uint16_t kset; uint8_t kdone, pad2;  /* partials set up so far; all done */
    uint32_t phI; int32_t nx;           /* the recorded attack's join: inc x nx, the played sample of the donor's
                                         * crossfade centre (ld_partials starts each partial at the excerpt's phase there) */
    uint8_t slot[LD_KMAX];
    uint32_t dth[LD_KMAX];              /* phase step a block of each partial */
    uint16_t p0[LD_KMAX];               /* start phase of each partial (Q16 turns) */
} ld_voice_t;

/* ---------------- arithmetic helpers (note-start and per-block only) ---------------- */
static inline int16_t ld_sat16(int32_t a) { return (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a); }
static inline int ld_clz(uint32_t x)
{
    int n = 0;
    if (!(x >> 16)) { x <<= 16; n += 16; }
    if (!(x >> 24)) { x <<= 8; n += 8; }
    if (!(x >> 28)) { x <<= 4; n += 4; }
    if (!(x >> 30)) { x <<= 2; n += 2; }
    if (!(x >> 31)) n += 1;
    return n;
}
/* log2(x), Q16 (x > 0) */
static int32_t ld_log2(uint32_t x)
{
    const int e = 31 - ld_clz(x);
    const uint32_t m = e >= 16 ? x >> (e - 16) : x << (16 - e);             /* 1.16 */
    const uint32_t i = (m >> 8) & 255, f = m & 255;
    return (e << 16) + (int32_t)(ld_lg[i] + (((ld_lg[i + 1] - ld_lg[i]) * f) >> 8));
}
/* 2^(l / 65536) for l in [0, 65536), Q30 */
static uint32_t ld_exp2f(int32_t l)
{
    const uint32_t i = (uint32_t)l >> 8, f = (uint32_t)l & 255;
    return ld_x2[i] + (uint32_t)((((uint64_t)(ld_x2[i + 1] - ld_x2[i])) * f) >> 8);
}
/* 2^(l / 65536) as an integer (l < 32 octaves) */
static uint32_t ld_exp2(int32_t l)
{
    const int32_t e = l >> 16; const uint32_t m = ld_exp2f(l & 0xffff);
    return e >= 30 ? m << (e - 30) : e <= -2 ? 0 : m >> (30 - e);
}
/* gain from log2 Q11: g = m x 2^-sh, m in [16384, 32767] */
static inline void ld_gain(int32_t lg, int32_t *m, int32_t *sh)
{
    const int32_t ip = lg >> 11, fq = lg & 2047;
    *m = ld_e2[(2048 - fq) >> 3];
    *sh = 14 - ip;
}
static inline uint32_t ld_mul32(uint32_t a, uint32_t b) { return a * b; }   /* low 32 bits */
/* the largest |t[i]| of a table (the synth's block limiter in ludwig.c) */
static inline int32_t ld_tpk(const int16_t *t, int n)
{
    int32_t hi = 0, lo = 0;
    for (int i = 0; i < n; i++) { const int32_t x = t[i]; hi = x > hi ? x : hi; lo = x < lo ? x : lo; }
    return hi > -lo ? hi : -lo;
}

/* ---------------- level: one set's log2 level (Q11) at read age A (Q8 blocks); seg is the segment hint ---------------- */
static int32_t ld_set_level(const ld_set_t *s, uint32_t A, uint32_t i)
{
    if (i >= LD_NKF - 1) {                                     /* after the last keyframe: the slope */
        const int32_t ex = (int32_t)((A - ((uint32_t)ld_kb[LD_NKF - 1] << 8)) >> 6);   /* Q2 blocks */
        return s->lev[LD_NKF - 1] + (int32_t)(((int64_t)s->slope * ex) >> 8);
    }
    const int32_t wt = (int32_t)(((A - ((uint32_t)ld_kb[i] << 8)) * ld_rcp[i]) >> 16);    /* Q8 */
    return s->lev[i] + (((s->lev[i + 1] - s->lev[i]) * wt) >> 8);
}
static inline uint32_t ld_seg(uint32_t A, uint32_t i)
{
    while (i < LD_NKF - 1 && A >= ((uint32_t)ld_kb[i + 1] << 8)) i++;
    return i;
}
static int32_t ld_level(const ld_voice_t *v, uint32_t A, uint32_t i)
{
    const int32_t la = ld_set_level(v->sa, A, i);
    if (!v->wl) return la;
    return la + (((ld_set_level(v->sb, A, i) - la) * v->wl) >> 8);
}

/* ---------------- the FFT (the prototype's: radix-2 DIT, input bit-reversed, one stage a call) ---------------- */
struct ld_stage { c16 *z; int32_t groups, half; const c16 *tw; int32_t twstep, mode; };   /* mode 0: inverse (the kernel's layout) */
#if defined(__bfin__) && !defined(LD_NO_ASM)
void ld_stage_s(struct ld_stage *);
#define LD_STAGE ld_stage_s
#else
static void ld_stage_c(struct ld_stage *a)
{
    c16 *z = a->z; const int h = a->half, st = a->twstep >> 2;
    for (int g = 0; g < a->groups; g++, z += 2 * h)
        for (int j = 0; j < h; j++) {
            const c16 x = z[j], t = c_cmul(z[j + h], a->tw[j * st]);
            z[j] = c_add(x, t); z[j + h] = c_sub(x, t);
        }
}
#define LD_STAGE ld_stage_c
#endif
/* the real table's pre-pass (Z_k = E_k + i O_k, the even / odd samples' spectra, placed bit-reversed): for k = 1..M-1,
 * y = X[M - k]: e = (sat(xr + yr), sat(xi - yi)), d = (sat(xr - yr), sat(xi + yi)) (x +- conj y), o = cmul(d, tw[k]),
 * z[br7[k] >> rs] = (sat(er - oi), sat(ei + or)) >> 1 (e + i o); z[0] = 0 (DC and Nyquist are never set) */
struct ld_pack { const c16 *X; c16 *z; const c16 *tw; const uint8_t *br7; int32_t M, twb, rs; };
#if defined(__bfin__) && !defined(LD_NO_ASM)
void ld_pack_s(struct ld_pack *);
#define LD_PACK ld_pack_s
#else
static void ld_pack_c(struct ld_pack *a)
{
    const int M = a->M, st = a->twb >> 2;
    a->z[0] = c_zero();
    for (int k = 1; k < M; k++) {
        const c16 x = a->X[k], y = a->X[M - k];
        const c16 e = c_pack(ld_sat16(c_re(x) + c_re(y)), ld_sat16(c_im(x) - c_im(y)));
        const c16 d = c_pack(ld_sat16(c_re(x) - c_re(y)), ld_sat16(c_im(x) + c_im(y)));
        const c16 o = c_cmul(d, a->tw[k * st]);
        a->z[a->br7[k] >> a->rs] = c_shr(c_pack(ld_sat16(c_re(e) - c_im(o)), ld_sat16(c_im(e) + c_re(o))), 1);
    }
}
#define LD_PACK ld_pack_c
#endif
/* the first two FFT stages in one pass (their twiddles are 1 and i): per group of four (a, b, c, d), s0 = a + b,
 * s1 = a - b, s2 = c + d, s3 = c - d, then s0 + s2, s1 + i s3, s0 - s2, s1 - i s3 (every add saturating per half) */
#if defined(__bfin__) && !defined(LD_NO_ASM)
void ld_s12_s(c16 *z, int32_t M);
#define LD_S12 ld_s12_s
#else
static void ld_s12_c(c16 *z, int32_t M)
{
    for (int g = 0; g < M; g += 4, z += 4) {
        const c16 s0 = c_add(z[0], z[1]), s1 = c_sub(z[0], z[1]), s2 = c_add(z[2], z[3]), s3 = c_sub(z[2], z[3]);
        z[0] = c_add(s0, s2); z[2] = c_sub(s0, s2);
        z[1] = c_pack(ld_sat16(c_re(s1) - c_im(s3)), ld_sat16(c_im(s1) + c_re(s3)));
        z[3] = c_pack(ld_sat16(c_re(s1) + c_im(s3)), ld_sat16(c_im(s1) - c_re(s3)));
    }
}
#define LD_S12 ld_s12_c
#endif
/* real table x[n] = sum_k Re(X_k e^{i 2 pi k n / N}), k = 1 .. N/2 - 1 (N = 2^lgN), into z (N int16 = N/2 packed) */
static void ld_rifft(const c16 *X, int lgN, c16 *z, const c16 *tw, const uint8_t *br7)
{
    const int lgM = lgN - 1, M = 1 << lgM;
    struct ld_pack p = { X, z, tw, br7, M, 4 << (8 - lgN), 7 - lgM };
    LD_PACK(&p);
    LD_S12(z, M);
    for (int s = 3; s <= lgM; s++) {
        struct ld_stage a = { z, 1 << (lgM - s), 1 << (s - 1), tw, 4 << (8 - s), 0 };
        LD_STAGE(&a);
    }
}

/* ---------------- oscillator and output: DRIFT's oscillator then its DC blocker and level ramp, one loop ----------------
 * per sample: q = ph >> sh, f = (ph << (32 - sh)) >> 17, g = 32767 - f; so, sn = the old / new table read at q, f
 * ((t[q] g + t[q+1] f) >> 15); y = sat16((so (32767 - xw) + sn xw) >> 17); z += y - (z >> 9); y2 = sat16(y - (z >> 9));
 * r += d; out = sat16((y2 (r >> 7)) >> osh); xw += 256, ph += inc. sh = 24 (256-point tables) or 25 (128); xw starts
 * at 255 (the old table fades out over the block). The prototype's pv_osc / pv_dcl (DRIFT's n2k_osc, n2k_dcl) in one. */
struct ld_od { const int16_t *tn, *to; int16_t *out; uint32_t ph, inc; int32_t z, r, d, osh, sh; };
#if defined(__bfin__) && !defined(LD_NO_ASM)
void ld_od_s(struct ld_od *);
#define LD_OD ld_od_s
#else
static void ld_od_c(struct ld_od *a)
{
    uint32_t ph = a->ph; int32_t xw = 255, z = a->z, r = a->r;
    const int sh = a->sh, fs = 32 - sh;
    for (int i = 0; i < LD_BLK; i++) {
        const uint32_t q = ph >> sh; const int32_t f = (int32_t)((ph << fs) >> 17), g = 32767 - f;
        const int32_t so = (a->to[q] * g + a->to[q + 1] * f) >> 15;
        const int32_t sn = (a->tn[q] * g + a->tn[q + 1] * f) >> 15;
        const int32_t y = ld_sat16((so * (32767 - xw) + sn * xw) >> 17);
        z += y - (z >> 9);
        const int32_t y2 = ld_sat16(y - (z >> 9));
        r += a->d; a->out[i] = ld_sat16((y2 * (r >> 7)) >> a->osh);
        xw += 256; ph += a->inc;
    }
    a->ph = ph; a->z = z; a->r = r;
}
#define LD_OD ld_od_c
#endif

/* the small tables the build reads: in the L1 lease (the audio thread) or the const originals (the screen) */
typedef struct { const c16 *cs, *tw; const int16_t *e2; const uint16_t *lgn; const uint8_t *br7; } ld_tabs_t;

/* ---------------- the splice: a 4-tap Catmull-Rom read of the decoded attack, gain, crossfade ---------------- */
/* per sample: j = sp >> 16, (w0 : w1, w2 : w3) = cw[(sp >> 9) & 127] (Q14), s = (sb[j] w0 + sb[j+1] w1 + sb[j+2] w2
 * + sb[j+3] w3) >> 14, s = sat16((s gm) >> gs), out = sat16((s (ws >> 9)) >> 14 + (out (wy >> 9)) >> 14);
 * ws += dws, wy += dwy (Q23), sp += step */
struct ld_spl { const int16_t *sb; int16_t *out; int32_t n; uint32_t sp, step; int32_t gm, gs, ws, dws, wy, dwy; const uint32_t *cw; };
#if defined(__bfin__) && !defined(LD_NO_ASM)
void ld_spl_s(struct ld_spl *);
#define LD_SPL ld_spl_s
#else
static void ld_spl_c(struct ld_spl *a)
{
    uint32_t sp = a->sp; int32_t ws = a->ws, wy = a->wy;
    for (int i = 0; i < a->n; i++) {
        const int16_t *p = a->sb + (sp >> 16); const uint32_t *w = a->cw + ((sp >> 9) & 127) * 2;
        int32_t s = (p[0] * (int16_t)w[0] + p[1] * (int16_t)(w[0] >> 16) + p[2] * (int16_t)w[1] + p[3] * (int16_t)(w[1] >> 16)) >> 14;
        s = ld_sat16((s * a->gm) >> a->gs);
        a->out[i] = ld_sat16(((s * (ws >> 9)) >> 14) + ((a->out[i] * (wy >> 9)) >> 14));
        ws += a->dws; wy += a->dwy; sp += a->step;
    }
}
#define LD_SPL ld_spl_c
#endif

/* ---------------- the magnitudes and phases -> X ---------------- */
/* magnitudes: per partial q, ca = a0 << 8 + (a1 - a0) wt, cb the same from b (Q8 codes between keyframes),
 * c = ca + ((cb - ca) wl) >> 8 - (tilt lgn[q] - tp) >> 8 (tp = tilt x pivot), c < 0 -> 0,
 * amp = e2[(c >> 4) & 255] >> (c >> 12)  (c >> 12 <= 22: a code past 255 is silent) */
struct ld_mag { const uint8_t *a0, *a1, *b0, *b1; const uint16_t *lgn; int16_t *amp; const int16_t *e2;
                int32_t K, wt, wl, tilt, tp; };
/* phases: per partial q, t = p0[q] << 16 (+ dth x n1), p = cs[t >> 24] interpolated by (t >> 9) & 0x7fff
 * (sub, x f truncated, add: saturating halves), X[slot] = sat(X[slot] + p x amp (truncated)) */
struct ld_phs { const uint8_t *sl; const uint32_t *dth; const int16_t *amp; c16 *X; const c16 *cs; int32_t K; uint32_t n1;
                const uint16_t *p0; };
#if defined(__bfin__) && !defined(LD_NO_ASM)
void ld_mag_s(struct ld_mag *); void ld_phs_s(struct ld_phs *);
#define LD_MAG ld_mag_s
#define LD_PHS ld_phs_s
#else
static void ld_mag_c(struct ld_mag *a)
{
    const int32_t wt = a->wt, wl = a->wl;
    for (int q = 0; q < a->K; q++) {
        const int32_t ca = (a->a0[q] << 8) + (a->a1[q] - a->a0[q]) * wt, cb = (a->b0[q] << 8) + (a->b1[q] - a->b0[q]) * wt;
        int32_t c = ca + (((cb - ca) * wl) >> 8) - ((a->tilt * a->lgn[q] - a->tp) >> 8);
        if (c < 0) c = 0;
        a->amp[q] = (int16_t)((uint16_t)a->e2[(c >> 4) & 255] >> (c >> 12));
    }
}
static void ld_phs_c(struct ld_phs *a)
{
    for (int q = 0; q < a->K; q++) {
        const uint32_t s = a->sl[q];
        const uint32_t t = ((uint32_t)a->p0[q] << 16) + ld_mul32(a->dth[q], a->n1);
        const uint32_t ix = t >> 24; const int32_t f = (int32_t)((t >> 9) & 0x7fff);
        const c16 p0 = a->cs[ix], p1 = a->cs[ix + 1];
        const c16 p = c_add(p0, c_mul(c_sub(p1, p0), c_pack(f, f)));
        const int32_t am = a->amp[q];
        a->X[s] = c_add(a->X[s], c_mul(p, c_pack(am, am)));
    }
}
#define LD_MAG ld_mag_c
#define LD_PHS ld_phs_c
#endif
static void ld_spectrum(const ld_voice_t *v, const ld_tabs_t *L, c16 *X, int16_t *amp)
{
    const int N = v->sk->N, M = 1 << (v->lgTL - 1);
    const uint32_t A = v->A, i = v->ia, i1 = i + 1 < LD_NKF ? i + 1 : i;
    const int32_t wt = i + 1 < LD_NKF ? (int32_t)(((A - ((uint32_t)ld_kb[i] << 8)) * ld_rcp[i]) >> 16) : 0;   /* Q8 */
    const ld_set_t *sb = v->wl ? v->sb : v->sa;
    struct ld_mag m = { v->sa->code + i * N, v->sa->code + i1 * N, sb->code + i * N, sb->code + i1 * N, L->lgn + 1, amp,
                        L->e2, v->K, wt, v->wl, v->tilt, v->tilt * v->piv };
    LD_MAG(&m);
    LD_T(0);
    for (int k = 0; k < M; k++) ((uint32_t *)(void *)X)[k] = 0;
    struct ld_phs p = { v->slot, v->dth, amp, X, L->cs, v->K, v->age + 1, v->p0 };
    LD_PHS(&p);
    LD_T(1);
}
#endif
