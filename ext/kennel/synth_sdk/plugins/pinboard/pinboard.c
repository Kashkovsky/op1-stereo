/* PINBOARD: a three-oscillator voice with ring modulator, coloured noise, a diode-ladder filter that squeals, a looping
 * trapezoid and a pin board (64 curated patterns, or the sound's own board from the pin editor), after the EMS VCS3's
 * voice. Integers only.
 *
 * Per voice and sample (128 samples a call at 88.2 kHz on R246):
 *   osc 3   triangle, 0.025 .. 500 Hz (Shift + orange, word 7 bits 8..14): a modulation source, at audio rate too
 *   noise   white through a one-pole: red -> white -> blue with its level (Shift + green, word 6)
 *   osc 2   triangle -> narrowing pulse (polyBLEP) with SHAPE, at an interval to osc 1 (Shift + blue, word 5, 8 steps)
 *   osc 1   a sine bent by phase distortion (the VCS3 shaper) towards a saw with SHAPE (blue, word 0)
 *   ring    osc 1 x osc 2 plus small mismatch terms (a transistor multiplier's carrier bleed and offset; after
 *           Hoffmann-Burchardi, DAFx-09, "Asymmetries make the difference"), level Shift + white (word 7 bits 0..6)
 *   filter  the VCS3 diode ladder (gen_tables.py: Zambon & Fontana's equations, linearised but for the input tanh,
 *           zero-delay), FREQUENCY (green, word 1) with half key tracking, RESPONSE (white, word 2): K 0 .. 6.25, the
 *           last fifth of the knob self-oscillates; coefficients from PB_LAD once per 32-sample sub-block
 *   VCA     the trapezoid (the engine's own envelope; T2's four words: ATTACK, ON, DECAY, OFF; OFF at the top =
 *           manual: no repeat, hold while the key is down)
 * Pin board (orange PATCH, word 3, 64 steps; or the sound's data, pinboard_edit.c): rows osc 3, trapezoid, tilt X,
 * tilt Y, noise, osc 2, key, random;
 * columns osc 1 pitch, osc 2 pitch, cutoff, response, shape, ring, noise level, level. Audio-rate routes into the
 * pitches run per sample (exponential, quadratic 2^x); everything else per sub-block. Drift: each voice's oscillators
 * and cutoff wander a few cents. Tilt is the OP-1's accelerometer copy (read only), smoothed about 30 ms.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_plugin.h"
#include "pinboard.h"
#include "pinboard_tables.h"

#ifdef OP1_HOST
extern int16_t host_accel[3];
#define PB_ACCEL host_accel
#else
#define PB_ACCEL ((const volatile int16_t *)0xFF801054)     /* X, Y, Z, 1 g = 16384 (aether.c) */
#endif

#define M16(a, b) ((int32_t)(int16_t)(a) * (int32_t)(int16_t)(b))
static inline uint32_t xs32(uint32_t r) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; }   /* xorshift32 */
#define SUB 32                                            /* samples a sub-block: the filter's coefficients, the pins */
#define C4_INC 12740061u                                  /* 2^32 * 261.63 / 88200 */
#define OSC3_INC0 1217u                                   /* 2^32 * 0.025 / 88200 */

typedef struct {
    int32_t s[4];                 /* ladder states, 1.0 (2 gamma) = 2^28 */
    uint32_t ph1, ph2, ph3;
    int32_t nl;                   /* noise colour state, Q14 */
    uint32_t rng;
    int32_t lvl;                  /* trapezoid, 2^24 = top */
    int32_t stage, timer;
    int32_t gprev;                /* last block's VCA gain, 2^24 = 1 */
    int32_t drift[3], dv[3];      /* osc 1, osc 2, cutoff: slow walks, +-32767 */
    int32_t rnd;                  /* random a note, Q15 */
    int16_t o2, t3, nz, pad;      /* last values of the per-sample sources */
    uint32_t trig;                /* the note-on count this voice has seen */
    int32_t pad2[7];
} __attribute__((aligned(32))) pb_voice;

/* the ladder's coefficients for one sub-block, as pinboard_kern.S loads them: eleven 32-bit words, each the operand
 * pair of a dual MAC (low half: A0's row, high half: A1's): PB_LAD's twenty (gen_tables.py LAD_ORDER: {D0, D12} {D1,
 * D13} {D2, D14} {D3, D15} {m0, m3} {D4, D8} {D5, D9} {D6, D10} {D7, D11} {m1, m2}) interpolated, then {F, cq} */
#define PB_SET 22
typedef struct {                                          /* a sub-block's filter: PB_LAD row, fraction, F, c */
    const int16_t *row;                                   /* PB_LAD[i]; the kernel interpolates towards row + 20 */
    int16_t fr7, f, cq, pad;                              /* fraction << 7 (Q15), F / 1.5 (Q13), K + 1/2 (Q11) */
} pb_lsb_t;
typedef struct {                                          /* per-block scratch, written before it is read */
    int16_t t3[OP1_BLOCK], nz[OP1_BLOCK], o2[OP1_BLOCK];  /* the kernels read one sample past each row */
    int16_t x[OP1_BLOCK + 2];                             /* the filter's input (+ the sample the ladder reads ahead) */
    int16_t lad[PB_SET];                                  /* the sub-block's coefficients */
    pb_lsb_t sb[OP1_BLOCK / SUB + 1];                     /* the four sub-blocks (+ one the ladder reads ahead) */
} pb_rows_t;
typedef struct {
    pb_voice v[OP1_VOICES];                               /* the state (the lease copies only these) */
    pb_rows_t rows;
} pb_hot_t;
#ifdef __bfin__
_Static_assert(sizeof(pb_voice) == 128 && sizeof(pb_hot_t) <= 8192, "the voices in OP1_L1_SYNTH");
#endif
static pb_hot_t pb_home __attribute__((aligned(32)));
static pb_hot_t *pb_hp;
static void pb_claim(void)
{
    pb_hot_t *h = &pb_home;
#if defined(__bfin__)
    int fresh;
    pb_hot_t *l = op1_l1_claim_state(OP1_L1_SYNTH, h, sizeof h->v, sizeof *h, &fresh);
    if (l) h = l;
#endif
    pb_hp = h;
}

/* note_on / note_off (VoiceCtl's thread) and finished (the audio thread, before render) touch only these */
static volatile uint32_t pb_trig[OP1_VOICES];             /* note-ons per voice */
static volatile uint8_t pb_gate[OP1_VOICES];              /* key down */
static volatile uint8_t pb_done[OP1_VOICES];              /* the trapezoid ended */
pb_live_t pb_live;

/* ---- block-rate helpers ---- */
static int32_t log2q12(uint32_t v)                        /* log2(v), Q12, mantissa linear */
{
    if (!v) return 0;
    const int32_t z = v & 0x80000000u ? 0 : __builtin_clrsb((int32_t)v) + 1;   /* leading zeros (SIGNBITS) */
    return (31 - z) * 4096 + (int32_t)(((v << z) >> 19) & 4095);
}

/* about 2^k / x for 0 < x < 2^31 (within 0.01 %): x's top 7 bits pick PB_RCP's pair, the next 9 interpolate */
static int32_t pb_rcp(int32_t x, int k)
{
    const int n = __builtin_clrsb(x);
    const uint32_t xn = (uint32_t)x << n;                 /* 2^30 .. 2^31 */
    const int32_t i = (int32_t)(xn >> 24) - 64, f = (int32_t)(xn >> 15) & 511;
    const int32_t y = PB_RCP[i] - (((PB_RCP[i] - PB_RCP[i + 1]) * f) >> 9);   /* 2^45 / xn */
    const int sh = k - 45 + n;
    return sh >= 0 ? y << sh : y >> -sh;
}

static uint32_t exp2mul(uint32_t inc, int32_t x)           /* inc * 2^(x / 4096), capped at 2^30 */
{
    const int32_t ip = x >> 12, f = x & 4095, i = f >> 4, fr = f & 15;
    const uint32_t m = 32768u + PB_EXP2[i] + (((uint32_t)(PB_EXP2[i + 1] - PB_EXP2[i]) * (uint32_t)fr) >> 4);
    uint32_t r = (inc >> 15) * m + (((inc & 32767u) * m) >> 15);
    if (ip > 0) r = ip >= 30 || r > (0x40000000u >> ip) ? 0x40000000u : r << ip;
    else if (ip < 0) r = ip <= -31 ? 0 : r >> -ip;
    return r > 0x40000000u ? 0x40000000u : r;
}

/* the trapezoid's times from the T2 words, per block in 2^24 units (cached while the words hold) */
typedef struct {
    int16_t w[4];
    int32_t valid, ra, rd, on, off, manual;
} pb_trap_t;
static pb_trap_t pb_tc;
static int32_t blocks_of_ms(int32_t ms_q4) { int32_t b = (ms_q4 * 689 + 8000) / 16000; return b < 1 ? 1 : b; }
static int32_t ms_exp(int32_t lo_ms, int32_t octaves_q8, int32_t x)    /* lo * 2^(x * oct), x Q15 -> ms, Q4 */
{
    const int32_t o = (int32_t)(((int64_t)x * octaves_q8 * 16) >> 15);   /* Q12 octaves */
    return (int32_t)exp2mul((uint32_t)lo_ms * 16u, o);
}
static void __attribute__((noinline)) pb_trap_update(const volatile int16_t *t2)
{
    pb_trap_t *c = &pb_tc;
    int32_t x[4];
    for (int i = 0; i < 4; i++) { c->w[i] = t2[i]; x[i] = pb_t2_norm(t2[i], i); }
    if (!(c->w[0] | c->w[1] | c->w[2] | c->w[3])) {        /* no T2 words at all (never on R246: 64 .. 16320): a plain
                                                              * key-held tone, attack 2 ms, decay 0.2 s, MANUAL */
        x[0] = x[1] = 0; x[2] = 16384; x[3] = 32767;
    }
    c->valid = 1;
    /* ATTACK 2 ms .. 2 s, ON 0 .. 4 s (square law), DECAY 3 ms .. 15 s, OFF 0.5 ms .. 5 s, the top 5 % manual */
    c->ra = (1 << 24) / blocks_of_ms(ms_exp(2, 2551, x[0]));                 /* 2^9.97 */
    c->on = (int32_t)(((int64_t)((x[1] * x[1]) >> 15) * 4 * 689) >> 15);
    c->rd = (1 << 24) / blocks_of_ms(ms_exp(3, 3146, x[2]));                 /* 2^12.29 */
    c->manual = x[3] >= PB_OFF_MANUAL;
    c->off = blocks_of_ms(ms_exp(1, 3401, x[3] < PB_OFF_MANUAL ? x[3] : PB_OFF_MANUAL) >> 1);   /* 0.5 ms: 1 ms / 2 */
}

/* everything the knob words decide, recomputed out of line when one changed */
typedef struct {
    int16_t q[8];
    int32_t valid, pattern;
    uint32_t gen;                                         /* pb_board's gen it was made with */
    uint16_t rows[PB_NSRC];                               /* the board in use */
    int16_t amt[PB_NSRC][PB_NDST];                        /* block-rate pins: Q15 per full source, in each column's unit */
    int32_t a13, a12, a1n, a23, a2n;                      /* per-sample pitch routes: Q12 octaves per full source */
    int32_t g1, g2, gain, thr, dpd, cut0, k0, ring0, noise0, ncol, nlo, nhi, inc3, tune;
} pb_knobs_t;
static pb_knobs_t pb_kc;
#ifdef OP1_HOST
int pb_test_mute;
#endif

/* a pin's amount in its column's unit (pitch, cutoff Q12 octaves; response Q11 K; the rest Q15) */
static const int16_t PB_STRONG[PB_NDST] = { 4096, 4096, 16384, 10240, 16384, 32767, 32767, 32767 };
static const int16_t PB_GENTLE[PB_NDST] = { 171, 171, 4096, 2560, 4096, 8192, 8192, 8192 };

static void __attribute__((noinline)) pb_knob_update(const int16_t *q)
{
    pb_knobs_t *c = &pb_kc;
    for (int i = 0; i < 8; i++) c->q[i] = q[i];
    c->valid = 1;
    c->pattern = pb_pattern_of(q);
    c->gen = pb_board.gen;                                /* gen first: a board written meanwhile comes next block */
    __asm__ volatile("" ::: "memory");
    pb_board_now(q, c->rows);
    c->a13 = c->a12 = c->a1n = c->a23 = c->a2n = 0;
    for (int r = 0; r < PB_NSRC; r++)
        for (int d = 0; d < PB_NDST; d++) {
            const int p = pb_pin(c->rows, r, d);
            int32_t a = p == PB_P_WHITE ? PB_STRONG[d] : p == PB_P_GREEN ? PB_GENTLE[d] : p == PB_P_RED ? -PB_STRONG[d] : 0;
            if (d <= PB_D_PITCH2 && (r == PB_S_OSC3 || r == PB_S_NOISE || r == PB_S_OSC2)) {   /* per sample */
                if (d == PB_D_PITCH1) { if (r == PB_S_OSC3) c->a13 = a; else if (r == PB_S_OSC2) c->a12 = a; else c->a1n = a; }
                else { if (r == PB_S_OSC3) c->a23 = a; else if (r == PB_S_NOISE) c->a2n = a; }
                a = 0;
            }
            c->amt[r][d] = (int16_t)a;
        }
    /* SHAPE */
    pb_shape_t s;
    pb_shape(q[0], &s);
    c->g1 = 2458;                                          /* 0.6 of the filter's knee for a full-scale osc 1 */
    c->g2 = (2458 * s.lv2) >> 15;
#ifdef OP1_HOST
    if (pb_test_mute) c->g1 = c->g2 = 0;                  /* host tests: the filter alone (self-oscillation) */
#endif
    c->gain = s.gain;
    c->thr = s.thr;
    c->dpd = s.d;
    /* FREQUENCY: the resonance 39 Hz .. 28 kHz at C4 (Q12 octaves over 28 Hz) */
    c->cut0 = 2048 + (((q[1] < 0 ? 0 : q[1]) * 38000) >> 15);
    /* RESPONSE: K 0 .. 6.25 (Q11), self-oscillation from 5.0 (80 %) */
    c->k0 = ((q[2] < 0 ? 0 : q[2]) * 12800) >> 15;
    /* OSC 2 TUNE, NOISE, RING, OSC 3 RATE */
    c->tune = PB_TUNE_Q12[pb_tune_of(q)];
    const int32_t nv = pb_noise_of(q);
    c->noise0 = (nv * 3277) >> 15;                         /* level: up to 0.8 of the knee */
    if (nv < 16384) { c->ncol = 655 + ((nv * 31457) >> 14); c->nlo = 32767; c->nhi = 0; }   /* red -> white */
    else { const int32_t t = nv - 16384; c->ncol = 4096; c->nlo = 32767 - ((t * 26214) >> 14); c->nhi = (t * 32767) >> 14; }   /* -> blue */
    if (c->ncol > 32767) c->ncol = 32767;
    c->ring0 = (pb_ring_of(q) * 3277) / 127;
    if (nv > 26214) {                                      /* NOISE's last fifth fades the oscillators and the ring out: noise alone */
        const int32_t f = (32767 - nv) * 5;
        c->g1 = (c->g1 * f) >> 15; c->g2 = (c->g2 * f) >> 15; c->ring0 = (c->ring0 * f) >> 15;
    }
    c->inc3 = (int32_t)exp2mul(OSC3_INC0, pb_rate_of(q) * 461);    /* 0.025 Hz * 2^(14.3 v / 127): .. 500 Hz */
}

/* tilt, smoothed once a block (about 30 ms) */
static int32_t pb_tx, pb_ty;
static void pb_tilt(void)
{
    int32_t x = PB_ACCEL[0] * 2, y = -PB_ACCEL[1] * 2;      /* 30 degrees (0.5 g) = full; front edge up = + */
    x = x > 32767 ? 32767 : x < -32767 ? -32767 : x;
    y = y > 32767 ? 32767 : y < -32767 ? -32767 : y;
    pb_tx += (x - pb_tx) >> 4;
    pb_ty += (y - pb_ty) >> 4;
    pb_live.tiltx = pb_tx;
    pb_live.tilty = pb_ty;
}

static void note_on(void *self, const int16_t *q)
{
    (void)q;
    pb_board_sync(op1_current_slot());                    /* the slot's custom board, if any (render only compares gen) */
    const int vi = op1_voice_index(self);
    pb_done[vi] = 0;
    pb_gate[vi] = 1;
    pb_trig[vi] = pb_trig[vi] + 1;
}

static void note_off(void *self) { pb_gate[op1_voice_index(self)] = 0; }
static int finished(void *self) { return pb_done[op1_voice_index(self)]; }

/* the trapezoid's block: -> the level at the block's end (2^24 = top) */
static void pb_trap_block(pb_voice *v, int vi)
{
    const pb_trap_t *t = &pb_tc;
    const int key = pb_gate[vi];
    const uint32_t trig = pb_trig[vi];
    if (trig != v->trig) {                                 /* a new note: attack from where the level is */
        if (v->stage == PB_ST_DONE || !v->rng) {           /* a fresh voice: its own random, its noise seed */
            v->rng = xs32(v->rng + (uint32_t)vi * 0x9E3779B9u + trig * 0x85EBCA6Bu);
            if (!v->rng) v->rng = 1;
        }
        v->trig = trig;
        v->stage = PB_ST_ATTACK;
        v->rng = xs32(v->rng | 1);
        v->rnd = (int32_t)(v->rng >> 16) - 32768;
        v->ph3 = 0;
        v->s[0] += 1 << 23;                                /* a nudge (0.03 of the knee): a squeal starts at the key */
    }
    switch (v->stage) {
    case PB_ST_ATTACK:
        v->lvl += t->ra;
        if (v->lvl >= 1 << 24) { v->lvl = 1 << 24; v->stage = PB_ST_ON; v->timer = t->on; }
        break;
    case PB_ST_ON:
        if (v->timer > 0) v->timer--;
        else v->stage = t->manual && key ? PB_ST_HOLD : PB_ST_DECAY;
        break;
    case PB_ST_HOLD:
        if (!key || !t->manual) v->stage = PB_ST_DECAY;
        break;
    case PB_ST_DECAY:
        v->lvl -= t->rd;
        if (v->lvl <= 0) {
            v->lvl = 0;
            if (!t->manual && key) { v->stage = PB_ST_OFF; v->timer = t->off; }
            else v->stage = PB_ST_DONE;
        }
        break;
    case PB_ST_OFF:
        if (!key) v->stage = PB_ST_DONE;
        else if (--v->timer <= 0) v->stage = PB_ST_ATTACK;
        break;
    default:
        v->lvl = 0;
        break;
    }
}


/* ---- the passes over a block: each a short loop with its values in registers (the Blackfin has eight data
 * registers; one loop for everything spilled most of them). They share the scratch rows after the voices. Each is
 * pinboard_kern.S's arithmetic step for step: every product 16 x 16 (M16: an integer multiply; MF: a fractional MAC,
 * 2 a b; mt: a fractional multiply truncated to 16 bits), sat16 a saturating extraction or << 16 (S). ---- */
static inline int32_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static inline int32_t mt(int32_t a, int32_t b) { return sat16(M16(a, b) >> 15); }
#define MF(a, b) (2 * M16(a, b))
static inline int32_t pb_habs(uint32_t ph) { const int32_t a = (int32_t)(ph >> 16) - 32768; return a < 0 ? (a == -32768 ? 32767 : -a) : a; }
typedef struct {                                          /* one pass's constants, as the kernel loads them */
    uint32_t inc;                                         /* byte 0: the phase increment */
    int16_t h[22];                                        /* byte 4 + 2 j: the pass's own (pairs for 32-bit loads) */
} pb_pass_t;

/* the per-sample pitch: 2^(m / 4096) - 1 for m clamped to 1.5 octaves, Q12: x (0.6931 + 0.2402 x), x4 = 4 x
 * (mt(x4, 3936) = x 984 / 2048, mt(x4, y2) = x y2 / 8192); the increment grows by (inc >> 16) e 16 */
static inline int32_t pb_exp2m1(int32_t m)
{
    const int32_t x4 = (m > 6144 ? 6144 : m < -6144 ? -6144 : m) * 4;
    return mt(x4, 5678 + mt(x4, 3936));
}

#if defined(__bfin__) && !defined(PINBOARD_C_LOOP)
void pb_pass_src(pb_voice *v, pb_rows_t *s, const pb_pass_t *k);
void pb_pass_osc2(pb_voice *v, pb_rows_t *s, const pb_pass_t *k);
void pb_pass_osc1(pb_voice *v, pb_rows_t *s, const pb_pass_t *k);
void pb_pass_lad(int32_t *st, const int16_t *x, int16_t *out, const pb_lsb_t *sb, int16_t *set, int32_t *pg,
                 int32_t gstep);
#else
/* osc 3 (triangle: 2 |phase.H| - 32768) and the noise (xorshift white, Q14, one pole: red .. white .. blue);
 * h = { ncol, nlo, nhi } */
static void __attribute__((noinline)) pb_pass_src(pb_voice *v, pb_rows_t *s, const pb_pass_t *k)
{
    uint32_t p3 = v->ph3, r = v->rng;
    int32_t nl = v->nl;
    const uint32_t inc3 = k->inc;
    const int32_t ncol = k->h[0], nlo = k->h[1], nhi = k->h[2];
    for (int i = 0; i < OP1_BLOCK; i++) {
        p3 += inc3;
        s->t3[i] = (int16_t)(pb_habs(p3) * 2 - 32768);
        r = xs32(r);
        const int32_t w = (int32_t)r >> 17;
        nl += mt(w - nl, ncol);
        s->nz[i] = (int16_t)sat16((M16(nl, nlo) + M16(w - nl, nhi)) >> 14);
    }
    v->ph3 = p3; v->rng = r; v->nl = nl;
}

/* osc 2: per-sample pitch from osc 3 and noise; a triangle (|phase.H|), then gain and offset into a clipped pulse;
 * h = { a3, an, gain, ih, 16384 + thr, 512, 6144, 3936, -6144, 5678, dc } */
static void __attribute__((noinline)) pb_pass_osc2(pb_voice *v, pb_rows_t *s, const pb_pass_t *k)
{
    uint32_t p2 = v->ph2;
    const uint32_t inc = k->inc;
    const int32_t a3 = k->h[0], an = k->h[1], gain = k->h[2], ih = k->h[3], c1 = k->h[4], dc = k->h[10];
    for (int i = 0; i < OP1_BLOCK; i++) {
        const int32_t e = pb_exp2m1(sat16((M16(s->t3[i], a3) + M16(s->nz[i], an)) >> 15));
        p2 += inc + (uint32_t)(M16(ih, e) * 16);
        s->o2[i] = (int16_t)sat16((M16(pb_habs(p2) - c1, gain) + dc * 512) >> 9);
    }
    v->ph2 = p2;
}

/* osc 1 (the bent sine: phase distortion with knee d, then -cos as a parabola and one correction, within 0.1 %), the
 * ring and the mix into the filter, Q12 of its knee; h = { a3, a2, an, ih, 6144, 3936, -6144, 5678, k1, k2, -32768,
 * 0, d, 16384, 32767, 7373, 655, 492, g1, g2, gn, gr } */
static void __attribute__((noinline)) pb_pass_osc1(pb_voice *v, pb_rows_t *s, const pb_pass_t *k)
{
    uint32_t p1 = v->ph1;
    const uint32_t inc = k->inc;
    const int32_t a3 = k->h[0], a2 = k->h[1], an = k->h[2], ih = k->h[3], k1 = k->h[8], k2 = k->h[9], d = k->h[12];
    const int32_t g1 = k->h[18], g2 = k->h[19], gn = k->h[20], gr = k->h[21];
    for (int i = 0; i < OP1_BLOCK; i++) {
        const int32_t o2 = s->o2[i], nz = s->nz[i];
        const int32_t e = pb_exp2m1(sat16((M16(s->t3[i], a3) + M16(o2, a2) + M16(nz, an)) >> 15));
        p1 += inc + (uint32_t)(M16(ih, e) * 16);
        const int32_t p = (int32_t)(p1 >> 17), q = p > d ? p - d : 0;      /* Q15 of a cycle */
        const int32_t a = sat16(M16(p, k1) >> 10);
        const int32_t pp = (a > 16384 ? 16384 : a) + sat16(M16(q, k2) >> 10);
        const int32_t x = (int16_t)(pp * 2 - 16384);                          /* -1 .. 1 for -pi .. pi, Q15 */
        const int32_t ax = x < 0 ? (x == -32768 ? 32767 : -x) : x;
        const int32_t y = sat16(M16(x, 32767 - ax) >> 13);                    /* 4 x (1 - |x|) */
        const int32_t ay = y < 0 ? (y == -32768 ? 32767 : -y) : y;
        const int32_t o1 = (int16_t)(y + mt(mt(y, ay) - y, 7373));           /* + 0.225 (y |y| - y) */
        const int32_t ring = sat16((M16(o1, sat16(o2 + 655)) + M16(o2, 492)) >> 15);   /* product, bleed, offset */
        s->x[i] = (int16_t)sat16((M16(o1, g1) + M16(o2, g2) + M16(nz, gn) + M16(ring, gr)) >> 15);
    }
    v->ph1 = p1;
}

/* the ladder over the block's x (Q12), in four sub-blocks of 32 samples, each with its coefficients interpolated
 * into set (PB_SET): S = H[3] s, u = sat(F (x - c S)), y = s + D s + m u, s <- 2 y - s; out (K + 1/2) v4 through the
 * VCA gain (2^24 = 1, ramped by gstep a sample). h = the states' high halves. The input stage: e = sat16(x - c S)
 * (Q12), w = e F (F carries 1/1.5: w = 1 at the knee) saturated to Q15, and the knee u = 1.5 (w - w^3 / 3) (Q12):
 * u - 4 u^3 / 27 clipped at u = 1.5. */
static void __attribute__((noinline)) pb_pass_lad(int32_t *st, const int16_t *x, int16_t *out, const pb_lsb_t *sb,
                                                  int16_t *c, int32_t *pg, int32_t gstep)
{
    int32_t s0 = st[0], s1 = st[1], s2 = st[2], s3 = st[3], g = *pg;
    for (int b = 0; b < OP1_BLOCK / SUB; b++, sb++) {
        for (int i = 0; i < PB_SET - 2; i++) c[i] = (int16_t)(sb->row[i] + mt(sb->row[i + 20] - sb->row[i], sb->fr7));
        c[20] = sb->f;
        c[21] = sb->cq;
        for (int i = 0; i < SUB; i++) {
            const int32_t h0 = s0 >> 16, h1 = s1 >> 16, h2 = s2 >> 16, h3 = s3 >> 16;
            const int32_t r3 = MF(h0, c[1]) + MF(h1, c[3]) + MF(h2, c[5]) + MF(h3, c[7]);     /* 2 H[3] s - 2 s3 */
            const int32_t a0 = MF(h0, c[0]) + MF(h1, c[2]) + MF(h2, c[4]) + MF(h3, c[6]);
            const int32_t S = s3 + r3;
            const int32_t e = sat16(*x++ - (M16(c[21], S >> 16) >> 11));
            const int32_t w = sat16(M16(e, c[20]) >> 11);
            const int32_t u = mt((int16_t)(w - mt(mt(mt(w, w), w), 10923)), 6144);
            const int32_t d3 = r3 + MF(u, c[9]), d0 = a0 + MF(u, c[8]);                   /* 2 (D s + m u) */
            const int32_t y3 = s3 + d3;
            s3 = y3 + d3;
            s0 += d0 * 2;
            const int32_t d1 = MF(h0, c[10]) + MF(h1, c[12]) + MF(h2, c[14]) + MF(h3, c[16]) + MF(u, c[18]);
            const int32_t d2 = MF(h0, c[11]) + MF(h1, c[13]) + MF(h2, c[15]) + MF(h3, c[17]) + MF(u, c[19]);
            s1 += d1 * 2;
            s2 += d2 * 2;
            const int32_t o = sat16(M16(c[21], y3 >> 16) >> 11);
            g += gstep;
            *out++ = (int16_t)sat16(M16(o, g >> 9) >> 13);
        }
    }
    st[0] = s0; st[1] = s1; st[2] = s2; st[3] = s3; *pg = g;
}
#endif

static int last_vi = OP1_VOICES;
static int blk_voices;

static void render(void *self, int16_t *out, const int16_t *q)
{
    pb_claim();
    const int vi = op1_voice_index(self);
    pb_voice *v = &pb_hp->v[vi];
    pb_rows_t *rows = &pb_hp->rows;
    if (vi <= last_vi) {                                   /* a new block (R246 renders in index order) */
        pb_tilt();
        pb_live.voices = blk_voices;
        pb_live.blocks++;
        blk_voices = 0;
        const int slot = op1_current_slot();
        const volatile int16_t *t2 = op1_t2_words(slot);
        if (!pb_tc.valid || t2[0] != pb_tc.w[0] || t2[1] != pb_tc.w[1] || t2[2] != pb_tc.w[2] || t2[3] != pb_tc.w[3])
            pb_trap_update(t2);
        const int16_t *cq = pb_kc.q;
        int same = pb_kc.valid && pb_board.gen == pb_kc.gen;
        for (int i = 0; i < 8 && same; i++) same = i == 4 || q[i] == cq[i];
        if (!same) pb_knob_update(q);
    }
    last_vi = vi;
    blk_voices++;
    const pb_knobs_t *c = &pb_kc;

    /* the trapezoid; the gain ramps over the block from last block's */
    pb_trap_block(v, vi);
    if (v->stage == PB_ST_DONE) pb_done[vi] = 1;
    const int32_t env = v->lvl >= 1 << 24 ? 32767 : v->lvl >> 9;   /* Q15 */

    /* drift: three slow walks a voice (osc 1, osc 2: up to about +-7 cents; cutoff about +-0.06 octave) */
    for (int j = 0; j < 3; j++) {
        v->rng = xs32(v->rng);
        v->dv[j] += ((((int32_t)(v->rng >> 20) - 2048) * 181) >> 8) - (v->drift[j] >> 7);
        v->dv[j] -= v->dv[j] >> 5;
        v->drift[j] += v->dv[j] >> 5;
        if (v->drift[j] > 32767) v->drift[j] = 32767;
        if (v->drift[j] < -32767) v->drift[j] = -32767;
    }

    /* the block's sources (Q15) and the block-rate pins */
    uint32_t inc0 = (uint32_t)OP1_PITCH_INC[0];
    if (inc0 < 4096) inc0 = 4096;
    const int32_t key = log2q12(inc0) - log2q12(C4_INC);  /* Q12 octaves from C4 */
    int32_t src[PB_NSRC];
    src[PB_S_OSC3] = v->t3;
    src[PB_S_TRAP] = env;
    src[PB_S_TILTX] = pb_tx;
    src[PB_S_TILTY] = pb_ty;
    src[PB_S_NOISE] = v->nz;
    src[PB_S_OSC2] = v->o2;
    src[PB_S_KEY] = key > 32767 ? 32767 : key < -32767 ? -32767 : key;
    src[PB_S_RAND] = v->rnd;
    int32_t mod[PB_NDST];
    for (int d = 0; d < PB_NDST; d++) {
        int32_t a = 0;
        for (int r = 0; r < PB_NSRC; r++) a += M16(src[r], c->amt[r][d]);
        mod[d] = a >> 15;
    }

    /* pitches: the block-rate part exactly (exp2), the per-sample routes in the passes */
    const uint32_t inc1 = exp2mul(inc0, ((v->drift[0] * 25) >> 15) + mod[PB_D_PITCH1]);
    const uint32_t inc2 = exp2mul(inc0, c->tune + ((v->drift[1] * 25) >> 15) + mod[PB_D_PITCH2]);

    /* osc 3 and the noise */
    pb_pass_t k;
    k.inc = (uint32_t)c->inc3; k.h[0] = (int16_t)c->ncol; k.h[1] = (int16_t)c->nlo; k.h[2] = (int16_t)c->nhi;
    pb_pass_src(v, rows, &k);

    /* osc 2: the pulse's gain no steeper than a 2-sample edge; the pulse's mean taken out as it narrows */
    int32_t gain = c->gain;
    const int32_t gmax = pb_rcp((int32_t)(inc2 >> 15) + 64, 25);   /* 32767 * 1024 / slope */
    if (gain > gmax) gain = gmax < 1024 ? 1024 : gmax;
    static const int16_t fm[4] = { 6144, 3936, -6144, 5678 };       /* pb_exp2m1's constants, as the kernels load them */
    k.inc = inc2; k.h[0] = (int16_t)c->a23; k.h[1] = (int16_t)c->a2n; k.h[2] = (int16_t)gain; k.h[3] = (int16_t)(inc2 >> 16);
    k.h[4] = (int16_t)(16384 + c->thr);
    k.h[5] = 512;
    for (int i = 0; i < 4; i++) k.h[6 + i] = fm[i];
    k.h[10] = (int16_t)((((c->thr * (gain - 1024)) >> 12) * 34953) >> 16);  /* dc: thr 2 (gain - 1) / 15 */
    pb_pass_osc2(v, rows, &k);

    /* osc 1: the knee no sharper than 3 samples a half cycle */
    int32_t dpd = c->dpd - (mod[PB_D_SHAPE] >> 1);         /* up = sharper */
    int32_t dmin = (int32_t)(inc1 >> 15) * 3 + 64;
    if (dmin < 512) dmin = 512;
    if (dpd > 16384) dpd = 16384;
    if (dpd < dmin) dpd = dmin > 16384 ? 16384 : dmin;
    int32_t gr = c->ring0 + ((M16(mod[PB_D_RING] >> 1, 3277)) >> 14);
    gr = gr < 0 ? 0 : gr > 3277 ? 3277 : gr;
    int32_t gn = c->noise0 + ((M16(mod[PB_D_NOISE] >> 1, 3277)) >> 14);
    gn = gn < 0 ? 0 : gn > 3277 ? 3277 : gn;
    const int32_t k1 = pb_rcp(dpd, 24), k2 = pb_rcp(32768 - dpd, 24);   /* 2^24 / d, 2^24 / (1 - d) */
    static const int16_t o1k[22] = { 0, 0, 0, 0, 6144, 3936, -6144, 5678, 0, 0, -32768, 0, 0, 16384, 32767, 7373, 655, 492 };
    k.inc = inc1;
    for (int i = 0; i < 22; i++) k.h[i] = o1k[i];
    k.h[0] = (int16_t)c->a13; k.h[1] = (int16_t)c->a12; k.h[2] = (int16_t)c->a1n; k.h[3] = (int16_t)(inc1 >> 16);
    k.h[8] = (int16_t)(k1 > 32767 ? 32767 : k1); k.h[9] = (int16_t)k2; k.h[12] = (int16_t)dpd;
    k.h[18] = (int16_t)c->g1; k.h[19] = (int16_t)c->g2; k.h[20] = (int16_t)gn; k.h[21] = (int16_t)gr;
    pb_pass_osc1(v, rows, &k);

    /* the VCA: trapezoid x level pins x the squeal's trim (above K 5), ramped from last block's */
    int32_t lv = 32767 + mod[PB_D_LEVEL];
    lv = lv < 0 ? 0 : lv > 32767 ? 32767 : lv;
    int32_t kblk = c->k0 + mod[PB_D_RES];
    kblk = kblk < 0 ? 0 : kblk > 20480 ? 20480 : kblk;
    const int32_t trim = kblk > 10240 ? 32767 - (((kblk - 10240) * 5) >> 1) : 32767;   /* -25 % at K 10 */
    const int32_t g24 = (int32_t)(((int64_t)((env * lv) >> 15) * trim) >> 6);           /* 2^24 = 1 */
    int32_t gacc = v->gprev;
    const int32_t gstep = (g24 - gacc) >> 7;
    v->gprev = g24;

    /* the cutoff: the knob, half key tracking, drift, the pins (Q12 octaves over 28 Hz); per sub-block with the
     * per-sample sources as they are at its start */
    const int32_t cutb = c->cut0 + (key >> 1) + ((v->drift[2] * 250) >> 15) + mod[PB_D_CUT];
    for (int sb = 0; sb < OP1_BLOCK / SUB; sb++) {
        const int32_t i0 = sb * SUB;
        const int32_t ps[3] = { rows->t3[i0], rows->nz[i0], rows->o2[i0] };
        static const uint8_t prow[3] = { PB_S_OSC3, PB_S_NOISE, PB_S_OSC2 };
        int32_t cut = cutb, kk = kblk;
        for (int i = 0; i < 3; i++) {
            cut += M16(ps[i], c->amt[prow[i]][PB_D_CUT]) >> 15;
            kk += M16(ps[i], c->amt[prow[i]][PB_D_RES]) >> 15;
        }
        cut = cut < 0 ? 0 : cut > (PB_LAD_N - 1) * 256 - 1 ? (PB_LAD_N - 1) * 256 - 1 : cut;
        kk = kk < 0 ? 0 : kk > 20480 ? 20480 : kk;
        if (sb == 3) { pb_live.cut = cut; pb_live.res = kk; }
        pb_lsb_t *l = &rows->sb[sb];
        l->row = PB_LAD[cut >> 8];
        l->fr7 = (int16_t)((cut & 255) << 7);
        const int32_t m3 = l->row[9] + mt(l->row[29] - l->row[9], l->fr7);   /* m3: u's gain into v4 */
        l->cq = (int16_t)(kk + 1024);                       /* c = K + 1/2, Q11 */
        int32_t ecq = (((PB_ETA_Q13 * l->cq) >> 9) * m3) >> 15;              /* eta c q, Q15 */
        ecq = ecq > 65535 ? 65535 : ecq;
        const int32_t j = ecq >> 10;
        l->f = (int16_t)(PB_FQ[j] - (((PB_FQ[j] - PB_FQ[j + 1]) * (ecq & 1023)) >> 10));   /* eta / (1 + eta c q) / 1.5 */
    }
    rows->sb[OP1_BLOCK / SUB].row = rows->sb[OP1_BLOCK / SUB - 1].row;   /* read ahead only: a valid row */
    pb_pass_lad(v->s, rows->x, out, rows->sb, rows->lad, &gacc, gstep);
    v->o2 = rows->o2[OP1_BLOCK - 1]; v->t3 = rows->t3[OP1_BLOCK - 1]; v->nz = rows->nz[OP1_BLOCK - 1];

    int32_t peak = 0;
    for (int i = 0; i < OP1_BLOCK; i += 8) { const int32_t o = out[i] < 0 ? -out[i] : out[i]; peak = o > peak ? o : peak; }
    pb_live.env = env;
    pb_live.stage = v->stage;
    pb_live.peak = peak;
    pb_live.pitch_inc = inc1;
    for (int r = 0; r < PB_NSRC; r++) pb_live.src[r] = src[r];
}

extern const op1_screen_t SCREEN_pinboard_t2;
/* own envelope (finished), its own T2 page and the engine input (the pin editor, pinboard_edit.c), no sum hook, no T4
 * page, no service: the 40-byte op1_engine_ext2_t */
const op1_engine_ext2_t ENGINE_pinboard = {
    { { note_on, render, note_off, { OP1_PRESS_NONE, OP1_PRESS_NONE, OP1_PRESS_NONE, OP1_PRESS_NONE } },
      finished,
      0,
      &SCREEN_pinboard_t2 },
    pb_input,
    0,
    0,
};
