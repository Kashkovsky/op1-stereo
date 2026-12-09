/* Imported 2026-10-27 (upstream commit f0d2216, ota_dsp.c).
 * Copyright (C) 2026 LizardMan. GPL-3.0 (upstream LICENSE); kennel's changes are marked "kennel:" and
 * listed in PROVENANCE.md. */
/* outatime's sound: lab's design, the owner's choice of 2026-10-25, then shaped by the owner on the device ("discard
 * the 88 mph jump zap effect and make that parameter more of a constant time-travel, morph sounding effect"; "the
 * electric sparks effect just sounds as annoying crackle ... it should be just a strong overdrive effect"; "the volume
 * is super inconsistent when changing settings"; time drift for speed, ignition for trail). Plain C, no SDK: the engine
 * (outatime.c) and the host renders (work/outatime) build the same file; every curve a table (make_tables.py: the
 * Blackfin has no floating point), every stage that would change the level matched there by simulation.
 *
 * A voice (88.2 kHz, the engine service's rate): three oscillators, the flux capacitor's arms.
 *   YEAR: their wave, 1955 a triangle (round, an organ's) -> 1985 a saw (the film's own synths) -> 2015 a sine folded
 *     up to 8 times (glassy): 9 waves at the same rms, an arm crossfading the two nearest its year.
 *   SPEED (0-88 mph): the time drift. The three arms sit at different points in time, a third of a cycle apart on one
 *     slow modulator, travelling around the year: at 0 mph all at the year, toward 88 up to 30 years either way and up
 *     to 1.9 Hz, so the voice keeps morphing between the eras.
 *   SPREAD (shift + blue): the outer arms detuned up to 20 cents from the middle one. FLUX (shift + white): the
 *     ensemble, the arms' pitch moved by a three-phase modulator (the old string machines' chorus), up to 22 cents at
 *     0.4-3 Hz.
 *   TRAIL: the ignition. A state-variable lowpass whose cutoff follows the year (900 Hz in 1955 to 14 kHz in 2015) and
 *     TONE (shift + green); each note ignites up to three octaves above it and burns down with 40 ms to 1.4 s, the
 *     resonance rising with TRAIL; the cutoff's loss of level made up, the resonance's gain taken back at the input.
 * The sum (44.1 kHz, the engine's block): POWER, a strong overdrive at 1 to 40 times in one of four shapes, the setting
 *   "overdrive type" (1.1): warm (tanh), hard (a clip), tube (the negative side clipping at 0.6, even harmonics) and
 *   fold (a triangle wavefolder). Its level is matched live, as a compressor would, so no power and full power sound
 *   as loud: two followers (23 ms) of the sum before the drive and of the drive's output, and a make-up gain from
 *   their ratio a block (1/64 to 2, eased over the block, resting at 1 / the drive in silence), so any power, shape,
 *   note or chord keeps the level the voices came in with. Then a DC blocker (10 Hz) and a lowpass at 7 kHz for the
 *   fizz, both inside the match; after it 4 dB more and a soft limiter easing anything above 0.7 of full scale into
 *   it. */
#include "ota_dsp.h"
#include "ota_tables.h"

#define SPREAD_MAX      195113             /* Q24: 20 cents, 2^(20/1200) - 1 */
#define THIRD           0x55555555u        /* a third of a cycle */
/* kennel: ota_block runs on the voices' sum as upstream's does, once a block from the core's voice-sum block (outatime.c,
 * 2026-11-11): 64 samples at 44.1 kHz with upstream's own constants. Until then it ran per voice at 88.2 kHz (OTA_FX_N
 * 128, its poles moved to that rate: FIZZ 13810, FOLLOW 11, DC_LEAK 24); that branch is kept for reference. */
#define OTA_FX_N        64
#define OTA_FX_LOG2     6
#define OTA_VOICE_N     128                /* kennel: a voice block, 88.2 kHz */
#if OTA_FX_N == 64
#define FIZZ            21800              /* Q15: 1 - exp(-2 pi 7000 / 44100) */
#else
#define FIZZ            13810              /* kennel: 21800's pole at 88.2 kHz */
#endif
#define IGNITE          192                /* the ignition's top: three octaves of the filter's index (64 an octave) */
#define FMAX            448                /* the filter's index: 100 Hz .. 12.8 kHz (14 kHz at most) */
#define BAND_MAX        65536              /* its band state kept inside +-2: the products stay in 32 bits */

static const short *bank = &WAVES_BANK[0][0];   /* the era waves: in the L1 pool while ota_place has it */
static const unsigned short *tanh_t = TANH;     /* the overdrive's tanh table (SDRAM; L1 holds the kernel's pairs) */

static short scratch_sdram[128];
static short *scratch = scratch_sdram;     /* the arms' sum, a voice block, fully rewritten before it is read */

/* kennel: the Blackfin kernel (ota_kern.S, ota_voice_block below; OTA_C_LOOP builds the C loops instead). Its parameter
 * block, read by offset there: keep the two in step. The constants come first, in reach of the parallel loads. */
#if defined(__bfin__) && !defined(OTA_C_LOOP)
#define OTA_KERN 1
struct ota_kp {
    int lim[2];                /*  0: the filter's clamps, 65536 and -65536 */
    int df;                    /*  8: drive | the fizz's 2 x 13810 << 16 */
    int amax;                  /* 12: 0x3FFFF, the tanh's last index and step */
    int zero;                  /* 16: a zero word, the first arm's sum */
    int *sum;                  /* 20: the arms' sum, 128 words, sum[-1] a pad word the lagging stores start in */
    short *out;                /* 24 */
    struct ota_voice *v;       /* 28 */
    struct ota_fx *fx;         /* 32 */
    const short *wa[3];        /* 36: each arm's wave a; b, the next row, is 512 bytes on */
    unsigned st[3];            /* 48: each arm's phase step */
    unsigned ww[3];            /* 60: (32768 - w) | w << 16, the crossfade */
    unsigned fd;               /* 72: f | damp << 16 */
    unsigned ogv;              /* 76: out_gain | velocity << 16 (32768: none) */
    const unsigned *tp;        /* 80: the tanh pairs, TANH[i] << 16 | (TANH[i + 1] - TANH[i]) */
    int ramp;                  /* 84: g0 << 7, the make-up gain's ramp */
    int gd;                    /* 88: g1 - g0 */
    int ok;                    /* 92: OUT_GAIN | KNEE << 16 */
};
_Static_assert(__builtin_offsetof(struct ota_kp, sum) == 20 && __builtin_offsetof(struct ota_kp, wa) == 36
               && __builtin_offsetof(struct ota_kp, fd) == 72 && __builtin_offsetof(struct ota_kp, ok) == 92
               && sizeof(struct ota_kp) == 96, "ota_kern.S reads ota_kp by these offsets");
_Static_assert(__builtin_offsetof(struct ota_voice, low) == 24 && __builtin_offsetof(struct ota_voice, band) == 28
               && __builtin_offsetof(struct ota_fx, in) == 4 && __builtin_offsetof(struct ota_fx, lp) == 24,
               "ota_kern.S reads the voice and its sum's state by these offsets");
void ota_kern(struct ota_kp *k);
static unsigned tp_sdram[512];
static int tp_made;
static int ksum_sdram[1 + 128];
static struct ota_kp kp_sdram;
static const unsigned *tpairs = tp_sdram;
static int *ksum = ksum_sdram + 1;
static struct ota_kp *kp = &kp_sdram;
static void make_pairs(unsigned *t)
{
    for (int i = 0; i < 512; ++i)
        t[i] = (unsigned)TANH[i] << 16 | (unsigned)(TANH[i + 1] - TANH[i]);
}
static void kp_init(struct ota_kp *k, int *sum, const unsigned *tp);   /* the fixed words (below) */
#endif

/* L1 pool (outatime.c claims OP1_L1_SYNTH every render and note_on call; l1 is after the voices' state lease there):
 * the layout from l1, all 32-byte aligned:
 *   0  WAVES_BANK 4,608 B    4,608  the tanh pairs 2,048 B    6,656  the arms' sum 544 B (a pad word, 128 words)
 *   7,200  the kernel's parameter block 96 B    = 7,296 B (OTA_L1_BYTES)
 * l1 is the partition (fresh: the tables are copied in first), or 0 for the SDRAM copies. Same values either way.
 * The C loops read TANH in SDRAM and their sum (shorts) from the same scratch. */
void ota_place(short *l1, int fresh)
{
    if (!l1) {
        bank = &WAVES_BANK[0][0];
        scratch = scratch_sdram;
#ifdef OTA_KERN
        if (!tp_made) {
            make_pairs(tp_sdram);
            kp_init(&kp_sdram, ksum_sdram + 1, tp_sdram);
            tp_made = 1;
        }
        tpairs = tp_sdram;
        ksum = ksum_sdram + 1;
        kp = &kp_sdram;
#endif
        return;
    }
    short *const lb = l1, *const ls = l1 + 3328 + 2;
    if (fresh) {
        const short *const from = &WAVES_BANK[0][0];
        for (int i = 0; i < OTA_WAVES * OTA_WLEN; ++i)
            lb[i] = from[i];
#ifdef OTA_KERN
        make_pairs((unsigned *)(void *)(l1 + 2304));
        kp_init((struct ota_kp *)(void *)(l1 + 3600), (int *)(void *)(l1 + 3328) + 1, (const unsigned *)(void *)(l1 + 2304));
#endif
    }
    bank = lb;
    scratch = ls;
#ifdef OTA_KERN
    tpairs = (const unsigned *)(void *)(l1 + 2304);
    ksum = (int *)(void *)(l1 + 3328) + 1;
    kp = (struct ota_kp *)(void *)(l1 + 3600);
#endif
}

static int clamp_knob(int v)
{
    return v < 0 ? 0 : v > 32767 ? 32767 : v;
}

static int knob_u(const unsigned *t, int v)
{
    v = clamp_knob(v);
    const int i = v >> 7, f = v & 127;
    return (int)t[i] + ((((int)t[i + 1] - (int)t[i]) * f) >> 7);   /* every table's steps x 127 fit 32 bits */
}

static int knob_h(const unsigned short *t, int v)
{
    v = clamp_knob(v);
    const int i = v >> 7, f = v & 127;
    return (int)t[i] + ((((int)t[i + 1] - (int)t[i]) * f) >> 7);
}

static int tanh_q15(int x)
{
    const int neg = x < 0;
    const unsigned a = (unsigned)(neg ? -x : x);
    int y;
    if (a >= 512u * 512u)
        y = 32767;
    else {
        const unsigned i = a >> 9, f = a & 511;
        y = (int)tanh_t[i] + ((((int)tanh_t[i + 1] - (int)tanh_t[i]) * (int)f) >> 9);
    }
    return neg ? -y : y;
}

int ota_year(int knob) { return 1955 + (clamp_knob(knob) * 60 + 16383) / 32767; }
int ota_mph(int knob) { return (clamp_knob(knob) * 88 + 16383) / 32767; }
int ota_gw100(int knob) { return (clamp_knob(knob) * 121 + 16383) / 32767; }

/* Arm k's year as the voice's last render left its time drift (ota_render's own sum, without the era's wave). */
int ota_arm_year(const short *par, unsigned drift, int k)
{
    const int depth = knob_h(DRIFT_DEPTH, clamp_knob(par[OTA_SPEED]));
    return ota_year(clamp_knob(par[OTA_YEAR]) + ((depth * SINE[(drift + (unsigned)k * THIRD) >> 22]) >> 15));
}

void ota_voice_init(struct ota_voice *v)
{
    for (int k = 0; k < 3; ++k)
        v->ph[k] = (unsigned)k * THIRD;    /* the arms apart from the start: no phasey onset */
    v->drift = v->flux = 0;
    v->env = v->low = v->band = 0;
}

void ota_note_on(struct ota_voice *v)
{
    v->env = 32767;                        /* ignited */
}

/* An arm's era: its wave (a row of the bank) and the share of the next, for a year (Q15) */
static void era(int year, const short **a, const short **b, int *w)
{
    year = clamp_knob(year);
    const int pos = year * (OTA_WAVES - 1), i = pos >> 15;
    const int r = i >= OTA_WAVES - 1 ? OTA_WAVES - 2 : i;
    *a = bank + r * OTA_WLEN;
    *b = *a + OTA_WLEN;
    *w = i >= OTA_WAVES - 1 ? 32767 : pos & 32767;
}

void ota_render(struct ota_voice *v, short *out, const short *par, unsigned pitch)
{
    const int year = clamp_knob(par[OTA_YEAR]), speed = clamp_knob(par[OTA_SPEED]), trail = clamp_knob(par[OTA_TRAIL]);
    /* the arms' steps: the note, the spread, the ensemble (32-bit products: libgcc's 64-bit ones cost thousands) */
    const int spread = (clamp_knob(par[OTA_SPREAD]) * (SPREAD_MAX >> 3)) >> 12;   /* Q24 */
    const int fdepth = knob_u(FLUX_DEPTH, par[OTA_FLUX]);                      /* Q24, up to 214,000 */
    unsigned st[3];
    for (int k = 0; k < 3; ++k) {
        const int m = SINE[(v->flux + (unsigned)k * THIRD) >> 22];
        const int d = ((k - 1) * spread + (((fdepth >> 3) * m) >> 12)) >> 8;   /* Q16 over 1 */
        st[k] = pitch + (unsigned)(((int)(pitch >> 12) * d) >> 4);
    }
    v->flux += (unsigned)knob_u(FLUX_STEP, par[OTA_FLUX]);
    /* the time drift: each arm's year, a third of a cycle apart around the knob's */
    const int depth = knob_h(DRIFT_DEPTH, speed);   /* Q15 of the year knob */
    const short *wa[3], *wb[3];
    int ww[3];
    for (int k = 0; k < 3; ++k)
        era(year + ((depth * SINE[(v->drift + (unsigned)k * THIRD) >> 22]) >> 15), &wa[k], &wb[k], &ww[k]);
    v->drift += (unsigned)knob_u(DRIFT_STEP, speed);
    /* the ignition: the cutoff from the year and the tone, up with the burning note; resonance with the trail */
    int ci = 203 + ((year * 256) >> 15) + ((clamp_knob(par[OTA_TONE]) - 16384) >> 7);   /* 900 Hz .. 14 kHz */
    ci = ci < 0 ? 0 : ci > FMAX ? FMAX : ci;
    const int comp = SVF_COMP[ci >> 3];    /* Q12: the static cutoff's level made up */
    int fi = ci + ((((v->env * IGNITE) >> 15) * trail) >> 15);
    fi = fi > FMAX ? FMAX : fi;
    const int f = SVF_F[fi];               /* Q14 */
    const int damp = 23101 - ((trail * 15000) >> 15);   /* Q14: 1.41 (none) .. 0.5 (resonant) */
    const int res_back = 32768 - ((trail * 13107) >> 15);   /* Q15: the resonance's gain taken back */
    const int out_gain = (((comp * 21845) >> 15) * res_back) >> 15;   /* Q12: made up x 4/3 (the quarter) x a half
                                                                        (a saw's peak), the resonance taken back */
    v->env = (v->env * knob_h(BURN, trail)) >> 15;
    /* The arms one pass each, a quarter of each into sum (the sum of three fits a short), then the filter's pass over
     * them into out: one loop doing it all held more values than the Blackfin has registers (93 instructions a sample,
     * 9 of them the stack's); a pass each holds a few. sum is in fast memory (L1) when the engine gave some: out, the
     * engine service's buffer, is written once a sample. */
    short *const sum = scratch;
    for (int k = 0; k < 3; ++k) {
        unsigned p = v->ph[k];
        const unsigned s = st[k];
        const short *const a = wa[k], *const b = wb[k];
        const int w = ww[k];
        for (int i = 0; i < 128; ++i) {
            p += s;
            const unsigned j = p >> 24;
            const int x = (a[j] + (((short)(b[j] - a[j]) * (short)w) >> 15)) >> 1;   /* half-scale waves:
                                                                                 16 x 16, one cycle */
            sum[i] = (short)(k ? sum[i] + x : x);
        }
        v->ph[k] = p;
    }
    int low = v->low, band = v->band;
    for (int i = 0; i < 128; ++i) {
        const int x = sum[i];              /* a quarter of the sum */
        low += (f * band) >> 14;
        low = low > BAND_MAX ? BAND_MAX : low < -BAND_MAX ? -BAND_MAX : low;
        const int high = x - low - ((damp * band) >> 14);
        band += (f * (high >> 2)) >> 12;   /* high up to about 5.6: a quarter of it keeps the product in 32 bits */
        band = band > BAND_MAX ? BAND_MAX : band < -BAND_MAX ? -BAND_MAX : band;
        const int y = (low * out_gain) >> 12;
        out[i] = (short)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
    }
    v->low = low;
    v->band = band;
}

void ota_fx_init(struct ota_fx *f)
{
    f->in = f->out = 0;
    f->gain = 4096;
    f->hp_x = f->hp_y = 0;
    f->lp = 0;
}

/* The drive's shape of v (Q15, up to 40 times full scale) -> Q15 within full scale. */
static int shape(int v, int s)
{
    switch (s) {
    case OTA_HARD:
        return v > 32767 ? 32767 : v < -32767 ? -32767 : v;
    case OTA_TUBE: {                       /* the negative side: tanh(5/3 v) x 0.6, clipping at 0.6 and sooner */
        if (v >= 0)
            return tanh_q15(v);
        const int c = v < -262144 ? -262144 : v;          /* past -8 the tanh is -1 anyway */
        return (tanh_q15(((c >> 3) * 54613) >> 12) * 19661) >> 15;
    }
    case OTA_FOLD: {                       /* a triangle folding back at full scale: itself within it */
        const int m = (v + 32768) & 131071;
        const int y = m < 65536 ? m - 32768 : 98304 - m;
        return y > 32767 ? 32767 : y;
    }
    default:
        return tanh_q15(v);
    }
}

#if OTA_FX_N == 64
#define FOLLOW          10                 /* the followers' time: 1024 samples, 23 ms */
#else
#define FOLLOW          11                 /* kennel: 2048 samples at 88.2 kHz, 23 ms */
#endif
#define SILENT          8388               /* Q23: -60 dB, below it the match rests at its floor */
#define MATCH_MIN       64                 /* the make-up gain's range, Q12: 1/64 .. 2 */
#define MATCH_MAX       8192
/* Q12: a driven wave's lower rms at the same average level, made up at full drive (x 1.21; a fold gets less square:
 * x 1.05), each measured in the host renders (work/outatime/host, the 20_ renders at power 0, 50 and 99). */
static const short SQUARE[OTA_SHAPES] = { 860, 860, 860, 210 };
#if OTA_FX_N == 64
#define DC_LEAK         47                 /* Q15: 2 pi 10 / 44100, the DC blocker's pole 1 - this */
#else
#define DC_LEAK         24                 /* kennel: 47's pole at 88.2 kHz */
#endif
#define OUT_GAIN        7628               /* Q12: +5.4 dB after the match: the engine's level among the others (level
                                              pass 2026-10-29: +1.4 dB, was 6492) */
#define KNEE            22938              /* the soft limiter above 0.7 of full scale: tanh to full scale */
#define KNEE_SCALE      3414               /* Q10: 32768 / (32767 - KNEE), the tanh's argument a step over the knee */

static int limit(int z)                    /* below the knee as it is; above, eased into full scale (never clipped) */
{
    const int a = z < 0 ? -z : z;
    if (a <= KNEE)
        return z;
    const int d = a - KNEE > 0x60000 ? 0x60000 : a - KNEE;   /* tanh's table ends at 8 anyway */
    const int y = KNEE + (((32767 - KNEE) * tanh_q15((d * KNEE_SCALE) >> 10)) >> 15);
    return z < 0 ? -y : y;
}

void ota_block(struct ota_fx *f, short *buf, const short *par)
{
    const int drive = knob_h(DRIVE_GAIN, par[OTA_POWER]);
    const int s = f->shape >= 0 && f->shape < OTA_SHAPES ? f->shape : OTA_WARM;
    int target, g0 = f->gain;
    if (f->in > SILENT) {                  /* the level in over the drive's level out, from the blocks before */
        const int o = f->out >> 8;
        target = ((f->in >> 8) << 12) / (o > 0 ? o : 1);
        target = target > MATCH_MAX ? MATCH_MAX : target;
        target = (target * (4096 + SQUARE[s] * (drive - 256) / drive)) >> 12;
        target = target < MATCH_MIN ? MATCH_MIN : target > MATCH_MAX ? MATCH_MAX : target;
    } else {                               /* silence: rest at 1 / the drive, so a note after it starts soft */
        target = (4096 * 256) / drive;
        target = target < MATCH_MIN ? MATCH_MIN : target;
        g0 = target;
    }
    const int g1 = g0 + (target < g0 ? (target - g0) >> 1 : (target - g0) >> 2);   /* down in 2 blocks, up in 4 */
    for (int i = 0; i < OTA_FX_N; ++i) {      /* kennel: OTA_FX_N (upstream 64) */
        const int x = buf[i];
        f->in += (((x < 0 ? -x : x) << 8) - f->in) >> FOLLOW;
        const int y = shape((x * drive) >> 8, s);
        /* Both steps rounded away from 0, so each always reaches its target and a silence ends at exactly 0. A floor
           left the blocker stuck at a small positive value (and the fizz at a small negative one) for ever after a
           note, which kept the effects after the engine awake (upstream fixed it later too; this is our own fix). */
        const int k = DC_LEAK * f->hp_y;
        const int h = y - f->hp_x + f->hp_y - ((k > 0 ? k + 32767 : k) >> 15);
        f->hp_x = y;
        f->hp_y = h;
        const int d = FIZZ * (h - f->lp);
        f->lp += (d > 0 ? d + 32767 : d) >> 15;  /* the drive's output as heard (the fizz's lowpass in), then matched */
        f->out += (((f->lp < 0 ? -f->lp : f->lp) << 8) - f->out) >> FOLLOW;
        const int z = limit((((f->lp * (g0 + (((g1 - g0) * i) >> OTA_FX_LOG2))) >> 12) * OUT_GAIN) >> 12);
        buf[i] = (short)(z > 32767 ? 32767 : z < -32768 ? -32768 : z);
    }
    f->gain = g1;
}

#ifdef OTA_KERN
static void kp_init(struct ota_kp *k, int *sum, const unsigned *tp)
{
    k->lim[0] = BAND_MAX;
    k->lim[1] = -BAND_MAX;
    k->amax = 512 * 512 - 1;
    k->zero = 0;
    k->sum = sum;
    k->tp = tp;
    k->ok = OUT_GAIN | KNEE << 16;
}

/* kennel: the knobs' values, worked out (out of line) only when a knob word changes: the same expressions as
 * ota_render's. */
static struct {
    int key[4];                            /* par[0..7] as four words; valid once set */
    int set;
    int year, trail, spread, fdepth8, fstep, depth, dstep, ci, damp, out_gain, burn;
} kc;
static void __attribute__((noinline)) knobs(const short *par)
{
    const int year = clamp_knob(par[OTA_YEAR]), speed = clamp_knob(par[OTA_SPEED]), trail = clamp_knob(par[OTA_TRAIL]);
    for (int i = 0; i < 4; ++i)
        kc.key[i] = (int)((unsigned short)par[2 * i] | (unsigned)(unsigned short)par[2 * i + 1] << 16);
    kc.set = 1;
    kc.year = year;
    kc.trail = trail;
    kc.spread = (clamp_knob(par[OTA_SPREAD]) * (SPREAD_MAX >> 3)) >> 12;
    kc.fdepth8 = knob_u(FLUX_DEPTH, par[OTA_FLUX]) >> 3;
    kc.fstep = knob_u(FLUX_STEP, par[OTA_FLUX]);
    kc.depth = knob_h(DRIFT_DEPTH, speed);
    kc.dstep = knob_u(DRIFT_STEP, speed);
    int ci = 203 + ((year * 256) >> 15) + ((clamp_knob(par[OTA_TONE]) - 16384) >> 7);
    ci = ci < 0 ? 0 : ci > FMAX ? FMAX : ci;
    kc.ci = ci;
    const int comp = SVF_COMP[ci >> 3];
    kc.damp = 23101 - ((trail * 15000) >> 15);
    const int res_back = 32768 - ((trail * 13107) >> 15);
    kc.out_gain = (((comp * 21845) >> 15) * res_back) >> 15;
    kc.burn = knob_h(BURN, trail);
}
#endif

/* kennel: a voice's block as outatime.c's render runs it: ota_render and the OS's velocity (vg, op1_voice_vel_gain:
 * 32767 = none), before the sum (upstream's order; the drive is ota_block on the sum). With the kernel (OTA_KERN) the
 * per-block values as ota_render works them out (the knobs' part cached in kc), then ota_kern.S's passes: the arms into
 * the sum, the filter and the velocity in place; the sum is then stored into out. Same samples as the C loops. */
void ota_voice_block(struct ota_voice *v, short *out, const short *par, unsigned pitch, int vg)
{
#ifdef OTA_KERN
    const int *const pw = (const int *)(const void *)par;   /* par word-aligned (outatime.c's is) */
    if (!kc.set || pw[0] != kc.key[0] || pw[1] != kc.key[1] || pw[2] != kc.key[2] || pw[3] != kc.key[3])
        knobs(par);
    struct ota_kp *const k = kp;
    const unsigned flux = v->flux, drift = v->drift;
    for (int i = 0; i < 3; ++i) {
        const int m = SINE[(flux + (unsigned)i * THIRD) >> 22];
        const int d = ((i - 1) * kc.spread + ((kc.fdepth8 * m) >> 12)) >> 8;
        k->st[i] = pitch + (unsigned)(((int)(pitch >> 12) * d) >> 4);
        const short *a, *b;
        int w;
        era(kc.year + ((kc.depth * SINE[(drift + (unsigned)i * THIRD) >> 22]) >> 15), &a, &b, &w);
        k->wa[i] = a;
        k->ww[i] = (unsigned)(32768 - w) | (unsigned)w << 16;
    }
    v->flux = flux + (unsigned)kc.fstep;
    v->drift = drift + (unsigned)kc.dstep;
    int fi = kc.ci + ((((v->env * IGNITE) >> 15) * kc.trail) >> 15);
    fi = fi > FMAX ? FMAX : fi;
    v->env = (v->env * kc.burn) >> 15;
    k->fd = (unsigned)SVF_F[fi] | (unsigned)kc.damp << 16;
    k->ogv = (unsigned)kc.out_gain | (unsigned)(vg < 32767 ? vg : 32768) << 16;
    k->v = v;
    ota_kern(k);
    const int *const sum = k->sum;
    for (int i = 0; i < OTA_VOICE_N; i++)
        out[i] = (short)sum[i];
#else
    ota_render(v, out, par, pitch);
    if (vg < 32767)
        for (int i = 0; i < OTA_VOICE_N; i++)
            out[i] = (short)((out[i] * vg) >> 15);
#endif
}
