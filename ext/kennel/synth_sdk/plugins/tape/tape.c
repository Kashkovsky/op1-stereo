/* "tape" - simple tape delay (custom FX, own screen display/tapeecho.svg: vintage tape echo).
 * Knobs in OP-1 order, matching the screen elements left to right:
 *   knob 0 (blue)  : age       erase head: darker + more saturated repeats (low-pass in the loop)
 *   knob 1 (green) : feedback  record head: 0 .. ~110 % (soft-saturated, self-oscillates safely)
 *   knob 2 (white) : time      play head / tape speed: 30 ms .. 1.45 s, glides like a speed change
 *   knob 3 (red)   : wow & flutter depth, capstan: 0.6 Hz wow up to ~+-1.5 % pitch + 7 Hz flutter up to
 *                    ~+-0.4 % on the read head (squared knob curve: subtle low half, seasick at max)
 * Page 2 (press the encoder; op1r 53, xoza, adapted to kennel's press kinds):
 *   blue  : heads   (word 5, OP1_PRESS_PAGE_STEPS(5): a head a detent) 1 head, 2 (1/2 + 1), 3 (1/3, 2/3 + 1), dotted
 *                    (3/4 + 1), swing (2/3 + 1); the extra play heads have their own tone filter, feedback comes from
 *                    the main (last) head, levels balanced
 *   green : mix     (word 6, OP1_PRESS_PAGE) dry / wet: 50 % = dry full + wet 70 % (the sound before page 2); 0 % dry
 *                    only, 100 % wet only. Word 0 = unset (sounds saved before page 2) = 50 %; the core keeps a turned
 *                    FX page word >= 1
 *   white : sync    (word 7, OP1_PRESS_PAGE_STEPS(10): a division a detent) free, 1/16 .. 1/2 (dotted, triplets) of
 *                    the beat clock; longer than 1.45 s: halved. Free (or no clock yet): the time knob. op1r 53 keeps
 *                    the division's index 1..9 in the word itself; such a word reads as that division here too
 * Saved words 0..4 keep their meaning; words 5..7 = 0 (every sound before page 2) play exactly as before.
 *
 * Reuses the built-in delay's scratch buffer for this FX position (synth/drum): 64 Ki int16
 * samples ring buffer (128 KiB of the 172 KiB area).
 */
#include "op1_plugin.h"

#define RING        65536u              /* samples, power of two */
#define MASK        (RING - 1)
#define DMIN        1323                /* 30 ms  */
#define DMAX        64000               /* 1.45 s */
#define WET         23000               /* wet level Q15 */

#define NPAT  5
#define NSYNC 10
static const int16_t pat_frac[NPAT][2] = { { 0, 0 }, { 2048, 0 }, { 1365, 2731 }, { 3072, 0 }, { 2731, 0 } };   /* extra heads, Q12 of the delay */
static const int32_t pat_gain[NPAT] = { 32768, 24576, 19661, 24576, 24576 };   /* per head, Q15 (1 head: exactly 1) */
static const int16_t sync_beats[NSYNC] = { 0, 1024, 1365, 1536, 2048, 2731, 3072, 4096, 6144, 8192 };   /* Q12 beats */

/* page-2 words -> heads pattern, mix word, sync division (0 free); shared by the DSP and the screen */
static inline int tape_pat(int16_t w5)
{
    int pat = ((w5 < 0 ? 0 : w5) * NPAT) >> 15;
    return pat >= NPAT ? NPAT - 1 : pat;
}
static inline int32_t tape_mix(int16_t w6) { return w6 > 0 ? w6 : 16384; }   /* 0 = unset = 50 % */
static inline int tape_sync(int16_t w7)
{
    if (w7 <= 0) return 0;
    if (w7 < NSYNC) return w7;                                           /* op1r 53's index */
    int sy = (w7 * NSYNC) >> 15;                                         /* kennel's step word */
    return sy >= NSYNC ? NSYNC - 1 : sy;
}

typedef struct {
    uint32_t w;         /* write index */
    uint32_t filled;    /* valid samples written since init (buffer starts with foreign data) */
    int32_t  d;         /* current delay, 22.10 fixed-point samples (smoothed) */
    uint32_t wow, flt;  /* LFO phases */
    int32_t  lp;        /* feedback low-pass state */
    int32_t  lpx[2];    /* extra heads' low-pass states */
    int32_t  rng;
} tape_t;

static tape_t st[4];
static volatile int16_t in_level[3];   /* input peak (hold + decay) per FX position, for the screen LED */
static volatile int16_t fb_level[3];   /* feedback signal peak (hold + decay), record head brightness */
static volatile uint32_t samples[3];   /* samples processed per FX position: audio clock for the screen */

/* sin(ph) = OP1_SINE_TABLE[(ph >> 19) + 4096], read from the table's first quadrant only (entries 0..2048): the
 * table is lrint(32767 sin(2 pi k / 8192)) on the unit, exactly quarter-wave symmetric (s[4096 + k] = -s[k],
 * s[2048 + i] = s[2048 - i]), so this is the same value (as MBIRA's sine()). tab = op1_l1_sine_quarter() (the core's
 * copy of those 2,049 entries in L1) or OP1_SINE_TABLE itself: the same numbers either way */
static inline int32_t sine(const int16_t *tab, uint32_t ph)
{
    const int32_t k = (int32_t)(ph << 1) >> 20;                            /* -2048 .. 2047 around the half-wave's peak */
    const int32_t n = (int32_t)ph >> 31;                                   /* -1: the positive half-wave */
    const int32_t v = tab[__builtin_abs(k)];                               /* ABS: no branch */
    return n - (v ^ n);                                                    /* v when n = -1, else -v (no branch) */
}
/* the sine table for this render: the L1 quarter (kennel cores with the L1 pool) or the firmware's table */
static inline const int16_t *sine_tab(void)
{
#if defined(__bfin__)
    const int16_t *q = op1_l1_sine_quarter();
    if (q) return q;
#endif
    return OP1_SINE_TABLE;
}

static inline int32_t softclip(int32_t x)          /* Q15 in/out, gentle cubic */
{
    if (x > 32767) x = 32767; else if (x < -32767) x = -32767;
    int32_t x3 = (((x * x) >> 15) * x) >> 15;
    return x - ((x3 * 10923) >> 15);                 /* x - x^3/3 */
}

static void tape_init(int pos)
{
    tape_t *t = &st[pos % 3];
    t->w = 0; t->filled = 0; t->lp = 0; t->lpx[0] = t->lpx[1] = 0; t->wow = 0; t->flt = 0x40000000u;
    t->d = -1;                                      /* set from knob on first render */
}

/* an extra play head dx (22.10 samples) behind the write index, interpolated; 0 before the ring holds it */
static inline int32_t xhead(const int16_t *ring, const tape_t *t, int32_t dx)
{
    if (dx < (2 << 10)) dx = 2 << 10;
    uint32_t xi = (uint32_t)dx >> 10, xf = (uint32_t)dx & 0x3ff;
    if (xi + 1 >= t->filled) return 0;
    uint32_t r = (t->w - xi) & MASK;
    int32_t a = ring[r], b = ring[(r - 1) & MASK];
    return a + (((b - a) * (int32_t)xf) >> 10);
}

static void tape_render(int pos, int16_t *buf, const int16_t *p)
{
    tape_t *t = &st[pos % 3];
    int16_t *ring = (int16_t *)op1_fx_scratch(pos);
    if (!ring) return;

    int32_t k0 = op1_fx_param_q15(p, 0), k1 = op1_fx_param_q15(p, 1);   /* raw words -> 0..32767 */
    int32_t k2 = op1_fx_param_q15(p, 2), k3 = op1_fx_param_q15(p, 3);
    int32_t target = DMIN + (int32_t)(((uint32_t)k2 * (DMAX - DMIN)) >> 15);     /* samples */
    int pat = tape_pat(p[5]), sy = tape_sync(p[7]);
    int32_t w6 = tape_mix(p[6]);
    if (sy) {                                                     /* tempo sync: the beat length from the beat clock */
        op1_beat_t c; op1_beat_clock(&c);
        if (c.len >= (256 << 14)) {
            uint32_t bl = (uint32_t)c.len >> 14;                  /* samples a beat (20 BPM: 132300) */
            if (bl > 262143) bl = 262143;                         /* x 8192 stays in 32 bits */
            int32_t tg = (int32_t)((bl * (uint32_t)sync_beats[sy]) >> 12);
            while (tg > DMAX) tg >>= 1;
            while (tg < DMIN) tg <<= 1;
            target = tg;
        }
    }
    int32_t dry = w6 > 16384 ? (32768 - w6) * 2 : 32768, wetg = w6 >= 16384 ? WET : (WET * w6) >> 14;   /* Q15, dry 1.0 exact */
    int32_t hg = pat_gain[pat];
    int32_t f0 = pat_frac[pat][0], f1 = pat_frac[pat][1];
    int32_t l0 = t->lpx[0], l1 = t->lpx[1];
    int32_t fb     = (k1 * 36045) >> 15;                                          /* 0..1.1 Q15 */
    int32_t wowd   = (k3 * k3) >> 15;                                             /* depth, squared */
    int32_t age    = k0;
    int32_t lpk    = 32767 - ((age * 29000) >> 15);                               /* LP coeff */
    int32_t drive  = 32768 + (age << 1);                                          /* 1x..3x */
    if (t->d < 0) t->d = target << 10;
    const int16_t *tab = sine_tab();

    int32_t peak = 0, inpk = 0, fbpk = 0;
    for (int n = 0; n < OP1_FX_BLOCK; n++) {
        /* tape-speed glide towards the target delay */
        t->d += ((target << 10) - t->d) >> 12;

        /* read-head modulation, 22.10 samples: wow 0.6 Hz up to 175 samples (2 pi 0.6 175 / 44100 = 1.5 %),
         * flutter 7 Hz up to 4 samples (0.4 %) */
        t->wow += 58436u;                    /* 0.6 Hz  */
        t->flt += 681788u;                   /* 7 Hz    */
        int32_t mod = (((sine(tab, t->wow) * wowd) >> 15) * 175 >> 5) + (((sine(tab, t->flt) * wowd) >> 15) * 4 >> 5);

        int32_t dd = t->d + mod;
        if (dd < (2 << 10)) dd = 2 << 10;
        uint32_t di = (uint32_t)dd >> 10, fr = (uint32_t)dd & 0x3ff;
        int32_t wet = 0;
        if (di + 1 < t->filled) {
            uint32_t r = (t->w - di) & MASK;
            int32_t a = ring[r], b = ring[(r - 1) & MASK];
            wet = a + (((b - a) * (int32_t)fr) >> 10);
        }

        /* age: low-pass + saturation in the loop */
        t->lp += ((wet - t->lp) * lpk) >> 15;
        int32_t loop = softclip((t->lp * drive) >> 15);
        int32_t heads = t->lp;                                    /* main head + the pattern's extra heads */
        if (f0) {
            heads = (heads * hg) >> 15;
            int32_t dx = ((dd >> 7) * f0) >> 5;                   /* dd * f / 4096 in 32 bits (dd >> 7 < 2^19) */
            l0 += ((xhead(ring, t, dx) - l0) * lpk) >> 15;
            heads += (l0 * hg) >> 15;
            if (f1) {
                dx = ((dd >> 7) * f1) >> 5;
                l1 += ((xhead(ring, t, dx) - l1) * lpk) >> 15;
                heads += (l1 * hg) >> 15;
            }
        }

        int32_t in = buf[n];
        if (in > inpk) inpk = in; else if (-in > inpk) inpk = -in;
        int32_t fbs = (loop * fb) >> 15;
        if (fbs > fbpk) fbpk = fbs; else if (-fbs > fbpk) fbpk = -fbs;
        ring[t->w] = (int16_t)softclip(in + fbs);
        t->w = (t->w + 1) & MASK;
        if (t->filled < RING) t->filled++;

        int32_t o = (dry == 32768 ? in : (in * dry) >> 15) + ((heads * wetg) >> 15);
        o = op1_sat16(o);
        buf[n] = (int16_t)o;
        if (o < 0) o = -o;
        if (o > peak) peak = o;
    }
    t->lpx[0] = l0; t->lpx[1] = l1;
    /* level meter like the built-in FX: peak hold with decay */
    volatile int16_t *m = op1_fx_meter(pos);
    int32_t mv = (*m * 0xfe00) >> 16;
    *m = (int16_t)(peak > mv ? peak : mv);
    int32_t il = (in_level[pos % 3] * 0xfc00) >> 16;
    in_level[pos % 3] = (int16_t)(inpk > il ? inpk : il);
    int32_t fl = (fb_level[pos % 3] * 0xfc00) >> 16;
    fb_level[pos % 3] = (int16_t)(fbpk > fl ? fbpk : fl);
    samples[pos % 3] += OP1_FX_BLOCK;
}

/* kennel's page-2 kinds (op1_plugin.h), not op1r 53's OP1_PRESS_EXTEND: its byte (0x80 | n) is kennel's OP1_FX_STEPS */
const op1_fx_t FX_tape = { tape_init, tape_render,
                           { OP1_PRESS_PAGE_STEPS(NPAT), OP1_PRESS_PAGE, OP1_PRESS_PAGE_STEPS(NSYNC), OP1_PRESS_NONE } };

/* ======================= screen (GUI thread) =======================
 * display/tapeecho.svg (generated by display/gen_tape_svg.py, geometry in tape_geom.h): tape loop over
 * erase / record / play heads and the capstan, then through a serpentine of guide rollers. Each knob sits
 * above the part it controls, in OP-1 knob order (blue age -> erase head, green feedback -> record head,
 * white time -> play head, red wow -> capstan). Drawn here: the heads (erase blue / play white glow with
 * their knob; record red, glowing with the recorded signal = input + feedback), the input LED (filled disc,
 * knob row above the record head) -> summing node -> record head, play head -> feedback amp (green knob)
 * -> summing node, and moving gaps along the tape; spokes rotate.
 * Tape speed is locked to the audio: every frame the tape advances by the samples the DSP processed
 * since the last frame, at the DSP's current (smoothed) delay, so a mark needs exactly the delay time
 * from the record to the play head - independent of the screen frame rate. Stops while the FX is idle. */
#include "tape_geom.h"
#include "op1_synth.h"                                  /* stock font texts (op1_text_*) */

#define GAP_STEP    44                             /* px between moving tape gaps */
static void *spokes[TP_ROLLERS], *pinch, *bars[4], *base2;
static uint8_t *dial_line[3], *dial_fill[3];       /* blue / green / white dial colours (dimmed on page 2) */
static uint32_t tpos;                             /* tape position, Q10 px */
static uint32_t rot;                              /* roller angle, 8192 per turn */
static uint32_t last_samples[3];
static const uint8_t COL_GAP[4]   = { 0x00, 0x00, 0x00, 0xFF };
static const uint8_t COL_ERASE[4] = { 0x4D, 0x9E, 0xFF, 0xFF };   /* blue  = age      */
static const uint8_t COL_REC[4]   = { 0xFF, 0x3A, 0x5D, 0xFF };   /* red: recorded signal */
static const uint8_t COL_PLAY[4]  = { 0xFF, 0xFF, 0xFF, 0xFF };   /* white = time     */
static const uint8_t COL_LED_OFF[4] = { 0x4E, 0x28, 0x32, 0xFF };  /* stock "offred"   */
static const uint8_t COL_LED_ON[4]  = { 0xFF, 0x42, 0x3F, 0xFF };  /* stock "orange"   */

static inline int32_t tsin(int32_t a) { return OP1_SINE_TABLE[a & 8191]; }   /* table[k] = sin(2 pi k/8192) */
static inline int32_t tcos(int32_t a) { return tsin(a + 2048); }

/* page-2 texts (stock font, lowercase): top left the active page-2 value, in the play-head window the division */
static uint32_t tx[2][OP1_TEXT_SIZE / 4];
static char tx_shown[2][16];
static uint8_t tx_made;
static const uint8_t COL_TXT[4] = { 0xAE, 0xB1, 0xDC, 0xFF };
static void txt(void *r, int i, const char *s)
{
    static const int32_t ident[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
    if (!tx_made) {
        op1_text_ctor(tx[0], OP1_Q10(4), 4, 10, COL_TXT);
        op1_text_ctor(tx[1], OP1_Q10(TP_PLAY_X - 8), 14, 10, COL_PLAY);   /* in the sync window */
        tx_made = 1;
    }
    int same = 1;
    for (int j = 0; j < 16; j++) { if (tx_shown[i][j] != s[j]) { same = 0; break; } if (!s[j]) break; }
    if (!same) { op1_text_set(tx[i], s); int j = 0; for (; j < 15 && s[j]; j++) tx_shown[i][j] = s[j]; tx_shown[i][j] = 0; }
    if (s[0]) op1_text_draw(tx[i], r, ident);
}
static const char *const pat_name[NPAT] = { "1 head", "2 heads", "3 heads", "dotted", "swing" };
static const char *const sync_name[NSYNC] = { "free", "1/16", "1/8t", "1/16.", "1/8", "1/4t", "1/8.", "1/4", "1/4.", "1/2" };

static void tape_screen_init(void *scr)
{
    for (int i = 0; i < TP_ROLLERS; i++) {                            /* ids s0 .. s99 */
        char id[4] = { 's', (char)('0' + (i < 10 ? i : i / 10)), (char)(i < 10 ? 0 : '0' + i % 10), 0 };
        spokes[i] = op1_find_node(scr, id);
    }
    pinch = op1_find_node(scr, "pinch");
    base2 = op1_find_node(scr, "base2");
    static const char *const lid[3] = { "bar0", "bar1", "bar2" }, *const fid[3] = { "base0", "base1", "base2" };
    for (int i = 0; i < 3; i++) { dial_line[i] = op1_node_line_rgba(scr, lid[i]); dial_fill[i] = op1_node_fill_rgba(scr, fid[i]); }
    static const char *ids[4] = { "bar0", "bar1", "bar2", "bar3" };
    for (int i = 0; i < 4; i++) bars[i] = op1_find_node(scr, ids[i]);
}

/* point at distance d (px, 0 <= d < loop length) along the tape loop, Q10, + unit direction Q10 */
static void tape_point(int32_t d, op1_pt *p, int32_t *ux, int32_t *uy)
{
    int i = 0;
    while (i < TP_N - 1 && d >= tp_len[i]) d -= tp_len[i++];
    int j = (i + 1) % TP_N, L = tp_len[i];
    int32_t dx = tp_pt[j][0] - tp_pt[i][0], dy = tp_pt[j][1] - tp_pt[i][1];
    *ux = dx * 1024 / L; *uy = dy * 1024 / L;
    p->x = OP1_Q10(tp_pt[i][0]) + d * *ux; p->y = OP1_Q10(tp_pt[i][1]) + d * *uy;
}

static void line(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    op1_pt a = { x0, y0 }, b = { x1, y1 };
    op1_raster_line(r, &a, &b, w, c);
}

static void scale_col(uint8_t *o, const uint8_t *c, int32_t lvl)          /* lvl 0..256 */
{
    for (int i = 0; i < 3; i++) o[i] = (uint8_t)((c[i] * lvl) >> 8);
    o[3] = 0xFF;
}

static void head(void *r, int x, const uint8_t *c)                         /* U-shaped head + gap */
{
    int32_t x0 = OP1_Q10(x - 6), x1 = OP1_Q10(x + 6), y0 = OP1_Q10(TP_HEAD_TOP), y1 = OP1_Q10(TP_TOP_Y - 2);
    line(r, x0, y1, x0, y0, 0x600, c);
    line(r, x0, y0, x1, y0, 0x600, c);
    line(r, x1, y0, x1, y1, 0x600, c);
    line(r, OP1_Q10(x), OP1_Q10(TP_HEAD_TOP + 3), OP1_Q10(x), y1, 0x400, c);
}

/* filled disc from 1-px horizontal scanlines (raster_line has no circle primitive); r in Q10 px */
#define LED_R  (9 * 512)                          /* 4.5 px */
static void disc(void *r, int cx, int cy, int32_t rad, const uint8_t *c)
{
    for (int32_t dy = -rad + 512; dy < rad; dy += 1024) {          /* row centres */
        int32_t h2 = (rad * rad - dy * dy) >> 10, w = 0;           /* half width^2, Q10 */
        while ((w + 32) * (w + 32) >> 10 <= h2) w += 32;            /* isqrt, 1/32 px steps */
        if (!w) continue;
        line(r, OP1_Q10(cx) - w, OP1_Q10(cy) + dy, OP1_Q10(cx) + w, OP1_Q10(cy) + dy, 0x600, c);
    }
}

static const uint8_t COL_FB[4]    = { 0x00, 0xED, 0x95, 0xFF };   /* feedback path (green) */
static const uint8_t COL_LANE[4]  = { 0xDF, 0xD9, 0xFF, 0xFF };   /* summing node -> record head */
static const uint8_t COL_TRACK[4] = { 0x30, 0x31, 0x33, 0xFF };   /* mix bar track */
static const uint8_t dial_col[3][4] = { { 0x4D, 0x9E, 0xFF, 0xFF }, { 0x00, 0xED, 0x95, 0xFF }, { 0xFF, 0xFF, 0xFF, 0xFF } };

/* signal lane: input LED -> sum -> record head; play head -> feedback amp -> sum */
static void lanes(void *r, int32_t inlvl, int32_t fb)            /* inlvl 0..256, fb 0..32767 */
{
    uint8_t c[4];
    int32_t ly = OP1_Q10(TP_LANE_Y), sx = OP1_Q10(TP_SUM_X), ax = OP1_Q10(TP_AMP_X);
    int32_t px = OP1_Q10(TP_PLAY_X - TP_HEAD_HW), hy = OP1_Q10(TP_HEAD_TOP);
    /* input: LED -> summing node, orange with the input level */
    for (int i = 0; i < 3; i++) c[i] = (uint8_t)(COL_LED_OFF[i] + (((COL_LED_ON[i] - COL_LED_OFF[i]) * inlvl) >> 8));
    c[3] = 0xFF;
    line(r, sx, OP1_Q10(TP_LED_Y) + 0x1A00, sx, ly - 0xE00, 0x600, c);     /* LED down to the node */
    /* feedback: play head (left corner) up to the lane, left to the amp: dim green */
    scale_col(c, COL_FB, 90);
    line(r, px, hy - 0x400, px, ly, 0x600, c);
    line(r, px, ly, ax + 0x800, ly, 0x600, c);
    /* amp -> summing node: green 15 % .. 100 % with the feedback amount; amp triangle pointing left */
    scale_col(c, COL_FB, 38 + (fb * 218 >> 15));
    line(r, ax - 0x1400, ly, sx + 0xE00, ly, 0x600, c);
    int32_t tl = ax - 0x1400, tr = ax + 0x800, th = 0x1400;              /* 7 px wide, 10 px high */
    line(r, tr, ly - th / 2 - 0x200, tr, ly + th / 2 + 0x200, 0x600, c);
    line(r, tr, ly - th / 2 - 0x200, tl, ly, 0x600, c);
    line(r, tr, ly + th / 2 + 0x200, tl, ly, 0x600, c);
    /* summing node -> record head */
    line(r, sx, ly + 0xE00, sx, hy - 0x400, 0x600, COL_LANE);
}

/* White's push is a SYNC / FREE switch (3.2.2 behaviour, user report 2026-11): the core toggles op1_fx_page[pos][2] on
 * each push; the screen sees the change and sets word 7 itself. Push into page 2 while free: the last division (1/8
 * the first time) at once, its window on screen; the turn then picks another one (the leftmost step is free). Push
 * out of page 2: free. The word keeps its meaning (step i = (2i+1) * 32768 / 20), so saved sounds play as before.
 * Written like the core's own page-2 turns (set_fx; the master's live words are saved by the firmware). The edge is
 * only trusted while this screen ran in the last half second: the flag also toggles under another FX. */
#ifndef OP1_HOST
#define TAPE_SET_FX(pos, w) ((void (*)(void *, const int16_t *))0x019FF664)((void *)((pos ? 0x01DDD9A8 : 0x01DDD7E8) + \
    ((*(volatile int *)((pos) ? 0xFF8016D8 : 0xFF8016D4)) & 7) * 0x38), (w))
#else
#define TAPE_SET_FX(pos, w) ((void)(pos), (void)(w))
#endif
#define SYNC_WORD(i)  ((((i) * 2 + 1) * 32768) / (2 * NSYNC))
static uint8_t  sy_seen[3], sy_last[3] = { 4, 4, 4 };            /* page flag as last seen; the division to come back to */
static uint32_t sy_time[3];
static uint8_t  sy_ok[3];                                        /* sy_time holds a frame time */
static void tape_take_push(int pos)
{
    int p = pos % 3;
    int16_t *w = (int16_t *)op1_fx_knobs(pos);
    const int f = op1_fx_page[p][2] != 0, sy = tape_sync(w[7]);
    const uint32_t now = op1_cycles();
    const int live = sy_ok[p] && now - sy_time[p] < 200000000u;        /* 0.5 s at 400 MHz */
    sy_time[p] = now; sy_ok[p] = 1;
    if (live && f != sy_seen[p]) {
        int16_t nw = w[7];
        if (f) { if (!sy) nw = (int16_t)SYNC_WORD(sy_last[p]); }
        else { if (sy) sy_last[p] = (uint8_t)sy; nw = (int16_t)SYNC_WORD(0); }
        if (nw != w[7]) { w[7] = nw; if (pos != OP1_FX_MASTER) TAPE_SET_FX(pos, w); }
    } else if (f && sy) sy_last[p] = (uint8_t)sy;
    sy_seen[p] = (uint8_t)f;
}

static void tape_screen_update(void *scr, int dt)
{
    int pos = op1_fx_screen_pos();
    int16_t k[4];
    tape_take_push(pos);
    op1_fx_knobs_live(k);
    const int16_t *wd = (const int16_t *)op1_fx_knobs(pos);          /* page-2 words 5..7 */
    int pat = tape_pat(wd[5]), sy = tape_sync(wd[7]);
    int32_t w6 = tape_mix(wd[6]);
    const volatile uint8_t *pg = op1_fx_page[pos % 3];
    /* a knob on page 2: its dial dimmed (blue: extra heads bright, green: mix bar bright, white: the division) */
    for (int i = 0; i < 3; i++) {
        int lv = pg[i] ? 80 : 256;
        if (dial_line[i]) scale_col(dial_line[i], dial_col[i], lv);
        if (dial_fill[i]) scale_col(dial_fill[i], dial_col[i], lv);
    }
    if (bars[2]) op1_node_set_visible(bars[2], !sy);                 /* synced: the white dial becomes a window */
    if (base2) op1_node_set_visible(base2, !sy);

    /* tape advance = (rec -> play distance) * elapsed samples / current delay in samples */
    uint32_t now = samples[pos % 3], ds = now - last_samples[pos % 3];
    last_samples[pos % 3] = now;
    if (ds > 8192) ds = 8192;                                          /* after a pause: no jump */
    int32_t delay = st[pos % 3].d >> 10;                               /* DSP's smoothed delay, samples */
    if (delay < DMIN) delay = DMIN + (int32_t)(((uint32_t)k[2] * (DMAX - DMIN)) >> 15);   /* not run yet */
    int32_t v = (int32_t)((uint32_t)(TP_PLAY_X - TP_REC_X) * 1024u * ds / (uint32_t)delay);   /* Q10 px */
    tpos += (uint32_t)v;
    rot += (uint32_t)v * 261u >> 10;                                    /* px / (2 pi R) * 8192 */

    for (int i = 0; i < 4; i++) if (bars[i]) {                        /* dials: -135..+135 degrees */
        int32_t a = ((int32_t)k[i] * 6144 >> 15) - 3072;
        op1_node_rotate(bars[i], OP1_Q10(tp_dial[i][0]), OP1_Q10(tp_dial[i][1]), tsin(a), tcos(a));
    }
    for (int i = 0; i < TP_ROLLERS; i++) if (spokes[i]) {
        int32_t a = (int32_t)rot * tp_roll[i][2];
        op1_node_rotate(spokes[i], tp_roll[i][0], tp_roll[i][1], tsin(a), tcos(a));
    }
    if (pinch) { int32_t a = -(int32_t)rot; op1_node_rotate(pinch, OP1_Q10(TP_CAPSTAN_X), OP1_Q10(TP_TOP_Y - 6), tsin(a), tcos(a)); }
    op1_screen_draw(scr, dt);

    void *r = op1_raster();
    int32_t off = (int32_t)((tpos >> 10) % GAP_STEP);                   /* moving gaps along the loop */
    for (int32_t d = off; d < TP_LOOP_LEN; d += GAP_STEP) {
        op1_pt a, b; int32_t ux, uy;
        tape_point(d, &a, &ux, &uy);
        b.x = a.x + ux * 2; b.y = a.y + uy * 2;
        op1_raster_line(r, &a, &b, 0x800, COL_GAP);
    }

    /* heads: erase / play glow 28..100 % with their knob, record with input + feedback signal */
    uint8_t c[4];
    scale_col(c, COL_ERASE, 72 + ((int32_t)k[0] * 184 >> 15));
    head(r, TP_ERASE_X, c);
    scale_col(c, COL_PLAY, 72 + ((int32_t)k[2] * 184 >> 15));
    head(r, TP_PLAY_X, c);
    for (int h = 0; h < 2 && pat_frac[pat][h]; h++)                  /* the pattern's extra play heads (blue page 2) */
        { uint8_t c2[4]; scale_col(c2, COL_ERASE, pg[0] ? 256 : 90); head(r, TP_REC_X + (((TP_PLAY_X - TP_REC_X) * pat_frac[pat][h]) >> 12), c2); }
    int32_t rec = (in_level[pos % 3] + fb_level[pos % 3]) >> 6; if (rec > 256) rec = 256;
    scale_col(c, COL_REC, 72 + (rec * 184 >> 8));
    head(r, TP_REC_X, c);

    /* input LED: off-red -> orange with the input peak, plus a hot white core when loud */
    int32_t lvl = in_level[pos % 3] >> 6; if (lvl > 256) lvl = 256; if (lvl < 0) lvl = 0;
    lanes(r, lvl, k[1]);
    for (int i = 0; i < 3; i++) c[i] = (uint8_t)(COL_LED_OFF[i] + (((COL_LED_ON[i] - COL_LED_OFF[i]) * lvl) >> 8));
    c[3] = 0xFF;
    disc(r, TP_LED_X, TP_LED_Y, LED_R, c);
    if (lvl > 192) {
        scale_col(c, (const uint8_t[4]){ 0xFF, 0xD0, 0xC0, 0xFF }, (lvl - 192) * 4);
        disc(r, TP_LED_X, TP_LED_Y, LED_R / 2, c);
    }

    /* mix (green page 2): a bar on the right edge, bottom up (y 10..138: the composition's lower edge) */
    {
        uint8_t mc[4]; scale_col(mc, COL_FB, pg[1] ? 256 : 80);
        int32_t x = OP1_Q10(314), yb = OP1_Q10(138), yt = OP1_Q10(10), ym = yb - (((yb - yt) >> 5) * w6 >> 10);
        line(r, x, yt, x, yb, 0x200, COL_TRACK);
        if (ym < yb) line(r, x, ym, x, yb, 0x600, mc);
    }
    /* sync: a window with the division in place of the white dial */
    if (sy) {
        static const int8_t tick[3][4] = { { -6, 6, -11, 11 }, { 0, -9, 0, -15 }, { 6, 6, 11, 11 } };   /* cover the dial ticks */
        for (int i = 0; i < 3; i++)
            line(r, OP1_Q10(TP_PLAY_X + 6 + tick[i][0]), OP1_Q10(20 + tick[i][1]), OP1_Q10(TP_PLAY_X + 6 + tick[i][2]), OP1_Q10(20 + tick[i][3]), 0x1400, COL_GAP);
        int32_t x0 = OP1_Q10(TP_PLAY_X + 6 - 17), x1 = OP1_Q10(TP_PLAY_X + 6 + 17), y0 = OP1_Q10(10), y1 = OP1_Q10(30);
        line(r, x0, y0, x1, y0, 0x400, COL_PLAY); line(r, x1, y0, x1, y1, 0x400, COL_PLAY);
        line(r, x1, y1, x0, y1, 0x400, COL_PLAY); line(r, x0, y1, x0, y0, 0x400, COL_PLAY);
    }
    txt(r, 1, sy ? sync_name[sy] : "");
    /* top left: the heads while blue is on page 2; "free" while white is on page 2 unsynced (synced: the window) */
    txt(r, 0, pg[0] ? pat_name[pat] : pg[2] && !sy ? sync_name[0] : "");
}

const op1_screen_t SCREEN_tape = { tape_screen_init, tape_screen_update };
