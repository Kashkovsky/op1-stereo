/* Fixed-point port of Mutable Instruments Clouds, see clouds_dsp.h.
 * Structure and names follow the original files (granular_processor.cc, granular_sample_player.h, grain.h,
 * audio_buffer.h, looping_sample_player.h, fx/diffuser.h, fx/reverb.h, fx/pitch_shifter.h, stmlib Svf).
 * Original code (c) 2014 Emilie Gillet, MIT license. */
#include "clouds_dsp.h"
#include "clouds_tables.h"
#ifdef __bfin__
/* clouds_dsp.S: the inner loops scheduled by hand, bit-exact against the C loops they replace (kern_check.py) */
#define CL_ASM_NORM
#define CL_ASM_DIFF
#define CL_ASM_SEED
#define CL_ASM_REC
#ifdef CLOUDS_QUARTER_REVERB
#define CL_ASM_REVERB
#endif
#ifdef CLOUDS_BLOCK_MIX
#define CL_ASM_MIX
#endif
int32_t cl_norm(int32_t *out, int32_t g, int32_t gn, int n);
void cl_diffuse(int32_t *io, int32_t *db, int32_t wp, int32_t amount, int n);
typedef struct { int16_t *rb; int32_t wp0, cnt; int32_t *io; int32_t i0, f0, i9, f9, lp1, lp2, wo, lp4, time, amount; } cl_rev_t;
void cl_reverb(cl_rev_t *a);
int cl_seed(uint32_t *st, int cnt, uint32_t thr, int32_t space, int det);
void cl_rec(int16_t *dst, const int16_t *src, int n);
typedef struct { const int32_t *sl; uint32_t f, d; int32_t n; } cl_mix_t;
void cl_mix(int16_t *output, const int16_t *input, const int32_t *w, const cl_mix_t *a);
#endif
#ifdef CLOUDS_DEBUG
#include <stdio.h>
#include <stdlib.h>
static FILE *dbgf[4];
static void dump(int k, const int32_t *o, int n){ if(!dbgf[k]){char nm[32]; sprintf(nm,"/tmp/dbg/p%d.raw",k); dbgf[k]=fopen(nm,"wb");} for(int i=0;i<n;i++){short v=(short)o[i]; fwrite(&v,2,1,dbgf[k]);} }
#define DUMP(k,o,n) dump(k,o,n)
#else
#define DUMP(k,o,n)
#endif

#define Q15 32768
#define CROSSFADE 256                 /* kCrossFadeSize */
#define INTERP_TAIL 8                 /* kInterpolationTail */
#define LOOP_XFADE 64                 /* kCrossfadeDuration */
#define SR_SCALE(x) ((int32_t)(((int64_t)(x) * CLOUDS_SR) / 32000))
enum { Q_LOW, Q_MEDIUM, Q_HIGH };

static inline int32_t clip16(int32_t x) { return x < -32768 ? -32768 : (x > 32767 ? 32767 : x); }
/* (a * b) >> 15 as the 64-bit product would give it, in 32-bit multiplies (the Blackfin has no 32 x 32 -> 64
 * instruction: a 64-bit product is a libgcc call). a = hi * 2^15 + lo (0 <= lo < 2^15), so the result is
 * hi * b + ((lo * b) >> 15) exactly; the operand within +-65536 goes in b so lo * b fits. Bit-exact with the
 * 64-bit version whenever the result fits 32 bits (as every call here does). */
static inline int32_t mulq15(int32_t a, int32_t b)
{
    if (((uint32_t)b + 65536u) > 131072u) { const int32_t t = a; a = b; b = t; }
    return (int32_t)((uint32_t)(a >> 15) * (uint32_t)b + (uint32_t)(((a & 32767) * b) >> 15));
}
/* (d * f) >> 16 exactly, f 0..65535, |d| < 2^31: the same split */
static inline int32_t mulf16(int32_t d, int32_t f) { return (d >> 16) * f + (int32_t)(((uint32_t)(d & 65535) * (uint32_t)f) >> 16); }
#ifdef CLOUDS_CHECK                   /* host: the split must equal the 64-bit result (clouds_compare CLOUDS_FLAGS) */
#include <assert.h>
static inline int32_t mulq15_c(int32_t a, int32_t b) { int32_t r = mulq15(a, b); assert(r == (int32_t)(((int64_t)a * b) >> 15)); return r; }
static inline int32_t mulf16_c(int32_t d, int32_t f) { int32_t r = mulf16(d, f); assert(r == (int32_t)(((int64_t)d * f) >> 16)); return r; }
#define mulq15 mulq15_c
#define mulf16 mulf16_c
#endif
/* same result as mulq15 when |a * b| < 2^31 (16-bit-ish operands): one 32-bit multiply on the Blackfin */
static inline int32_t mul16(int32_t a, int32_t b) { return (a * b) >> 15; }
static inline uint32_t rnd(clouds_t *c) { c->rng = c->rng * 1664525u + 1013904223u; return c->rng; }

/* SoftLimit(x), x and result Q15 (x clamped to +-8) */
static inline int32_t soft_limit(int32_t x)
{
    if (x <= -8 * Q15) return cl_soft_limit[0];
    if (x >= 8 * Q15 - 1) return cl_soft_limit[4096];
    int32_t i = (x + 8 * Q15) >> 7, f = (x + 8 * Q15) & 127;          /* 1/256 steps = 128 Q15 units */
    return cl_soft_limit[i] + (((cl_soft_limit[i + 1] - cl_soft_limit[i]) * f) >> 7);   /* Q15 step * 0..127: 32 bit */
}
static inline int16_t soft_convert(int32_t x) { return (int16_t)clip16(soft_limit(x)); }

/* Interpolate(table, x, size): x Q15 (0..1), table of size+1 Q15 points */
static inline int32_t interp_q15(const int16_t *t, int32_t x, int size_log2)
{
    if (x < 0) x = 0;
    int32_t pos = x << size_log2;                                       /* Q15 index */
    int32_t i = pos >> 15, f = pos & 32767;
    if (i >= (1 << size_log2)) return t[1 << size_log2];
    return t[i] + (((t[i + 1] - t[i]) * f) >> 15);
}

/* SemitonesToRatio, semitones*256 -> ratio Q30 (64 bit: up to +-48 semitones), 1/16 semitone steps
 * interpolated linearly in between */
static uint64_t semitones_to_ratio_q30(int32_t st256)
{
    int32_t s16 = st256 >> 4, fr = st256 & 15;                          /* 1/16 semitones + 1/256 rest */
    int32_t oct = s16 >= 0 ? s16 / 192 : -((-s16 + 191) / 192);
    int32_t k = s16 - oct * 192;
    uint64_t r = cl_pow2_semi16[k];
    if (fr) r += ((uint64_t)(cl_pow2_semi16[k + 1] - cl_pow2_semi16[k]) * fr) >> 4;
    return oct >= 0 ? r << oct : r >> -oct;
}
static inline uint32_t semitones_to_ratio(int32_t st256) { return (uint32_t)(semitones_to_ratio_q30(st256) >> 14); }  /* Q16 */

static __attribute__((unused)) uint32_t isqrt64(uint64_t v)
{
    uint64_t r = 0, b = (uint64_t)1 << 62;
    while (b > v) b >>= 2;
    while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return (uint32_t)r;
}

/* isqrt64(m << 16) for m < 2^22 in 32-bit arithmetic: the same digit-by-digit square root, two bits of m << 16 per
 * step (the remainder stays below 2^21); no 64-bit shifts or compares */
static uint32_t isqrt_q16(uint32_t m)
{
    uint32_t r = 0, rem = 0;
    for (int i = 18; i >= 0; i--) {
        rem = (rem << 2) | (i >= 8 ? (m >> (2 * i - 16)) & 3 : 0);
        const uint32_t t = (r << 2) | 1;
        if (rem >= t) { rem -= t; r = (r << 1) | 1; } else r <<= 1;
    }
#ifdef CLOUDS_CHECK
    assert(m < (1u << 22) && r == isqrt64((uint64_t)m << 16));
#endif
    return r;
}

/* ---------------- stmlib Svf (FREQUENCY_FAST), coefficients Q24 ---------------- */
static void svf_set(clouds_svf_t *s, int32_t f_q30, int32_t r_q24)    /* f = cutoff / sample rate */
{
    /* tan approximation: f * (pi + f^2 (a + b f^2)), a = 0.326 pi^3, b = 0.1823 pi^5 */
    int64_t f = f_q30, f2 = (f * f) >> 30;                               /* Q30, f <= 0.5 */
    int64_t poly = 52707179 + ((f2 * (169584874 + ((f2 * 935957068) >> 30))) >> 30);   /* Q24 */
    int64_t g = (f * poly) >> 30;                                        /* Q24 */
    s->g = (int32_t)g; s->r = r_q24;
    int64_t den = (1LL << 24) + (((int64_t)r_q24 * g) >> 24) + ((g * g) >> 24);
    s->h = (int32_t)((1LL << 48) / den);
}
/* state and internal signals Q23 (8 extra bits: integrators with tiny g would drift in Q15) */
static inline int32_t svf_hp(clouds_svf_t *s, int32_t in, int32_t *lp_out)
{
    int64_t hp = ((int64_t)(in * 256 - (int32_t)(((int64_t)(s->r + s->g) * s->s1) >> 24) - s->s2) * s->h) >> 24;
    int32_t gh = (int32_t)((s->g * hp) >> 24);
    int32_t bp = gh + s->s1;
    s->s1 = gh + bp;
    int32_t gb = (int32_t)(((int64_t)s->g * bp) >> 24);
    int32_t lp = gb + s->s2;
    s->s2 = gb + lp;
    if (lp_out) *lp_out = lp >> 8;
    return (int32_t)(hp >> 8);
}

/* ---------------- AudioBuffer (16 bit) ---------------- */
static void buf_write(clouds_t *c, int32_t x)                          /* AudioBuffer::Write, x Q15 */
{
    c->s16[c->head] = (int16_t)clip16(x);
    if (c->head < INTERP_TAIL) c->s16[c->head + c->size] = c->s16[c->head];
    if (++c->head >= c->size) c->head = 0;
}
static void buf_write_fade(clouds_t *c, const int32_t *in, int n, int write)
{
    if (!write) {
        while (n-- && c->crossfade < CROSSFADE)
            c->tail[c->crossfade++] = (int16_t)clip16(mul16(*in++, 32767));
    } else if (!c->crossfade && c->head >= INTERP_TAIL && c->head < c->size - n) {
        while (n--) c->s16[c->head++] = (int16_t)clip16(mul16(*in++, 32767));
    } else {
        while (n--) {
            int32_t x = *in++;
            if (c->crossfade) {
                --c->crossfade;
                int32_t t = c->tail[CROSSFADE - c->crossfade];
                x += ((t - x) * c->crossfade) >> 8;                     /* 17 bit * 0..256: 32 bit */
            }
            buf_write(c, x);
        }
    }
}
static inline int32_t buf_read(const clouds_t *c, int quality, int32_t i, uint32_t frac)   /* -> Q15 */
{
    if (i >= c->size) i -= c->size;
    const int16_t *s = c->s16 + i;
    if (quality == Q_LOW) return s[0];
    if (quality == Q_MEDIUM) return s[0] + (((s[1] - s[0]) * (int32_t)(frac >> 1)) >> 15);
    /* Hermite (Laurent de Soras), t Q16 */
    int32_t xm1 = s[0], x0 = s[1], x1 = s[2], x2 = s[3], t = (int32_t)frac;   /* frac 0..65535 */
    int32_t cc = (x1 - xm1) >> 1, v = x0 - x1, w = cc + v, a = w + v + ((x2 - x0) >> 1), b = w + a;   /* |.| < 2^21 */
    return mulf16(mulf16(mulf16(a, t) - b, t) + cc, t) + x0;               /* exact 32-bit (d * t) >> 16 */
}

/* ---------------- Grain ---------------- */
#define ENV_END INT32_MIN
static void grain_envelope(clouds_grain_t *g, int32_t *dst, int n)
{
    int use_lut = g->env_smoothness != 0;
    uint32_t ph = g->env_phase;
    while (n--) {
        uint32_t x = ph >= 0x40000000u ? 0x80000000u - ph : ph;        /* triangle, Q30 */
        int32_t gain = (int32_t)(x >> 15);                              /* Q15 */
        if (use_lut) {
            if (g->quality == Q_HIGH) {
                int32_t i = (int32_t)(x >> 18), f = (int32_t)((x >> 3) & 32767);   /* x * 4096 */
                int32_t w = i >= 4096 ? cl_lut_window[4096] : cl_lut_window[i] + (((cl_lut_window[i + 1] - cl_lut_window[i]) * f) >> 15);
                gain += mul16(g->env_smoothness, w - gain);
            }
        } else if (g->quality >= Q_MEDIUM) {
            gain = gain >= g->env_slope_limit ? 32767 : (gain * g->env_slope) >> 12;
        }
        ph += g->env_increment;
        if (ph >= 0x80000000u) { *dst = ENV_END; break; }
        *dst++ = gain;
    }
    g->env_phase = ph;
}
/* grain_envelope + the read, fused into one loop per grain and specialised per envelope branch (same arithmetic,
 * sample for sample as grain_envelope then the read: no env[] pass, buffer, size and grain state in registers).
 * GRAIN_LOOP(ENV): ENV turns gain (the triangle, Q15) and x (Q30) into the envelope value. */
#define GRAIN_LOOP(...)                                                                                      \
    for (i = 0; i < n; i++) {                                                                                \
        const uint32_t x = eph >= 0x40000000u ? 0x80000000u - eph : eph;                                     \
        int32_t gain = (int32_t)(x >> 15);                                                                   \
        __VA_ARGS__;                                                                                       \
        eph += einc;                                                                                         \
        if (eph >= 0x80000000u) { g->active = 0; break; }                                                    \
        int32_t k = first + (ph >> 16);                                                                      \
        if (k >= size) k -= size;                                                                            \
        const int16_t *r = s16 + k;                                                                          \
        const int32_t s = r[0] + (((r[1] - r[0]) * (int32_t)(((uint32_t)ph & 65535) >> 1)) >> 15);           \
        out[i] += mul16(mul16(s, gain), 23170);                                    /* mono: lut_sin(0.5) */  \
        ph += inc;                                                                                           \
    }
#ifdef CLOUDS_FAST_GRAINS
/* OP-1 CPU (hundekraft, 2026-10-16): the grain envelope is evaluated every FG_CH (64) samples and ramped linearly in
 * between (the triangle itself is linear; the window LUT and slope only bend it), and the read loop skips the
 * buffer-wrap check when the chunk cannot wrap. The envelope's value at a phase, as grain_envelope computes it: */
#define FG_CH 64
#ifdef __bfin__
/* clouds_dsp.S: the no-wrap chunk loop below, scheduled by hand (bit-exact; kern_check.py). The gains run as 16-bit
 * pairs: g0 and g1 are mul16(0 .. 32768, 23170), so every gn of the ramp stays within 0 .. 23170 (+- one dg step). */
#define CL_ASM_GRAIN
void cl_grain(int32_t *o, const int16_t *base, int32_t ph, int32_t inc, int32_t g0, int32_t dg, int m);
#endif
static const int16_t fg_rcp[FG_CH + 1] = { 0, 32767, 16384, 10923, 8192, 6554, 5461, 4681, 4096, 3641, 3277, 2979, 2731, 2521, 2341, 2185, 2048, 1928, 1820, 1725, 1638, 1560, 1489, 1425, 1365, 1311, 1260, 1214, 1170, 1130, 1092, 1057, 1024, 993, 964, 936, 910, 886, 862, 840, 819, 799, 780, 762, 745, 728, 712, 697, 683, 669, 655, 643, 630, 618, 607, 596, 585, 575, 565, 555, 546, 537, 529, 520, 512 };
static inline int32_t fg_env(const clouds_grain_t *g, uint32_t eph, int mode)
{
    const uint32_t x = eph >= 0x40000000u ? 0x80000000u - eph : eph;
    int32_t gain = (int32_t)(x >> 15);
    if (mode == 2) {
        const int32_t j = (int32_t)(x >> 18), f = (int32_t)((x >> 3) & 32767);
        const int32_t w = j >= 4096 ? cl_lut_window[4096] : cl_lut_window[j] + (((cl_lut_window[j + 1] - cl_lut_window[j]) * f) >> 15);
        gain += mul16(g->env_smoothness, w - gain);
    } else if (mode == 0) {
        gain = gain >= g->env_slope_limit ? 32767 : (gain * g->env_slope) >> 12;
    }
    return gain;
}
#endif
static void grain_overlap_add(clouds_t *c, clouds_grain_t *g, int32_t *out, int32_t *env, int n)
{
    if (!g->active) return;
    while (g->pre_delay && n) { out++; n--; g->pre_delay--; }
#ifdef CLOUDS_FAST_GRAINS
    if (g->quality != Q_LOW && g->env_increment < (1u << 25)) {        /* grains of 64+ samples: chunked */
        const int16_t *const s16 = c->s16;
        const int32_t size = c->size, first = g->first_sample, inc = g->phase_increment;
        const uint32_t einc = g->env_increment;
        const int mode = g->env_smoothness ? (g->quality == Q_HIGH ? 2 : 1) : (g->quality >= Q_MEDIUM ? 0 : 1);
        uint32_t eph = g->env_phase;
        int32_t ph = g->phase;
        int i = 0;
        while (i < n) {
            int m = n - i, ended = 0;
            if (m > FG_CH) m = FG_CH;
            if (eph + (uint32_t)m * einc >= 0x80000000u) {           /* the grain ends in this chunk */
                const int cnt = (int)((0x7FFFFFFFu - eph) / einc);   /* samples still played (grain_envelope) */
                if (cnt < m) { m = cnt; ended = 1; }
            }
            if (m > 0) {
                const int32_t g0 = mul16(fg_env(g, eph, mode), 23170);                  /* mono: lut_sin(0.5) */
                const uint32_t e1 = eph + (uint32_t)m * einc;
                const int32_t g1 = mul16(e1 >= 0x80000000u ? 0 : fg_env(g, e1, mode), 23170);
                const int32_t dg = ((g1 - g0) * fg_rcp[m]) >> 15;
                int32_t gn = g0;
                int32_t *o = out + i;
                const int32_t k_last = first + ((ph + (m - 1) * inc) >> 16);
                if (inc >= 0 && k_last < size) {                    /* no wrap in this chunk */
#ifdef CL_ASM_GRAIN
                    cl_grain(o, s16 + first, ph, inc, gn, dg, m);
                    ph = (int32_t)((uint32_t)ph + (uint32_t)m * (uint32_t)inc);
#else
                    const int16_t *const base = s16 + first;
                    for (int j = 0; j < m; j++) {
                        const int16_t *r = base + (ph >> 16);
                        const int32_t sm = r[0] + (((r[1] - r[0]) * (int32_t)(((uint32_t)ph & 65535) >> 1)) >> 15);
                        *o++ += (sm * gn) >> 15;
                        gn += dg;
                        ph += inc;
                    }
#endif
#ifdef CL_ASM_GRAIN
                } else if (inc >= 0 && ph >= 0 && (uint32_t)ph + (uint32_t)(m - 1) * (uint32_t)inc < 0x80000000u
                           && k_last < 2 * size) {                 /* the chunk wraps once: two runs of cl_grain */
                    const uint32_t lim = (uint32_t)(size - first) << 16;     /* ph from here reads s16 + k - size */
                    int js = 0, hi = m;                              /* js: samples before the wrap (binary search) */
                    while (js < hi) {
                        const int mid = (js + hi) >> 1;
                        if ((uint32_t)ph + (uint32_t)mid * (uint32_t)inc < lim) js = mid + 1; else hi = mid;
                    }
                    if (js) cl_grain(o, s16 + first, ph, inc, gn, dg, js);
                    if (js < m) cl_grain(o + js, s16 + first - size, (int32_t)((uint32_t)ph + (uint32_t)js * (uint32_t)inc),
                                         inc, gn + js * dg, dg, m - js);
                    ph = (int32_t)((uint32_t)ph + (uint32_t)m * (uint32_t)inc);
#endif
                } else {
                    for (int j = 0; j < m; j++) {
                        int32_t k = first + (ph >> 16);
                        if (k >= size) k -= size;
                        const int16_t *r = s16 + k;
                        const int32_t sm = r[0] + (((r[1] - r[0]) * (int32_t)(((uint32_t)ph & 65535) >> 1)) >> 15);
                        *o++ += (sm * gn) >> 15;
                        gn += dg;
                        ph += inc;
                    }
                }
                eph += (uint32_t)m * einc;
                i += m;
            }
            if (ended) { g->active = 0; break; }
        }
        g->phase = ph;
        g->env_phase = eph;
        return;
    }
#endif
#ifdef CLOUDS_LINEAR_READ
    if (g->quality != Q_LOW) {                                     /* the reads are all Q_MEDIUM (linear) */
        const int16_t *const s16 = c->s16;
        const int32_t size = c->size, first = g->first_sample, inc = g->phase_increment;
        const int32_t sm = g->env_smoothness, slope = g->env_slope, lim = g->env_slope_limit;
        const uint32_t einc = g->env_increment;
        uint32_t eph = g->env_phase;
        int32_t ph = g->phase;
        int i;
        if (sm && g->quality == Q_HIGH) {
            GRAIN_LOOP({
                const int32_t j = (int32_t)(x >> 18), f = (int32_t)((x >> 3) & 32767);
                const int32_t w = j >= 4096 ? cl_lut_window[4096] : cl_lut_window[j] + (((cl_lut_window[j + 1] - cl_lut_window[j]) * f) >> 15);
                gain += mul16(sm, w - gain);
            })
        } else if (sm) {
            GRAIN_LOOP((void)0)
        } else {
            GRAIN_LOOP(gain = gain >= lim ? 32767 : (gain * slope) >> 12)
        }
        g->phase = ph;
        g->env_phase = eph;
        return;
    }
#endif
    grain_envelope(g, env, n);
    int32_t ph = g->phase;
    for (int i = 0; i < n; i++) {
        int32_t gain = env[i];
        if (gain == ENV_END) { g->active = 0; break; }
#ifdef CLOUDS_LINEAR_READ
        int32_t s = buf_read(c, g->quality == Q_LOW ? Q_LOW : Q_MEDIUM, g->first_sample + (ph >> 16), (uint32_t)ph & 65535);
#else
        int32_t s = buf_read(c, g->quality, g->first_sample + (ph >> 16), (uint32_t)ph & 65535);
#endif
        out[i] += mul16(mul16(s, gain), 23170);                        /* mono: lut_sin(pan 0.5) */
        ph += g->phase_increment;
    }
    g->phase = ph;
}

/* ---------------- GranularSamplePlayer ---------------- */
/* what schedule_grain works out from the parameters alone: the same for every grain of a block, so it is done once
 * per block (grain_tpl) and each grain start only copies it (schedule_grain). Same values as computing it per grain. */
static void grain_tpl(const clouds_t *c, const clouds_params_t *p, int32_t window_shape, clouds_tpl_t *t)
{
    /* grain size (samples, Q8): Interpolate(lut_grain_size, size, 256), rescaled to CLOUDS_SR */
    int32_t pos = p->size << 8, i = pos >> 15, f = pos & 32767;
    int64_t gs = cl_lut_grain_size[i] + (i < 256 ? (((int64_t)(cl_lut_grain_size[i + 1] - cl_lut_grain_size[i]) * f) >> 15) : 0);
    gs = SR_SCALE(gs);
    uint32_t ratio = semitones_to_ratio(p->pitch), inv = semitones_to_ratio(-p->pitch);
    int64_t bs = (int64_t)c->size << 8;
    if (ratio > 65536) { int64_t lim = ((bs >> 2) * inv) >> 16; if (gs > lim) gs = lim; }
    int64_t eaten_play = (gs * ratio) >> 16;
    int64_t available = bs - eaten_play - gs;
    t->gs = gs;
    t->width = (int32_t)(gs >> 8) & ~1;
    t->offset = (int32_t)((((available * p->position) >> 15) + eaten_play) >> 8);
    t->inc = (int32_t)ratio;
    /* Grain::Start's envelope set-up */
    t->env_increment = t->width > 0 ? (uint32_t)(0x80000000u / (uint32_t)t->width) : 0x80000000u;
    if (window_shape >= 16384) { t->env_smoothness = (window_shape - 16384) * 2; t->env_slope = 0; }
    else { t->env_smoothness = 0; t->env_slope = (int32_t)((2048LL * 32768) / (window_shape + 328)); }
    t->env_slope_limit = t->env_slope ? (int32_t)((32767u << 12) / (uint32_t)t->env_slope) : 32767;
}
/* a grain start (cold: out of line, so the per-block path stays short); grains[i] was free (gact[i] == 0) */
static void __attribute__((noinline, cold)) schedule_grain(clouds_t *c, int i, int32_t pre_delay, int32_t head, int quality,
                                                           int pan_rnd)
{
    clouds_grain_t *const g = &c->grains[i];
    const clouds_tpl_t *const t = &c->tpl;
    if (pan_rnd) (void)rnd(c);                                          /* pan: Random::GetFloat() */
    int32_t start = head - t->offset, first = start + c->size;
    if (first < 0 || first >= 2 * c->size) first %= c->size;            /* = (start + size) % size */
    else if (first >= c->size) first -= c->size;
    g->first_sample = first;
    g->phase_increment = t->inc;
    g->phase = 0;
    g->env_phase = 0;
    g->env_increment = t->env_increment;
    g->env_smoothness = (uint16_t)t->env_smoothness;                    /* 0 .. 32768 */
    g->env_slope = t->env_slope;
    g->env_slope_limit = (uint16_t)t->env_slope_limit;                  /* 656 .. 33,428 */
    g->pre_delay = (uint8_t)pre_delay;
    g->active = 1;
    c->gact[i] = 1;
    g->quality = (uint8_t)quality;
    c->hint_q8 += ((int32_t)t->gs - c->hint_q8) / 10;                   /* ONE_POLE 0.1 (gs fits 32 bits) */
}

/* floor(n / d) for d > 0: restoring division in 32-bit words, the quotient shifting in as the dividend shifts out (the
 * same value as the 64-bit division; libgcc's __divdi3 is 34 code lines, this loop 3) */
static uint64_t __attribute__((noinline, cold)) udiv64(uint64_t n, uint32_t d)
{
    uint32_t hi = (uint32_t)(n >> 32), lo = (uint32_t)n, r = 0;
    for (int i = 0; i < 64; i++) {
        const uint32_t top = r >> 31;
        r = r << 1 | hi >> 31; hi = hi << 1 | lo >> 31; lo <<= 1;
        if (top || r >= d) { r -= d; lo |= 1; }
    }
    return (uint64_t)hi << 32 | lo;
}

/* the seeding thresholds: the two 64-bit divisions of the original, from the target count and the grain-size hint
 * (once per change of either; the hint moves after grain starts until it settles) */
static void __attribute__((noinline, cold)) sd_setup(clouds_t *c)
{
    const int32_t t = c->g_target, h = c->hint_q8;
    int64_t p_q32 = -1, space_q8 = INT64_MAX;
    if (t > 0) {
        if (h > 0) {                                                     /* both positive: the unsigned quotients */
            p_q32 = (int64_t)udiv64((uint64_t)t << 24, (uint32_t)h);     /* target / hint * 2^32 */
            space_q8 = (int64_t)udiv64((uint64_t)h << 16, (uint32_t)t);  /* hint / target, Q8 */
        } else {
            p_q32 = ((int64_t)t << 24) / h;
            space_q8 = ((int64_t)h << 16) / t;
        }
    }
    if (c->g_det) p_q32 = -1;
    c->g_pok = p_q32 >= 0;
    c->g_pall = p_q32 > 0xFFFFFFFFLL;
    c->g_thr = c->g_pall || !c->g_pok ? 0 : (uint32_t)p_q32;
    c->g_space32 = space_q8 > 0x7FFFFFFF ? 0x7FFFFFFF : (int32_t)space_q8;
    c->g_never = space_q8 > 0x7FFFFFFF;
    c->gk[5] = h;
}

/* DENSITY / TEXTURE meta parameters (GranularProcessor::ProcessGranular) and everything else play_granular works out from
 * the knobs alone, once per change of one of them (cold): the same values as working them out every block. */
static void __attribute__((noinline, cold)) gr_setup(clouds_t *c, const clouds_params_t *p)
{
    int32_t overlap = 0;                                                 /* Q15 */
    /* mulq15 = the 64-bit (a * b) >> 15 here (results within 32 bits), without libgcc's 64-bit multiply */
    if (p->density >= 17367) overlap = mulq15(p->density - 17367, 69468);       /* *2.12 */
    else if (p->density <= 15401) overlap = mulq15(15401 - p->density, 69468);
    int32_t window_shape = p->texture < 24576 ? mulq15(p->texture, 43680) : 32768;  /* *1.333 */
    if (window_shape > 32768) window_shape = 32768;
    const int32_t o3 = mulq15(mulq15(overlap, overlap), overlap);
    /* max * overlap^3, Q16 - with the original's 40 even if the grain pool is smaller (CLOUDS_MAX_GRAINS),
     * so DENSITY keeps its mapping; a smaller pool only limits the very dense end. overlap <= 32650: o3 < 2^15, so
     * the target stays below 2^22 */
    c->g_target = 80 * o3;
    c->g_det = p->density < 16384;
    int32_t wg = 32768 + 2 * window_shape; if (wg > 65536) wg = 65536;   /* window_gain, Q15 */
    c->g_wfac = 32768 + mulq15(wg - 32768, overlap);
    /* the grain set-up depends on SIZE, PITCH, POSITION and the window only: kept while they don't move */
    if (!c->tpl_ok || c->tpl_key[0] != p->size || c->tpl_key[1] != p->pitch || c->tpl_key[2] != p->position
        || c->tpl_key[3] != window_shape) {
        grain_tpl(c, p, window_shape, &c->tpl);
        c->tpl_key[0] = p->size; c->tpl_key[1] = p->pitch; c->tpl_key[2] = p->position; c->tpl_key[3] = window_shape;
        c->tpl_ok = 1;
    }
    c->gk[0] = p->density; c->gk[1] = p->texture; c->gk[2] = p->size; c->gk[3] = p->pitch; c->gk[4] = p->position;
    c->g_ok = 1;
    c->gn_ok = 0;                                                        /* g_wfac may have moved */
    sd_setup(c);
}

/* the normalization gain for num_grains_q16 (cold: once per change of the grain count's one-pole, or of the window) */
static void __attribute__((noinline, cold)) gn_setup(clouds_t *c)
{
    int32_t gn = 32767;
    if (c->num_grains_q16 > (2 << 16)) {
        uint32_t sq = isqrt_q16((uint32_t)(c->num_grains_q16 - 65536));      /* sqrt(n-1) * 2^16 */
        gn = (int32_t)(0x80000000u / sq);                                    /* sq > 2^16: 32 bits */
    }
    c->gn_val = mulq15(gn, c->g_wfac);
    c->gn_key = c->num_grains_q16;
    c->gn_ok = 1;
}

static void __attribute__((noinline)) play_granular(clouds_t *c, const clouds_params_t *p, int32_t *out, int n)
{
    if (!c->g_ok || c->gk[0] != p->density || c->gk[1] != p->texture || c->gk[2] != p->size || c->gk[3] != p->pitch
        || c->gk[4] != p->position)
        gr_setup(c, p);
    else if (c->gk[5] != c->hint_q8)
        sd_setup(c);
    if (!c->g_det) c->phasor = -1000 * 256;
    int avail[CLOUDS_MAX_GRAINS], navail = 0;
#pragma GCC unroll 1                                    /* keep these scans rolled (GCC rolls them anyway at -O2) */
    for (int i = 0; i < CLOUDS_MAX_GRAINS; i++) if (!c->gact[i]) avail[navail++] = i;
#ifdef CLOUDS_GRAIN_BUDGET
    /* OP-1 CPU cap (not in the original): the pool may start fewer grains while the reverb (and the diffuser) run,
     * so grains + effects stay within CLOUDS_GRAIN_BUDGET grain-costs (bcore: a grain ~2.6k packets per block, the
     * reverb ~11 grains, the diffuser ~6). Playing grains finish; the gain normalization follows the count. With the
     * reverb off nothing changes. Measured 2026-10-16 with budget.py's one() at blocks 1500..1520, all knobs at
     * the budget's max sets: 24 grains 62k, reverb 28k, diffuser 15k, the rest 28k (stub the reverb / diffuser to
     * remeasure). A cap on SIZE alone was tried first: SIZE 50 % with 24 grains and both effects still ran 133k. */
    int seedable = navail;
    if (p->reverb) {
        int lim = CLOUDS_GRAIN_BUDGET - 11 - (p->texture > 24576 ? 6 : 0);
        if (lim < CLOUDS_MAX_GRAINS) {
            seedable = navail - (CLOUDS_MAX_GRAINS - lim);
            if (seedable < 0) seedable = 0;
        }
    }
#else
    int seedable = navail;
#endif

    int trigger = p->trigger;
    /* the seeding tests, decided once per block (same results: w is 32 bit, phasor and the grain count do not
     * change their comparison partners within the block) */
    const int prob_on = c->g_pok && c->g_target > c->num_grains_q16, prob_all = c->g_pall;
    const uint32_t prob_thr = prob_on ? c->g_thr : 0;
    const int32_t space32 = c->g_space32;
    const int space_never = c->g_never;
#ifdef CLOUDS_BLOCK_MIX
    if (!prob_on && n == 64) {
        /* no random seeding this block: the per-sample random numbers only advance the generator (the pan draws are
         * unused in mono), so it jumps 64 + seeds steps at the end; same state, same grains as the loop below */
        int32_t ph = c->phasor;
        int seeds = 0;
        for (int t = 0; t < n; t++) {
            ph = (int32_t)((uint32_t)ph + 256u);
            if (seedable && ((!space_never && ph >= space32) || trigger)) {
                --navail;
                --seedable;
                schedule_grain(c, avail[navail], t, c->head - n + t, navail < (3 * CLOUDS_MAX_GRAINS / 4) ? Q_MEDIUM : Q_HIGH, 0);
                ph = 0;
                trigger = 0;
                seeds++;
            }
        }
        c->phasor = ph;
        c->rng = c->rng * 0x27C47101u + 0x74A4C940u;                     /* 64 LCG steps at once */
        while (seeds--) (void)rnd(c);
    } else {
        /* the same loop with the generator and the phasor in registers (schedule_grain draws from c->rng) */
        uint32_t rng = c->rng;
        int32_t ph = c->phasor;
        for (int t = 0; t < n; t++) {
#ifdef CL_ASM_SEED
            if (!prob_all && !trigger) {
                /* clouds_dsp.S: the samples up to the next seed (or the block's end) in one call, the same steps and tests */
                uint32_t st[2] = { rng, (uint32_t)ph };
                t += cl_seed(st, n - t, seedable ? prob_thr : 0, space32, seedable && !space_never);
                rng = st[0]; ph = (int32_t)st[1];
                if (t >= n) break;
            } else
#endif
            {
            ph = (int32_t)((uint32_t)ph + 256u);
            rng = rng * 1664525u + 1013904223u;
            const int seed_prob = prob_on && (prob_all || rng < prob_thr);
            const int seed_det = !space_never && ph >= space32;
            if (!(seedable && (seed_prob || seed_det || trigger))) continue;
            }
            {
                --navail;
                --seedable;
                c->rng = rng;
                schedule_grain(c, avail[navail], t, c->head - n + t, navail < (3 * CLOUDS_MAX_GRAINS / 4) ? Q_MEDIUM : Q_HIGH, 1);
                rng = c->rng;
                ph = 0;
                trigger = 0;
            }
        }
        c->rng = rng;
        c->phasor = ph;
    }
#else
    for (int t = 0; t < n; t++) {
        c->phasor = (int32_t)((uint32_t)c->phasor + 256u);
        uint32_t w = rnd(c);
        int seed_prob = prob_on && (prob_all || w < prob_thr);
        int seed_det = !space_never && c->phasor >= space32;
        if (seedable && (seed_prob || seed_det || trigger)) {
            --navail;
            --seedable;
            schedule_grain(c, avail[navail], t, c->head - n + t, navail < (3 * CLOUDS_MAX_GRAINS / 4) ? Q_MEDIUM : Q_HIGH, 1);
            c->phasor = 0;
            trigger = 0;
        }
    }
#endif
#pragma GCC unroll 1
    for (int t = 0; t < n; t++) out[t] = 0;
    int32_t env[CLOUDS_MAX_BLOCK];
#pragma GCC unroll 1
    for (int i = 0; i < CLOUDS_MAX_GRAINS; i++)
        if (c->gact[i]) {
            grain_overlap_add(c, &c->grains[i], out, env, n);
            c->gact[i] = c->grains[i].active;
        }

    /* normalization */
    int32_t active = CLOUDS_MAX_GRAINS - navail, err = (active << 16) - c->num_grains_q16;
    c->num_grains_q16 += err > 0 ? mulq15(err, 29491) : mulq15(err, 6554);
    if (!c->gn_ok || c->gn_key != c->num_grains_q16) gn_setup(c);
    const int32_t gn = c->gn_val;
#ifdef CL_ASM_NORM
    /* clouds_dsp.S: the same loop while the gain stays within 0 .. 65535 (it moves toward gn, at most 1 past it) */
    if (gn >= 1 && gn <= 65535 && c->gain_norm_q15 >= 1 && c->gain_norm_q15 <= 65535)
        c->gain_norm_q15 = cl_norm(out, c->gain_norm_q15, gn, n);
    else
#endif
    for (int t = 0; t < n; t++) {
        c->gain_norm_q15 += mul16(gn - c->gain_norm_q15, 328);            /* ONE_POLE 0.01 */
        out[t] = mulq15(out[t], c->gain_norm_q15);
    }
}

#ifndef CLOUDS_GRANULAR_ONLY                             /* clouds.c runs the granular mode only */
/* ---------------- LoopingSamplePlayer (Q12 positions) ---------------- */
static void play_looping(clouds_t *c, const clouds_params_t *p, int32_t *out, int n)
{
    int32_t max_delay = c->size - LOOP_XFADE;
    if (!p->freeze) {
        int64_t target = ((int64_t)p->position * max_delay) << 13;            /* Q28 samples */
        for (int k = n - 1, t = 0; t < n; t++, k--) {
#ifdef CLOUDS_EMULATE_F32_DELAY
            /* host verification only: the original keeps current_delay_ in float32, where the glide stalls
             * ~20 samples short of the target (increments < 1/2 ulp are lost). The OP-1 build converges. */
            { float cur = (float)c->lp_current_delay / 268435456.0f, tgt = (float)target / 268435456.0f;
              cur = cur + 0.00005f * (tgt - cur); c->lp_current_delay = (int64_t)((double)cur * 268435456.0); }
            int32_t d = (c->head - 4 - k + c->size) * 4096 - (int32_t)((float)c->lp_current_delay / 268435456.0f * 4096.0f);
#else
            c->lp_current_delay += ((target - c->lp_current_delay) * 107374) >> 31;   /* 0.00005 */
            int32_t d = (c->head - 4 - k + c->size) * 4096 - (int32_t)(c->lp_current_delay >> 16);
#endif
            out[t] = buf_read(c, Q_HIGH, d >> 12, ((uint32_t)d << 4) & 65535);
        }
        c->lp_phase = 0;
        return;
    }
    int32_t loop_point = (int32_t)((((int64_t)p->position * max_delay) * 15 / 16) >> 3) + (LOOP_XFADE << 12);
    int64_t d3 = (int64_t)p->size * p->size * p->size;                       /* Q45 */
    int64_t frac = 351843720888LL + d3 / 100 * 99;                            /* 0.01 + 0.99 d^3, Q45 */
    int32_t loop_duration = (int32_t)((frac * max_delay) >> 33);              /* Q12 */
    if (loop_point + loop_duration >= (max_delay << 12)) loop_point = (max_delay << 12) - loop_duration;
    int32_t inc = (int32_t)(semitones_to_ratio(p->pitch) >> 4);         /* Q12 */
    int32_t base = (c->head - 4 + c->size) << 12;
    for (int t = 0; t < n; t++) {
        if (c->lp_phase >= c->lp_loop_duration || c->lp_phase == 0) {
            if (c->lp_phase >= c->lp_loop_duration) c->lp_loop_reset = c->lp_loop_duration;
            if (c->lp_loop_reset >= c->lp_loop_duration) c->lp_loop_reset = c->lp_loop_duration;
            c->lp_tail_start = c->lp_loop_duration - c->lp_loop_reset + c->lp_loop_point;
            c->lp_phase = 0;
            c->lp_tail_duration = inc < 4096 ? (LOOP_XFADE * inc) : (LOOP_XFADE << 12);
            c->lp_inv_tail = c->lp_tail_duration ? (int32_t)((1LL << 42) / c->lp_tail_duration) : 0;  /* Q30 */
            c->lp_loop_point = loop_point;
            c->lp_loop_duration = loop_duration;
#ifdef CLOUDS_DEBUG
            if (getenv("LDBG")) fprintf(stderr, "P reset head=%d lp=%.3f ld=%.3f ts=%.3f lr=%.3f td=%.3f\n", (int)c->head, c->lp_loop_point / 4096.0, c->lp_loop_duration / 4096.0, c->lp_tail_start / 4096.0, c->lp_loop_reset / 4096.0, c->lp_tail_duration / 4096.0);
#endif
        }
        c->lp_phase += inc;
        int32_t gain = 32768;
        if (c->lp_tail_duration) {
            gain = (int32_t)(((int64_t)c->lp_phase * c->lp_inv_tail) >> 27);    /* Q15 */
            if (gain > 32768) gain = 32768;
            if (gain < 0) gain = 0;
        }
        int32_t pos = base - (c->lp_loop_duration - c->lp_phase + c->lp_loop_point);
        int32_t x = mulq15(buf_read(c, Q_HIGH, pos >> 12, ((uint32_t)pos << 4) & 65535), gain);
        if (gain != 32768) {
            int32_t pos2 = base - (c->lp_tail_start - c->lp_phase);
            x += mulq15(buf_read(c, Q_HIGH, pos2 >> 12, ((uint32_t)pos2 << 4) & 65535), 32768 - gain);
        }
        out[t] = x;
    }
}

#endif

/* ---------------- Diffuser (FxEngine<2048, 32 bit>, left chain) ---------------- */
static void __attribute__((noinline)) diffuser(clouds_t *c, int32_t *io, int n, int32_t amount)
{
    /* lines 126, 180, 269, 444 at bases 0, 127, 308, 578 (diff_len + 1 each); write pointer in a register.
     * kap = 0.625 = 5/8 exactly: mulq15(a, +-20480) = (+-a * 5) >> 3 (same result, no multiply split) */
#ifdef CL_ASM_DIFF
    if (amount >= 1 && amount <= 32767 && n >= 1) {      /* clouds_dsp.S: the same loop */
        const int32_t wp0 = (c->diff_wp - 1) & 2047;
        cl_diffuse(io, c->diff_buf, wp0, amount, n);
        c->diff_wp = (c->diff_wp - n) & 2047;
        return;
    }
#endif
    int32_t *const db = c->diff_buf;
    int32_t wp = c->diff_wp;
#define K58(a) (((a) * 5) >> 3)
    for (int t = 0; t < n; t++) {
        if (--wp < 0) wp += 2048;
        int32_t acc = io[t], prev;
        prev = db[(wp + 125) & 2047]; acc += K58(prev); db[wp & 2047] = acc;         acc = K58(-acc) + prev;
        prev = db[(wp + 306) & 2047]; acc += K58(prev); db[(wp + 127) & 2047] = acc; acc = K58(-acc) + prev;
        prev = db[(wp + 576) & 2047]; acc += K58(prev); db[(wp + 308) & 2047] = acc; acc = K58(-acc) + prev;
        prev = db[(wp + 1021) & 2047]; acc += K58(prev); db[(wp + 578) & 2047] = acc; acc = K58(-acc) + prev;
        io[t] += mulq15(amount, acc - io[t]);
    }
#undef K58
    c->diff_wp = wp;
}

#ifndef CLOUDS_GRANULAR_ONLY
/* ---------------- PitchShifter (FxEngine<4096, 16 bit>, left line, len 2047) ---------------- */
static inline int32_t ps_interp(clouds_t *c, int64_t off_q16)
{
    int32_t i = (int32_t)(off_q16 >> 16), f = (int32_t)(off_q16 & 65535);
    int32_t a = c->ps_buf[(c->ps_wp + i) & 4095], b = c->ps_buf[(c->ps_wp + i + 1) & 4095];
    return a + mulf16(b - a, f);
}
static void pitch_shifter(clouds_t *c, int32_t *io, int n, uint64_t ratio_q30, int32_t size_q15)
{
    int64_t s3 = (int64_t)size_q15 * size_q15 * size_q15;                      /* Q45 */
    int32_t target = (128 << 16) + (int32_t)(((2047 - 128) * s3) >> 29);         /* Q16 samples */
    c->ps_size_q16 += (int32_t)(((int64_t)(target - c->ps_size_q16) * 1638) >> 15);  /* ONE_POLE 0.05 */
    int64_t delta = (((1LL << 30) - (int64_t)ratio_q30) * 262144) / c->ps_size_q16;  /* (1 - ratio)/size, 2^32 */
    for (int t = 0; t < n; t++) {
        if (--c->ps_wp < 0) c->ps_wp += 4096;
        c->ps_phase += (uint32_t)delta;
        uint32_t ph = c->ps_phase;
        int32_t tri = (int32_t)((ph >= 0x80000000u ? ~ph : ph) >> 16);          /* Q15 */
        int64_t phase = ((uint64_t)ph * (uint32_t)c->ps_size_q16) >> 32;        /* Q16 */
        int64_t half = phase + (c->ps_size_q16 >> 1);
        if (half >= c->ps_size_q16) half -= c->ps_size_q16;
        c->ps_buf[c->ps_wp & 4095] = (int16_t)clip16(io[t]);
        io[t] = mulq15(ps_interp(c, phase), tri) + mulq15(ps_interp(c, half), 32767 - tri);
    }
}

#endif

/* ---------------- Reverb (FxEngine<16384, 12 bit>) ---------------- */
static inline int32_t rv_dec(int16_t v) { return (int32_t)v * 8; }          /* Q12 -> Q15 */
static inline int16_t rv_enc(int32_t v) { return (int16_t)clip16(v / 8); }       /* truncate like the float cast */
/* The reverb with its state in registers and the line offsets as constants: lines of 113, 162, 241, 399, 1653, 2038,
 * 3411, 1913, 1663, 4782 samples (FxEngine), line k at RBk (each line + 1 after the previous), its tail at
 * RTk = RBk + length - 1. A buffer word v is v * 8 in Q15 (rv_dec), so mulq15(v * 8, k) = (v * k) >> 12 exactly,
 * one 16 x 16 multiply. */
enum { RL0 = 113, RL1 = 162, RL2 = 241, RL3 = 399, RL4 = 1653, RL5 = 2038, RL6 = 3411, RL7 = 1913, RL8 = 1663,
       RB0 = 0, RB1 = RB0 + RL0 + 1, RB2 = RB1 + RL1 + 1, RB3 = RB2 + RL2 + 1, RB4 = RB3 + RL3 + 1, RB5 = RB4 + RL4 + 1,
       RB6 = RB5 + RL5 + 1, RB7 = RB6 + RL6 + 1, RB8 = RB7 + RL7 + 1, RB9 = RB8 + RL8 + 1,
       RT0 = RB0 + RL0 - 1, RT1 = RB1 + RL1 - 1, RT2 = RB2 + RL2 - 1, RT3 = RB3 + RL3 - 1, RT4 = RB4 + RL4 - 1,
       RT5 = RB5 + RL5 - 1, RT6 = RB6 + RL6 - 1, RT7 = RB7 + RL7 - 1, RT8 = RB8 + RL8 - 1 };
typedef char rv_layout_ok[RB1 == 114 && RB5 == 2573 && RB9 == 11602 && RT0 == 112 && RT8 == 11600 ? 1 : -1];
#define RW(o) rb[(wp + (o)) & 16383]
#define VK(v, k) (((int32_t)(v) * (k)) >> 12)                       /* mulq15(rv_dec(v), k), |k| < 2^15 */
static inline int32_t rv_interp_at(const int16_t *rb, int32_t wp, int32_t base, int32_t off_q16)
{
    const int32_t k = base + (off_q16 >> 16), f = off_q16 & 65535;
    const int32_t a = rv_dec(RW(k)), d = rv_dec(RW(k + 1)) - a;
    return a + (((d * (f >> 8)) + ((d * (f & 255)) >> 8)) >> 8);
}
static void reverb(clouds_t *c, int32_t *io, int n, int32_t amount, int32_t time, int32_t lp)
{
    const int32_t kap = 22938, gain = 6554;                               /* diffusion 0.7, input 0.2 */
    int16_t *const rb = c->rev_buf;
    int32_t wp = c->rev_wp, lp1 = c->rev_lp1, lp2 = c->rev_lp2, l0 = c->rev_lfo[0], l1 = c->rev_lfo[1];
    for (int t = 0; t < n; t++) {
        if (--wp < 0) wp += 16384;
        if ((wp & 31) == 0) {                                               /* LFOs: CosineOscillator::Next */
            for (int k = 0; k < 2; k++) {
                int32_t y = c->lfo_y0[k];
                c->lfo_y0[k] = (int32_t)(((int64_t)c->lfo_iir[k] * y) >> 29) - c->lfo_y1[k];
                c->lfo_y1[k] = y;
                c->rev_lfo[k] = (y + (1 << 28)) >> 14;                     /* temp + 0.5, Q29 -> Q15 */
            }
            l0 = c->rev_lfo[0]; l1 = c->rev_lfo[1];
        }
        int32_t acc, prev, apout, wet;
        int16_t v;
        /* smear AP1 inside the loop */
        acc = rv_interp_at(rb, wp, RB0, (10 << 16) + 120 * l0);
        RW(RB0 + 100) = rv_enc(acc);
        acc = mulq15(2 * io[t], gain);                                     /* Read(l + r, gain) */
        v = RW(RT0); prev = rv_dec(v); acc += VK(v, kap); RW(RB0) = rv_enc(acc); acc = mulq15(acc, -kap) + prev;
        v = RW(RT1); prev = rv_dec(v); acc += VK(v, kap); RW(RB1) = rv_enc(acc); acc = mulq15(acc, -kap) + prev;
        v = RW(RT2); prev = rv_dec(v); acc += VK(v, kap); RW(RB2) = rv_enc(acc); acc = mulq15(acc, -kap) + prev;
        v = RW(RT3); prev = rv_dec(v); acc += VK(v, kap); RW(RB3) = rv_enc(acc); acc = mulq15(acc, -kap) + prev;
        apout = acc;
        /* left branch */
        acc = apout + mulq15(rv_interp_at(rb, wp, RB9, (4680 << 16) + 200 * l1), time);
        lp1 += mulq15(lp, acc - lp1); acc = lp1;
        v = RW(RT4); prev = rv_dec(v); acc += VK(v, -kap); RW(RB4) = rv_enc(acc); acc = mulq15(acc, kap) + prev;
        v = RW(RT5); prev = rv_dec(v); acc += VK(v, kap);  RW(RB5) = rv_enc(acc); acc = mulq15(acc, -kap) + prev;
        RW(RB6) = rv_enc(acc); acc *= 2;                                    /* Write(del1, 2.0) */
        wet = acc;
        io[t] += mulq15(wet - io[t], amount);
        /* right branch (feeds del2, output unused in mono) */
        acc = apout + VK(RW(RT6), time);
        lp2 += mulq15(lp, acc - lp2); acc = lp2;
        v = RW(RT7); prev = rv_dec(v); acc += VK(v, kap);  RW(RB7) = rv_enc(acc); acc = mulq15(acc, -kap) + prev;
        v = RW(RT8); prev = rv_dec(v); acc += VK(v, -kap); RW(RB8) = rv_enc(acc); acc = mulq15(acc, kap) + prev;
        RW(RB9) = rv_enc(acc);
    }
    c->rev_wp = wp; c->rev_lp1 = lp1; c->rev_lp2 = lp2;
}

#ifdef CLOUDS_QUARTER_REVERB
/* OP-1 CPU (hundekraft, 2026-10-16): the same reverb at a quarter of the rate (CLOUDS_SR / 4): four input samples
 * averaged in, the wet signal interpolated back. Delay lengths and the LFO-swept offsets / 4 (same times; del2 a
 * little shorter so all lines fit 4096 words), the loop low-pass set for the same cutoff (1 - (1 - lp)^4), diffusion
 * and decay per loop unchanged. The 4096-word line is written twice in rev_buf (i and i + 4096), so reads need no
 * mask; storage keeps the 12-bit format (x / 8). */
enum { QB0 = 0, QB1 = 29, QB2 = 71, QB3 = 132, QB4 = 233, QB5 = 647, QB6 = 1158, QB7 = 2012, QB8 = 2491, QB9 = 2908,
       QT0 = 27, QT1 = 69, QT2 = 130, QT3 = 231, QT4 = 645, QT5 = 1156, QT6 = 2010, QT7 = 2489, QT8 = 2906 };
#define QN 4096
#define QRD(o) q[o]
#define QWR(o, x) do { const int32_t i_ = (wp + (o)) & (QN - 1); const int16_t v_ = rv_enc(x); rb[i_] = v_; rb[i_ + QN] = v_; } while (0)
/* mulq15(a, b) for b within +-65536: the split without the operand swap (a branch per call) */
#define MQ(a, b) (((a) >> 15) * (b) + ((((a) & 32767) * (b)) >> 15))
static inline int32_t qinterp(const int16_t *q, int32_t base, int32_t off_q16)
{
    const int16_t *r = q + base + (off_q16 >> 16);
    const int32_t f = off_q16 & 65535, a = rv_dec(r[0]), d = rv_dec(r[1]) - a;
    return a + (((d * (f >> 8)) + ((d * (f & 255)) >> 8)) >> 8);
}
static void __attribute__((noinline)) reverb_quarter(clouds_t *c, int32_t *io, int n, int32_t amount, int32_t time, int32_t lp)
{
    const int32_t kap = 22938, gain = 6554;                               /* diffusion 0.7, input 0.2 */
    const int32_t q1 = 32768 - lp, q2 = mul16(q1, q1), lp4 = 32768 - mul16(q2, q2);   /* 1 - (1 - lp)^4 */
    int16_t *const rb = c->rev_buf;
    int32_t wp = c->rev_wp & (QN - 1), lp1 = c->rev_lp1, lp2 = c->rev_lp2, l0 = c->rev_lfo[0], l1 = c->rev_lfo[1], wo = c->rev_wo;
#ifdef CL_ASM_REVERB
    if (lp4 <= 32767 && time <= 32767 && amount >= 0 && amount <= 32767 && n <= CLOUDS_MAX_BLOCK) {
        /* clouds_dsp.S: the passes between LFO steps, line by line (the same samples and buffer) */
        cl_rev_t a = { rb, 0, 0, io, 0, 0, 0, 0, lp1, lp2, wo, lp4, time, amount };
        const int iters = n >> 2;
        for (int it = 0; it < iters;) {
            const int32_t w1 = (wp - 1) & (QN - 1);
            if ((w1 & 31) == 0) {                                           /* LFOs: CosineOscillator::Next */
                for (int k = 0; k < 2; k++) {
                    int32_t y = c->lfo_y0[k];
                    c->lfo_y0[k] = (int32_t)(((int64_t)c->lfo_iir[k] * y) >> 29) - c->lfo_y1[k];
                    c->lfo_y1[k] = y;
                    c->rev_lfo[k] = (y + (1 << 28)) >> 14;
                }
                l0 = c->rev_lfo[0]; l1 = c->rev_lfo[1];
            }
            int seg = (w1 & 31) ? (int)(w1 & 31) : 32;                       /* passes until the next LFO step */
            if (seg > iters - it) seg = iters - it;
            const int32_t o0 = (5 << 15) + 30 * l0, o9 = (1159 << 16) + 50 * l1;
            a.wp0 = w1; a.cnt = seg; a.io = io + 4 * it;
            a.i0 = QB0 + (o0 >> 16); a.f0 = o0 & 65535; a.i9 = QB9 + (o9 >> 16); a.f9 = o9 & 65535;
            cl_reverb(&a);
            wp = (w1 - (seg - 1)) & (QN - 1);
            it += seg;
        }
        c->rev_wp = wp; c->rev_lp1 = a.lp1; c->rev_lp2 = a.lp2; c->rev_wo = a.wo;
        return;
    }
#endif
    for (int t = 0; t + 3 < n; t += 4) {
        if (--wp < 0) wp += QN;
        if ((wp & 31) == 0) {                                               /* LFOs: CosineOscillator::Next */
            for (int k = 0; k < 2; k++) {
                int32_t y = c->lfo_y0[k];
                c->lfo_y0[k] = (int32_t)(((int64_t)c->lfo_iir[k] * y) >> 29) - c->lfo_y1[k];
                c->lfo_y1[k] = y;
                c->rev_lfo[k] = (y + (1 << 28)) >> 14;
            }
            l0 = c->rev_lfo[0]; l1 = c->rev_lfo[1];
        }
        const int16_t *const q = rb + wp;
        int32_t acc, prev, apout, wet;
        int16_t v;
        acc = qinterp(q, QB0, (5 << 15) + 30 * l0);                           /* ap1 smear: 2.5 + 15 lfo1 */
        QWR(QB0 + 25, acc);
        acc = MQ((io[t] + io[t + 1] + io[t + 2] + io[t + 3]) >> 1, gain);     /* Read(l + r): 2 x the mean */
        v = QRD(QT0); prev = rv_dec(v); acc += VK(v, kap); QWR(QB0, acc); acc = MQ(acc, -kap) + prev;
        v = QRD(QT1); prev = rv_dec(v); acc += VK(v, kap); QWR(QB1, acc); acc = MQ(acc, -kap) + prev;
        v = QRD(QT2); prev = rv_dec(v); acc += VK(v, kap); QWR(QB2, acc); acc = MQ(acc, -kap) + prev;
        v = QRD(QT3); prev = rv_dec(v); acc += VK(v, kap); QWR(QB3, acc); acc = MQ(acc, -kap) + prev;
        apout = acc;
        acc = apout + MQ(qinterp(q, QB9, (1159 << 16) + 50 * l1), time);       /* del2: 1159 + 25 lfo2 */
        lp1 += MQ(acc - lp1, lp4); acc = lp1;
        v = QRD(QT4); prev = rv_dec(v); acc += VK(v, -kap); QWR(QB4, acc); acc = MQ(acc, kap) + prev;
        v = QRD(QT5); prev = rv_dec(v); acc += VK(v, kap);  QWR(QB5, acc); acc = MQ(acc, -kap) + prev;
        QWR(QB6, acc); acc *= 2;                                            /* Write(del1, 2.0) */
        wet = acc;
        acc = apout + VK(QRD(QT6), time);
        lp2 += MQ(acc - lp2, lp4); acc = lp2;
        v = QRD(QT7); prev = rv_dec(v); acc += VK(v, kap);  QWR(QB7, acc); acc = MQ(acc, -kap) + prev;
        v = QRD(QT8); prev = rv_dec(v); acc += VK(v, -kap); QWR(QB8, acc); acc = MQ(acc, kap) + prev;
        QWR(QB9, acc);
        const int32_t dw = (wet - wo) >> 2;                                  /* back to the full rate: linear */
        io[t] += MQ(wo + dw - io[t], amount);
        io[t + 1] += MQ(wo + 2 * dw - io[t + 1], amount);
        io[t + 2] += MQ(wet - dw - io[t + 2], amount);
        io[t + 3] += MQ(wet - io[t + 3], amount);
        wo = wet;
    }
    c->rev_wp = wp; c->rev_lp1 = lp1; c->rev_lp2 = lp2; c->rev_wo = wo;
}
#endif

/* ---------------- GranularProcessor ---------------- */
void clouds_init(clouds_t *c, void *mem, int mode)
{
    uint8_t *m = (uint8_t *)mem;
    /* init runs in the audio callback: 32-bit clears (the per-byte / per-halfword loops were ~86k packets) */
    _Static_assert(sizeof(*c) % 4 == 0 && CLOUDS_BUFFER_BYTES % 4 == 0, "clouds clear sizes");
    for (size_t i = 0; i < sizeof(*c) / 4; i++) ((uint32_t *)(void *)c)[i] = 0;
    c->mode = c->prev_mode = mode;
    c->s16 = (int16_t *)m;
    c->size = CLOUDS_BUFFER_BYTES / 2 - INTERP_TAIL;
#ifndef FX_SPREAD_INIT                                  /* else the wrapper clears the buffers per block (fx_spread.h) */
    for (int i = 0; i < CLOUDS_BUFFER_BYTES / 4; i++) ((uint32_t *)(void *)m)[i] = 0;
#endif
    m += CLOUDS_BUFFER_BYTES;
    c->diff_buf = (int32_t *)m; m += 2048 * 4;
    c->rev_buf = (int16_t *)m;  m += 16384 * 2;
    c->ps_buf = (int16_t *)m;
#ifndef FX_SPREAD_INIT
    {   /* diff_buf (2048 words), rev_buf (16384 halfwords), ps_buf (4096 halfwords): contiguous */
        uint32_t *z = (uint32_t *)(void *)c->diff_buf;
        for (int i = 0; i < 2048 + 8192 + 2048; i++) z[i] = 0;
    }
#endif
    /* reverb LFOs: stmlib CosineOscillator::InitApproximate(f * 32), f = 0.5 Hz, 0.3 Hz (Q29) */
    for (int k = 0; k < 2; k++) {
#ifdef CLOUDS_QUARTER_REVERB
        int64_t f = ((int64_t)(k ? 3 : 5) * 32 << 29) / (10LL * (CLOUDS_SR / 4));  /* the reverb's rate */
#else
        int64_t f = ((int64_t)(k ? 3 : 5) * 32 << 29) / (10LL * CLOUDS_SR);        /* frequency * 32 / SR */
#endif
        int64_t fr = (1LL << 27) - f;                                            /* 0.25 - f (f < 0.25) */
        c->lfo_iir[k] = (int32_t)((16 * fr * ((1LL << 29) - 2 * fr)) >> 29);
        c->lfo_y1[k] = c->lfo_iir[k] / 4;                                        /* initial amplitude */
        c->lfo_y0[k] = 1 << 28;                                                  /* 0.5 */
        c->rev_lfo[k] = (c->lfo_y1[k] + (1 << 28)) >> 14;                       /* value() before Next */
    }
    c->hint_q8 = 1024 << 8;
    c->gain_norm_q15 = 32767;
    c->ps_size_q16 = 2047 << 16;
    c->rng = 0x21;                                                         /* stmlib Random seed */
    svf_set(&c->fb_filter, 0, 1 << 24);
    c->lp_filter = c->hp_filter = c->fb_filter;
}

#ifdef CLOUDS_BLOCK_MIX
static void __attribute__((noinline, cold)) xf_setup(clouds_t *c, int32_t dw)
{
    /* both ends x sqrt 2 on the equal-power curves (the old output stage halved the sum, so the old gains were 1 / 2.83 of
     * these): dry is unity at mix 0 and the wet post gain 1.2 x sqrt 2 puts full wet near FX off; the dry / wet balance
     * across MIX is as it was. The sum goes to the soft limiter as it is (unity for small signals, ceiling about 1.0). */
    c->xf_fi = mulq15(interp_q15(cl_lut_xfade_in, dw, 4), 55609);
    const int32_t fo = mulq15(interp_q15(cl_lut_xfade_out, dw, 4), 46341);
    c->xf_fo = fo > 32767 ? 32767 : fo;
    c->xf_key = dw;
    c->xf_ok = 1;
}
#endif

void clouds_process(clouds_t *c, const clouds_params_t *p, const int16_t *input, int16_t *output, int n)
{
    int32_t in[CLOUDS_MAX_BLOCK], out[CLOUDS_MAX_BLOCK];
    if (n > CLOUDS_MAX_BLOCK) n = CLOUDS_MAX_BLOCK;

    /* feedback with high-pass (freeze_lp: ONE_POLE 0.0005 per block) */
    c->freeze_lp_q30 += mulq15((p->freeze ? (1 << 30) : 0) - c->freeze_lp_q30, 16777) >> 10;   /* = the 64-bit (d * 16777) >> 25 */
#ifdef CLOUDS_NO_FEEDBACK
    /* clouds.c fixes FEEDBACK at 0: the feedback filter, the fed-back mix and the feedback terms below are all 0 there */
    const int32_t fbk = 0;
    int32_t fb_gain = 0;
#else
    int32_t fbk = p->feedback;
    int64_t cutoff_hz_q15 = 20LL * 32768 + 100LL * mulq15(fbk, fbk);              /* Hz, Q15 */
#ifdef CLOUDS_SKIP_IDLE
    if (fbk)                                                                       /* the filter only runs with feedback */
#endif
    svf_set(&c->fb_filter, (int32_t)((cutoff_hz_q15 << 15) / CLOUDS_SR), 1 << 24);
#ifdef CLOUDS_SKIP_IDLE
    if (fbk)
#endif
    for (int i = 0; i < n; i++) c->fb[i] = svf_hp(&c->fb_filter, c->fb[i], 0);
    int32_t fb_gain = mulq15(fbk, 32768 - (c->freeze_lp_q30 >> 15));
#endif
#ifdef CL_ASM_REC
    if (!fb_gain && !p->freeze && !c->crossfade && c->head >= INTERP_TAIL && c->head < c->size - n && n >= 1) {
        cl_rec(c->s16 + c->head, input, n);              /* clouds_dsp.S: buf_write_fade's plain write from input */
        c->head += n;
    } else
#endif
    {
    for (int i = 0; i < n; i++) in[i] = input[i];
#ifndef CLOUDS_NO_FEEDBACK
    if (fb_gain)
        for (int i = 0; i < n; i++) {
            int32_t x = mulq15(mulq15(fb_gain, 45875), c->fb[i]) + in[i];          /* 1.4 */
            in[i] += mulq15(fb_gain, soft_limit(x) - in[i]);
        }
#endif

    /* recording + playback */
    buf_write_fade(c, in, n, !p->freeze);
    }
#ifdef CLOUDS_GRANULAR_ONLY                             /* the wrapper inits CLOUDS_GRANULAR only (clouds.c) */
    play_granular(c, p, out, n);
    DUMP(0, out, n);
    int32_t diffusion = p->texture > 24576 ? (p->texture - 24576) * 4 : 0;
#ifdef CLOUDS_SKIP_IDLE
    if (diffusion)
#endif
    diffuser(c, out, n, diffusion);
#else
    if (c->mode == CLOUDS_GRANULAR) play_granular(c, p, out, n);
    else play_looping(c, p, out, n);

    DUMP(0, out, n);
    /* diffusion, pitch shifting, filters */
    int32_t diffusion = c->mode == CLOUDS_GRANULAR ? (p->texture > 24576 ? (p->texture - 24576) * 4 : 0) : p->density;
#ifdef CLOUDS_SKIP_IDLE
    if (diffusion)
#endif
    diffuser(c, out, n, diffusion);
    if (c->mode == CLOUDS_LOOPING) {
        if (!p->freeze) pitch_shifter(c, out, n, semitones_to_ratio_q30(p->pitch), p->size);
        DUMP(1, out, n);
        int32_t tex = p->texture;
        int32_t lp_st = tex < 16384 ? (int32_t)(((int64_t)(tex - 16384) * 216 * 256) >> 15) : 0;   /* semitones*256 */
        int32_t hp_st = (int32_t)(((int64_t)(tex < 16384 ? -16384 : tex - 32768) * 216 * 256) >> 15);
        /* lp_cutoff = 0.5 * ratio, hp_cutoff = 0.25 * ratio, Q30 (ratio Q16), clamped to 0.499 */
        int64_t lpc = (int64_t)semitones_to_ratio(lp_st) << 13, hpc = (int64_t)semitones_to_ratio(hp_st) << 12;
        if (lpc > 535797310) lpc = 535797310;
        if (hpc > 535797310) hpc = 535797310;
        /* lpq = 1 + 3 (1 - fb) (0.5 - lp_cutoff), Q24; r = 1 / lpq */
        int64_t lpq_q24 = (1LL << 24) + ((3LL * (32768 - fbk) * (((1LL << 29) - lpc) >> 15)) >> 6);
        svf_set(&c->lp_filter, (int32_t)lpc, (int32_t)((1LL << 48) / lpq_q24));
        svf_set(&c->hp_filter, (int32_t)hpc, 1 << 24);
        for (int i = 0; i < n; i++) {
            int32_t lp;
            svf_hp(&c->lp_filter, out[i], &lp);
            out[i] = svf_hp(&c->hp_filter, lp, 0);
        }
    }
#endif
    DUMP(2, out, n);
#ifndef CLOUDS_NO_FEEDBACK
    for (int i = 0; i < n; i++) c->fb[i] = out[i];                                 /* fed back, no reverb */
#endif

    /* reverb */
#ifdef CLOUDS_NO_FEEDBACK
    int32_t amt = mulq15(p->reverb, 31130);                             /* fbk 0: the freeze term is mulq15(0, frz) = 0 */
#else
    int32_t frz = c->freeze_lp_q30 >> 15;
    int32_t amt = mulq15(p->reverb, 31130) + mulq15(mulq15(fbk, 65536 - fbk), frz);  /* 0.95 r + fb (2 - fb) frz */
#endif
    if (amt > 32767) amt = 32767;
    if (amt < 0) amt = 0;
#ifdef CLOUDS_SKIP_IDLE
    if (amt)
#endif
#ifdef CLOUDS_QUARTER_REVERB
    reverb_quarter(c, out, n, mulq15(amt, 17695), 11469 + mulq15(amt, 20644), 19661 + mulq15(fbk, 12124));
#else
    reverb(c, out, n, mulq15(amt, 17695), 11469 + mulq15(amt, 20644), 19661 + mulq15(fbk, 12124));
#endif

    /* dry / wet (ParameterInterpolator) */
#ifdef CLOUDS_BLOCK_MIX
    /* OP-1 CPU: the crossfade curves read at the block's ends and ramped (the original ramps dry/wet linearly over
     * the block and reads the curves per sample; over 64 samples the curves are near linear) */
    {
        /* the curves at the last dry_wet value, kept (xf_*): the previous block's end is this block's start */
        if (!c->xf_ok || c->xf_key != c->dry_wet_q15) xf_setup(c, c->dry_wet_q15);
        const int32_t fi0 = c->xf_fi, fo0 = c->xf_fo;
        if (c->xf_key != p->dry_wet) xf_setup(c, p->dry_wet);
        const int32_t fi1 = c->xf_fi, fo1 = c->xf_fo;
        /* n is the FX block (64) on the unit: a constant divisor is a shift sequence, not a library call */
        const int32_t dfi = n == 64 ? (fi1 - fi0) / 64 : (fi1 - fi0) / n, dfo = n == 64 ? (fo1 - fo0) / 64 : (fo1 - fo0) / n;
#ifdef CL_ASM_MIX
        /* clouds_dsp.S: the same loop; fi (0 .. 39322) and fo (0 .. 32767) ramp in 16-bit lanes */
        /* L1 pool (clouds.c): sl_l1 = the soft-limit table's centre (index 2048) with sl_n entries either side, a copy of
         * cl_soft_limit's. The kernel reads sl[floor(x / 128)] and the next one; x is bounded here from the block's peaks
         * (|input * fo >> 15| <= peak, mulq15(w, fi) <= 1.2 |w| + 2 for fi <= 39322), so when the bound stays inside the
         * copy every read is of the copy, the same words as the table's; a louder block reads the table in SDRAM. */
        const int32_t *slp = cl_soft_limit + 2048;
        if (c->sl_l1 && fi0 >= 0 && fi1 >= 0 && fi0 <= 39322 && fi1 <= 39322 && fo0 >= 0 && fo1 >= 0 && fo0 <= 32767 && fo1 <= 32767) {
            int32_t pi = 0, pw = 0;
            for (int i = 0; i < n; i++) {
                const int32_t a = input[i], b = out[i];
                const int32_t ma = a < 0 ? -a : a, mb = b < 0 ? -b : b;
                if (ma > pi) pi = ma;
                if (mb > pw) pw = mb;
            }
            if (pw < (1 << 24) && pi + pw + (pw >> 2) + 4 + 1 <= 128 * (c->sl_n - 1)) slp = c->sl_l1;
        }
        const cl_mix_t a = { slp, (uint32_t)fi0 << 16 | (uint16_t)fo0, (uint32_t)dfi << 16 | (uint16_t)dfo, n };
        cl_mix(output, input, out, &a);
#else
        int32_t fi = fi0, fo = fo0;
        const int32_t *const sl = cl_soft_limit;
        for (int i = 0; i < n; i++) {                                   /* = soft_convert(mul16(in, fo) + mulq15(out, fi)) */
            fi += dfi; fo += dfo;
            const int32_t w = out[i];
            int32_t x = ((input[i] * fo) >> 15) + (w >> 15) * fi + (((w & 32767) * fi) >> 15);
            int32_t y;
            if (x <= -8 * Q15) y = sl[0];
            else if (x >= 8 * Q15 - 1) y = sl[4096];
            else {
                const int32_t u = x + 8 * Q15, k = u >> 7;
                y = sl[k] + (((sl[k + 1] - sl[k]) * (u & 127)) >> 7);
            }
            output[i] = (int16_t)clip16(y);
        }
#endif
    }
#else
    int32_t dw = c->dry_wet_q15, inc = (p->dry_wet - dw) / n;
    for (int i = 0; i < n; i++) {
        dw += inc;
        int32_t fin = interp_q15(cl_lut_xfade_in, dw, 4), fout = mulq15(interp_q15(cl_lut_xfade_out, dw, 4), 46341);
        if (fout > 32767) fout = 32767;                                                   /* dry x sqrt 2: mix 0 is unity */
        int32_t x = mul16(input[i], fout) + mulq15(mulq15(out[i], 55609), fin);        /* post gain 1.2 x sqrt 2 */
        output[i] = soft_convert(x);
    }
#endif
    c->dry_wet_q15 = p->dry_wet;
}
