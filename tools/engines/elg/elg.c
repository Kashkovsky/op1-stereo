/* "elg": a drone synth (the moose). Three saws per voice (root, a detuned root, and a third voice at an
 * interval above), a growl drive and a resonant two-pole low-pass, all slowly moving.
 * blue   (knob 0): pitch: the third voice's interval, in steps: unison, fifth, octave, octave + fifth, two octaves
 * green  (knob 1): detune: beating between the voices, up to about +-20 cents
 * white  (knob 2): timbre: low-pass cutoff (40 Hz .. 6 kHz) and how hard the growl drive is pushed
 * red    (knob 3): movement: an LFO (0.03 .. 2 Hz) sweeping the cutoff (up to +-1.5 octaves) and swelling the
 *                  level, plus a slow pitch drift per voice
 * Follows note velocity. Int-only; per sample: 3 saws, a soft clip, a Chamberlin state-variable filter.
 */
#include "../engine.h"

typedef struct {
    uint32_t ph[3], lfo;
    int32_t low, band;
    int32_t drift, drift_v;   /* pitch drift, Q15 of +-6 cents */
    uint32_t rnd;
    int32_t control[5]; /* previous detune/drift/filter/drive/gain targets */
    int control_ready;
} voice_t;

static voice_t voices[ENGINE_VOICES];
volatile uint32_t elg_blocks;   /* for the screen */
volatile int32_t elg_level, elg_lfo;

/* the third voice's interval, Q12: 1, 3/2, 2, 3, 4 */
static const int32_t ratio[5] = {4096, 6144, 8192, 12288, 16384};

/* 2^(x / 4096), Q12 (4096 .. 4096 * 2^7) for x in 0..32767 */
static int32_t exp2q(int32_t x)
{
    if (x < 0) x = 0;
    const int32_t e = x >> 12, f = x & 4095;
    return (4096 + ((f * (2839 + ((f * 1257) >> 12))) >> 12)) << e;
}

/* Exact replacements for per-sample 64-bit products and a divide: the Blackfin does them in libgcc
   (__muldi3, __divsi3 through a 32-step loop). Bit-identical to the 64-bit / C expressions in their ranges. */

/* (int64_t)u * m >> s for s = 15 or 16, cast to uint32_t; |m| < 2^15 (here |dr| <= 115, 0 <= det <= 392) */
static inline uint32_t mul_u32_s(uint32_t u, int32_t m, int s)
{
    const int32_t hi = (int32_t)(u >> 16) * m, lo = (int32_t)(u & 0xFFFF) * m;
    return (uint32_t)(hi * (1 << (16 - s)) + (lo >> s));
}

/* (int64_t)a * b >> 15 for 0 <= b < 2^15 and |a| < 2^30, in 32 bits: a = ah 2^15 + al */
static inline int32_t mul_q15(int32_t a, int32_t b)
{
    return (a >> 15) * b + (((a & 0x7FFF) * b) >> 15);
}

/* x / 3 (C truncation) for |x| < 2^17; 43691 = ceil(2^17 / 3), split so no product exceeds 32 bits */
static inline int32_t div3(int32_t x)
{
    const uint32_t a = (uint32_t)(x < 0 ? -x : x);
    const int32_t q = (int32_t)(((a >> 8) * 43691u + (((a & 255) * 43691u) >> 8)) >> 9);
    return x < 0 ? -q : q;
}

static inline int32_t sine_lfo(uint32_t ph)   /* parabolic sine, +-32767 */
{
    const int32_t x = (int32_t)(ph >> 16) - 32768;          /* -32768 .. 32767 = -pi .. pi */
    const int32_t ax = x < 0 ? -x : x;
    const int32_t y = (x * (32768 - ax)) >> 13;              /* 4 x (1 - |x|): 0 at 0 and +-pi, peak at +-pi/2 */
    return y > 32767 ? 32767 : y;
}

void engine_note_on(void *self, const int16_t *knobs)
{
    const int vi = ENGINE_VOICE(self);
    voice_t *v = &voices[vi];
    (void)knobs;
    v->control_ready = 0;
    v->rnd = v->rnd * 1664525u + 1013904223u + (uint32_t)vi * 0x9E3779B9u;
    v->ph[0] = 0;
    v->ph[1] = v->rnd;
    v->ph[2] = v->rnd << 7;
    v->lfo = v->rnd << 3;   /* each voice moves on its own */
    v->low = v->band = 0;
}

void engine_note_off(void *self, const int16_t *knobs)
{
    (void)self;
    (void)knobs;
}

/* the knobs as this block hears them (after the slot LFO), for the screen */
volatile int16_t elg_knobs[4];

void engine_render(void *self, int16_t *out, const int16_t *knobs)
{
    for (int i = 0; i < 4; i++) elg_knobs[i] = knobs[i];
    const int vi = ENGINE_VOICE(self);
    voice_t *v = &voices[vi];
    int vel = ENGINE_VELOCITY(vi);
    if (vel < 1 || vel > 127) vel = 100;
    const int32_t k0 = knobs[0] < 0 ? 0 : knobs[0], k1 = knobs[1] < 0 ? 0 : knobs[1];
    const int32_t k2 = knobs[2] < 0 ? 0 : knobs[2], k3 = knobs[3] < 0 ? 0 : knobs[3];

    /* movement: LFO 0.03 .. 2 Hz (per block: 2^32 f 128 / 44100), and a slow random walk on the pitch */
    v->lfo += (uint32_t)((373000 * (int64_t)exp2q((k3 * 24800) >> 15)) >> 12);
    const int32_t lfo = sine_lfo(v->lfo);
    v->rnd = v->rnd * 1664525u + 1013904223u;
    v->drift_v += ((int32_t)(v->rnd >> 20) - 2048) - (v->drift >> 6);
    v->drift_v -= v->drift_v >> 4;
    v->drift += v->drift_v >> 4;
    if (v->drift > 32767) v->drift = 32767;
    if (v->drift < -32767) v->drift = -32767;

    /* pitches: detune up to +-1.2 % (~20 cents), drift up to +-0.35 % (~6 cents) times movement */
    const int32_t det = (k1 * 393) >> 15;                                   /* Q15 fraction */
    const int32_t dr = (int32_t)(((int64_t)v->drift * k3) >> 15) * 115 >> 15;
    int step = (k0 * 5) >> 15;
    if (step > 4) step = 4;

    /* cutoff: 40 Hz .. 6 kHz plus +-1.5 octaves of LFO; f = 2 sin(pi fc / fs), Q15, 187 .. ~27000 */
    int32_t cx = (k2 * 29500) >> 15;
    cx += (int32_t)(((int64_t)lfo * k3) >> 15) * 6144 >> 15;
    int32_t f = (187 * exp2q(cx)) >> 12;
    if (f > 27000) f = 27000;
    if (f < 120) f = 120;
    const int32_t q = 20000;                                                /* damping, mild resonance */
    const int32_t drive = 4096 + ((k2 * 12288) >> 15);                      /* Q12, 1 .. 4 */
    /* level swell: down to 70 % at the LFO's peak, with movement */
    const int32_t swell = 32767 - ((int32_t)((((int64_t)(lfo + 32767) >> 1) * k3) >> 15) * 9830 >> 15);
    const int32_t gain = (int32_t)(((int64_t)swell * ((11000 * vel) >> 7)) >> 15);

    /* Preserve the intentionally stepped interval selector; smooth continuous coefficients. */
    const int32_t target[5] = {det, dr, f, drive, gain};
    int32_t control[5], delta[5];
    for (int j = 0; j < 5; j++) {
        const int32_t previous = v->control_ready ? v->control[j] : target[j];
        control[j] = previous * ENGINE_BLOCK;
        delta[j] = target[j] - previous;
        v->control[j] = target[j];
    }
    v->control_ready = 1;
    uint32_t p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2];
    int32_t low = v->low, band = v->band, peak = 0;
    for (int i = 0; i < ENGINE_BLOCK; i++) {
        const int32_t det = control[0] >> 7, dr = control[1] >> 7, f = control[2] >> 7;
        const int32_t drive = control[3] >> 7, gain = control[4] >> 7;
        const uint32_t inc = ENGINE_PITCH[i];
        const uint32_t base = inc + mul_u32_s(inc, dr, 15);
        p0 += base;
        p1 += base + mul_u32_s(base, det, 15);
        /* base * ratio >> 12: ratio is 2048 * {2, 3, 4, 6, 8}, so base * (ratio >> 11) >> 1, mod 2^32 */
        p2 += ((base >> 1) * (uint32_t)(ratio[step] >> 11) + ((base & 1) * (uint32_t)(ratio[step] >> 11) >> 1))
              - mul_u32_s(base, det, 16);
        int32_t x = div3(((int32_t)(p0 >> 16) - 32768) + ((int32_t)(p1 >> 16) - 32768)
                         + ((int32_t)(p2 >> 16) - 32768));
        /* growl: drive into a soft clip (1.5x - 0.5x^3) */
        x = (x * drive) >> 12;
        if (x > 32767) x = 32767;
        if (x < -32767) x = -32767;
        x = (x * (98304 - ((x * x) >> 15))) >> 16;
        /* Chamberlin state-variable low-pass */
        low += (f * band) >> 15;
        const int32_t high = x - low - ((q * band) >> 15);
        /* at the top cutoff on high notes |high| passes 80000 and f * high (f <= 27000) overflowed 32 bits */
        band += mul_q15(high, f);
        if (band > 65535) band = 65535;
        if (band < -65535) band = -65535;
        const int32_t y = engine_sat16(mul_q15(low, gain));            /* same for low * gain */
        out[i] = (int16_t)y;
        for (int j = 0; j < 5; j++) control[j] += delta[j];
        peak = y > peak ? y : -y > peak ? -y : peak;
    }
    v->ph[0] = p0;
    v->ph[1] = p1;
    v->ph[2] = p2;
    v->low = low;
    v->band = band;
    elg_blocks++;
    elg_level = peak;
    elg_lfo = (int32_t)(((int64_t)lfo * k3) >> 15);
}
