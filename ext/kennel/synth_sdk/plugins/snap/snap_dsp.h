/* SNAP's DSP: pitch detection on the live input and a pitch-synchronous overlap-add (PSOLA) shifter, integers only.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 * Design: OP1-Emulator docs/vocoder-autotune-design-2026-11-04.md sections 3 and 9. Our own code; the method is the
 * textbook YIN detector and TD-PSOLA (Autotalent is the same family; nothing is copied from it).
 *
 * One call per 64-sample block at 44.1 kHz (sn_block), after the voices of that block have published their pitch:
 *  1. input pass: the full-rate ring (sn_ring, .bss), a 1 kHz two-pole lowpass ring for the pitch marks, and two
 *     7-tap half-band stages (44.1 -> 22.05 -> 11.025 kHz) with a slow AGC into the decimated ring;
 *  2. YIN, incremental: d(tau) = sum over every second one of the last N decimated samples of (x[j] - x[j - tau])^2
 *     for tau 1..tmax+1 (all lags, half the terms: half the CPU of every sample, measured no worse on the host tests),
 *     updated per second new sample (add the new squared difference, subtract the one leaving: one multiply,
 *     (e - f)(e + f)); per block the cumulative-mean test d(tau) tau < thr sum d(1..tau) by cross-multiplying
 *     (first dip under 0.15, else under 0.25), the local minimum, a parabola (one division), then the full-rate
 *     difference of the lowpassed input at three lags over 256 samples (walked down to its minimum) and a second parabola (one division): the period in 1/256 samples;
 *     octave guard (an octave jump must persist 3 blocks), level gate, voiced hangover of 2 blocks;
 *  3. pitch marks, causal: each mark is predicted one period after the last and pulled halfway to the lowpassed
 *     waveform's peak near the last, once the input has passed it by a quarter period; seeded L + T back at a voiced
 *     onset, so a stream can start at once;
 *  4. output streams (the lead and one per held key): grain k is centred at output time ts_k on analysis mark m_k
 *     and reads x(m_k + (t - ts_k) rho) (rho: FORMANT's read rate). ts_k+1 = ts_k + the output period tt; m_k+1 is
 *     the mark nearest ts_k+1 - L (L: the fixed delay of RANGE). Each grain reaches at most one input period T past
 *     its mark and before it (a Hann window 2T wide, peak 1): with tt <= T (upshifts, ratio 1) grain k crossfades
 *     into grain k+1 over the whole interval with 0.5 - 0.5 cos (sn_xfade), the weights summing to one; with tt > T
 *     (downshifts) grain k fades out over T after its centre and k+1 fades in over T before its own (sn_seg2 /
 *     sn_segf2: a window per grain), overlapping for tt < 2T (the plain Hann sum, which dips below one in the
 *     middle: normalising it there cannot meet the gap continuously) and with silence between them past 2T. Grains
 *     longer than T would hold copies of the next input period and bring the sung pitch back. Locked (correction
 *     under one cent, FORMANT 0): m_k+1 is the next mark and ts_k+1 - ts_k its spacing, so both grains read the same
 *     delayed input and the output is exactly the input L samples late. Key periods fold by octaves into 44 .. 2048
 *     samples (1,002 .. 21.5 Hz);
 *  5. mix: lead and key voices with their gains; unvoiced input passes through unshifted (x(t - L)), crossfaded over
 *     4 blocks, the streams going on at their last period until the crossfade is over. A RANGE change keeps the note
 *     going (the streams take their next mark at the new delay, the pitch held while the detector's window refills,
 *     about 26 blocks) and crossfades the dry input from the old delay to the new; preset trim; a soft knee above
 *     -6 dBFS only (exact below it).
 * Widths (no 64-bit maths, no division per sample):
 *  - decimated samples after the AGC are clipped to +-2047, so a squared difference is < 2^24 and N = 256 of them
 *    < 2^32: d(tau) is exact in uint32 (the incremental sum may wrap in between; the true sum fits);
 *  - the search uses dd = d >> 8 (< 2^24): dd tau and sum dd(1..tau) < 158 * 2^24 < 2^32 (unsigned);
 *  - full-rate refinement: samples >> sh clipped to +-2047, squares >> 4: 256 of them < 2^31;
 *  - cubic Hermite in Q11 on int16 samples: every partial product < 2^31; the crossfade (yb - ya) c < 2^31, the two
 *    windows ya wa + yb wb < 2^31 (w <= 32767);
 *  - a grain's read offset (t - ts) rho: |t - ts| stays within min(tt, T) <= 640 samples, so Q8 x rho / 16 < 2^30.
 */
#ifndef SNAP_DSP_H
#define SNAP_DSP_H
#include <stdint.h>
#include "snap_tables.h"

#define SN_RING    4096                 /* full-rate input ring (power of two), stored twice: a read from any start
                                           index runs on linearly for up to SN_RING samples */
#define SN_RMASK   (SN_RING - 1)
#define SN_LPN     2048                 /* lowpassed ring for the marks and the refinement, stored twice (2 x SN_LPN) */
#define SN_LPMASK  (SN_LPN - 1)
#define SN_DRN     512                  /* decimated ring, stored twice (linear reads 512 back) */
#define SN_DMAX    158                  /* d[1..158]: LOW's 157 + 1 for the parabola */
#define SN_MARKS   64
#define SN_KEYS    6
#define SN_STREAMS (1 + SN_KEYS)
#define SN_TAUMIN  11                   /* decimated lag 11: 1,002 Hz */
#define SN_GATE    128                  /* level gate: -48 dBFS peak */
#define SN_BLOCK_US 1451                /* one block: 64 / 44,100 s */

enum { SN_LOW, SN_MID, SN_HIGH };       /* RANGE (page 2 green) */
enum { SN_AUTO, SN_CHROM, SN_KEYSTGT }; /* TARGET (page 2 blue) */
/* per RANGE: longest decimated lag (70 / 100 / 150 Hz), YIN window, the fixed delay L in 44.1 kHz samples */
static const int16_t sn_tau[3] = { 157, 110, 73 }, sn_win[3] = { 256, 256, 128 }, sn_delay[3] = { 705, 573, 353 };

#ifndef SN_READ_CHECK
#define SN_READ_CHECK(rel) ((void)0)    /* host tests: a read must stay inside the ring's written past */
#endif

typedef struct {
    uint32_t ts0, ts1;                  /* grain centres, output time in 1/256 samples (absolute, mod 2^32) */
    uint32_t m0, m1;                    /* their analysis marks (absolute samples) */
    uint32_t q0, q1;                    /* the marks' sequence numbers */
    int32_t dphi;                       /* crossfade phase per 1/256 sample, Q24 per interval: 2^24 / span */
    int32_t tt;                         /* output period for the next grain, Q8 */
    int32_t gain;                       /* gain at the end of the last block, Q15 */
    int32_t hw;                         /* this interval's window half-width, Q8: 0 = the whole interval (a crossfade) */
    uint8_t on, lock, resync, pad;      /* resync: RANGE changed, pick the next mark at the new delay before locking */
} sn_stream;

typedef struct {                        /* the persistent state: the L1 synth partition when the core gives it */
    int16_t dr[2 * SN_DRN];             /* decimated, AGC'd input, each sample at i and i + SN_DRN */
    uint32_t d[SN_DMAX + 2];            /* YIN difference function, d[tau] */
    uint32_t mk[SN_MARKS];              /* pitch marks (absolute samples), by sequence number & 63 */
    sn_stream st[SN_STREAMS];           /* 0 lead, 1 + v key voice v */
    int32_t h1[6], h2[6];               /* half-band histories */
    uint32_t n0;                        /* absolute index of this block's first sample */
    uint32_t dw;                        /* decimated samples since the detector's reset */
    uint32_t mk_n, mk_lo;               /* marks pushed; first valid sequence number of this voiced run */
    uint32_t blk;                       /* blocks since reset */
    int32_t lp1, lp2;                   /* mark lowpass */
    int32_t lev, lpk, dpk, agc;         /* full-rate level, its slow peak, decimated peak, AGC gain Q8 */
    int32_t per;                        /* the accepted period, Q8 full-rate samples */
    int32_t cand, cand_n;               /* octave-guard candidate */
    int32_t in_c, tgt_c, s;             /* detected pitch, lead target, correction applied: cents x 16 (MIDI * 1600) */
    int32_t key_c;                      /* KEYS: the newest key's pitch, x 16 */
    int32_t held;                       /* blocks since the lead target changed */
    int32_t cv;                         /* voiced crossfade, Q15 (32768 = all shifted) */
    int32_t dry;                        /* dry gain of the last block, Q15 */
    int32_t ap;                         /* aperiodicity of the last estimate, Q8 (0.15 = 38) */
    uint32_t rt_blk;                    /* block of the last target change */
    int32_t rt_ms;                      /* how long the lead took to reach it (within 5 cents), ms; -1 still gliding */
    int32_t lold, lfade;                /* RANGE change: the old delay, and its dry crossfade left (Q15) */
    uint8_t range, voiced, unv, mk_on, tgt_ok, key_ok, vblk, pad;  /* vblk: blocks since the voiced onset (to 255) */
} sn_state;

typedef struct {                        /* the controls of one block (snap.c from the knobs, voices and scale) */
    int32_t tau_us;                     /* SPEED: the correction's time constant, us (0: hard) */
    int32_t human;                      /* HUMAN, 0..32767 */
    int32_t rho;                        /* FORMANT read rate, Q16 (65536: none) */
    int32_t gl, gk;                     /* VOICES: lead and key-voice gains, Q15 (32768 = 1) */
    int32_t trim;                       /* preset trim, Q13 */
    int target, range, root;            /* TARGET, RANGE, scale root (0 = C) */
    uint32_t mask;                      /* scale: bit n = n semitones above the root; 0 chromatic */
    int32_t key_per[SN_KEYS];           /* held keys: period, Q8 44.1 kHz samples */
    int32_t key_gain[SN_KEYS];          /* envelope x velocity x level, Q15 */
    uint8_t key_on[SN_KEYS];
    int newest;                         /* the newest held key's voice, -1 none */
} sn_ctl;

static inline int32_t sn_clip16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
static inline int32_t sn_abs(int32_t x) { return x < 0 ? -x : x; }

/* log2(x) in Q16, x >= 1 */
static inline int32_t sn_log2q16(uint32_t x)
{
    int e = 31;
    while (e && !(x >> e)) e--;
    uint32_t n = e >= 16 ? x >> (e - 16) : x << (16 - e);          /* 1.16 */
    uint32_t f = n & 0xFFFF, k = f >> 10, r = f & 1023;
    return (e << 16) + (int32_t)(sn_log2[k] + (((sn_log2[k + 1] - sn_log2[k]) * r) >> 10));
}
/* 2^(e / 65536) in Q16; e in -16..+14 octaves */
static inline uint32_t sn_exp2q16(int32_t e)
{
    int32_t n = e >> 16;                                             /* floor */
    uint32_t f = (uint32_t)e & 0xFFFF, k = f >> 10, r = f & 1023;
    uint32_t v = sn_exp2[k] + (((sn_exp2[k + 1] - sn_exp2[k]) * r) >> 10);
    return n >= 0 ? v << n : v >> -n;
}
/* pitch of a period (1/256 samples at 44.1 kHz) as MIDI note x 1600 */
static inline int32_t sn_cents(int32_t per_q8) { return SN_K_CENTS - ((sn_log2q16((uint32_t)per_q8) * 75) >> 8); }
/* 2^(-c / 19200) in Q16 for a correction c in cents x 16: the output period's factor */
static inline uint32_t sn_ratio(int32_t c) { return sn_exp2q16(-(c * 3 + ((c * 27088) >> 16))); }

static inline void sn_reset(sn_state *s, int range)
{
    uint32_t *w = (uint32_t *)s;
    for (unsigned i = 0; i < sizeof *s / 4; i++) w[i] = 0;
    s->range = (uint8_t)range; s->agc = 256; s->rt_ms = -1;
}
/* the detector alone (RANGE changed: another window and lag range). A voiced note goes on: the streams keep their
 * marks and pick the next one at the new delay (a jump of whole pitch marks, so nothing cancels), and sn_detect holds
 * the pitch while the window refills. The dry input crossfades from the old delay to the new over 4 blocks */
static inline void sn_reset_detector(sn_state *s, int range)
{
    for (int i = 0; i < 2 * SN_DRN; i++) s->dr[i] = 0;
    for (int i = 0; i < SN_DMAX + 2; i++) s->d[i] = 0;
    s->lold = sn_delay[s->range]; s->lfade = 32768;
    s->dw = 0; s->range = (uint8_t)range;
    for (int k = 0; k < SN_STREAMS; k++) s->st[k].resync = 1;
}
/* key periods outside SN_PMIN..SN_PMAX samples (1,002 Hz .. 21.5 Hz) are folded into it by octaves: one grain a
 * period must fit the ring's past, and a block holds at most two intervals' runs per 44 samples */
#define SN_PMIN 44
#define SN_PMAX 2048
static inline int32_t sn_fold_period(uint32_t per_q8)
{
    if (!per_q8) return SN_PMIN * 256;
    while (per_q8 > SN_PMAX * 256u) per_q8 >>= 1;
    while (per_q8 < SN_PMIN * 256u) per_q8 <<= 1;
    return (int32_t)per_q8;
}

/* one new decimated sample: the incremental difference function, lags 1..tmax (C reference of sn_dupdate_asm) */
static inline void sn_dupdate_c(uint32_t *d, const int16_t *cur, int n, int tmax)
{
    const int32_t x0 = cur[0], xn = cur[-n];
    const int16_t *a = cur - 1, *b = cur - n - 1;
    for (int t = 1; t <= tmax; t++) {
        const int32_t e = x0 - *a--, f = xn - *b--;
        d[t] += (uint32_t)((e - f) * (e + f));
    }
}
#if defined(__bfin__) && !defined(SN_C_KERNEL)
void sn_dupdate_asm(uint32_t *d, const int16_t *cur, int n, int tmax);
#define sn_dupdate sn_dupdate_asm
#else
#define sn_dupdate sn_dupdate_c
#endif

/* the full-rate difference at one lag over the 256 samples ending at p (the doubled lowpassed ring: smooth near its
 * minimum, so the parabola is not biased by a saw's edges), every second sample. Samples >> sh where the slow peak
 * follower >> sh <= 2047: the lowpass never exceeds its input, and the follower loses < 6 % over the 20 ms read, so a
 * difference stays under 4,320, a square >> 2 under 2^22.2 and 128 of them under 2^32. */
static inline uint32_t sn_dfull(const int16_t *p, int lag, int sh)
{
    uint32_t d = 0;
    const int16_t *q = p - lag;
    for (int j = 0; j < 256; j += 2) {
        const int32_t e = (p[-j] >> sh) - (q[-j] >> sh);
        d += (uint32_t)(e * e) >> 2;
    }
    return d;
}
/* parabola through (-1, a) (0, b) (1, c): the minimum's offset in Q8, -128..128 (one division); the three are scaled
 * down together until num * 128 fits */
static inline int32_t sn_parabola(uint32_t ua, uint32_t ub, uint32_t uc)
{
    while ((ua | ub | uc) >> 22) { ua >>= 1; ub >>= 1; uc >>= 1; }
    const int32_t a = (int32_t)ua, b = (int32_t)ub, c = (int32_t)uc;
    int32_t den = a - 2 * b + c, num = a - c;
    if (den <= 0) return 0;
    int32_t p = (num * 128) / den;
    return p > 128 ? 128 : p < -128 ? -128 : p;
}

/* input pass: rings, decimation, the incremental difference function */
static inline void sn_input(sn_state *s, int16_t *ring, int16_t *lpr, const int16_t *in)
{
    int32_t z[70], y1[38], pk = 0, dp = 0;
    const int n = sn_win[s->range], tmax = sn_tau[s->range] + 1;
    for (int i = 0; i < 6; i++) { z[i] = s->h1[i]; y1[i] = s->h2[i]; }
    for (int i = 0; i < 64; i++) {
        const int32_t x = in[i];
        const uint32_t j = (s->n0 + (uint32_t)i) & SN_RMASK;
        ring[j] = (int16_t)x;
        ring[SN_RING + j] = (int16_t)x;
        s->lp1 += ((x - s->lp1) * 4362) >> 15;                      /* two one-poles at about 1 kHz */
        s->lp2 += ((s->lp1 - s->lp2) * 4362) >> 15;
        const uint32_t k = (s->n0 + (uint32_t)i) & SN_LPMASK;
        lpr[k] = lpr[k + SN_LPN] = (int16_t)s->lp2;
        const int32_t a = sn_abs(x);
        if (a > pk) pk = a;
        z[6 + i] = x;
    }
    for (int j = 0; j < 32; j++) {                                   /* half-band [-1 0 9 16 9 0 -1] / 32 */
        const int32_t *c = z + 2 * j;
        y1[6 + j] = (16 * c[3] + 9 * (c[2] + c[4]) - c[0] - c[6]) >> 5;
    }
    for (int i = 0; i < 6; i++) { s->h1[i] = z[64 + i]; s->h2[i] = y1[32 + i]; }
    for (int j = 0; j < 16; j++) {
        const int32_t *c = y1 + 2 * j;
        int32_t y = (16 * c[3] + 9 * (c[2] + c[4]) - c[0] - c[6]) >> 5;
        if (sn_abs(y) > dp) dp = sn_abs(y);
        y = (y * s->agc) >> 8;
        y = y > 2047 ? 2047 : y < -2047 ? -2047 : y;
        const uint32_t w = s->dw & (SN_DRN - 1);
        s->dr[w] = s->dr[w + SN_DRN] = (int16_t)y;
        if (!(s->dw & 1)) sn_dupdate(s->d, s->dr + w + SN_DRN, n, tmax);   /* every second sample: half the work */
        s->dw++;
    }
    s->lev = pk > s->lev ? pk : s->lev - (s->lev >> 4);
    s->lpk = pk > s->lpk ? pk : s->lpk - (s->lpk >> 8);
    s->dpk = dp > s->dpk ? dp : s->dpk - (s->dpk >> 6);
    /* AGC: the decimated peak to about 1,500 of 2,047; down by at most 1/16 a block, up by at most 1/64 */
    int32_t g = s->dpk > 24 ? (1500 << 8) / s->dpk : 16000;
    if (g > 16000) g = 16000;
    if (g < 16) g = 16;
    if (g < s->agc) { int32_t lo = s->agc - (s->agc >> 4); s->agc = g < lo ? lo : g; }
    else { int32_t hi = s->agc + (s->agc >> 6) + 1; s->agc = g > hi ? hi : g; }
}

/* the period estimate of this block (0: none) */
static inline int32_t sn_estimate(sn_state *s, const int16_t *lpr)
{
    const int tmax = sn_tau[s->range];
    if (s->dw < (uint32_t)(sn_win[s->range] + tmax + 2) || s->lev < SN_GATE) return 0;
    uint32_t S = 0, s15 = 0;
    int f15 = 0, f25 = 0;
    for (int t = 1; t <= tmax; t++) {
        const uint32_t dd = s->d[t] >> 8;
        S += dd;
        if (t < SN_TAUMIN || f15) continue;
        const uint32_t lhs = dd * (uint32_t)t, k = S >> 10;
        if (lhs < k * 154u) { f15 = t; s15 = S; }
        else if (!f25 && lhs < k * 256u) { f25 = t; s15 = S; }
    }
    int t = f15 ? f15 : f25;
    if (!t) return 0;
    {   /* aperiodicity at the first dip, Q8 (one division) */
        const uint32_t q = s15 >> 8;
        s->ap = q ? (int32_t)(((s->d[t] >> 8) * (uint32_t)t) / q) : 255;
    }
    while (t < tmax && s->d[t + 1] < s->d[t]) t++;
    if (t <= SN_TAUMIN - 1) t = SN_TAUMIN;
    const int32_t fr = sn_parabola(s->d[t - 1], s->d[t], s->d[t + 1]);
    const int32_t p0 = ((t << 8) + fr) * 4;                         /* full-rate period, Q8 */
    /* refine at full rate: three lags over the last 256 samples */
    int lc = (p0 + 128) >> 8;
    int sh = 0;
    while ((s->lpk >> sh) > 2047) sh++;
    /* the window's centre on the audio being shifted now, L back (not the newest): the period then belongs to it */
    const int32_t back = sn_delay[s->range] - 128 - 64;
    const int16_t *pe = lpr + ((s->n0 + 63 - (uint32_t)(back > 0 ? back : 0)) & SN_LPMASK) + SN_LPN;
    uint32_t da = sn_dfull(pe, lc - 1, sh), db = sn_dfull(pe, lc, sh), dc = sn_dfull(pe, lc + 1, sh);
    for (int k = 0; k < 4 && (da < db || dc < db); k++) {          /* walk down to the minimum, at most 4 lags */
        if (da < dc) { dc = db; db = da; lc--; da = sn_dfull(pe, lc - 1, sh); }
        else { da = db; db = dc; lc++; dc = sn_dfull(pe, lc + 1, sh); }
    }
    if (db <= da && db <= dc) return (lc << 8) + sn_parabola(da, db, dc);
    return p0;
}

/* detection: the accepted period, voiced or not */
static inline void sn_detect(sn_state *s, const int16_t *lpr)
{
    const int32_t p = sn_estimate(s, lpr);
    if (p) {
        if (s->voiced && s->per) {
            const int32_t q = s->per;
            const int oct = (p * 100 > q * 185 && p * 100 < q * 215) || (p * 200 > q * 93 && p * 200 < q * 107);
            if (oct) {
                if (s->cand_n && sn_abs(p - s->cand) * 32 < s->cand) s->cand_n++;
                else { s->cand = p; s->cand_n = 1; }
                if (s->cand_n >= 3) { s->per = p; s->cand_n = 0; }
            } else { s->per = p; s->cand_n = 0; }
        } else { s->per = p; s->cand_n = 0; }
        s->unv = 0;
        if (!s->voiced) { s->voiced = 1; s->mk_on = 0; s->s = 0; s->tgt_ok = 0; s->vblk = 0; }   /* a new note: no hysteresis yet */
        if (s->vblk < 255) s->vblk++;
        s->in_c = sn_cents(s->per);
    } else if (s->voiced && !(s->dw < (uint32_t)(sn_win[s->range] + sn_tau[s->range] + 2) && s->lev >= SN_GATE) && ++s->unv >= 3) {
        s->voiced = 0; s->mk_on = 0;                                 /* (a window refilling after a RANGE change holds) */
    }
}

static inline uint32_t sn_peak(const int16_t *lpr, uint32_t a, uint32_t b)
{   /* the doubled ring: a linear scan from a's slot */
    const int16_t *p = lpr + (a & SN_LPMASK);
    const int n = (int)(b - a);
    int best = 0;
    int32_t v = p[0];
    for (int i = 1; i <= n; i++) if (p[i] > v) { v = p[i]; best = i; }
    return a + (uint32_t)best;
}
/* causal pitch marks: seed at a voiced onset, then one new mark each time the input passes the newest by T/4 */
static inline void sn_marks(sn_state *s, const int16_t *lpr)
{
    const int32_t T = (s->per + 128) >> 8, h = T >> 2, L = sn_delay[s->range];
    const uint32_t end = s->n0 + 63;
    if (!s->mk_on) {
        const uint32_t c = s->n0 - (uint32_t)(L + T);
        s->mk_lo = s->mk_n;
        s->mk[s->mk_n++ & (SN_MARKS - 1)] = sn_peak(lpr, c - (uint32_t)h, c + (uint32_t)h);
        s->mk_on = 1;
    }
    for (;;) {
        const uint32_t m = s->mk[(s->mk_n - 1) & (SN_MARKS - 1)];
        if ((int32_t)(m + (uint32_t)h - end) > 0) break;
        const int32_t e = (int32_t)(sn_peak(lpr, m - (uint32_t)h, m + (uint32_t)h) - m);
        s->mk[s->mk_n++ & (SN_MARKS - 1)] = m + (uint32_t)(T + (e >> 1));
    }
}
static inline uint32_t sn_mk_lo(const sn_state *s)
{
    const uint32_t lo = s->mk_n > SN_MARKS ? s->mk_n - SN_MARKS : 0;
    return (int32_t)(s->mk_lo - lo) > 0 ? s->mk_lo : lo;
}

/* the next grain of a stream: grain 1 becomes grain 0, and a new grain 1 */
static inline void sn_next(const sn_state *s, sn_stream *st, int32_t rho)
{
    const int32_t L = sn_delay[s->range];
    const uint32_t lo = sn_mk_lo(s), n0 = s->n0;
    st->ts0 = st->ts1; st->m0 = st->m1; st->q0 = st->q1;
    /* each grain reaches at most one input period past its mark (and before it): the window's half-width */
    const int32_t hmax = s->per > (SN_PMIN << 8) ? s->per : (SN_PMIN << 8);
    int locked = 0;
    if (st->lock && !st->resync && st->q0 + 1 < s->mk_n && (int32_t)(st->q0 - lo) >= 0) {
        locked = 1;
        st->q1 = st->q0 + 1;
        st->m1 = s->mk[st->q1 & (SN_MARKS - 1)];
        st->ts1 = st->ts0 + ((st->m1 - st->m0) << 8);
    } else {
        st->ts1 = st->ts0 + (uint32_t)st->tt;
        const int32_t c1 = (int32_t)(st->ts1 - (n0 << 8)) >> 8, want = c1 - L;   /* relative to the block start */
        uint32_t j = (int32_t)(st->q0 - lo) >= 0 ? st->q0 : lo;
        if ((int32_t)(j - s->mk_n) >= 0) j = s->mk_n - 1;
        while (j + 1 < s->mk_n && (int32_t)(s->mk[(j + 1) & (SN_MARKS - 1)] - n0) <= want) j++;
        while (j > lo && (int32_t)(s->mk[j & (SN_MARKS - 1)] - n0) > want) j--;
        if (j + 1 < s->mk_n) {
            const int32_t a = (int32_t)(s->mk[j & (SN_MARKS - 1)] - n0), b = (int32_t)(s->mk[(j + 1) & (SN_MARKS - 1)] - n0);
            if (b - want < want - a) j++;
        }
        /* the grain must not read ahead of the input: D = ts - m >= reach |rho - 1| + 4 (reach: min(tt, hmax)) */
        const int32_t reach = st->tt < hmax ? st->tt : hmax;
        const int32_t dmin = (((reach >> 8) * sn_abs(rho - 65536)) >> 16) + 4;
        while (j > lo && c1 - (int32_t)(s->mk[j & (SN_MARKS - 1)] - n0) < dmin) j--;
        st->q1 = j; st->m1 = s->mk[j & (SN_MARKS - 1)];
        st->resync = 0;
    }
    int32_t span = (int32_t)(st->ts1 - st->ts0);
    if (span < 256) { span = 256; st->ts1 = st->ts0 + 256; }
    /* up to one input period apart (upshifts, ratio 1, locked): grain k crossfades into grain k+1 over the whole
     * interval. Further apart (downshifts): each grain's half Hann window is one input period wide, k fading out over
     * hmax after its centre and k+1 fading in over hmax before its own, with a gap between them past 2 hmax */
    st->hw = locked || span <= hmax ? 0 : hmax;
    st->dphi = (1 << 24) / (st->hw ? st->hw : span);
}
/* start a stream at this block: grain 0 on the latest mark m with m + L <= block start, so its delay is exactly L */
static inline int sn_stream_start(const sn_state *s, sn_stream *st, int32_t rho)
{
    const int32_t L = sn_delay[s->range];
    const uint32_t lo = sn_mk_lo(s);
    if ((int32_t)(s->mk_n - lo) <= 0) return 0;
    uint32_t j = s->mk_n - 1;
    while (j > lo && (int32_t)(s->mk[j & (SN_MARKS - 1)] - s->n0) + L > 0) j--;
    st->q1 = j; st->m1 = s->mk[j & (SN_MARKS - 1)];
    st->ts1 = (st->m1 + (uint32_t)L) << 8;
    st->resync = 0;                                                  /* a new start is at the current delay already */
    if ((int32_t)(st->ts1 - (s->n0 << 8)) > 0) st->ts1 = s->n0 << 8;  /* defensive: no mark old enough */
    sn_next(s, st, rho);
    for (int guard = 0; guard < 64 && (int32_t)(st->ts1 - (s->n0 << 8)) <= 0; guard++) sn_next(s, st, rho);
    st->on = 1;
    return 1;
}
/* Catmull-Rom weights for a fixed fraction f (Q16) in Q14, summing to 16384 (f = 0: 0, 16384, 0, 0, so a whole-sample
 * read returns the sample itself) */
static inline void sn_weights(int32_t f, int32_t *w)
{
    const int32_t x = f >> 2, x2 = (x * x) >> 14, x3 = (x2 * x) >> 14;                 /* Q14 */
    w[0] = (-x3 + 2 * x2 - x) >> 1;
    w[2] = (-3 * x3 + 4 * x2 + x) >> 1;
    w[3] = (x3 - x2) >> 1;
    w[1] = 16384 - w[0] - w[2] - w[3];
}
/* One run of a stream with no formant shift: the fraction is fixed over the run, so each grain is a 4-tap FIR read at
 * whole steps (linear: the ring's guard holds a block past its end). C reference of snap_kernel.S's sn_seg_asm:
 *   ya = sat16(sum wa_i ra[k+i] >> 14), yb likewise, y = ya + (sat16(yb - ya) c >> 15), c = xf[ph >> 15];
 *   unity: acc[k] += y; else acc[k] += sat16(y) (gq >> 16) >> 15 (the caller keeps gq <= 32767 << 16).
 * Offsets are fixed: the asm reads them. */
typedef struct {
    const int16_t *ra, *rb;             /* 0, 4: each grain's first tap (position - 1) */
    int32_t w[4];                       /* 8: Q14 weights, grain b's in the high half, grain a's in the low */
    uint32_t ph, dph;                   /* 24, 28: crossfade phase (xf[ph >> 15]) and its step per sample */
    int32_t gq, dg;                     /* 32, 36: gain << 16 and its step per sample; gq is written back */
    const int16_t *xf;                  /* 40 */
    int32_t *acc;                       /* 44 */
    int32_t n, unity;                   /* 48, 52 */
    uint32_t pha; int32_t dpha;         /* 56, 60: sn_seg2 only, grain a's own phase (xf[pha >> 15]) and step */
} sn_seg_t;
static inline void sn_seg_c(sn_seg_t *g)
{
    const int16_t *ra = g->ra, *rb = g->rb;
    uint32_t ph = g->ph;
    int32_t gq = g->gq;
    for (int k = 0; k < g->n; k++, ra++, rb++) {
        int32_t sa = 0, sb = 0;
        for (int i = 0; i < 4; i++) { sa += (int16_t)g->w[i] * ra[i]; sb += (int16_t)(g->w[i] >> 16) * rb[i]; }
        const int32_t ya = sn_clip16(sa >> 14), yb = sn_clip16(sb >> 14);
        const int32_t y = ya + ((sn_clip16(yb - ya) * g->xf[ph >> 15]) >> 15);
        if (g->unity) g->acc[k] += y;
        else g->acc[k] += (sn_clip16(y) * (gq >> 16)) >> 15;
        ph += g->dph; gq += g->dg;
    }
    if (!g->unity) g->gq = gq;                   /* unity: the gain is not used */
}
/* The same run with a window of its own for each grain (downshift intervals: grain k fading out, k+1 fading in, each
 * over one input period, so their weights need not add up to one). C reference of snap_kernel.S's sn_seg2_asm:
 *   ya, yb as in sn_seg_c, y = sat16((ya xf[pha >> 15] + yb xf[ph >> 15]) >> 15) (< 2^31: xf <= 32767),
 *   acc[k] += y (gq >> 16) >> 15 (always the gain: unity is not used); ph += dph, pha += dpha (dpha may be negative or 0;
 *   a silent grain: its phase 0 and step 0, xf[0] = 0, its taps anywhere readable). */
static inline void sn_seg2_c(sn_seg_t *g)
{
    const int16_t *ra = g->ra, *rb = g->rb;
    uint32_t ph = g->ph, pha = g->pha;
    int32_t gq = g->gq;
    for (int k = 0; k < g->n; k++, ra++, rb++) {
        int32_t sa = 0, sb = 0;
        for (int i = 0; i < 4; i++) { sa += (int16_t)g->w[i] * ra[i]; sb += (int16_t)(g->w[i] >> 16) * rb[i]; }
        const int32_t ya = sn_clip16(sa >> 14), yb = sn_clip16(sb >> 14);
        const int32_t y = sn_clip16((ya * g->xf[pha >> 15] + yb * g->xf[ph >> 15]) >> 15);
        g->acc[k] += (y * (gq >> 16)) >> 15;
        ph += g->dph; pha += (uint32_t)g->dpha; gq += g->dg;
    }
    g->gq = gq;
}
#if defined(__bfin__) && !defined(SN_C_KERNEL)
void sn_seg_asm(sn_seg_t *g);
void sn_seg2_asm(sn_seg_t *g);
#define sn_seg sn_seg_asm
#define sn_seg2 sn_seg2_asm
#else
#define sn_seg sn_seg_c
#define sn_seg2 sn_seg2_c
#endif

/* One run of a stream with FORMANT: each read moves by rho a sample, so its fraction changes every sample and the
 * Catmull-Rom weights come from sn_crt at 1/64 sample (phase error < 1/128 sample). Positions are Q16 indices into the
 * doubled ring (a run never passes its end). C reference of snap_kernel.S's sn_segf_asm:
 *   ya = sat16(sum crt[(fa >> 10) & 63][i] ring[(fa >> 16) + i] >> 14), yb likewise, y = ya + (sat16(yb - ya) c >> 15),
 *   acc[k] += sat16(y) (gq >> 16) >> 15 (never unity: the caller keeps gq <= 32767 << 16); fa, fb += rho. */
typedef struct {
    const int16_t *ring;                /* 0 */
    uint32_t fa, fb;                    /* 4, 8 */
    int32_t rho;                        /* 12 */
    uint32_t ph, dph;                   /* 16, 20 */
    int32_t gq, dg;                     /* 24, 28: written back */
    const int16_t *xf, *crt;            /* 32, 36 */
    int32_t *acc;                       /* 40 */
    int32_t n;                          /* 44 */
    uint32_t pha; int32_t dpha;         /* 48, 52: sn_segf2 only, as in sn_seg_t */
} sn_segf_t;
static inline void sn_segf_c(sn_segf_t *g)
{
    uint32_t fa = g->fa, fb = g->fb, ph = g->ph;
    int32_t gq = g->gq;
    for (int k = 0; k < g->n; k++) {
        const int16_t *r = g->ring + (fa >> 16), *w = g->crt + 4 * ((fa >> 10) & 63);
        const int32_t ya = sn_clip16((w[0] * r[0] + w[1] * r[1] + w[2] * r[2] + w[3] * r[3]) >> 14);
        r = g->ring + (fb >> 16); w = g->crt + 4 * ((fb >> 10) & 63);
        const int32_t yb = sn_clip16((w[0] * r[0] + w[1] * r[1] + w[2] * r[2] + w[3] * r[3]) >> 14);
        const int32_t y = ya + ((sn_clip16(yb - ya) * g->xf[ph >> 15]) >> 15);
        g->acc[k] += (sn_clip16(y) * (gq >> 16)) >> 15;
        gq += g->dg; fa += (uint32_t)g->rho; fb += (uint32_t)g->rho; ph += g->dph;
    }
    g->gq = gq;
}
/* FORMANT's run with a window per grain (C reference of sn_segf2_asm): ya, yb as in sn_segf_c, y as in sn_seg2_c */
static inline void sn_segf2_c(sn_segf_t *g)
{
    uint32_t fa = g->fa, fb = g->fb, ph = g->ph, pha = g->pha;
    int32_t gq = g->gq;
    for (int k = 0; k < g->n; k++) {
        const int16_t *r = g->ring + (fa >> 16), *w = g->crt + 4 * ((fa >> 10) & 63);
        const int32_t ya = sn_clip16((w[0] * r[0] + w[1] * r[1] + w[2] * r[2] + w[3] * r[3]) >> 14);
        r = g->ring + (fb >> 16); w = g->crt + 4 * ((fb >> 10) & 63);
        const int32_t yb = sn_clip16((w[0] * r[0] + w[1] * r[1] + w[2] * r[2] + w[3] * r[3]) >> 14);
        const int32_t y = sn_clip16((ya * g->xf[pha >> 15] + yb * g->xf[ph >> 15]) >> 15);
        g->acc[k] += (y * (gq >> 16)) >> 15;
        gq += g->dg; fa += (uint32_t)g->rho; fb += (uint32_t)g->rho; ph += g->dph; pha += (uint32_t)g->dpha;
    }
    g->gq = gq;
}
#if defined(__bfin__) && !defined(SN_C_KERNEL)
void sn_segf_asm(sn_segf_t *g);
void sn_segf2_asm(sn_segf_t *g);
#define sn_segf sn_segf_asm
#define sn_segf2 sn_segf2_asm
#else
#define sn_segf sn_segf_c
#define sn_segf2 sn_segf2_c
#endif

typedef struct { const int16_t *ring, *xf; int32_t *acc; uint32_t n0; int32_t g0q, dg, rho, rq12; uint32_t dph; int unity; } sn_runc;
#ifndef SN_PH_CHECK
#define SN_PH_CHECK(ph, d, n) ((void)0)   /* host tests: a phase stays inside xf over the run */
#endif
/* samples t..te-1 of the block: grain a read from pa, grain b from pb (Q16 positions relative to the block start, at
 * sample t), crossfaded from a to b by xf[ph >> 15] (ph at sample t, r->dph a sample) */
static inline void sn_run(const sn_runc *r, int t, int te, int32_t pa, int32_t pb, uint32_t ph)
{
    const int n = te - t;
    if (n <= 0) return;
    const int32_t gq = r->g0q + r->dg * t;
    const uint32_t n0 = r->n0;
    SN_PH_CHECK(ph, r->dph, n);
    if (r->rho == 65536) {
        int32_t wa[4], wb[4];
        SN_READ_CHECK(pa >> 16); SN_READ_CHECK((pa >> 16) + n - 1);
        SN_READ_CHECK(pb >> 16); SN_READ_CHECK((pb >> 16) + n - 1);
        sn_weights(pa & 0xFFFF, wa); sn_weights(pb & 0xFFFF, wb);
        sn_seg_t sg;
        sg.ra = r->ring + ((n0 + (uint32_t)(pa >> 16) - 1) & SN_RMASK);
        sg.rb = r->ring + ((n0 + (uint32_t)(pb >> 16) - 1) & SN_RMASK);
        for (int i = 0; i < 4; i++) sg.w[i] = (int32_t)((uint32_t)wb[i] << 16 | (uint16_t)wa[i]);
        sg.ph = ph; sg.dph = r->dph; sg.gq = gq; sg.dg = r->dg; sg.xf = r->xf; sg.acc = r->acc + t; sg.n = n; sg.unity = r->unity;
        sn_seg(&sg);
        return;
    }
    SN_READ_CHECK(pa >> 16); SN_READ_CHECK((pa + (n - 1) * r->rho) >> 16);
    SN_READ_CHECK(pb >> 16); SN_READ_CHECK((pb + (n - 1) * r->rho) >> 16);
    sn_segf_t sg;
    sg.ring = r->ring;
    sg.fa = (((n0 + (uint32_t)(pa >> 16) - 1) & SN_RMASK) << 16) | ((uint32_t)pa & 0xFFFF);
    sg.fb = (((n0 + (uint32_t)(pb >> 16) - 1) & SN_RMASK) << 16) | ((uint32_t)pb & 0xFFFF);
    sg.rho = r->rho; sg.ph = ph; sg.dph = r->dph; sg.gq = gq; sg.dg = r->dg; sg.xf = r->xf; sg.crt = &sn_crt[0][0];
    sg.acc = r->acc + t; sg.n = n;
    sn_segf(&sg);
}
/* the same with a window per grain (sn_seg2 / sn_segf2): grain a weighted xf[pha >> 15], pha falling by dph a sample,
 * grain b xf[phb >> 15], rising; SN_SILENT for a grain that is not sounding (phase and step 0: xf[0] = 0; its reads go
 * to the other grain's samples) */
#define SN_SILENT ((int32_t)0x80000000)
static inline void sn_run2(const sn_runc *r, int t, int te, int32_t pa, uint32_t pha, int32_t pb, uint32_t phb)
{
    const int n = te - t;
    if (n <= 0) return;
    const int32_t gq = r->g0q + r->dg * t;
    const uint32_t n0 = r->n0;
    int32_t dpha = -(int32_t)r->dph, dphb = (int32_t)r->dph;
    if (pa == SN_SILENT) { pa = pb; pha = 0; dpha = 0; }
    else { SN_READ_CHECK(pa >> 16); SN_READ_CHECK((pa + (n - 1) * r->rho) >> 16); SN_PH_CHECK(pha, dpha, n); }
    if (pb == SN_SILENT) { pb = pa; phb = 0; dphb = 0; }
    else { SN_READ_CHECK(pb >> 16); SN_READ_CHECK((pb + (n - 1) * r->rho) >> 16); SN_PH_CHECK(phb, dphb, n); }
    if (r->rho == 65536) {
        int32_t wa[4], wb[4];
        sn_weights(pa & 0xFFFF, wa); sn_weights(pb & 0xFFFF, wb);
        sn_seg_t sg;
        sg.ra = r->ring + ((n0 + (uint32_t)(pa >> 16) - 1) & SN_RMASK);
        sg.rb = r->ring + ((n0 + (uint32_t)(pb >> 16) - 1) & SN_RMASK);
        for (int i = 0; i < 4; i++) sg.w[i] = (int32_t)((uint32_t)wb[i] << 16 | (uint16_t)wa[i]);
        sg.ph = phb; sg.dph = (uint32_t)dphb; sg.pha = pha; sg.dpha = dpha;
        sg.gq = gq; sg.dg = r->dg; sg.xf = r->xf; sg.acc = r->acc + t; sg.n = n; sg.unity = 0;
        sn_seg2(&sg);
        return;
    }
    sn_segf_t sg;
    sg.ring = r->ring;
    sg.fa = (((n0 + (uint32_t)(pa >> 16) - 1) & SN_RMASK) << 16) | ((uint32_t)pa & 0xFFFF);
    sg.fb = (((n0 + (uint32_t)(pb >> 16) - 1) & SN_RMASK) << 16) | ((uint32_t)pb & 0xFFFF);
    sg.rho = r->rho; sg.ph = phb; sg.dph = (uint32_t)dphb; sg.pha = pha; sg.dpha = dpha;
    sg.gq = gq; sg.dg = r->dg; sg.xf = r->xf; sg.crt = &sn_crt[0][0]; sg.acc = r->acc + t; sg.n = n;
    sn_segf2(&sg);
}

/* render one stream into acc, its gain ramping from st->gain to g over the block (unity: both 32768, exact). A grain's
 * read position at sample t: its mark + (t - its centre) rho, Q16 relative to the block start; t - centre stays within
 * the window (one input period, or the interval when that is shorter), so the product fits 32 bits */
static inline void sn_stream_run(const sn_state *s, sn_stream *st, const int16_t *ring, const int16_t *xf, int32_t *acc,
                                 int32_t g, int32_t rho)
{
    const uint32_t n0 = s->n0, n0q = n0 << 8;
    sn_runc r;
    r.ring = ring; r.xf = xf; r.acc = acc; r.n0 = n0; r.rho = rho; r.rq12 = rho >> 4;
    r.unity = g == 32768 && st->gain == 32768 && rho == 65536;
    const int32_t g0 = st->gain > 32767 ? 32767 : st->gain, g1 = g > 32767 ? 32767 : g;
    r.g0q = g0 << 16;
    r.dg = (g1 - g0) * 1024;
    int t = 0;
    while (t < 64) {
        const int32_t a = (int32_t)(st->ts0 - n0q), b = (int32_t)(st->ts1 - n0q);
        if (b <= (t << 8)) { sn_next(s, st, rho); continue; }
        int te = (b + 255) >> 8;
        if (te > 64) te = 64;
        const int32_t ma = (int32_t)(st->m0 - n0) * 65536, mb = (int32_t)(st->m1 - n0) * 65536;
        r.dph = (uint32_t)st->dphi << 8;
        if (!st->hw) {                                               /* one crossfade over the whole interval */
            const int32_t u = (t << 8) - a;
            sn_run(&r, t, te, ma + ((u * r.rq12) >> 4), mb + ((((t << 8) - b) * r.rq12) >> 4), (uint32_t)(u * st->dphi));
        } else {      /* grain k sounds before a + h (fading out), grain k+1 from b - h (fading in); both, one or none */
            const int32_t h = st->hw;
            int ae = (a + h + 255) >> 8, bs = (b - h + 255) >> 8;
            if (ae > te) ae = te;
            if (ae < t) ae = t;
            if (bs < t) bs = t;
            if (bs > te) bs = te;
            const int cut[4] = { t, ae < bs ? ae : bs, ae < bs ? bs : ae, te };
            for (int k = 0; k < 3; k++) {
                const int x = cut[k];
                if (cut[k + 1] <= x) continue;
                const int aon = x < ae, bon = x >= bs;
                if (!aon && !bon) continue;                          /* the gap between the two windows */
                const int32_t ua = (x << 8) - a, ub = (x << 8) - (b - h);
                sn_run2(&r, x, cut[k + 1], aon ? ma + ((ua * r.rq12) >> 4) : SN_SILENT, aon ? (uint32_t)((h - ua) * st->dphi) - 1 : 0,
                        bon ? mb + (((ub - h) * r.rq12) >> 4) : SN_SILENT, bon ? (uint32_t)(ub * st->dphi) : 0);
            }
        }
        t = te;
    }
    st->gain = g;
}

/* the nearest allowed note to the detected pitch (x 1600), with 40 cents of hysteresis around the current one */
static inline int32_t sn_nearest(const sn_state *s, const sn_ctl *c)
{
    const uint32_t mask = (c->target == SN_AUTO && c->mask) ? c->mask : 0xFFF;
    const int32_t r = (s->in_c + 800) / 1600;
    int32_t best = r * 1600, bd = 1 << 30;
    for (int k = 0; k <= 6; k++)
        for (int sg = -1; sg <= 1; sg += 2) {
            const int32_t n = r + sg * k;
            const int pc = ((n - c->root) % 12 + 12) % 12;
            if (!(mask >> pc & 1)) continue;
            const int32_t dd = sn_abs(s->in_c - n * 1600);
            if (dd < bd) { bd = dd; best = n * 1600; }
        }
    /* the first 16 blocks of a note (23 ms) follow the nearest note: until the refinement window (L back) is all inside the note, its estimate can still move */
    if (s->tgt_ok && s->vblk > 16 && best != s->tgt_c && bd + 640 >= sn_abs(s->in_c - s->tgt_c)) {
        const uint32_t pc = (uint32_t)((((s->tgt_c / 1600) - c->root) % 12 + 12) % 12);
        if (mask >> pc & 1) return s->tgt_c;                          /* keep it while it is still in the scale */
    }
    return best;
}

/* the lead: target, HUMAN's tolerance and slow-down, SPEED's glide; returns the output period for new grains */
static inline int32_t sn_lead(sn_state *s, const sn_ctl *c)
{
    int32_t tg;
    if (c->target == SN_KEYSTGT && c->newest >= 0) { s->key_c = sn_cents(c->key_per[c->newest]); s->key_ok = 1; }
    if (c->target == SN_KEYSTGT && s->key_ok) tg = s->key_c;
    else tg = sn_nearest(s, c);
    if (!s->tgt_ok || tg != s->tgt_c) { s->tgt_c = tg; s->tgt_ok = 1; s->held = 0; s->rt_blk = s->blk; s->rt_ms = -1; }
    else s->held++;
    int32_t d = s->tgt_c - s->in_c;
    const int32_t tol = (640 * c->human) >> 15;                      /* up to 40 cents */
    if (tol > 0 && sn_abs(d) < tol) d = d * sn_abs(d) / tol;
    if (d > 24 * 1600) d = 24 * 1600;
    if (d < -24 * 1600) d = -24 * 1600;
    int32_t tau = c->tau_us;
    if (s->held > 103) tau += (tau * 3 * (c->human >> 7)) >> 8;     /* held > 150 ms: up to 4x slower */
    const int32_t alpha = tau <= 0 ? 32768 : (SN_BLOCK_US * 32768) / (tau + SN_BLOCK_US);
    if (alpha >= 32767) s->s = d;
    else s->s += (((d - s->s) >> 2) * alpha) >> 13;
    if (s->rt_ms < 0 && sn_abs(s->in_c + s->s - s->tgt_c) < 80) s->rt_ms = (int32_t)((s->blk - s->rt_blk) * SN_BLOCK_US / 1000);
    s->st[0].lock = sn_abs(s->s) < 16 && c->rho == 65536;
    const uint32_t r = sn_ratio(s->s);
    return (int32_t)(((uint32_t)(s->per >> 4) * (r >> 4)) >> 8);
}

/* one block: in[64] -> out[64] */
static inline void sn_block(sn_state *s, int16_t *ring, int16_t *lpr, const int16_t *xf, const int16_t *in, int16_t *out,
                            const sn_ctl *c)
{
    if (c->range != s->range) sn_reset_detector(s, c->range);
    sn_input(s, ring, lpr, in);
    sn_detect(s, lpr);
    const int32_t L = sn_delay[s->range], rho = c->rho;
    int32_t acc[64];
    for (int i = 0; i < 64; i++) acc[i] = 0;
    int anykey = 0;
    for (int v = 0; v < SN_KEYS; v++) anykey |= c->key_on[v];
    if (s->voiced) {
        sn_marks(s, lpr);
        sn_stream *ld = &s->st[0];
        ld->tt = sn_lead(s, c);
        if (!ld->on) { ld->gain = c->gl; sn_stream_start(s, ld, rho); }
        if (ld->on) sn_stream_run(s, ld, ring, xf, acc, c->gl, rho);
        for (int v = 0; v < SN_KEYS; v++) {
            sn_stream *st = &s->st[1 + v];
            if (!c->key_on[v]) { st->on = 0; continue; }
            st->tt = c->key_per[v]; st->lock = 0;
            if (!st->on) { st->gain = 0; sn_stream_start(s, st, rho); }
            if (st->on) sn_stream_run(s, st, ring, xf, acc, (c->key_gain[v] * c->gk) >> 15, rho);
        }
    } else if (s->cv > 0) {                                          /* unvoiced, still crossfading to the dry input: the */
        sn_stream *ld = &s->st[0];                                   /* streams go on at their last period, no new marks */
        if (ld->on) sn_stream_run(s, ld, ring, xf, acc, c->gl, rho);
        for (int v = 0; v < SN_KEYS; v++) {
            sn_stream *st = &s->st[1 + v];
            if (!c->key_on[v]) { st->on = 0; continue; }
            st->tt = c->key_per[v];
            if (st->on) sn_stream_run(s, st, ring, xf, acc, (c->key_gain[v] * c->gk) >> 15, rho);
        }
    } else
        for (int k = 0; k < SN_STREAMS; k++) s->st[k].on = 0;
    /* mix: shifted streams against the unshifted input, x(t - L) */
    int32_t dg = c->gl > (anykey ? c->gk : 0) ? c->gl : (anykey ? c->gk : 0);
    const int32_t cv0 = s->cv, cv1 = s->voiced ? (cv0 + 8192 > 32768 ? 32768 : cv0 + 8192) : (cv0 - 8192 < 0 ? 0 : cv0 - 8192);
    const int32_t dd0 = s->dry, lf0 = s->lfade, lf1 = lf0 - 8192 < 0 ? 0 : lf0 - 8192;
    for (int i = 0; i < 64; i++) {
        int32_t x = ring[(s->n0 + (uint32_t)i - (uint32_t)L) & SN_RMASK];
        if (lf0) {                                                   /* RANGE changed: the old delay fades out */
            const int32_t xo = ring[(s->n0 + (uint32_t)i - (uint32_t)s->lold) & SN_RMASK], lf = lf0 + (((lf1 - lf0) * i) >> 6);
            x += ((xo - x) * lf) >> 15;
        }
        int32_t y;
        if (cv0 == 32768 && cv1 == 32768) y = acc[i] > 65535 ? 65535 : acc[i] < -65535 ? -65535 : acc[i];
        else {
            const int32_t dgi = dd0 + (((dg - dd0) * i) >> 6), cv = cv0 + (((cv1 - cv0) * i) >> 6);
            const int32_t xd = (x * dgi) >> 15;
            y = xd + (((sn_clip16(acc[i]) - xd) * cv) >> 15);
        }
        y = (y * c->trim) >> 13;
        const int32_t a = sn_abs(y);
        if (a > 16384) {                                             /* soft knee above -6 dBFS, monotone up to full scale */
            int32_t e = a - 16384;
            if (e > 32768) e = 32768;
            int32_t m = 16384 + e - ((e * e) >> 16);
            if (m > 32767) m = 32767;
            y = y < 0 ? -m : m;
        }
        out[i] = (int16_t)y;
    }
    s->cv = cv1; s->dry = dg; s->lfade = lf1;
    s->n0 += 64; s->blk++;
}
#endif
