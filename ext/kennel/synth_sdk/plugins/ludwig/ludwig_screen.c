/* ludwig_screen.c: LUDWIG's screen, Rackes's Beethoven (op-forums): the head in the static SVG (ludwig.svg), the red
 * squares and the green wave drawn live (ludwig_geom.h, gen_svg.py), the readouts in kennel's stroke font. The art and
 * its drawing come from the earlier piano engine's screen (kennel branch `piano`, piano_screen.h), geometry unchanged.
 * The SVG is empty (as MOAI's): the head is drawn from a polyline table (ludwig_geom.h, generated from the same art
 * strokes) as raster lines, captured once in the static cache (op1_screen_cached_extra).
 *   squares  the outer one stays at the art's angle; the second rocks with HAMMER, the third turns with STRETCH (both
 *            kicked by a strike on a damped spring), the innermost spins on each strike and slows as the loudest
 *            voice fades; all within the angles that keep them inside the OLED margin; the head hides them
 *   wave     at rest the art's square wave; while a note sounds its plateaus follow the loudest voice's wave table
 *            (ludwig_view_table, rebuilt on this thread every other frame)
 *   text     four corners, a knob each (blue top left, green top right, white bottom left, orange bottom right): its
 *            name in the knob's colour and the value in white, only while the knob is turned or reset, held 2 s,
 *            then a 0.3 s fade. Page 1 HAMMER, STRETCH, SUSTAIN, TONE; the Shift layer RELEASE, ATTACK, TUNING, PEDAL
 *            (shown for a turned page-2 word). A small PEDAL stays bottom right while PEDAL is on.
 * GUI thread only: reads ludwig_view (ludwig_view.h) and the slot's words; the engine's audio path pays nothing for it.
 * Shift + turn is the engine's Shift layer (op1_engine_shift, registered in init): word 5 RELEASE, word 6 ATTACK,
 * word 7 bits 0..6 TUNING and bits 8..14 PEDAL (0 / 1), saved with the sound. The four encoder presses are
 * OP1_PRESS_PAGE: the core sets op1_eng_page[k], this screen clears it at once and acts: a press resets the knob's
 * word to the value it had when the sound loaded (a load = several words changing in one frame, per slot; a change to
 * words 5..7 alone is a Shift turn, never a load: ATTACK's two steps are 16384 apart); with Shift
 * held a press resets the Shift word, and Shift + orange toggles PEDAL.
 * T2: LUDWIG has its own envelope, so R246's ADSR page would do nothing; the engine entry is an op1_engine_ext_t whose
 * t2 is SCREEN_ludwig_t2 (below), a short user guide in the stroke font (the four knobs, their Shift functions, the
 * pushes). Leaving T2 returns to the normal screen; the page reads and changes nothing.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_plugin.h"
#include "ludwig_view.h"
#include "seq/seq_text.h"
#include "ludwig_geom.h"

#ifndef OP1_HOST
#define LW_SHIFT (*(volatile uint8_t *)0x01DD7F78)                 /* Shift held (the core reads it there too) */
#define LW_SET_KNOBS(slot, w) \
    ((void (*)(void *, const int16_t *))0x01A00D14)((void *)(0x01DDD7E8 + ((slot) & 7) * 0x38), (w))
#else
extern uint8_t host_shift;
#define LW_SHIFT host_shift
#define LW_SET_KNOBS(slot, w) ((void)(slot), (void)(w))
#endif
extern const op1_engine_ext_t ENGINE_ludwig;

#if defined(OP1_HOST) && !defined(ENGINE_HOST_TEST)
/* the screen harness (golden.py, render.py) links the engine without a pool: the engine works on its SDRAM home */
void *op1_l1_claim_state(int part, void *home, uint32_t state_bytes, uint32_t bytes, int *fresh)
{
    (void)part; (void)home; (void)state_bytes; (void)bytes; if (fresh) *fresh = 0; return 0;
}
#endif

#define LQ(v) OP1_Q10(v)
#define LW_WAVE 64                                     /* points of the loudest voice's table */
#define LW_TUNINGS 8
static const char *const lw_tuning_name[LW_TUNINGS] = { "EQUAL", "EQUAL A430", "VALLOTTI", "YOUNG", "WERCKM. III",
                                                        "KIRNB. III", "1/6 MEANTONE", "VALLOTTI 440" };
static const uint8_t LW_RED[4] = { 0xFF, 0x3A, 0x5D, 0xFF }, LW_GREEN[4] = { 0x00, 0xED, 0x95, 0xFF },
                     LW_BLUE[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, LW_WHITE[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
static const uint8_t *const LW_ENC[4] = { LW_BLUE, LW_GREEN, LW_WHITE, LW_RED };
#define LW_HOLD_MS 2000                                /* a value stays this long after the last turn or reset ... */
#define LW_FADE_MS 300                                 /* ... then dims out over this */
#define LW_LOAD_BIG 4000                               /* a sound load: 3+ words change in a frame, or 2 with one this far */
#define LW_LOAD_ONE 12000                              /* ... or one word this far (a turn is a few detents a frame) */
#define LW_W LQ(1.875)                                 /* the art's 1.5 px stroke as a live line (x 1.25) */
#define LW_LEV_LO (-23808)                             /* -70 dB (log2 Q11): the wave is the art's, the spin stops */
#define LW_LEV_SPAN 10240                              /* -70 .. -40 dB: the wave blends from the art to the sound */

typedef struct {
    int32_t ang[LW_SQUARES], vel[LW_SQUARES];          /* kick angle (deg x 16, Q8) and its speed */
    int32_t spin, spin_v;                              /* the innermost square's own turn and speed, deg x 16 Q8 */
    int32_t agc;                                       /* the wave's level follower */
    int32_t mix;                                       /* art (0) .. live (256) */
    uint32_t strike_seen;
    int16_t last[8][8], orig[8][8];                    /* per slot: the words as last seen, as the sound loaded */
    int16_t wave[LW_WAVE];                             /* the loudest voice's table (every other frame) */
    int16_t t_ms[4];                                   /* per corner: ms of display left (HOLD + FADE after a change) */
    uint8_t t_pg[4];                                   /* per corner: 1 = the Shift layer's word */
    uint8_t known, frame;                              /* known: bit per slot whose last / orig are set */
} lw_scr_t;
static lw_scr_t lw_s;

static void lw_line(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, const uint8_t *c)
{
    op1_pt a = { x0, y0 }, b = { x1, y1 };
    op1_raster_line(r, &a, &b, LW_W, c);
}

/* the head: the art's strokes (round caps and joins in the SVG; raster lines have butt caps, so each segment is
 * lengthened by LW_CAP at both ends, which closes the joins. 0.125 px is the value with the fewest pixels off
 * the SVG's render in the host harness: no pixel off by more than a fleck of antialiasing) */
#define LW_CAP 128                                     /* Q10 px */
static uint32_t lw_isqrt(uint64_t v)
{
    uint64_t r = 0, b = (uint64_t)1 << 62;
    while (b > v) b >>= 2;
    for (; b; b >>= 2) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; }
    return (uint32_t)r;
}
static void lw_head(void *scr)
{
    (void)scr;
    void *r = op1_raster();
    int p = 0;
    for (int i = 0; i < LW_HEAD_N; i++) {
        const uint8_t *c = lw_head_white[i] ? LW_WHITE : LW_BLUE;
        const int32_t w = lw_head_white[i] ? LQ(1.55) : LQ(1.5);
        for (int j = 1; j < lw_head_n[i]; j++) {
            const int32_t x0 = lw_head_pt[p + j - 1][0] << 4, y0 = lw_head_pt[p + j - 1][1] << 4;
            const int32_t x1 = lw_head_pt[p + j][0] << 4, y1 = lw_head_pt[p + j][1] << 4;
            const int32_t dx = x1 - x0, dy = y1 - y0;
            const int32_t len = (int32_t)lw_isqrt((uint64_t)((int64_t)dx * dx + (int64_t)dy * dy));
            const int32_t ex = len ? (int32_t)((int64_t)dx * LW_CAP / len) : 0, ey = len ? (int32_t)((int64_t)dy * LW_CAP / len) : 0;
            op1_pt a = { x0 - ex, y0 - ey }, b = { x1 + ex, y1 + ey };
            op1_raster_line(r, &a, &b, w, c);
        }
        p += lw_head_n[i];
    }
}

/* inside the head's silhouette (Q10 point) */
static int lw_hidden(int32_t x, int32_t y)
{
    int row = (y >> 10) - LW_MASK_Y0;
    if (row < 0 || row >= LW_MASK_ROWS) return 0;
    int32_t xq = x >> 8;                               /* x 4 */
    const int16_t *m = lw_mask[row];
    return (xq >= m[0] && xq <= m[1]) || (xq >= m[2] && xq <= m[3] && m[3] > m[2]);
}

/* one square edge from (x0, y0) to (x1, y1), the parts outside the head */
static void lw_edge(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t len = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    int n = (int)(len >> 11) + 1;                      /* a sample every 2 px or less */
    if (n > 96) n = 96;
    int run = -1;
    for (int i = 0; i <= n; i++) {
        int32_t x = x0 + dx * i / n, y = y0 + dy * i / n;
        int vis = !lw_hidden(x, y);
        if (vis && run < 0) run = i;
        if ((!vis || i == n) && run >= 0) {
            int e = vis ? i : i - 1;
            if (e > run) lw_line(r, x0 + dx * run / n, y0 + dy * run / n, x0 + dx * e / n, y0 + dy * e / n, LW_RED);
            run = -1;
        }
    }
}

static inline int32_t lw_sin16(int32_t deg16) { return OP1_SINE_TABLE[(((deg16 % 5760) + 5760) * 1456 >> 10) & 8191]; }

static void lw_square(void *r, const lw_sq_t *q, int32_t deg16)
{
    int32_t s = lw_sin16(deg16), c = lw_sin16(deg16 + 1440);         /* Q15 */
    int32_t hx = (int32_t)(((int64_t)q->h * c) >> 15), hy = (int32_t)(((int64_t)q->h * s) >> 15);
    /* corners: centre + R (+-h, +-h), clockwise on screen (y down) */
    int32_t px[4], py[4];
    static const int8_t sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
    for (int i = 0; i < 4; i++) {
        px[i] = q->cx + sx[i] * hx - sy[i] * hy;
        py[i] = q->cy + sx[i] * hy + sy[i] * hx;
    }
    for (int i = 0; i < 4; i++) lw_edge(r, px[i], py[i], px[(i + 1) & 3], py[(i + 1) & 3]);
}

/* one half of the wave, outer end first: art plateaus (mix 0) blended with the table (mix 256) */
static void lw_wave(void *r, const int32_t *ex, const int32_t *ly, int n, const int32_t *ends, int right)
{
    int32_t prev_x = ends[0], prev_y = 0;
    for (int i = 0; i < n; i++) {
        int32_t art = ly[i], amp = art - LW_WAVE_BASE;           /* the art's level at this plateau */
        if (amp < 0) amp = -amp;
        int si = right ? LW_WAVE - 1 - i * LW_WAVE / n : i * LW_WAVE / n;
        int32_t sig = lw_s.wave[si];
        int32_t live = LW_WAVE_BASE - (int32_t)(((int64_t)amp * sig) / (lw_s.agc > 64 ? lw_s.agc : 64));
        int32_t lmax = LW_WAVE_BASE + amp, lmin = LW_WAVE_BASE - amp;
        if (live > lmax) live = lmax;
        if (live < lmin) live = lmin;
        int32_t y = art + (((live - art) * lw_s.mix) >> 8);
        int32_t x_end = i < n - 1 ? ex[i] : ends[1];
        if (i > 0) lw_line(r, prev_x, prev_y, prev_x, y, LW_GREEN);   /* the edge */
        lw_line(r, prev_x, y, x_end, y, LW_GREEN);                     /* the plateau */
        prev_x = x_end; prev_y = y;
    }
    lw_line(r, prev_x, prev_y, ends[1], ends[2], LW_GREEN);           /* down to the tip */
}

static char *lw_cat(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }
static char *lw_num(char *o, int v)
{
    char b[8]; int n = 0;
    if (v < 0) { *o++ = '-'; v = -v; }
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 7);
    while (n) *o++ = b[--n];
    *o = 0;
    return o;
}
static char *lw_dec(char *o, int v10, int sign)          /* v10 / 10 with one decimal, "+" when asked */
{
    if (v10 < 0) { *o++ = '-'; v10 = -v10; } else if (sign && v10 > 0) *o++ = '+';
    o = lw_num(o, v10 / 10); *o++ = '.'; return lw_num(o, v10 % 10);
}
static int lw_units(const char *t) { int u = 0; for (; *t; t++) u += *t == '1' || *t == '.' ? 4 : 6; return u ? u - 2 : 0; }
static int32_t lw_wd(const int16_t *w, int i) { return w[i] < 0 ? 0 : w[i]; }
/* 100 x 2^(x / 8192) for x in -2 .. +2 octaves (8192 an octave), quadratic within the octave (0.2 %): readouts only */
static int lw_pow2pct(int32_t x)
{
    int sh = 0;
    while (x < 0) { x += 8192; sh--; }
    while (x >= 8192) { x -= 8192; sh++; }
    int32_t f = x, m = 8192 + ((f * (5378 + ((f * 2814) >> 13))) >> 13);   /* 2^f, Q13 */
    int32_t p = sh >= 0 ? (m * 100) << sh : (m * 100) >> -sh;
    return (int)((p + 4096) >> 13);
}
static int lw_tsel(const int16_t *w) { int t = lw_wd(w, 7) & 0x7F; return t < LW_TUNINGS ? t : LW_TUNINGS - 1; }

/* the name and value of knob k on page pg (0 = page 1, 1 = the Shift layer), as ludwig.c reads the words */
static void lw_param_text(int k, int pg, const int16_t *w, char *name, char *val)
{
    static const char *const n1[4] = { "HAMMER", "STRETCH", "SUSTAIN", "TONE" };
    name[0] = val[0] = 0;
    if (!pg) {
        lw_cat(name, n1[k]);
        if (k == 0) lw_dec(val, (int)((lw_wd(w, 0) - 16384) * 50 / 16384), 1);         /* layers: -5 .. +5 */
        else if (k == 1) {                                                             /* the recorded stretch, % */
            int32_t k1 = lw_wd(w, 1), s8 = k1 <= 16384 ? k1 >> 6 : 256 + ((7 * ((k1 - 16384) >> 6) * ((k1 - 16384) >> 6)) >> 8);
            lw_cat(lw_num(val, (int)((s8 * 100 + 128) >> 8)), "%");
        } else if (k == 2) lw_cat(lw_num(val, lw_pow2pct(lw_wd(w, 2) - 16384) ), "%"); /* decay time: 25 .. 400 % */
        else lw_cat(lw_dec(val, (int)((lw_wd(w, 3) - 16384) * 40 / 16384), 1), " DB");  /* dB / octave */
    } else if (k == 0) {                                                               /* RELEASE: 200 ms .. 2.6 s */
        lw_cat(name, "RELEASE");
        int ms = lw_pow2pct((int32_t)((lw_wd(w, 5) * 237) >> 8)) * 200 / 100;   /* ludwig.c: (w5 * 237 >> 5) / 8 */
        if (ms < 1000) lw_cat(lw_num(val, ms), " MS");
        else lw_cat(lw_dec(val, (ms + 50) / 100, 0), " S");
    } else if (k == 1) { lw_cat(name, "ATTACK"); lw_cat(val, lw_wd(w, 6) < 16384 ? "RECORDED" : "SYNTH"); }
    else if (k == 2) { lw_cat(name, "TUNING"); lw_cat(val, lw_tuning_name[lw_tsel(w)]); }
    else { lw_cat(name, "PEDAL"); lw_cat(val, lw_wd(w, 7) & 0x100 ? "ON" : "OFF"); }
}

static void lw_shade(uint8_t *o, const uint8_t *c, int32_t a)      /* a = 0 .. 256 */
{
    for (int i = 0; i < 3; i++) o[i] = (uint8_t)((c[i] * a) >> 8);
    o[3] = 0xFF;
}

/* corner k (0 top left, 1 top right, 2 bottom left, 3 bottom right): name in the knob's colour, value in white; ms =
 * what is left of HOLD + FADE. The top corners sit as the old readout did (name y 8, value y 22), the bottom ones end
 * where the old temperament line did (ink to y 132.6, inside the OLED's margin). Left ones start at x 6 and stay left
 * of the squares' ink (x ~ 93, centred on x 160), right ones end at x 314 (= 320 - 6; a space is as wide as sq_text
 * advances it) and stay right of it (x ~ 227); both 80 units wide at most. */
static void lw_corner(void *r, int k, int pg, const int16_t *w, int ms)
{
    char name[16], val[16];
    uint8_t cn[4], cv[4];
    lw_param_text(k, pg, w, name, val);
    const int32_t a = ms >= LW_FADE_MS ? 256 : ms * 256 / LW_FADE_MS;
    lw_shade(cn, LW_ENC[k], a); lw_shade(cv, LW_WHITE, a);
    const int right = k & 1, bottom = k >> 1;
    const int32_t maxw = LQ(80);
    const int uv = lw_units(val), un = lw_units(name);
    const int32_t sv = uv * LQ(2.0) > maxw ? maxw / uv : LQ(2.0);
    const int32_t xn = right ? LQ(314) - un * LQ(1.6) : LQ(6), xv = right ? LQ(314) - uv * sv : LQ(6);
    const int32_t yn = bottom ? LQ(107) : LQ(8), yv = bottom ? LQ(132.5) - 6 * sv : LQ(22);
    sq_text(r, xn, yn, LQ(1.6), name, LQ(1.1), cn);
    sq_text(r, xv, yv, sv, val, sv < LQ(2.0) ? LQ(1.1) : LQ(1.3), cv);
}

static void lw_screen_init(void *scr)
{
    (void)scr;
    op1_engine_shift(&ENGINE_ludwig.voice, 0, 1);      /* Shift + blue: RELEASE, fine (word 5) */
    op1_engine_shift(&ENGINE_ludwig.voice, 1, 2);      /* Shift + green: ATTACK, recorded / synth (word 6) */
    op1_engine_shift(&ENGINE_ludwig.voice, 2, LW_TUNINGS);   /* Shift + white: TUNING 0..7 (word 7 bits 0..6) */
    op1_engine_shift(&ENGINE_ludwig.voice, 3, 2);      /* Shift + orange: PEDAL off / on (word 7 bits 8..14) */
}

/* words w against what was seen: a sound load (the words become the reset values) or turns (the corners light) */
static void lw_watch(int slot, int16_t *w, int dt)
{
    int16_t *last = lw_s.last[slot], *orig = lw_s.orig[slot];
    if (!(lw_s.known >> slot & 1)) {
        for (int i = 0; i < 8; i++) last[i] = orig[i] = w[i];
        lw_s.known |= (uint8_t)(1 << slot);
    } else {
        int n = 0, big = 0, p1 = 0;
        for (int i = 0; i < 8; i++) {
            if (i == 4) continue;
            int d = w[i] - last[i]; if (d < 0) d = -d;
            if (d) { n++; p1 |= i < 4; if (d > big) big = d; }
        }
        /* a Shift turn changes only words 5..7, and ATTACK's two steps are 16384 apart (8192 / 24576, the core's step
         * words for n = 2), more than LW_LOAD_ONE: such a change is a turn, never a load */
        const int shift_turn = !p1 && (n == 1 || LW_SHIFT);
        if (!shift_turn && (n >= 3 || (n == 2 && big > LW_LOAD_BIG) || big > LW_LOAD_ONE)) {   /* another sound: its words are the originals */
            for (int i = 0; i < 8; i++) last[i] = orig[i] = w[i];
            for (int k = 0; k < 4; k++) lw_s.t_ms[k] = 0;
        } else {
            const int ch7 = w[7] ^ last[7];
            for (int k = 0; k < 4; k++) {
                int pg = 0;
                if (w[k] != last[k]) pg = 0;
                else if (k < 2 && w[5 + k] != last[5 + k]) pg = 1;
                else if (k == 2 && (ch7 & 0x7F)) pg = 1;
                else if (k == 3 && (ch7 & 0x100)) pg = 1;
                else continue;
                lw_s.t_ms[k] = LW_HOLD_MS + LW_FADE_MS; lw_s.t_pg[k] = (uint8_t)pg;
            }
            for (int i = 0; i < 8; i++) last[i] = w[i];
        }
    }
    for (int k = 0; k < 4; k++) lw_s.t_ms[k] = lw_s.t_ms[k] > dt ? (int16_t)(lw_s.t_ms[k] - dt) : 0;
}

/* a push on encoder k: its word back to the sound's value (Shift: the Shift layer's; Shift + orange: PEDAL toggles) */
static void lw_press(int slot, int16_t *w, int k, int shift)
{
    const int16_t *orig = lw_s.orig[slot];
    if (!shift) w[k] = orig[k];
    else if (k < 2) w[5 + k] = orig[5 + k];
    else if (k == 2) w[7] = (int16_t)((w[7] & ~0x7F) | (orig[7] & 0x7F));
    else w[7] ^= 0x100;
    LW_SET_KNOBS(slot, w);
    for (int i = 0; i < 8; i++) lw_s.last[slot][i] = w[i];
    lw_s.t_ms[k] = LW_HOLD_MS + LW_FADE_MS; lw_s.t_pg[k] = (uint8_t)shift;
}

static void lw_screen_update(void *scr, int dt)
{
    const int slot = OP1_SCREEN_SLOT & 7;
    int16_t *w = (int16_t *)op1_synth_knobs(slot);
    if (dt < 1) dt = 1; else if (dt > 100) dt = 100;
    lw_watch(slot, w, dt);
    for (int k = 0; k < 4; k++)                                    /* encoder pushes: the core's page flag, cleared at once */
        if (op1_eng_page[k]) { op1_eng_page[k] = 0; lw_press(slot, w, k, LW_SHIFT != 0); }

    /* the sound: the loudest voice's level and table, strikes */
    ludwig_view_sync();
    const int loud = ludwig_view.loudest;
    const int32_t lev = loud >= 0 ? ludwig_view.v[loud].level : -32768;
    int32_t want = lev <= LW_LEV_LO ? 0 : lev >= LW_LEV_LO + LW_LEV_SPAN ? 256 : ((lev - LW_LEV_LO) << 8) / LW_LEV_SPAN;
    if (!(++lw_s.frame & 1) && loud >= 0 && (want || lw_s.mix)) {
        if (!ludwig_view_table(loud, lw_s.wave, LW_WAVE)) want = 0;
    }
    int32_t wpk = 0;
    for (int s = 0; s < LW_WAVE; s++) { int32_t a = lw_s.wave[s] < 0 ? -lw_s.wave[s] : lw_s.wave[s]; if (a > wpk) wpk = a; }
    lw_s.agc += wpk > lw_s.agc ? (wpk - lw_s.agc) >> 1 : (wpk - lw_s.agc) >> 4;
    lw_s.mix += (want - lw_s.mix) >> 2;
    if (lw_s.mix < 2 && !want) lw_s.mix = 0;
    if (ludwig_view.strike_serial != lw_s.strike_seen) {          /* a strike kicks the squares (velocity squared) */
        lw_s.strike_seen = ludwig_view.strike_serial;
        int32_t kv = ludwig_view.strike_vel;
        int32_t kick = kv * kv / 4;                                /* deg x 16 Q8 a frame: up to ~4 degrees */
        for (int i = 1; i < LW_SQUARES - 1; i++) lw_s.vel[i] += (i & 1) ? kick : -kick;
        lw_s.spin_v += kv * kv / 2;                                /* the innermost: up to ~2 degrees a frame more */
    }
    for (int i = 1; i < LW_SQUARES - 1; i++) {                    /* damped springs back to rest */
        lw_s.vel[i] -= lw_s.ang[i] >> 4;
        lw_s.vel[i] -= lw_s.vel[i] >> 3;
        lw_s.ang[i] += lw_s.vel[i];
    }
    {   /* the innermost's speed falls with the loudest voice: no faster than its level allows (0 when silent) */
        const int32_t cap = lev <= LW_LEV_LO ? 0 : (lev - LW_LEV_LO) / 3;   /* up to ~8,000 (2 degrees a frame) */
        if (lw_s.spin_v > cap) lw_s.spin_v -= (lw_s.spin_v - cap) >> 4;
        if (lw_s.spin_v > 32768) lw_s.spin_v = 32768;
        if (lw_s.spin_v < 16) lw_s.spin_v = 0;
        lw_s.spin = (lw_s.spin + lw_s.spin_v) % (5760 << 8);
    }

    op1_screen_cached_extra(lw_head);                              /* the head, once, with the (empty) art */
    op1_screen_draw_cached(scr, dt, 0);
    void *r = op1_raster();

    /* squares: 0 still, 1 HAMMER, 2 STRETCH (across their ranges, plus the kick), 3 free */
    const int32_t pos[LW_SQUARES] = { 0, lw_wd(w, 0), lw_wd(w, 1), 0 };
    for (int i = 0; i < LW_SQUARES; i++) {
        const lw_sq_t *q = &lw_sq[i];
        int32_t a = q->base;
        if (q->lo <= q->hi) {
            if (i == 1 || i == 2) a = q->lo + (int32_t)(((int64_t)(q->hi - q->lo) * pos[i]) >> 15);
            a += lw_s.ang[i] >> 8;
            if (a < q->lo) a = q->lo;
            if (a > q->hi) a = q->hi;
        } else {
            a = q->base + (lw_s.spin >> 8);
        }
        lw_square(r, q, a);
    }
    /* the wave */
    lw_wave(r, lw_wave_left_x, lw_wave_left_y, LW_WAVE_LEFT_N, lw_wave_left_ends, 0);
    lw_wave(r, lw_wave_right_x, lw_wave_right_y, LW_WAVE_RIGHT_N, lw_wave_right_ends, 1);

    /* text: the corners lit by a turn or a reset; a small PEDAL stays bottom right while it is on and the corner is free */
    for (int k = 0; k < 4; k++)
        if (lw_s.t_ms[k]) lw_corner(r, k, lw_s.t_pg[k], w, lw_s.t_ms[k]);
    if ((w[7] & 0x100) && !lw_s.t_ms[3]) {
        uint8_t c[4];
        lw_shade(c, LW_RED, 150);
        sq_text(r, LQ(314) - lw_units("PEDAL") * LQ(1.1), LQ(126), LQ(1.1), "PEDAL", LQ(1.0), c);
    }
}

const op1_screen_t SCREEN_ludwig = { lw_screen_init, lw_screen_update };

/* ---- T2: the guide page (GUI thread). Stroke font at 1.45 units a grid step (8.7 px tall), four columns' worth of text
 * on fixed x: the encoder's colour word, the knob, its Shift function. Ink y 12 .. 129.6 (inside the OLED's bottom
 * margin: the main screen's own readouts end at y 132.6) and x 19 .. ~303 (centred on x 160: the old ink x 10 .. 294 moved 9 right), so 3 px from the 376-wide panel's edge
 * holds (the raster scales 320 x 160 by 1.175 there). Wording is the owner's (2026-11-15). */
#define LW_G_S LQ(1.45)
#define LW_G_W LQ(1.1)
static void lw_t2_init(void *scr) { (void)scr; }

static void lw_t2_update(void *scr, int dt)
{
    static const char *const colour[4] = { "BLUE", "GREEN", "WHITE", "ORANGE" };
    static const char *const knob[4] = { "HAMMER", "STRETCH", "SUSTAIN", "TONE" };
    static const char *const shift[4] = { "SHIFT: RELEASE", "SHIFT: ATTACK", "SHIFT: TUNING", "SHIFT: PEDAL" };
    op1_screen_draw(scr, dt);                                      /* the page's SVG is empty: all text is raster lines */
    void *r = op1_raster();
    sq_text(r, LQ(19), LQ(12), LW_G_S, "LUDWIG HAS ITS OWN ENVELOPE", LW_G_W, LW_WHITE);
    for (int k = 0; k < 4; k++) {
        const int32_t y = LQ(34 + 16 * k);
        sq_text(r, LQ(19), y, LW_G_S, colour[k], LW_G_W, LW_ENC[k]);
        sq_text(r, LQ(89), y, LW_G_S, knob[k], LW_G_W, LW_ENC[k]);
        sq_text(r, LQ(169), y, LW_G_S, shift[k], LW_G_W, LW_ENC[k]);
    }
    sq_text(r, LQ(19), LQ(104), LW_G_S, "PUSH: RESET TO PRESET VALUE", LW_G_W, LW_WHITE);
    sq_text(r, LQ(19), LQ(120), LW_G_S, "SHIFT + PUSH ORANGE: PEDAL ON/OFF", LW_G_W, LW_WHITE);
}

const op1_screen_t SCREEN_ludwig_t2 = { lw_t2_init, lw_t2_update };
