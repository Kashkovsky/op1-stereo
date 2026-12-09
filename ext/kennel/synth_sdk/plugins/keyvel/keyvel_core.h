/* keyvel's estimator, per-key gains and tilt copy, free of firmware calls (host-tested: harness/keyvel_test.c).
 *
 * Samples: ADXL345 X, Y, Z as R246 keeps them (10 bit, +-2 g, left-justified: 1 g = 16384, one step = 64), one per
 * audio block while the feature is on (689 Hz on the unit, 1.45 ms apart; the chip at 800 Hz).
 * - hp: per axis the sample minus a fast average (a quarter of the difference per sample: corner about 27 Hz), summed
 *   over the axes as absolute values. Tilt and slow hand movement stay near 0; a key hitting the case shows as a
 *   spike. A ring keeps the last KV_RING values.
 * - noise: a slow average of hp while no strike is going on (what the panel calls "noise").
 * - the strike (unit test 2026-11-13, photos of the monitor page): the case jolt arrives 2..9 samples AFTER R246
 *   reports the key-down and its size follows the force (soft / medium / hard on key 2: 79 / 125 / 354 steps), while
 *   the samples before the key-down barely change with it (26 / 46 / 50). So the key-down waits KV_WAIT samples
 *   (6 ms; the owner's pick on the unit, 3.3 rc9) and estimates the strike from what came: the largest sample since the
 *   key-down, or, when the last one still rises, the last plus half its rise (at most 1.5 x the last), plus half the
 *   largest of the KV_PRE samples before the key-down. The estimate minus twice the noise, times the key's gain, is
 *   scaled so that the sensitivity's full scale gives 127, through the curve, lifted to the floor.
 * - per-key gain (the sensor sits nearer the left end: the same force jolts it harder there). Calibrated: what the
 *   monitor page's calibration measured, one medium press per key, normalised to the median key (Q6 bytes, saved as
 *   setting keyvel.cal). Until then a default from the same photos: keys 0..2 read R x the keys from 11 up (R 1.8
 *   after the 6 ms wait: the late peak is where the left end reads 2.6 x), straight in between.
 * - tilt copy for R246 (the G-force LFO, the sketch sequencer, Aether): every KV_PUB samples the mean of the last
 *   KV_PUB samples, which R246 used to read itself every 10 blocks. Samples reach that mean KV_LAG samples late (5.8
 *   ms): a key-down (kv_keydown, before the wait) replaces the ones still waiting and the next KV_HOLD with the last
 *   sample that went in before them, so a key hit doesn't jolt the copy. Only key-downs hold: shaking (Aether's
 *   vibrato) and quick tilts go through as before. The noise average skips samples above the larger of KV_GATE and
 *   4 x the noise.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef KEYVEL_CORE_H
#define KEYVEL_CORE_H
#include <stdint.h>
#include "../../op1_keyvel.h"

#define KV_RING   32                    /* hp history (power of 2) */
#define KV_PRE    6                     /* samples before the key-down the estimate looks at (8.7 ms on the unit) */
#define KV_PUB    10                    /* tilt copy: one value per 10 samples, as R246's own poll */
#define KV_GATE   (6 * 64)              /* the noise average skips hp above 6 steps (or 4 x the noise) */
#define KV_HOLD   16                    /* a key-down holds the tilt copy for 16 samples after it (23 ms) */
#define KV_LAG    4                     /* and replaces the 4 samples before it, still waiting for the mean */
#define KV_FULL   0x7FC0                /* +full scale of a 10-bit left-justified sample */
#define KV_KEYS   24
#define KV_CAL_HEX (2 * KV_KEYS)        /* keyvel.cal: 2 hex digits per key */

#define KV_WAIT   4                     /* samples after the key-down the estimate waits for (6 ms on the unit) */

typedef struct {
    int32_t lp[3];                      /* fast average, counts << 8 */
    int32_t noise8;                     /* hp at rest, counts << 8 */
    volatile uint32_t n;                /* samples taken (written by the TWI interrupt) */
    uint16_t ring[KV_RING];
    int32_t acc[3];                     /* tilt copy: sum of this period */
    int16_t quiet[3];                   /* the last sample outside a strike */
    uint8_t acc_n, primed, pub_ready;
    volatile uint8_t gate;              /* samples the tilt copy is still held (set by kv_keydown) */
    int16_t lag[KV_LAG][3];             /* samples on their way to the mean (oldest at lag_i) */
    uint8_t lag_i, lag_n;
    int16_t pub[3];                     /* the tilt copy to publish (pub_ready = 1) */
    int32_t last_x;                     /* the last key-down's strike estimate, before the gain (counts) */
    op1_keyvel_diag *d;                 /* live numbers, may be 0 */
} kv_state;

typedef struct { int sens, curve, floor_v; } kv_settings;

typedef struct {
    uint8_t gain[KV_KEYS];              /* Q6 (64 = 1.0), 16..255; valid while have */
    uint16_t raw[KV_KEYS];              /* calibration: each key's strike estimate this run (counts / 4) */
    uint32_t mask;                      /* keys measured this run */
    uint8_t have, running, n;           /* gains calibrated; a run going on; keys measured */
} kv_cal;

/* full scale of the estimate per sensitivity 1..16, counts: 96 steps (6144) at 8, a factor sqrt(2) per step */
static const int32_t kv_fs[16] = { 69511, 49152, 34755, 24576, 17378, 12288, 8690, 6144,
                                   4344, 3072, 2172, 1536, 1086, 768, 543, 384 };

static inline int32_t kv_abs(int32_t v) { return v < 0 ? -v : v; }

static void kv_reset(kv_state *s, op1_keyvel_diag *d)
{
    for (unsigned i = 0; i < sizeof *s; i++) ((uint8_t *)s)[i] = 0;
    s->d = d;
}

static void kv_diag_clear(op1_keyvel_diag *d)                        /* the session's numbers start again */
{
    for (unsigned i = 0; i < sizeof *d; i++) ((uint8_t *)d)[i] = 0;
    d->magic = OP1_KV_MAGIC;
    for (int k = 0; k < KV_KEYS; k++) d->kmin[k] = 0xFFFF;
}

static uint32_t kv_isqrt(uint32_t v)    /* floor(sqrt(v)) */
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}

/* the curve: t 0..1024 -> 0..1024 (0 soft = square root, 1 linear, 2 hard = square) */
static int32_t kv_curve(int32_t t, int curve)
{
    if (t <= 0) return 0;
    if (t > 1024) t = 1024;
    if (curve == 0) return (int32_t)kv_isqrt((uint32_t)t << 10);
    if (curve == 2) return (t * t) >> 10;
    return t;
}

/* estimate (counts, gain applied) -> velocity 1..127 */
static int kv_map(int32_t peak, int32_t noise, const kv_settings *c)
{
    int sens = c->sens < 1 ? 1 : c->sens > 16 ? 16 : c->sens;
    int fl = c->floor_v < 1 ? 1 : c->floor_v > 127 ? 127 : c->floor_v;
    int32_t x = peak - 2 * noise;
    if (x < 0) x = 0;
    int32_t fs = kv_fs[sens - 1];
    int32_t t = x >= fs ? 1024 : (x << 10) / fs;              /* x < fs < 2^17: no overflow */
    int32_t v = fl + (((127 - fl) * kv_curve(t, c->curve) + 512) >> 10);
    return v < 1 ? 1 : v > 127 ? 127 : (int)v;
}

/* ---- per-key gain ---- */
/* the default (no calibration): keys 0..2 read R x the keys from 11 up; the gain is 1 / that (Q8) */
static int32_t kv_default_gain(int key)
{
    const int32_t r = 461;                                                /* R in Q8: 1.8 */
    int32_t rel = 256;
    if (key <= 2) rel = r;
    else if (key < 11) rel = r + (256 - r) * (key - 2) / 9;
    return (256 * 256 + rel / 2) / rel;
}
static int32_t kv_gain(const kv_cal *c, int key)                           /* Q8 */
{
    if ((unsigned)key >= KV_KEYS) return 256;
    return c->have ? c->gain[key] * 4 : kv_default_gain(key);
}
static void kv_cal_start(kv_cal *c) { c->mask = 0; c->n = 0; c->running = 1; }
static void kv_cal_clear(kv_cal *c) { c->have = 0; c->running = 0; c->mask = 0; c->n = 0; }
/* the gains from the run: each key's estimate against the median key's, 0.25 .. 4 */
static void kv_cal_finish(kv_cal *c)
{
    uint16_t s[KV_KEYS];
    for (int k = 0; k < KV_KEYS; k++) {                                   /* insertion sort */
        int j = k; const uint16_t v = c->raw[k];
        while (j > 0 && s[j - 1] > v) { s[j] = s[j - 1]; j--; }
        s[j] = v;
    }
    const uint32_t med = ((uint32_t)s[KV_KEYS / 2 - 1] + s[KV_KEYS / 2] + 1) / 2;
    for (int k = 0; k < KV_KEYS; k++) {
        uint32_t g = c->raw[k] ? (med * 64 + c->raw[k] / 2) / c->raw[k] : 255;
        c->gain[k] = (uint8_t)(g < 16 ? 16 : g > 255 ? 255 : g);
    }
    c->have = 1; c->running = 0;
}
/* a key-down during a run: its estimate (counts, before the gain, above the noise); a key pressed again replaces its
 * value. Returns 1 when that completed the run (the gains are new: save them). */
static int kv_cal_add(kv_cal *c, int key, int32_t x)
{
    if (!c->running || (unsigned)key >= KV_KEYS) return 0;
    x >>= 2;
    c->raw[key] = (uint16_t)(x < 1 ? 1 : x > 0xFFFF ? 0xFFFF : x);
    c->mask |= 1u << key;
    int n = 0;
    for (int k = 0; k < KV_KEYS; k++) n += (c->mask >> k) & 1;
    c->n = (uint8_t)n;
    if (n < KV_KEYS) return 0;
    kv_cal_finish(c);
    return 1;
}
static void kv_cal_encode(const kv_cal *c, char out[KV_CAL_HEX + 1])
{
    static const char h[] = "0123456789abcdef";
    for (int k = 0; k < KV_KEYS; k++) { out[2 * k] = h[c->gain[k] >> 4]; out[2 * k + 1] = h[c->gain[k] & 15]; }
    out[KV_CAL_HEX] = 0;
}
static int kv_hexv(char ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}
/* keyvel.cal as saved: 48 hex digits, each gain 16..255; anything else (none, "-") = the default */
static int kv_cal_decode(kv_cal *c, const char *s)
{
    uint8_t g[KV_KEYS];
    for (int k = 0; k < KV_KEYS; k++) {
        const int a = kv_hexv(s[2 * k]), b = a < 0 ? -1 : kv_hexv(s[2 * k + 1]);
        if (a < 0 || b < 0 || (a << 4 | b) < 16) { c->have = 0; return 0; }
        g[k] = (uint8_t)(a << 4 | b);
    }
    if (s[KV_CAL_HEX]) { c->have = 0; return 0; }
    for (int k = 0; k < KV_KEYS; k++) c->gain[k] = g[k];
    c->have = 1;
    return 1;
}

/* one sample (TWI interrupt). Returns hp. */
static int32_t kv_sample(kv_state *s, int16_t x, int16_t y, int16_t z)
{
    const int16_t v[3] = { x, y, z };
    int32_t hp = 0, clip = 0;
    if (!s->primed) {
        for (int i = 0; i < 3; i++) { s->lp[i] = v[i] * 256; s->quiet[i] = v[i]; }
        s->lag_i = s->lag_n = 0;
        s->primed = 1;
    }
    for (int i = 0; i < 3; i++) {
        hp += kv_abs(v[i] - (s->lp[i] >> 8));
        s->lp[i] += (v[i] * 256 - s->lp[i]) >> 2;
        if (v[i] >= KV_FULL || v[i] <= -32768) clip = 1;
    }
    if (hp > 0xFFFF) hp = 0xFFFF;
    s->ring[s->n & (KV_RING - 1)] = (uint16_t)hp;
    s->n++;
    int32_t thr = s->noise8 >> 6;                                       /* 4 x the noise */
    if (thr < KV_GATE) thr = KV_GATE;
    if (hp <= thr) s->noise8 += (hp * 256 - s->noise8) >> 6;            /* the noise from the quiet samples only */
    /* the tilt copy: into the lag line (held samples as the last quiet one), the oldest out into the mean */
    int16_t *slot = s->lag[(s->lag_i + s->lag_n) % KV_LAG];
    if (s->lag_n == KV_LAG) {                                            /* full: the oldest goes into the mean */
        int16_t *o = s->lag[s->lag_i];
        for (int i = 0; i < 3; i++) { s->acc[i] += o[i]; s->quiet[i] = o[i]; }
        s->lag_i = (uint8_t)((s->lag_i + 1) % KV_LAG); s->lag_n--;
        slot = o;
        s->acc_n++;
    }
    const uint8_t gate = s->gate;
    for (int i = 0; i < 3; i++) slot[i] = gate ? s->quiet[i] : v[i];
    s->lag_n++;
    if (gate) s->gate = (uint8_t)(gate - 1);
    if (s->acc_n >= KV_PUB) {
        for (int i = 0; i < 3; i++) { s->pub[i] = (int16_t)(s->acc[i] / KV_PUB); s->acc[i] = 0; }
        s->acc_n = 0; s->pub_ready = 1;
    }
    op1_keyvel_diag *d = s->d;
    if (d) {
        d->samples++;
        if (clip) d->clips++;
        d->noise = s->noise8 >> 8;
        d->gated = gate != 0;
        if (gate) d->held++;
        if (d->trace_n >= OP1_KV_PRE && d->trace_n < OP1_KV_TRACE) {      /* the samples after the last key-down */
            const int at = d->trace_n - OP1_KV_PRE + 1;
            d->trace[d->trace_n++] = (uint16_t)hp;
            if (hp > d->peak_after) { d->peak_after = hp; d->after_at = (int8_t)at; }
        }
    }
    return hp;
}

/* a key-down, at once (KeyHandler thread, before the wait): hold the tilt copy. The samples still in the lag line
 * become the last quiet one and the next KV_HOLD too (the ISR may run between these lines: the worst is one impact
 * sample that went into the mean, as before). */
static void kv_keydown(kv_state *s)
{
    s->gate = KV_HOLD;
    for (int k = 0; k < s->lag_n; k++)
        for (int i = 0; i < 3; i++) s->lag[(s->lag_i + k) % KV_LAG][i] = s->quiet[i];
}

/* the strike from the ring: samples [n0 - KV_PRE, n0) before the key-down and [n0, last) after it (counts) */
static int32_t kv_strike(const kv_state *s, uint32_t n0, uint32_t last, int *at)
{
    int32_t pre = 0, m = 0, h = 0, prev = 0;
    *at = 0;
    for (uint32_t i = n0 >= KV_PRE ? n0 - KV_PRE : 0; i < n0; i++) {
        const int32_t v = s->ring[i & (KV_RING - 1)];
        if (v > pre) { pre = v; if (v > m) { m = v; *at = (int)(i - n0); } }
    }
    int32_t post = 0;
    for (uint32_t i = n0; i < last; i++) {
        prev = h; h = s->ring[i & (KV_RING - 1)];
        if (h > post) { post = h; if (h > m) { m = h; *at = (int)(i - n0) + 1; } }
    }
    int32_t e = post;
    if (last - n0 >= 2 && h > prev) {                                     /* still rising: half the rise again */
        const int32_t x = h + (h - prev) / 2;                             /* at most 1.5 x the last */
        if (x > e) e = x;
    }
    return e + pre / 2;
}

/* a key-down (KeyHandler thread, after the wait): the velocity from the samples so far. n0 = the sample count when
 * the key-down arrived; samples [n0, n0 + KV_WAIT) are used as far as they came. gain: the key's, Q8. */
static int kv_estimate(kv_state *s, uint32_t n0, int key, const kv_settings *c, int32_t gain)
{
    const uint32_t n = s->n;
    uint32_t last = n;
    if (last > n0 + KV_WAIT) last = n0 + KV_WAIT;
    if (last - n0 > KV_RING - KV_PRE) last = n0 + KV_RING - KV_PRE;
    int at;
    const int32_t raw = kv_strike(s, n0, last, &at);
    const int32_t noise = s->noise8 >> 8, x = raw - 2 * noise;          /* above the noise, then the key's gain */
    const int v = kv_map(x > 0 ? (int32_t)(((int64_t)x * gain + 128) >> 8) : 0, 0, c);
    s->last_x = x;
    op1_keyvel_diag *d = s->d;
    if (d) {
        d->presses++;
        d->peak = raw; d->peak_at = (int8_t)at; d->vel = (uint8_t)v; d->key = (uint8_t)key;
        d->gain = (uint16_t)gain;
        d->window = (uint8_t)(n0 < KV_PRE ? last : last - n0 + KV_PRE);
        d->peak_after = 0; d->after_at = 0;
        d->trace_n = 0;                                                     /* the ISR doesn't append below PRE */
        for (int i = 0; i < OP1_KV_PRE; i++) {
            const uint32_t k = n0 - OP1_KV_PRE + (uint32_t)i;
            d->trace[i] = (n0 >= OP1_KV_PRE - i) ? s->ring[k & (KV_RING - 1)] : 0;
        }
        /* samples that arrived between n0 and now go straight in */
        int t = OP1_KV_PRE;
        for (uint32_t i = n0; i < n && t < OP1_KV_TRACE; i++, t++) {
            const int32_t h = s->ring[i & (KV_RING - 1)];
            d->trace[t] = (uint16_t)h;
            if (h > d->peak_after) { d->peak_after = h; d->after_at = (int8_t)(t - OP1_KV_PRE + 1); }
        }
        d->trace_n = (uint8_t)t;
        if ((unsigned)key < KV_KEYS) {
            if (d->kmin[key] > raw) d->kmin[key] = (uint16_t)(raw > 0xFFFF ? 0xFFFF : raw);   /* kv_diag_clear: 0xFFFF */
            if (d->kmax[key] < raw) d->kmax[key] = (uint16_t)(raw > 0xFFFF ? 0xFFFF : raw);
            if (!d->kvmin[key] || d->kvmin[key] > v) d->kvmin[key] = (uint8_t)v;
            if (d->kvmax[key] < v) d->kvmax[key] = (uint8_t)v;
        }
    }
    return v;
}
#endif
