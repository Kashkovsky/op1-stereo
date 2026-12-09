/* Clock T2 placeholder: a demoscene loop (owner 2026-11-15; concepts docs/design/coming-soon/ig-9.png (sphere),
 * ig-7.png (torus knot and scroller) and ig-10.png (terrain) in the full project; it replaces the plain "COMING SOON" in white of 2026-11-14). Core, not a feature: kennel/kn_pages.c
 * puts it on T2 only when no feature registered a T2 page, so a plugin that claims page:t2 always wins. Its push and
 * turn do nothing (they swallow the clock's encoders while it is shown).
 *
 * SN_N dots: a rotating golden-spiral sphere coloured in longitude bands (the encoder colours, lavender and yellow
 * accents), perspective (far dots dim and 1 px, near ones bright and up to a 3 px cross), an orbit ring of dim
 * dots. The whole cycle is SN_CYCLE (112) beats at the OP-1 tempo (the stock metronome's beat clock; 120 BPM when it
 * has none): the sphere scene 0..40 (sphere 16 beats, a burst outwards on each bar's downbeat, morph 4, the demo text
 * 16, morph back 4), its dots fly out and fade 40..42, the torus knot and scroller 42..78 (sn_torus), the terrain
 * 78..110 (sn_terrain), each fading in over its first half beat and out over its last, the dots fly back into the
 * sphere out of black 110..112. A long text goes on two lines (sn_layout). The demo text is "OP-1" unless the settings page's DEMO
 * page changed it (12 characters, saved as demo.text); any other text's letters are the bold outline letters of
 * soon_font.h (soon_font.py: the wordmark's style for A-Z 0-9 - ! . ?), as are the scroller's and the sign's. The "OP-1" letters are
 * bold geometric outlines (sn_outline: round O, P with a round bowl, short bar, 1 with flag and base) in the encoder
 * colours (O blue, P green, - white, 1 red), extruded: front and back outlines plus side-wall dots at two depths;
 * they sway +-13 degrees around Y and 6 in X, never smaller than 2 px. Every beat kicks the scale and brightness a
 * little. A morph unfolds left to right: each dot eases on its own (delayed by its target's x rank, 60 % of the
 * morph) along a path that swings forward, and the faster ones leave two dim trail pixels.
 * The morph runs in view space: lerp(spin x sphere_i, sway x letter_i), so the letters never take the sphere's full
 * spin. Dot i goes to a letter point matched by x rank, then by y rank within columns of 20 (init). Time comes from dt
 * (R246's frame dt: audio blocks of 64 samples since the last frame, OP1-Emulator docs/firmware/ui.md), so the page also runs while the tape and its beat clock stand still; while the clock runs, each frame snaps
 * the beat phase to it (the kick lands on the metronome's beat; which beat starts a bar is ours).
 * Drawing: R246 clears the frame (the empty usbout.svg), then the dots are written as RGB565 pixels straight into
 * the raster (op1_panel_rows layout, as plugins/dx/dx_gfx.c), far to near by eight depth buckets, and the frame-skip
 * hash gets the phase. Every pixel stays inside x 2..318, y 3..138 (docs/screen-art.md placement): the geometry is
 * sized for it at the extremes (burst + kick, sway + perspective) and a clip counts anything that would leave
 * (soon_demo_test checks the count is 0 over whole cycles on the 400 and 376 row panels).
 * Integers only, no division per dot, tables built once at the first frame (.farbss, 23.5 KB with the knot's rings, the
 * line reciprocals, the terrain's height rows and sky-sign cache, and the scenes' frame scratch, one union).
 * Lines (knot, scroller, terrain) are DDAs on the raster (sn_span: the reciprocal table, no test a pixel), clipped
 * silently to the box only where a part crosses it on purpose (flying dots, scroller window, terrain); elsewhere the
 * clip counts, as for the dots. One scene a frame: scenes hand over through black on the beat (sn_update, sn_sfade).
 * Cost on the Blackfin: harness/soon_cost.py.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#pragma GCC optimize("no-tree-loop-distribute-patterns")          /* the firmware has no memcpy / memset */
#include "../op1_synth.h"
#include "../op1_feature.h"
#include "../kn_mem.h"
#define SF_SHARED                                   /* sf_text / sf_glyph: kennel/kn_text.c's copy in the firmware */
#include "stroke_font.h"
#ifdef OP1_HOST
#include <string.h>
#endif

#define SN_N      400                       /* dots */
#define SN_RING   96                        /* orbit ring dots */
#define SN_Q      6                         /* point coordinates: units x 64 */
#define SN_R      48                        /* sphere radius, units */
#define SN_D      320                       /* camera distance, units (perspective D / (D + z)) */
#define SN_LS     300                       /* letter outline scale: Q2 design units -> Q6 units (x 1.17; 310 clips) */
#define SN_DEPTH  9                         /* letter extrusion: front at z -9, back at +9 units */
#define SN_NF     176                       /* letter dots: front outline, back outline, side-wall spots (x 2) */
#define SN_NB     128
#define SN_ND     48
#define SN_CX     160                       /* centre of x 2..318 */
#define SN_CY2    141                       /* centre of y 3..138, x 2 (70.5) */
#define SN_BEAT_DEF (22050 << 14)           /* 120 BPM in the beat clock's 1/16384 samples */
/* the picture's lead over the beat clock, ms (owner on rc17: "the animation comes a bit late"). Native (op1emu,
 * panel b, 125 BPM, 2026-11-16): a frame draws the tick engine's phase exactly (0.1 ms) right after the frame
 * hand-out; its DMA starts at the next one, 33.4 ms later; the panel scan reaches the middle about 7 ms after that
 * (14 ms a frame) and the frame then stays 33 ms. The drums sound 7.4 ms (2.8 .. 9.9) after their beat tick (the
 * step on the tick or the next one, a TX block). Mean lag of the picture behind the sound: 33.4 + 7 + 16.7 - 7.4
 * = 50 ms. 50 centres the beat frame on the hit; 33 never shows it early. The unit's panel refresh and codec are
 * not modelled: owner range 33 .. 70 */
#define SN_LEAD_MS 50
#define SN_CYCLE  112                      /* beats in the whole cycle: sphere 0..40, out 40..42, torus 42..78,
                                               terrain 78..110, the sphere back in 110..112 */
#define SN_RINGS  64                        /* torus knot: rings along the tube */
#define SN_SIDES  12                        /* vertices a ring */
#define SN_KV     (SN_RINGS * SN_SIDES)
#define SN_SEC    (SN_RINGS / 2)               /* tube sections (two rings each): sorted, filled, drawn far to near */
#define SN_TK     12                        /* knot scale, units (core curve radius 1..3, tube 0.7) */
#define SN_GX     35                        /* terrain grid: columns (-17 .. 17) */
#define SN_GZ     16                        /* and rows */
#define SN_TD     18                        /* terrain cell, units */
#define SN_TZ0    20                        /* nearest row's distance, units */
#define SN_TH     22                        /* camera height, units */
#define SN_TNEAR  12                        /* terrain rows nearer than this (units) are not drawn, */
#define SN_TFLAT  90                        /* and the land rises from flat there to full height here (far enough that few peaks need the sky clearance) */
#define SN_TLOD   10                        /* terrain rows from this one on: every other column */
#define SN_TSKY   38                        /* ridge tops stay below this y (units): under the sky sign */
#define SN_SROW   2                         /* the sign's cache starts at this panel row, 48 rows */
#define SN_ZT     192                       /* reciprocal table: view z in half units, -SN_ZT .. SN_ZT */

static const uint8_t sn_rgb[8][3] = {       /* blue, green, white, red (the encoders), lavender, yellow */
    { 0x69, 0x8E, 0xFF }, { 0x00, 0xED, 0x95 }, { 0xFF, 0xFF, 0xFF }, { 0xFF, 0x3A, 0x5D },
    { 0xDE, 0xD7, 0xFF }, { 0xF2, 0xC1, 0x4E }, { 0x7C, 0x79, 0x90 }, { 0, 0, 0 } };
static const uint8_t sn_band[8] = { 0, 0, 1, 1, 2, 4, 3, 5 };   /* longitude eighths -> colour */

/* "OP-1" as bold geometric outlines (owner 2026-11-15: rounded, like the OP-1 wordmark), design units, y down,
 * cap height 90 (-45..45), stroke 18, ink x -118..117. Rows { op, glyph, ... }: SN_MOVE x y starts a contour,
 * SN_LINE x y, SN_ARC cx cy rx ry a0 a1 (angles 8192 a turn, x = cos, y = sin), SN_CLOSE back to the start.
 * The glyph is its colour: O blue, P green, - white, 1 red. */
enum { SN_MOVE, SN_LINE, SN_ARC, SN_CLOSE };
static const int16_t sn_outline[][8] = {
    { SN_MOVE, 0, -42, 0 }, { SN_ARC, 0, -80, 0, 38, 45, 0, 8192 },                    /* O: an elliptic ring */
    { SN_MOVE, 0, -62, 0 }, { SN_ARC, 0, -80, 0, 20, 27, 0, 8192 },
    { SN_MOVE, 1, -30, 45 }, { SN_LINE, 1, -30, -45 }, { SN_LINE, 1, 0, -45 },            /* P: stem and round bowl */
    { SN_ARC, 1, 0, -20, 25, 25, -2048, 2048 }, { SN_LINE, 1, -12, 5 }, { SN_LINE, 1, -12, 45 }, { SN_CLOSE, 1 },
    { SN_MOVE, 1, -12, -27 }, { SN_LINE, 1, 0, -27 }, { SN_ARC, 1, 0, -20, 7, 7, -2048, 2048 },
    { SN_LINE, 1, -12, -13 }, { SN_CLOSE, 1 },
    { SN_MOVE, 2, 41, -8 }, { SN_LINE, 2, 63, -8 }, { SN_ARC, 2, 63, -4, 4, 4, -2048, 0 },  /* -: a short bar */
    { SN_LINE, 2, 67, 4 }, { SN_ARC, 2, 63, 4, 4, 4, 0, 2048 }, { SN_LINE, 2, 41, 8 },      /* with round corners */
    { SN_ARC, 2, 41, 4, 4, 4, 2048, 4096 }, { SN_LINE, 2, 37, -4 }, { SN_ARC, 2, 41, -4, 4, 4, 4096, 6144 },
    { SN_CLOSE, 2 },
    { SN_MOVE, 3, 89, -45 }, { SN_LINE, 3, 107, -45 }, { SN_LINE, 3, 107, 33 }, { SN_LINE, 3, 117, 33 },   /* 1: */
    { SN_LINE, 3, 117, 45 }, { SN_LINE, 3, 79, 45 }, { SN_LINE, 3, 79, 33 }, { SN_LINE, 3, 89, 33 },      /* flag, */
    { SN_LINE, 3, 89, -27 }, { SN_LINE, 3, 79, -27 }, { SN_LINE, 3, 79, -35 }, { SN_CLOSE, 3 } };          /* base */
static const int8_t sn_layer_z[4] = { -SN_DEPTH, SN_DEPTH, -SN_DEPTH / 3, SN_DEPTH / 3 };

typedef struct {
    int16_t sx[SN_N], sy[SN_N], sz[SN_N];   /* sphere, object space, Q6 units */
    int16_t lx[SN_N], ly[SN_N], lz[SN_N];   /* letter target of dot i, Q6 units */
    uint8_t col[SN_N], lcol[SN_N], jit[SN_N];
    uint8_t del[SN_N];                      /* morph delay (x rank of the target): 0 .. 102 of 256 */
    int16_t rec[2 * SN_ZT + 1];             /* D / (D + z) Q12, z in half units */
    int32_t rcp[401];                       /* lines: 2^20 / n (rcp[0] 0) */
    /* the terrain's caches, kept across frames (the knot draws in the same frames while one hands over to the other) */
    int16_t th[SN_GZ][SN_GX];               /* heights by world row (row & 15), Q4 units, before the rise */
    int32_t thr[SN_GZ];                     /* the world row each line of th holds (-1: none) */
    uint32_t sm[400][3];                    /* the sky sign, drawn once: 2 bits a pixel (1 back, 2 front), rows */
    uint8_t sc[400];                        /* SN_SROW.. down; a column's colours: front | back << 2 */
    int16_t kr[SN_RINGS][9];                /* torus knot rings: centre (Q6 units), two frame vectors (Q14) */
    union {                                 /* frame scratch, one scene's at a time */
        struct {                            /* sphere */
            int16_t px[SN_N], py[SN_N], pz[SN_N];   /* the drawn view position (init: outline vertices, x ranks) */
            int16_t link[SN_N];             /* depth bucket lists (init: vertex flags, x ranks) */
            uint8_t ee[SN_N];               /* the dot's morph (e >> 4) */
        };
        struct {                            /* knot: projected vertices, their brightness (0 turned away) */
            int16_t kx[SN_KV], ky[SN_KV];
            uint8_t kf[SN_KV];
            uint8_t kc[SN_RINGS][3];        /* a ring's colour (its band blended, the fade in), RGB */
            int16_t kz[SN_RINGS];           /* ring centre depth (sections' draw order key) */
            int16_t kcx[SN_RINGS], kcy[SN_RINGS], kcr[SN_RINGS];   /* ring centre and tube radius, Q4 pixels */
            int16_t kbb[SN_SEC][4];         /* drawn sections' boxes (pixels), in drawing order */
            uint8_t ko[SN_SEC];             /* sections far to near */
            int16_t ox[400], oy[400];       /* the orbits' near dots (Q4 pixels), drawn after the knot */
            uint16_t oc[400];
        };
        struct {                            /* terrain: projected grid, heights, the floating horizon */
            int16_t gx[SN_GX * SN_GZ], gy[SN_GX * SN_GZ];
            uint8_t gh[SN_GX * SN_GZ];
            int16_t hor[400], hor2[400];    /* per panel column: the highest row the nearer land reached */
            uint8_t tc[SN_GZ];              /* a row's columns that can reach the box: |col| <= tc */
        };
    };
} sn_tab_t;
static sn_tab_t sn kn_farbss;
static uint8_t sn_ready;
static int32_t sn_beats, sn_acc;            /* beats into the SN_CYCLE-beat cycle; time into the beat, 1/16384 samples */
static int32_t sn_len_prev;
static volatile int32_t sn_shown;           /* the cycle position the last frame drew, Q12 beats (with the lead; native checks read it) */
#ifdef OP1_HOST
static int32_t sn_lead_ms;                  /* host tests: 0 keeps the goldens; soon_demo_test sets SN_LEAD_MS */
#define SN_LEAD sn_lead_ms
#else
#define SN_LEAD SN_LEAD_MS
#endif

static uint32_t sn_isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
        b >>= 2;
    }
    return r;
}
static int32_t sn_sin(int32_t k) { return OP1_SINE_TABLE[k & 8191]; }
static int32_t sn_cos(int32_t k) { return OP1_SINE_TABLE[(k + 2048) & 8191]; }

/* cold code (the letter layout, built once per text change) in -Os: the core image is at its limit */
#pragma GCC push_options
#pragma GCC optimize ("Os")
/* ord[lo..hi) = those indices sorted by key (insertion sort, init only) */
static void sn_sort(const int16_t *key, int16_t *ord, int lo, int hi)
{
    for (int i = lo + 1; i < hi; i++) {
        const int16_t v = ord[i];
        int j = i;
        while (j > lo && key[ord[j - 1]] > key[v]) { ord[j] = ord[j - 1]; j--; }
        ord[j] = v;
    }
}

/* the outline as vertices (Q2 design units) in sn.px / sn.py; sn.link: glyph, 0x10 on a contour's first vertex */
static int sn_vertices(void)
{
    int n = 0, start = 0;
    for (unsigned r = 0; r < sizeof sn_outline / sizeof sn_outline[0]; r++) {
        const int16_t *o = sn_outline[r];
        if (o[0] == SN_MOVE || o[0] == SN_LINE || o[0] == SN_CLOSE) {
            if (o[0] == SN_MOVE) start = n;
            sn.px[n] = (int16_t)(o[0] == SN_CLOSE ? sn.px[start] : o[2] * 4);
            sn.py[n] = (int16_t)(o[0] == SN_CLOSE ? sn.py[start] : o[3] * 4);
            sn.link[n++] = (int16_t)(o[1] | (o[0] == SN_MOVE ? 0x10 : 0));
            continue;
        }
        const int steps = (o[7] - o[6]) >> 8;                                /* 32 a full turn */
        for (int j = 0; j <= steps; j++) {
            const int32_t a = o[6] + ((o[7] - o[6]) * j) / steps;
            sn.px[n] = (int16_t)(o[2] * 4 + (o[4] * 4 * sn_cos(a) >> 15));
            sn.py[n] = (int16_t)(o[3] * 4 + (o[5] * 4 * sn_sin(a) >> 15));
            sn.link[n++] = o[1];
        }
    }
    return n;
}
static int32_t sn_seglen(int v)                                                /* Q2, 0 at a contour start */
{
    if (sn.link[v] & 0x10) return 0;
    const int32_t dx = sn.px[v] - sn.px[v - 1], dy = sn.py[v] - sn.py[v - 1];
    return (int32_t)sn_isqrt((uint32_t)(dx * dx + dy * dy));
}
/* n points evenly along the whole outline (phase: Q8 of a spacing) on one layer, from letter point k */
static int sn_sample(int nv, int32_t total, int n, int32_t phase, int layer, int k)
{
    int v = 1;
    int32_t at = 0, len = sn_seglen(1);
    for (int j = 0; j < n; j++, k++) {
        const int32_t want = (j * 256 + phase) * total / (n * 256);
        while (v < nv - 1 && want >= at + len) { at += len; v++; len = sn_seglen(v); }
        const int32_t f = len ? (want - at) * 256 / len : 0;
        const int32_t x = sn.px[v - 1] * 256 + (sn.px[v] - sn.px[v - 1]) * f;        /* Q10 design units */
        const int32_t y = sn.py[v - 1] * 256 + (sn.py[v] - sn.py[v - 1]) * f;
        sn.lx[k] = (int16_t)((x >> 8) * SN_LS >> 4);
        sn.ly[k] = (int16_t)((y >> 8) * SN_LS >> 4);
        sn.jit[k] = (uint8_t)(layer << 2 | (sn.link[v] & 3));                        /* until the mapping */
    }
    return k;
}

/* ---- the demo text: the DEMO settings page edits it, the letters and the scroller show it; saved as "demo.text" ---- */
#define SN_TMAX   12                                /* characters */
static const char sn_cs[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -!.?";   /* the DEMO page's green, in order */
#define SN_NCS    41
static char sn_text[SN_TMAX + 1] = "OP-1";
static volatile uint8_t sn_gen;                     /* bumped on every change (KeyHandler, boot load) */
static uint8_t sn_built = 0xFF;                     /* the generation the letters were built from (Gfx) */
static volatile uint8_t sn_dirty;                   /* changed since the last save */
static uint32_t sn_dirty_at;                        /* audio blocks at the last change */
static int sn_cur;                                  /* the DEMO page's cursor, 0 .. length (the append slot) */
static int sn_shrunk;                               /* the text was shrunk to fit: its back and walls drawn as shadow */
static int sn_dense;                                /* shrunk under 0.6 x: the front gets the dots, drawn 3 x 3 */
static int16_t sn_zs = 60;                          /* letter depth scale (60: the full SN_DEPTH) */
static const uint8_t sn_xg[7][4] = { {2,0,2,4},{2,5,2,6},                                   /* ! and ? (not in */
                                     {0,1,1,0},{1,0,4,0},{4,0,4,3},{4,3,2,3},{2,5,2,6} };     /* the core's font) */
static const uint8_t *sn_glyph(char c, int *n)      /* stroke font segments, 4 x 6 grid */
{
    if (c == '!') { *n = 2; return sn_xg[0]; }
    if (c == '?') { *n = 5; return sn_xg[2]; }
    return sf_glyph(c, n);
}
static int sn_adv(char c) { return c == '1' || c == '.' ? 4 : 6; }
static int sn_len(const char *t) { int n = 0; while (n < SN_TMAX && t[n]) n++; return n; }
static int sn_csi(char c) { for (int i = 0; i < SN_NCS; i++) if (sn_cs[i] == c) return i; return -1; }
static int sn_is_op1(const char *t) { return t[0] == 'O' && t[1] == 'P' && t[2] == '-' && t[3] == '1' && !t[4]; }

/* ---- the bold outline letters (soon_font.h, generated by soon_font.py): the "OP-1" wordmark's style for every
 * character the DEMO page offers; O, P, - and 1 are the wordmark's own shapes. Ink widths in design units (cap height
 * 90), SN_GAP between ink boxes as in the wordmark. ---- */
#include "soon_font.h"
#define SN_GAP    12
#define SN_GPMAX  80                                    /* points a glyph, contour ends repeated (soon_font.py) */
static int16_t sn_gq[2 * SN_GPMAX];                     /* a glyph's points (Gfx thread only: off the stack) */
static uint8_t sn_gst[SN_GPMAX];
static int sn_fwid(char c) { const int i = sn_csi(c); return i < 0 ? 0 : sn_fw[i]; }
/* the gap after character i (design units, 0 after the last): SN_GAP between ink boxes, plus a side bearing for the
 * narrow ! and . so they don't crowd their neighbours. Every layout (letters, scroller, sign, tests) uses this. */
static int sn_sb(char c) { return c == '!' || c == '.' ? 7 : 0; }
static int32_t sn_gap(const char *t, int i, int n) { return i + 1 < n ? SN_GAP + sn_sb(t[i]) + sn_sb(t[i + 1]) : 0; }
static int32_t sn_twid(const char *t, int n)            /* the text's width, design units */
{
    int32_t w = 0;
    for (int i = 0; i < n; i++) w += sn_fwid(t[i]) + sn_gap(t, i, n);
    return w;
}
static int sn_inked(char c) { const int gi = sn_csi(c); return gi >= 0 && sn_fo[gi + 1] > sn_fo[gi]; }
/* the dash '-' is an outline box 32 half design units tall: where that comes out under 3.5 px its top and bottom
 * lines would close up, so its y is stretched (Q8) to 3.5 px (at most 6 x); v: 256 x 28 Q4 px / (16 half units' Q4 px) */
static int sn_ps;                                   /* (below) unit -> pixel Q12 */
static int32_t sn_dys(int32_t v) { return v < 256 ? 256 : v > 1536 ? 1536 : v; }
/* glyph gi's contours as closed polylines: q = x, y pairs (half design units from the ink box's left, cap centre
 * y 0), each contour's first point again at its end; st marks a contour's first point */
static int sn_gpts(int gi, int16_t *q, uint8_t *st)
{
    const int8_t *p = sn_fp + 2 * sn_fo[gi], *e = sn_fp + 2 * sn_fo[gi + 1];
    int n = 0, s = 0;
    for (; p < e; p += 2) {
        if (p[1] == -128) {
            if (n > s) { q[2 * n] = q[2 * s]; q[2 * n + 1] = q[2 * s + 1]; st[n++] = 0; }
            s = n;
            continue;
        }
        q[2 * n] = (int16_t)(uint8_t)p[0]; q[2 * n + 1] = p[1]; st[n] = (uint8_t)(n == s); n++;
    }
    if (n > s) { q[2 * n] = q[2 * s]; q[2 * n + 1] = q[2 * s + 1]; st[n++] = 0; }
    return n;
}
static int32_t sn_seg16(const int16_t *q, int i)         /* length of segment i-1 .. i, 1/32 design units */
{
    const int32_t dx = (q[2 * i] - q[2 * i - 2]) << 4, dy = (q[2 * i + 1] - q[2 * i - 1]) << 4;
    return (int32_t)sn_isqrt((uint32_t)(dx * dx + dy * dy));
}
static int32_t sn_glen(int gi)                           /* outline length, 1/32 design units */
{
    int16_t *q = sn_gq; uint8_t *st = sn_gst;
    const int n = sn_gpts(gi, q, st);
    int32_t L = 0;
    for (int i = 1; i < n; i++) if (!st[i]) L += sn_seg16(q, i);
    return L;
}
/* n letter points evenly along glyph gi's outline (phase: Q8 of a spacing) on one layer, from point k; xo: the
 * glyph's left edge from the text's centre (half design units), K: Q6 units a design unit, Q8 */
static int sn_gsample(int gi, int32_t xo, int32_t yo, int32_t K, int n, int32_t phase, int layer, int col, int k)
{
    int16_t *q = sn_gq; uint8_t *st = sn_gst;
    const int np = sn_gpts(gi, q, st);
    const int32_t ys = sn_cs[gi] == '-' ? sn_dys(14680064 / ((K * sn_ps) >> 8)) : 256;   /* 3.5 px tall at least */
    int32_t L = 0;
    for (int i = 1; i < np; i++) if (!st[i]) L += sn_seg16(q, i);
    int v = 1;
    int32_t at = 0, len = st[1] ? 0 : sn_seg16(q, 1);
    for (int j = 0; j < n; j++, k++) {
        const int32_t want = (j * 256 + phase) * (L >> 2) / (n * 64);
        while (v < np - 1 && want >= at + len) { at += len; v++; len = st[v] ? 0 : sn_seg16(q, v); }
        const int32_t f = len ? (want - at) * 256 / len : 0;
        const int32_t x = q[2 * v - 2] * 256 + (q[2 * v] - q[2 * v - 2]) * f;          /* Q8 half design units */
        const int32_t y = (q[2 * v - 1] * 256 + (q[2 * v + 1] - q[2 * v - 1]) * f) * ys >> 8;
        sn.lx[k] = (int16_t)(((xo << 8) + x) / 256 * K >> 9);
        sn.ly[k] = (int16_t)(((yo << 8) + y) / 256 * K >> 9);
        sn.jit[k] = (uint8_t)(layer << 2 | (col & 3));
    }
    return k;
}
/* the sphere's layout of a text: one line at most 235 design units wide (the wordmark's envelope), or two lines
 * (broken at the space nearest the middle, else in the middle) when that makes the letters at least 25 % bigger:
 * two caps and a 16-unit gap within y -48 .. 48 (the sway brings a line end near: +10 %). xl / yl: each character's ink box left and its line's centre y
 * (half design units at full size); returns K (Q6 units a design unit, Q8; 75 x 256 at full size) */
#define SN_LH     96                                    /* two lines: their height, design units (y -48 .. 48) */
static int32_t sn_layout(const char *t, int n, int32_t *xl, int32_t *yl)
{
    const int32_t W = sn_twid(t, n);
    int32_t K = W > 235 ? 75 * 256 * 235 / W : 75 * 256;
    int brk = 0;
    if (n >= 4) {                                       /* the best break: the line 2 starts at character b */
        int32_t best = 1 << 30;
        for (int i = 1; i < n - 1; i++) {
            if (t[i] != ' ') continue;
            const int32_t a = sn_twid(t, i), b = sn_twid(t + i + 1, n - i - 1), m = a > b ? a : b;
            if (m < best) { best = m; brk = i + 1; }
        }
        if (!brk) {
            brk = n / 2;
            const int32_t a = sn_twid(t, brk), b = sn_twid(t + brk, n - brk);
            best = a > b ? a : b;
        }
        int32_t K2 = 75 * 256 * 235 / best;
        if (K2 > 75 * 256 * SN_LH / 196) K2 = 75 * 256 * SN_LH / 196;
        if (K2 * 4 > K * 5) K = K2; else brk = 0;
    }
    for (int ln = 0, s = 0; ln < (brk ? 2 : 1); ln++) {
        const int e = brk ? (ln ? n : (t[brk - 1] == ' ' ? brk - 1 : brk)) : n;
        int32_t x = -sn_twid(t + s, e - s);
        for (int i = s; i < n; i++) {
            xl[i] = x; yl[i] = brk ? (ln ? 106 : -106) : 0;
            if (i < e) x += 2 * (sn_fwid(t[i]) + sn_gap(t + s, i - s, e - s));
        }
        s = brk;
    }
    return K;
}
/* the letter targets of any text but "OP-1": its glyphs laid out by sn_layout; every glyph gets dots by its outline
 * length, at least a few a layer. A full-size text gets the front dense enough for about 3 units between dots, the
 * rest on the back and the side walls (a shrunk text's back and walls drawn as a shadow); one shrunk under 0.6 x puts
 * all but 4 a glyph (at least 10 %) on the front, drawn 3 x 3, and the rest on the back.
 * 0: no ink */
static int sn_text_targets(const char *t)
{
    const int n = sn_len(t);
    int32_t L[SN_TMAX], tot = 0, xl[SN_TMAX], yl[SN_TMAX];
    int G = 0;
    for (int i = 0; i < n; i++) {
        const int gi = sn_csi(t[i]);
        L[i] = gi >= 0 && sn_fo[gi + 1] > sn_fo[gi] ? sn_glen(gi) : 0;
        tot += L[i];
        if (L[i]) G++;
    }
    if (!G) return 0;
    const int32_t K = sn_layout(t, n, xl, yl);
    sn_shrunk = K < 75 * 256;
    sn_zs = (int16_t)(30 + 30 * K / (75 * 256));            /* depth: half the shrink, so long texts keep their 3D */
    int nf = (int)(((tot >> 5) * K >> 14) / 3), nd, nb;      /* outline in units / 3 */
    sn_dense = K < 75 * 256 * 3 / 5;                        /* under 0.6 x: the dots sit far apart */
    if (sn_dense) { nb = 4 * G < SN_N / 10 ? SN_N / 10 : 4 * G; nf = SN_N - nb; nd = 0; }   /* the back: 4 a glyph */
    else {                                                  /* front, back and walls as "OP-1" */
        if (nf < SN_NF) nf = SN_NF;
        if (nf > SN_N * 7 / 10) nf = SN_N * 7 / 10;
        nd = (SN_N - nf) * 3 / 22; nb = SN_N - nf - 2 * nd;
    }
    const int cnt[4] = { nf, nb, nd, nd };
    static const int16_t ph[4] = { 128, 0, 64, 64 };
    int k = 0;
    for (int layer = 0; layer < 4; layer++) {
        const int N = cnt[layer];
        if (!N) continue;
        int mn = layer == 0 ? 10 : layer == 1 ? 4 : 1;
        if (mn * G > N) mn = N / G;
        int got[SN_TMAX], sum = 0;
        for (int i = 0; i < n; i++) { got[i] = L[i] ? mn + (N - mn * G) * (L[i] >> 4) / (tot >> 4) : 0; sum += got[i]; }
        for (int i = 0; i < n && sum < N; i++) if (L[i]) { got[i]++; sum++; }
        int col = 0;
        for (int i = 0; i < n; i++)
            if (L[i]) { k = sn_gsample(sn_csi(t[i]), xl[i], yl[i], K, got[i], ph[layer], layer, col, k); col++; }
    }
    return k == SN_N;
}

/* the letter targets of the text (the sphere is built once; this again when the text changes) */
static int sn_tok, sn_sok;                          /* the terrain's height rows (sn.th), the sky sign (sn.sm) are valid */
static int sn_live;                                 /* this frame's raster is shown (a frame-skip record frame: not) */
static int sn_sx0, sn_sx1, sn_srows;                /* the sign's columns, the panel it was drawn for */
static void sn_sign(void);
static void sn_letters(const char *t)
{
    sn_sok = 0;                                         /* a new text: a new sign */
    /* letters: front and back outlines (the back half a spacing on) and side-wall spots (two depths each). "OP-1"
     * is the wordmark (sn_outline, the approved letters); any other text the bold outline letters (soon_font.h) */
    sn_zs = 60; sn_shrunk = 0; sn_dense = 0;
    if (sn_is_op1(t) || !sn_text_targets(t)) {
        sn_shrunk = 0; sn_dense = 0;
        sn_zs = 60;
        const int nv = sn_vertices();
        int32_t total = 0;
        for (int v = 1; v < nv; v++) total += sn_seglen(v);
        int k = sn_sample(nv, total, SN_NF, 128, 0, 0);
        k = sn_sample(nv, total, SN_NB, 0, 1, k);
        k = sn_sample(nv, total, SN_ND, 64, 2, k);
        sn_sample(nv, total, SN_ND, 64, 3, k);
    }
    /* dot i -> a letter point: both sorted by x, then in columns of 20 by y, matched rank for rank, so the sphere
     * unfolds sideways into the letters without dots crossing; the target's x rank delays the dot's morph */
    int16_t *lord = sn.link, *sord = sn.pz;
    for (int i = 0; i < SN_N; i++) { lord[i] = (int16_t)i; sord[i] = (int16_t)i; }
    sn_sort(sn.lx, lord, 0, SN_N);
    sn_sort(sn.sx, sord, 0, SN_N);
    for (int c = 0; c < SN_N; c += 20) { sn_sort(sn.ly, lord, c, c + 20); sn_sort(sn.sy, sord, c, c + 20); }
    for (int i = 0; i < SN_N; i++) { sn.px[i] = sn.lx[i]; sn.py[i] = sn.ly[i]; sn.ee[i] = sn.jit[i]; }
    for (int r = 0; r < SN_N; r++) {
        const int d = sord[r], l = lord[r];
        sn.lx[d] = sn.px[l]; sn.ly[d] = sn.py[l];
        sn.lz[d] = (int16_t)((sn_layer_z[sn.ee[l] >> 2] * sn_zs / 60) << SN_Q);
        sn.lcol[d] = (uint8_t)((sn.ee[l] & 3) | (sn_shrunk && (sn.ee[l] >> 2) ? 4 : 0));   /* 4: a shrunk text's back / wall dot */
        sn.del[d] = (uint8_t)(r * 102 / SN_N);
    }
    for (int i = 0; i < SN_N; i++) sn.jit[i] = (uint8_t)(64 + ((i * 97 + 31) & 127));   /* burst 0.5 .. 1.5 (x 128) */
}

static void sn_build(void)
{
    /* sphere: golden spiral, y from top to bottom, longitude i x 3129 / 8192 turns (the golden angle) */
    for (int i = 0; i < SN_N; i++) {
        const int32_t y = 32768 - (2 * i + 1) * 32768 / SN_N;                 /* Q15 */
        const int32_t r = (int32_t)sn_isqrt((uint32_t)((1 << 30) - y * y));  /* Q15 */
        const int32_t a = (i * 3129) & 8191;
        sn.sx[i] = (int16_t)((r * sn_cos(a) >> 15) * (SN_R << SN_Q) >> 15);
        sn.sz[i] = (int16_t)((r * sn_sin(a) >> 15) * (SN_R << SN_Q) >> 15);
        sn.sy[i] = (int16_t)(y * (SN_R << SN_Q) >> 15);
        sn.col[i] = sn_band[a >> 10];
    }
    for (int n = 1; n <= 400; n++) sn.rcp[n] = (1 << 20) / n;
    for (int z2 = -SN_ZT; z2 <= SN_ZT; z2++) sn.rec[z2 + SN_ZT] = (int16_t)(SN_D * 2 * 4096 / (SN_D * 2 + z2));
    /* the (2,3) torus knot: C(t) = ((2 + cos 3t) cos 2t, (2 + cos 3t) sin 2t, sin 3t); it lies on a torus, whose unit
     * normal there (cos 3t cos 2t, cos 3t sin 2t, sin 3t) is one frame vector; the other is tangent x normal */
    for (int r = 0; r < SN_RINGS; r++) {
        const int32_t t = r * 8192 / SN_RINGS;
        const int32_t c2 = sn_cos(2 * t), s2 = sn_sin(2 * t), c3 = sn_cos(3 * t), s3 = sn_sin(3 * t);   /* Q15 */
        const int32_t rr = 2 * 32768 + c3;                                     /* Q15, 1 .. 3 */
        int16_t *k = sn.kr[r];
        k[0] = (int16_t)((rr * (c2 >> 3) >> 12) * (SN_TK << SN_Q) >> 15);
        k[1] = (int16_t)((rr * (s2 >> 3) >> 12) * (SN_TK << SN_Q) >> 15);
        k[2] = (int16_t)(s3 * (SN_TK << SN_Q) >> 15);
        const int32_t nx = c3 * c2 >> 15, ny = c3 * s2 >> 15, nz = s3;         /* Q15 */
        const int32_t tx = (-3 * (s3 * c2 >> 15) - 2 * ((rr >> 3) * (s2 >> 3) >> 9)) >> 4;   /* Q11 */
        const int32_t ty = (-3 * (s3 * s2 >> 15) + 2 * ((rr >> 3) * (c2 >> 3) >> 9)) >> 4;
        const int32_t tz = (3 * c3) >> 4;
        const int32_t bx = (ty * nz - tz * ny) >> 15, by = (tz * nx - tx * nz) >> 15, bz = (tx * ny - ty * nx) >> 15;
        const int32_t bl = (int32_t)sn_isqrt((uint32_t)(bx * bx + by * by + bz * bz));
        k[3] = (int16_t)(nx >> 1); k[4] = (int16_t)(ny >> 1); k[5] = (int16_t)(nz >> 1);
        k[6] = (int16_t)(bl ? bx * 16384 / bl : 0); k[7] = (int16_t)(bl ? by * 16384 / bl : 0); k[8] = (int16_t)(bl ? bz * 16384 / bl : 0);
    }
    sn_ready = 1;
}
static void sn_text_check(void)                     /* Gfx, each frame: rebuild the letters when the text changed */
{
    const uint8_t g = sn_gen;
    if (g == sn_built) return;
    sn_built = g;
    char t[SN_TMAX + 1];
    const int n = sn_len(sn_text);
    for (int i = 0; i < n; i++) t[i] = sn_text[i];
    t[n] = 0;
    sn_letters(t);
}
#pragma GCC pop_options

/* ---- the frame ---- */
static uint16_t *sn_fb;
static int sn_rows, sn_x0, sn_x1, sn_y0, sn_y1, sn_ps;   /* panel rows, allowed pixel box, unit -> pixel Q12 */
static int sn_quiet;                                       /* parts that cross the box on purpose: clipped silently */
static int32_t sn_cy2 = SN_CY2, sn_fade = 4096;            /* projection centre y (x 2); brightness of the scene, Q12 */
static int32_t sn_sf = 4096;                               /* the knot's and the land's fade from / to black, Q12 */
uint32_t sn_clipped;                                       /* pixels the margin clip dropped where nothing should (tests: 0) */

static void sn_px(int x, int y, uint16_t v)
{
    if (x < sn_x0 || x > sn_x1 || y < sn_y0 || y > sn_y1) { if (!sn_quiet) { sn_clipped++; } return; }
    sn_fb[(sn_rows - 1 - x) * 256 + y] = v;
}
static uint16_t sn_565(int c0, int c1, int32_t e, int32_t lum)   /* colour c0 -> c1 by e (Q12), x lum (Q8) */
{
    const uint8_t *a = sn_rgb[c0], *b = sn_rgb[c1];
    int32_t r = a[0] + ((b[0] - a[0]) * e >> 12), g = a[1] + ((b[1] - a[1]) * e >> 12), u = a[2] + ((b[2] - a[2]) * e >> 12);
    lum = lum * sn_fade >> 12;
    r = r * lum >> 8; g = g * lum >> 8; u = u * lum >> 8;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (u > 255) u = 255;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | u >> 3);
}
/* view position (Q6 units, z away from the viewer) -> panel pixel centre (Q4 pixels) */
static int sn_project(int32_t x, int32_t y, int32_t z, int32_t *px, int32_t *py)
{
    int32_t zi = z >> (SN_Q - 1);
    if (zi < -SN_ZT) zi = -SN_ZT;
    if (zi > SN_ZT) zi = SN_ZT;
    const int32_t k = sn.rec[zi + SN_ZT];
    *px = ((SN_CX << SN_Q) + (x * k >> 12)) * sn_ps >> (12 + SN_Q - 4);
    *py = ((sn_cy2 << (SN_Q - 1)) + (y * k >> 12)) * sn_ps >> (12 + SN_Q - 4);
    return zi;
}
static void sn_dot(int32_t px, int32_t py, int size, uint16_t v)    /* centre Q4 pixels; size 1, 2, 3 (a cross) or 4 (3 x 3) */
{
    if (size == 4) {
        const int x = px >> 4, y = py >> 4;
        for (int j = -1; j <= 1; j++) { sn_px(x - 1, y + j, v); sn_px(x, y + j, v); sn_px(x + 1, y + j, v); }
        return;
    }
    if (size == 2) {
        const int x = (px - 8) >> 4, y = (py - 8) >> 4;
        sn_px(x, y, v); sn_px(x + 1, y, v); sn_px(x, y + 1, v); sn_px(x + 1, y + 1, v);
        return;
    }
    const int x = px >> 4, y = py >> 4;
    sn_px(x, y, v);
    if (size == 3) { sn_px(x - 1, y, v); sn_px(x + 1, y, v); sn_px(x, y - 1, v); sn_px(x, y + 1, v); }
}

/* the orbit ring's far (far = 1) or near half: a circle of radius 1.5 R tilted by (crt, srt), turned by a */
static void sn_ring(int on, int far, int32_t a, int32_t crt, int32_t srt, uint16_t c)
{
    if (!on) return;
    const int32_t rr = (SN_R * 3 / 2) << SN_Q;
    for (int i = 0; i < SN_RING; i++) {
        const int32_t k = a + (i * 2731 >> 5);                  /* 8192 / 96 a dot */
        const int32_t x = rr * sn_cos(k) >> 15, zr = rr * sn_sin(k) >> 15, z = zr * crt >> 15;
        if ((z >= 0) != far) continue;
        int32_t px, py;
        sn_project(x, -(zr * srt) >> 15, z, &px, &py);
        sn_dot(px, py, 1, c);
    }
}

static int32_t sn_ease(int32_t u)           /* smoothstep, Q12 */
{
    if (u <= 0) return 0;
    if (u >= 4096) return 4096;
    return (u * u >> 12) * (3 * 4096 - 2 * u) >> 12;
}

/* the clock: dt audio blocks at the tempo, snapped to the beat clock while it runs */
/* ---- the beat the drums play on (2026-11-15, the owner on rc14: "not beat-synced with a drum beat running") ----
 * The metronome's beat clock is not it: with the tempo sync mode != 0 (the default, 1) tempo_recompute_clock
 * (0x01A5E7E4) makes it follow the tape (metronome_set_tempo 0x019DE8F0, byte 0x01AADAD0), so while the tape is
 * stopped it stands still, and on PLAY it restarts at the play position. The sequencers play on R246's tick engine
 * (sequencer_tick 0x01A0D2C0, OP1-Emulator docs/firmware/sequencers.md): 96 ticks a beat, counter C 0..47
 * (0x018C1884) passed to the current mode's player, which runs only while its mode's flag is on (0x01AB3140 drum,
 * 0x01AB3141 synth; mode 0x01DE4C40 == 1 drum). It follows the internal tempo, the tape speed and MIDI clock in.
 * Every stock player starts on a tick with C == 0 (armed, then running: pattern 0x01DE33D0, endless 0x01CF0959,
 * finger 0x01DDC598, sketch 0x01CFE8BC, arp 0x01DF554C; tombola has no start), and its step 0 is the bar's first
 * beat. A kennel sequencer type is followed through op1_seq_playing (its start), op1_seq_position (its song position
 * every tick: composer, euclid, dots, peal, oracle) or else from its first tick after SEQ on. kn_soon_clock (audio
 * thread, every block, from kennel/kn_core.c kn_features_tick) counts the ticks (C's steps, mod 48, so a late block
 * loses none) and keeps the tick the playing sequencer started on. The page then runs on: a playing sequencer's
 * ticks from its start (beat 1 of a bar on its step 0); else the tape's grid while the tape plays (a beat every
 * beat length from tape position 0); else its own time, snapped to the metronome while that runs. */
#ifndef OP1_HOST
#define SN_SEQ_C      (*(volatile int32_t *)0x018C1884)
#define SN_SEQ_ACC    (*(volatile int32_t *)0x01AB3170)        /* samples << 18 towards the next tick */
#define SN_SEQ_THR    (*(volatile int32_t *)0x01B60524)        /* one tick, samples << 18 */
#define SN_SEQ_DRUM   (*(volatile int32_t *)0x01DE4C40 == 1)
#define SN_SEQ_ON(d)  (((volatile uint8_t *)0x01AB3140)[(d) ? 0 : 1])
#define SN_SEQ_TYPE(d) (*(volatile int32_t *)((d) ? 0x01AB3148 : 0x01AB3144))
#define SN_SEQ_BYTE(a) (*(volatile uint8_t *)(a))
#define SN_TAPE_RUN   (*(volatile int32_t *)0xFF802960)        /* 1 recording, 2 playing */
#define SN_TAPE_POS   ((int32_t)(*(volatile uint32_t *)0xFF802974 >> 6))
#else
struct sn_r246 { int32_t c, acc, thr, drum, type[2], tape_run, tape_pos; uint8_t on[2], start[6]; } sn_r246;
#define SN_SEQ_C      sn_r246.c
#define SN_SEQ_ACC    sn_r246.acc
#define SN_SEQ_THR    sn_r246.thr
#define SN_SEQ_DRUM   sn_r246.drum
#define SN_SEQ_ON(d)  sn_r246.on[(d) ? 0 : 1]
#define SN_SEQ_TYPE(d) sn_r246.type[(d) ? 1 : 0]
#define SN_SEQ_BYTE(a) sn_r246.start[(a) - 1]
#define SN_TAPE_RUN   sn_r246.tape_run
#define SN_TAPE_POS   sn_r246.tape_pos
#endif
#ifndef OP1_HOST
static const uint32_t sn_start_byte[6] = { 0x01DE33D0, 0x01CF0959, 0, 0x01DDC598, 0x01CFE8BC, 0x01DF554C };
#else
static const uint32_t sn_start_byte[6] = { 1, 2, 0, 4, 5, 6 };            /* sn_r246.start[i - 1] */
#endif
int kn_seq_custom(int mode) __attribute__((weak));       /* kennel/kn_seq.c: the mode's kennel type (index + 1), 0 = stock */
static struct {
    volatile int32_t ticks, origin;                       /* ticks counted; the tick the playing sequencer started */
    volatile uint8_t playing, prev;                       /* a sequencer plays now; a stock player ran last block */
    volatile int8_t kstart[2];                            /* op1_seq_playing: C of the start, -1 stopped, -2 taken */
    int32_t c_prev;
    volatile uint32_t kpos[2];                            /* op1_seq_position's last report (SN_KP_*), 0 = none */
    uint8_t kact[2], kexpl[2], kbypos[2], kfresh[2], kseq[2], klock[2];   /* per mode, audio thread only */
} sn_clk = { 0, 0, 0, 0, { -1, -1 }, 0, { 0, 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 } };
/* op1_seq_position's report in one word (one store, read whole by the audio thread): bit 31 playing, 30..23 a
 * sequence number (a new report), 22..17 the counter, 16..0 the position mod SN_CYCLE x 96 (10752, a whole number of
 * bars: 28) */
#define SN_KP_PLAY    0x80000000u
#define SN_KP_SEQ(w)  ((uint8_t)((w) >> 23))
#define SN_KP_C(w)    ((int32_t)((w) >> 17 & 63))
#define SN_KP_POS(w)  ((int32_t)((w) & 0x1FFFF))
#define SN_BAR        384                                 /* ticks a 4/4 bar */

/* kennel sequencer types, from the player's tick (sequencer thread). op1_seq_playing: the pattern started (its step
 * 0, a bar's first beat) at the tick with counter c, or stopped (c < 0). op1_seq_position: this tick (counter c) is
 * `pos` ticks after the type's bar 1 beat 1 (pos >= 0; a song position, any length), or the type plays nothing now
 * (pos < 0). A type that calls neither is followed from its first tick after SEQ comes on (kn_soon_clock). */
void op1_seq_playing(int mode, int counter)
{
    sn_clk.kstart[mode & 1] = (int8_t)(counter < 0 ? -1 : counter % 48);
}
void op1_seq_position(int mode, int counter, int pos)
{
    static uint8_t seq[2];
    const int m = mode & 1;
    const uint8_t q = ++seq[m];
    uint32_t w = (uint32_t)q << 23 | (uint32_t)((counter % 48 + 48) % 48) << 17;
    if (pos >= 0) w |= SN_KP_PLAY | (uint32_t)(pos % (SN_CYCLE * 96));
    sn_clk.kpos[m] = w;
}
/* a kennel type's beat: an explicit start (op1_seq_playing) wins, then a position, else the first tick after SEQ on.
 * A position sets the whole origin when the type starts; while it plays, only the bar is kept (the origin moves by
 * the nearest whole-bar difference), so a song's section wrap or jump (composer: 8 bars, the cycle is 28) does not
 * throw the page back, and a part paused while the other mode was shown comes back on its bar. */
kn_audio_text static int sn_kennel(int m, int a, int on, int32_t c, int32_t d, int32_t t)
{
    if (a != sn_clk.kact[m]) {                            /* another type: forget how the last one reported */
        sn_clk.kact[m] = (uint8_t)a; sn_clk.kexpl[m] = sn_clk.kbypos[m] = sn_clk.klock[m] = 0; sn_clk.kfresh[m] = 1;
        sn_clk.kstart[m] = -1; sn_clk.kseq[m] = SN_KP_SEQ(sn_clk.kpos[m]);
    }
    if (!on) { sn_clk.kfresh[m] = 1; sn_clk.klock[m] = 0; return 0; }
    const int k = sn_clk.kstart[m];
    if (k != -1) sn_clk.kexpl[m] = 1;
    if (sn_clk.kexpl[m]) {
        if (k >= 0) {                                     /* started at counter k: R246 steps C after the call */
            int32_t back = c - k - 1;
            if (back < 0) back += 48;
            if (back == 47) back = -1;
            sn_clk.origin = t - back;
            sn_clk.kstart[m] = -2;
        }
        return k != -1;
    }
    const uint32_t w = sn_clk.kpos[m];
    if (SN_KP_SEQ(w) != sn_clk.kseq[m]) {                 /* a new position report */
        sn_clk.kseq[m] = SN_KP_SEQ(w); sn_clk.kbypos[m] = 1;
        if (!(w & SN_KP_PLAY)) { sn_clk.klock[m] = 0; return 0; }
        int32_t back = c - SN_KP_C(w) - 1;               /* C is k + 1 after the tick with counter k */
        if (back < 0) back += 48;
        if (back == 47) back = -1;                        /* reported, C not stepped yet: the tick counts next block */
        const int32_t o = t - back - SN_KP_POS(w);
        if (!sn_clk.klock[m]) sn_clk.origin = o;
        else {
            int32_t e = (o - sn_clk.origin) % SN_BAR;
            if (e < 0) e += SN_BAR;
            if (e >= SN_BAR / 2) e -= SN_BAR;
            sn_clk.origin += e;
        }
        sn_clk.klock[m] = 1;
        return 1;
    }
    if (sn_clk.kbypos[m]) return sn_clk.klock[m];
    if (sn_clk.kfresh[m]) {                               /* the type's first tick since SEQ came on */
        if (d <= 0) return 0;
        sn_clk.origin = t - d + 1;
        sn_clk.kfresh[m] = 0;
    }
    return 2;                                             /* a guess: the tape's grid wins while the tape plays */
}
kn_audio_text void kn_soon_clock(void)
{
    const int32_t c = SN_SEQ_C;
    int32_t d = c - sn_clk.c_prev;
    if (d < 0) d += 48;
    sn_clk.c_prev = c;
    const int32_t t = sn_clk.ticks + d;
    sn_clk.ticks = t;
    const int drum = SN_SEQ_DRUM, m = drum ? 1 : 0;
    const int on = SN_SEQ_ON(drum), type = SN_SEQ_TYPE(drum);
    const int a = type == 3 && kn_seq_custom ? kn_seq_custom(m) : 0;
    int play = 0;
    if (a) {
        play = sn_kennel(m, a, on, c, d, t);
        sn_clk.prev = 0;
    } else if (on && (uint32_t)type < 6 && sn_start_byte[type]) {
        const int run = SN_SEQ_BYTE(sn_start_byte[type]) != 0;
        if (run && !sn_clk.prev) sn_clk.origin = t - c;   /* it started at the last C == 0 */
        sn_clk.prev = (uint8_t)run;
        play = run;
    }
    if (!a) { sn_clk.kfresh[m] = 1; sn_clk.klock[m] = 0; }  /* a stock player (or none): a kennel type starts afresh */
    sn_clk.playing = (uint8_t)play;
}

/* the cycle position (Q12 beats, 0 .. SN_CYCLE x 4096) when something plays in time, else -1 */
static int32_t sn_locked(int32_t len)
{
    const int32_t run = SN_TAPE_RUN, bs = len >> 14;      /* samples a beat */
    if (sn_clk.playing && !(sn_clk.playing == 2 && (run == 1 || run == 2))) {
        int32_t p = (sn_clk.ticks - sn_clk.origin) % (SN_CYCLE * 96);
        if (p < 0) p += SN_CYCLE * 96;
        int32_t fq = 0;                                   /* the tick engine's way to the next tick, Q12 */
        const int32_t acc = SN_SEQ_ACC, thr = SN_SEQ_THR;
        if (thr > 0x1000 && acc > 0 && acc < thr) fq = (acc >> 8) * 4096 / (thr >> 8);
        return (p * 4096 + fq) / 96;
    }
    if ((run == 1 || run == 2) && bs > 0) {
        const int32_t pos = SN_TAPE_POS;
        return (pos / bs) % SN_CYCLE * 4096 + (pos % bs) * 4096 / bs;
    }
    return -1;
}

static void sn_time(int dt, int32_t *len_out)
{
    op1_beat_t b;
    op1_beat_clock(&b);
    int32_t len = b.len;
    if (len < 180633600 || len > 1083801600) len = SN_BEAT_DEF;                 /* 240 .. 40 BPM, else 120 */
    if (sn_len_prev && len != sn_len_prev)                                      /* new tempo: keep the beat fraction */
        sn_acc = (sn_acc / (sn_len_prev >> 12)) * (len >> 12);
    sn_len_prev = len;
    if (dt < 0) dt = 0;
    if (dt > 200) dt = 200;                                                     /* 0.29 s at most */
    sn_acc += dt * (64 << 14);                                                  /* one 64-sample block, x 16384 */
    if (b.len == len && b.step > 0 && b.next >= 0 && b.next <= len) {          /* the metronome's phase */
        int32_t d = (len - b.next) - sn_acc;
        while (d > len / 2) d -= len;
        while (d < -len / 2) d += len;
        sn_acc += d;
    }
    while (sn_acc >= len) { sn_acc -= len; sn_beats++; }
    while (sn_acc < 0) { sn_acc += len; sn_beats--; }
    while (sn_beats >= SN_CYCLE) sn_beats -= SN_CYCLE;
    while (sn_beats < 0) sn_beats += SN_CYCLE;
    const int32_t T = sn_locked(len);                                           /* the drums' beat wins */
    if (T >= 0) { sn_beats = T >> 12; sn_acc = (T & 4095) * (len >> 12); }
    *len_out = len;
}

/* ---- lines (torus, scroller, terrain): Bresenham on panel pixels; in quiet mode clipped to the box first ---- */
static int sn_code(int x, int y) { return (x < sn_x0) | (x > sn_x1) << 1 | (y < sn_y0) << 2 | (y > sn_y1) << 3; }
static int sn_clipline(int *ax, int *ay, int *bx, int *by)    /* Cohen-Sutherland: divides only for a crossing */
{
    int ca = sn_code(*ax, *ay), cb = sn_code(*bx, *by);
    for (int it = 0; it < 4; it++) {
        if (!(ca | cb)) return 1;
        if (ca & cb) return 0;
        const int c = ca ? ca : cb, dx = *bx - *ax, dy = *by - *ay;
        int x, y;
        if (c & 1) { x = sn_x0; y = *ay + dy * (x - *ax) / dx; }
        else if (c & 2) { x = sn_x1; y = *ay + dy * (x - *ax) / dx; }
        else if (c & 4) { y = sn_y0; x = *ax + dx * (y - *ay) / dy; }
        else { y = sn_y1; x = *ax + dx * (y - *ay) / dy; }
        if (c == ca) { *ax = x; *ay = y; ca = sn_code(x, y); } else { *bx = x; *by = y; cb = sn_code(x, y); }
    }
    return !(ca | cb);
}
/* a line between two pixels inside the box, straight into the raster: a DDA along the longer axis (the other one in
 * Q20 steps from the reciprocal table, rounded), no test a pixel */
static void sn_span(int x0, int y0, int x1, int y1, uint16_t c, int thick)
{
    uint16_t *q = sn_fb + (sn_rows - 1 - x0) * 256 + y0;
    const int adx = x1 > x0 ? x1 - x0 : x0 - x1, ady = y1 > y0 ? y1 - y0 : y0 - y1;
    int32_t acc = 1 << 19;
    if (adx >= ady) {                                           /* along x: the raster's columns */
        const int32_t st = (y1 - y0) * sn.rcp[adx];
        const int qx = x1 >= x0 ? -256 : 256;
        if (thick) for (int i = 0; i <= adx; i++) { uint16_t *r = q + (acc >> 20); r[0] = c; r[1] = c; q += qx; acc += st; }
        else for (int i = 0; i <= adx; i++) { q[acc >> 20] = c; q += qx; acc += st; }
    } else {                                                    /* along y: down the raster's rows */
        const int32_t st = (x0 - x1) * sn.rcp[ady];             /* panel x up = raster column down */
        const int sy = y1 >= y0 ? 1 : -1;
        if (thick) for (int i = 0; i <= ady; i++) { uint16_t *r = q + ((acc >> 20) << 8); r[0] = c; r[1] = c; q += sy; acc += st; }
        else for (int i = 0; i <= ady; i++) { q[(acc >> 20) << 8] = c; q += sy; acc += st; }
    }
}
static void sn_line(int32_t ax, int32_t ay, int32_t bx, int32_t by, uint16_t c, int thick)   /* Q4 pixels */
{
    int x0 = ax >> 4, y0 = ay >> 4, x1 = bx >> 4, y1 = by >> 4;
    if (sn_quiet && !sn_clipline(&x0, &y0, &x1, &y1)) return;
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    const int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    if (sn_code(x0, y0) | sn_code(x1, y1) | (thick && (y0 >= sn_y1 || y1 >= sn_y1))) {   /* an end outside: by pixel */
        for (;;) {
            sn_px(x0, y0, c);
            if (thick) sn_px(x0, y0 + 1, c);
            if (x0 == x1 && y0 == y1) break;
            const int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
        return;
    }
    sn_span(x0, y0, x1, y1, c, thick);
}
static int32_t sn_u2p(int32_t u) { return u * sn_ps >> (12 + SN_Q - 4); }   /* Q6 units -> Q4 pixels */
static int32_t sn_kick(int32_t f) { const int32_t inv = 4096 - f; return inv * inv >> 12; }   /* (1 - f)^2 */

/* ---- outline letters on the raster: glyph gi centred on (ox, oy), Q4 pixels; its points (x, y), half design units
 * from the glyph's centre, land at (ox + (m0 x + m1 y) >> 16, oy + (m2 x + m3 y) >> 16) ---- */
/* glyph gi centred on (ox, oy), matrix m (Q16, half design units -> Q4 pixels, scale M along its rows). Points
 * closer than 1.5 pixels to the last one drawn are left out before they are transformed (a contour's last point
 * never); a glyph inside the box draws straight into the raster. */
static void sn_fdraw(int gi, int32_t ox, int32_t oy, const int32_t *m, int32_t M, uint16_t c)
{
    int16_t *q = sn_gq; uint8_t *st = sn_gst;
    const int n = sn_gpts(gi, q, st), w = sn_fw[gi];
    const int32_t dq = (24 << 16) / M;                         /* the skip distance, half design units */
    const int32_t ex = (((m[0] < 0 ? -m[0] : m[0]) * w + (m[1] < 0 ? -m[1] : m[1]) * 92) >> 16) + 2;   /* the ink box's */
    const int32_t ey = (((m[2] < 0 ? -m[2] : m[2]) * w + (m[3] < 0 ? -m[3] : m[3]) * 92) >> 16) + 2;   /* reach, Q4 px */
    const int in = !(sn_code((ox - ex) >> 4, (oy - ey) >> 4) | sn_code((ox + ex) >> 4, (oy + ey) >> 4));
    int32_t lx = 0, ly = 0, lqx = 0, lqy = 0;
    const int32_t ys = sn_cs[gi] == '-' ? sn_dys(29360128 / M) : 256;      /* the dash: 3.5 px tall at least */
    for (int i = 0; i < n; i++) {
        const int32_t x = q[2 * i] - w, y = ys == 256 ? q[2 * i + 1] : q[2 * i + 1] * ys >> 8;
        if (!st[i]) {
            const int last = i + 1 == n || st[i + 1];
            if (!last && (x > lqx ? x - lqx : lqx - x) + (y > lqy ? y - lqy : lqy - y) < dq) continue;
        }
        const int32_t px = ox + ((m[0] * x + m[1] * y) >> 16), py = oy + ((m[2] * x + m[3] * y) >> 16);
        if (!st[i]) {
            if (in) sn_span(lx >> 4, ly >> 4, px >> 4, py >> 4, c, 0);
            else sn_line(lx, ly, px, py, c, 0);
        }
        lx = px; ly = py; lqx = x; lqy = y;
    }
}
static int32_t sn_fscale(int32_t cap) { return ((cap * sn_ps >> 12) << 14) / 180; }   /* cap Q6 units -> Q16 matrix */

/* a convex quad (Q4 pixel corners) filled black: the knot's tube hides what lies behind it. Scanned by panel
 * column, so each span runs along the raster's rows (y is the raster's fast direction); one divide an edge. */
static void sn_fillq(const int32_t *qx, const int32_t *qy, int fx0, int fx1, int fy0, int fy1)
{
    int32_t xa = qx[0], xb = qx[0];
    for (int i = 1; i < 4; i++) { if (qx[i] < xa) xa = qx[i]; if (qx[i] > xb) xb = qx[i]; }
    int c0 = (xa - 8 + 15) >> 4, c1 = (xb - 8) >> 4;
    if (c0 < sn_x0) c0 = sn_x0;
    if (c1 > sn_x1) c1 = sn_x1;
    if (c0 < fx0) c0 = fx0;                                    /* only over the overlap */
    if (c1 > fx1) c1 = fx1;
    if (fy0 < sn_y0) fy0 = sn_y0;
    if (fy1 > sn_y1) fy1 = sn_y1;
    if (c1 - c0 > 31) c1 = c0 + 31;
    if (c1 < c0) return;
    int32_t yt[32], yb[32];
    for (int c = 0; c <= c1 - c0; c++) { yt[c] = 1 << 20; yb[c] = -(1 << 20); }
    for (int i = 0; i < 4; i++) {
        int32_t x0 = qx[i], y0 = qy[i], x1 = qx[(i + 1) & 3], y1 = qy[(i + 1) & 3];
        if (x0 == x1) continue;
        if (x0 > x1) { int32_t u = x0; x0 = x1; x1 = u; u = y0; y0 = y1; y1 = u; }
        const int32_t sl = x1 - x0 <= 400 ? (y1 - y0) * sn.rcp[x1 - x0] >> 8 : ((y1 - y0) << 12) / (x1 - x0);
        int ca = (x0 - 8 + 15) >> 4, cb = (x1 - 8) >> 4;
        if (ca < c0) ca = c0;
        if (cb > c1) cb = c1;
        for (int c = ca; c <= cb; c++) {
            const int32_t y = y0 + (((c << 4) + 8 - x0) * sl >> 12);
            if (y < yt[c - c0]) yt[c - c0] = y;
            if (y > yb[c - c0]) yb[c - c0] = y;
        }
    }
    for (int c = c0; c <= c1; c++) {
        int r0 = (yt[c - c0] - 8 + 15) >> 4, r1 = (yb[c - c0] - 8) >> 4;
        if (r0 < fy0) r0 = fy0;
        if (r1 > fy1) r1 = fy1;
        uint16_t *p = sn_fb + (sn_rows - 1 - c) * 256;
        for (int r = r0; r <= r1; r++) p[r] = 0;
    }
}

/* ---- scene 2: a rotating wireframe (2,3) torus knot inside dotted orbits, and the demo text as a sine scroller ----
 * t: Q12 beats into the scene (0 .. 36): the knot grows out of a point over 2 beats and shrinks back in the last 2.
 * It turns once around its axis every 16 beats, its axis tilted 35 +- 6 degrees (32 beats) and yawed +- 16 (64 beats);
 * +1.5 % on each beat. The tube: 64 rings of 12, its sections drawn far to near, a section's silhouette filled black
 * first where it overlaps a farther, non-adjacent one (so a strand hides the one it crosses), faces turned away left out; ring and length lines in colour bands (green,
 * blue, white, yellow, red, lavender) that flow along the tube a quarter band a beat; bright where the tube faces the
 * viewer and near, dim at its rim and far. Four dotted orbits (blue fine, green, red, yellow) circle it, their far
 * halves behind it. The scroller: the bold letters ride a sine wave across the whole width (one wave every 157 units,
 * a quarter turn a beat), each letter lifted and turned with the wave, 72 design units a beat, fading in at the
 * edges between two pairs of guide lines. */
static const uint8_t sn_kband[6] = { 1, 0, 2, 5, 3, 4 };
static const int16_t *sn_trow(int32_t row);
/* the dotted orbits: the far halves now, the near halves into sn.ox / oy / oc (drawn after the knot by sn_onear) */
static int sn_on;
static void sn_orbits(int32_t t, int32_t g)
{
    static const struct { uint8_t col, n; int16_t r, tilt, roll, sp; } ob[4] = {
        { 0, 160, 120, 1700, 120, 3 }, { 1, 80, 136, 1720, -90, -2 }, { 3, 72, 108, 1760, -200, 4 }, { 5, 88, 148, 1700, 60, -3 } };
    sn_on = 0;
    for (int o = 0; o < 4; o++) {
        const int32_t rr = (ob[o].r << SN_Q) * (2048 + (g >> 1)) >> 12;
        const int32_t ct = sn_cos(ob[o].tilt), st = sn_sin(ob[o].tilt), cr = sn_cos(ob[o].roll), sr = sn_sin(ob[o].roll);
        const int32_t a0 = (t >> 6) * ob[o].sp, step = 8192 / ob[o].n;
        const uint16_t cf = sn_565(ob[o].col, ob[o].col, 0, 70), cn = sn_565(ob[o].col, ob[o].col, 0, 190);
        const int32_t cx = sn_u2p(SN_CX << SN_Q), cy = sn_u2p(sn_cy2 << (SN_Q - 1));
        for (int i = 0; i < ob[o].n; i++) {
            const int32_t a = a0 + i * step;
            const int32_t x0 = rr * sn_cos(a) >> 15, yy = rr * sn_sin(a) >> 15;
            const int32_t y0 = yy * ct >> 15, z = yy * st >> 15;
            const int32_t k = 4096 - (z * 3 >> SN_Q);                       /* a weak perspective: +-11 % */
            const int32_t x = (x0 * cr - y0 * sr) >> 15, y = (x0 * sr + y0 * cr) >> 15;
            const int32_t px = cx + ((x * k >> 12) * sn_ps >> 14), py = cy + ((y * k >> 12) * sn_ps >> 14);   /* Q4 pixels */
            if ((a & 8191) < 4096) sn_dot(px, py, 1, cf);                  /* z >= 0: the far half */
            else { sn.ox[sn_on] = (int16_t)px; sn.oy[sn_on] = (int16_t)py; sn.oc[sn_on++] = cn; }
        }
    }
}
static void sn_onear(void) { for (int i = 0; i < sn_on; i++) sn_dot(sn.ox[i], sn.oy[i], 1, sn.oc[i]); }
/* a line of the knot: ring colour c (RGB) at brightness lum (0 .. 255); in = the whole knot is inside the box */
static inline void sn_kl(int in, int32_t ax, int32_t ay, int32_t bx, int32_t by, const uint8_t *c, int32_t lum)
{
    const uint16_t v = (uint16_t)((c[0] * lum >> 11) << 11 | (c[1] * lum >> 10) << 5 | c[2] * lum >> 11);
    if (in) sn_span(ax >> 4, ay >> 4, bx >> 4, by >> 4, v, 0);
    else sn_line(ax, ay, bx, by, v, 0);
}
static void sn_torus(int32_t t, int32_t f)
{
    int32_t g = 4096;                                          /* grown 0 .. 1 over the first beat, shrunk in the last */
    if (t < 4096) g = sn_ease(t);
    else if (t > 35 * 4096) g = sn_ease(36 * 4096 - t);
    const int32_t fb = sn_sf;                                  /* the scene's fade from and to black */
    const int32_t kick = sn_kick(f);
    const int32_t ks = g * (4096 + (kick * 61 >> 12)) >> 12;  /* knot scale Q12 */
    const int32_t rt = (SN_TK * 45) * g >> 12;                /* tube radius, Q6 units (0.7 x SN_TK units) */
    sn_cy2 = 108;                                              /* centre y 54: the scroller below */
    sn_fade = fb;
    const int32_t phi = t >> 3, psi = 796 + (137 * sn_sin(t >> 4) >> 15), chi = 364 * sn_sin(t >> 5) >> 15;
    const int32_t c = sn_cos(phi), s = sn_sin(phi), cp = sn_cos(psi), sp = sn_sin(psi), cy = sn_cos(chi), sy = sn_sin(chi);
    /* M = Ry(chi) Rx(psi) Rz(phi), Q15 */
    const int32_t a0[3] = { c, -s, 0 }, a1[3] = { cp * s >> 15, cp * c >> 15, -sp }, a2[3] = { sp * s >> 15, sp * c >> 15, cp };
    int32_t m[9];
    for (int k = 0; k < 3; k++) {
        m[k] = (cy * a0[k] + sy * a2[k]) >> 15;
        m[3 + k] = a1[k];
        m[6 + k] = (-sy * a0[k] + cy * a2[k]) >> 15;
    }
    sn_orbits(t, g);
    int32_t cj[SN_SIDES], sj[SN_SIDES];
    for (int j = 0; j < SN_SIDES; j++) { cj[j] = sn_cos(j * 8192 / SN_SIDES) >> 1; sj[j] = sn_sin(j * 8192 / SN_SIDES) >> 1; }
    const int32_t flow = t >> 2;                               /* a quarter band a beat */
    const int32_t lk = kick * 40 >> 12;
    int32_t bx0 = 1 << 20, bx1 = -(1 << 20), by0 = 1 << 20, by1 = -(1 << 20);   /* the knot's box, Q4 pixels */
    for (int r = 0; r < SN_RINGS; r++) {
        const int16_t *k = sn.kr[r];
        int32_t C[3], N1[3], N2[3];
        for (int a = 0; a < 3; a++) {
            const int32_t *mr = m + 3 * a;
            C[a] = ((mr[0] * k[0] + mr[1] * k[1] + mr[2] * k[2]) >> 15) * ks >> 12;
            N1[a] = (mr[0] * k[3] + mr[1] * k[4] + mr[2] * k[5]) >> 15;
            N2[a] = (mr[0] * k[6] + mr[1] * k[7] + mr[2] * k[8]) >> 15;
        }
        sn.kz[r] = (int16_t)C[2];
        /* the ring in perspective as its centre's: the tube's own depth (+-8 units at 320) changes it by 2.5 % */
        int32_t pcx, pcy;
        const int32_t zi = sn_project(C[0], C[1], C[2], &pcx, &pcy);
        const int32_t rp = sn_u2p(rt * sn.rec[zi + SN_ZT] >> 12);   /* tube radius, Q4 pixels */
        sn.kcx[r] = (int16_t)pcx; sn.kcy[r] = (int16_t)pcy; sn.kcr[r] = (int16_t)(rp + 4);
        if (pcx - rp - 2 < bx0) bx0 = pcx - rp - 2;           /* (2: the shifts' rounding) */
        if (pcx + rp + 2 > bx1) bx1 = pcx + rp + 2;
        if (pcy - rp - 2 < by0) by0 = pcy - rp - 2;
        if (pcy + rp + 2 > by1) by1 = pcy + rp + 2;
        int32_t pos = r * 6 * 4096 / SN_RINGS + flow;
        while (pos >= 6 * 4096) pos -= 6 * 4096;
        {                                                      /* the ring's colour: band to the next, the fade in */
            const int b = pos >> 12, bn = b + 1 == 6 ? 0 : b + 1;
            const uint8_t *ca = sn_rgb[sn_kband[b]], *cb = sn_rgb[sn_kband[bn]];
            const int32_t e = pos & 4095;
            for (int i = 0; i < 3; i++) sn.kc[r][i] = (uint8_t)((ca[i] + ((cb[i] - ca[i]) * e >> 12)) * fb >> 12);
        }
        const int32_t near0 = (60 << SN_Q) - C[2];
        for (int j = 0; j < SN_SIDES; j++) {
            const int v = r * SN_SIDES + j;
            const int32_t oz = (cj[j] * N1[2] + sj[j] * N2[2]) >> 14;                      /* Q14 */
            if (oz > 2600) { sn.kf[v] = 0; continue; }                                    /* turned away */
            const int32_t ox = (cj[j] * N1[0] + sj[j] * N2[0]) >> 14, oy = (cj[j] * N1[1] + sj[j] * N2[1]) >> 14;
            sn.kx[v] = (int16_t)(pcx + (ox * rp >> 14)); sn.ky[v] = (int16_t)(pcy + (oy * rp >> 14));
            int32_t nz = (near0 - (oz * rt >> 14)) >> 5;            /* near 0 .. 240 */
            if (nz < 0) nz = 0;
            if (nz > 240) nz = 240;
            const int32_t fa = oz < 0 ? -oz : 0;                    /* facing the viewer, Q14 */
            int32_t lum = ((105 + (nz * 150 >> 8)) * (8192 + (fa >> 1)) >> 14) + lk;
            if (lum < 1) lum = 1;
            if (lum > 255) lum = 255;
            sn.kf[v] = (uint8_t)lum;
        }
    }
    const int in = !(sn_code(bx0 >> 4, by0 >> 4) | sn_code(bx1 >> 4, by1 >> 4));
    for (int i = 0; i < SN_SEC; i++) {                         /* sections far to near (insertion sort) */
        const int32_t key = sn.kz[2 * i] + sn.kz[2 * i + 1] + sn.kz[2 * i + 2 == SN_RINGS ? 0 : 2 * i + 2];
        int j = i;
        while (j > 0) {
            const int p = sn.ko[j - 1];
            if (sn.kz[2 * p] + sn.kz[2 * p + 1] + sn.kz[2 * p + 2 == SN_RINGS ? 0 : 2 * p + 2] >= key) break;
            sn.ko[j] = sn.ko[j - 1]; j--;
        }
        sn.ko[j] = (uint8_t)i;
    }
    for (int o = 0; o < SN_SEC; o++) {
        const int sec = sn.ko[o], r0 = 2 * sec, r2 = r0 + 2 == SN_RINGS ? 0 : r0 + 2;
        {                                                      /* the section's silhouette */
            const int32_t dx = sn.kcx[r2] - sn.kcx[r0], dy = sn.kcy[r2] - sn.kcy[r0];
            const int32_t len = (int32_t)sn_isqrt((uint32_t)(dx * dx + dy * dy));
            const int32_t R0 = sn.kcr[r0], R1 = sn.kcr[r2];
            int32_t qx[4], qy[4];
            if (len > 8) {
                const int32_t inv = len <= 400 ? sn.rcp[len] >> 4 : (1 << 16) / len, ux = dx * inv, uy = dy * inv;   /* Q16 */
                const int32_t ex = ux >> 13, ey = uy >> 13;   /* half a pixel on along the tube (Q4) */
                qx[0] = sn.kcx[r0] - ex - (uy * R0 >> 16); qx[1] = sn.kcx[r2] + ex - (uy * R1 >> 16);
                qx[2] = sn.kcx[r2] + ex + (uy * R1 >> 16); qx[3] = sn.kcx[r0] - ex + (uy * R0 >> 16);
                qy[0] = sn.kcy[r0] - ey + (ux * R0 >> 16); qy[1] = sn.kcy[r2] + ey + (ux * R1 >> 16);
                qy[2] = sn.kcy[r2] + ey - (ux * R1 >> 16); qy[3] = sn.kcy[r0] - ey - (ux * R0 >> 16);
            } else {                                           /* along the view: the ring's square */
                qx[0] = qx[3] = sn.kcx[r0] - R0; qx[1] = qx[2] = sn.kcx[r0] + R0;
                qy[0] = qy[1] = sn.kcy[r0] - R0; qy[2] = qy[3] = sn.kcy[r0] + R0;
            }
            int16_t *bb = sn.kbb[o];
            bb[0] = bb[1] = (int16_t)(qx[0] >> 4); bb[2] = bb[3] = (int16_t)(qy[0] >> 4);
            for (int i = 1; i < 4; i++) {
                const int x = qx[i] >> 4, y = qy[i] >> 4;
                if (x < bb[0]) bb[0] = (int16_t)x;
                if (x > bb[1]) bb[1] = (int16_t)x;
                if (y < bb[2]) bb[2] = (int16_t)y;
                if (y > bb[3]) bb[3] = (int16_t)y;
            }
            /* filled only where it overlaps a farther, not adjacent section (the boxes' overlaps) */
            int fx0 = 1000, fx1 = -1, fy0 = 1000, fy1 = -1;
            for (int q = 0; q < o; q++) {
                int ds = sn.ko[q] - sec;
                if (ds < 0) ds = -ds;
                if (ds <= 1 || ds >= SN_SEC - 1) continue;
                const int16_t *pb = sn.kbb[q];
                if (pb[0] > bb[1] || bb[0] > pb[1] || pb[2] > bb[3] || bb[2] > pb[3]) continue;
                const int ax = pb[0] > bb[0] ? pb[0] : bb[0], bx = pb[1] < bb[1] ? pb[1] : bb[1];
                const int ay = pb[2] > bb[2] ? pb[2] : bb[2], by = pb[3] < bb[3] ? pb[3] : bb[3];
                if (ax < fx0) fx0 = ax;
                if (bx > fx1) fx1 = bx;
                if (ay < fy0) fy0 = ay;
                if (by > fy1) fy1 = by;
            }
            if (fx1 >= fx0) sn_fillq(qx, qy, fx0, fx1, fy0, fy1);
        }
        /* its two ring steps: each ring's edges once (the ring the step starts on) and the lines along the tube; an
         * edge shows when both its ends face the viewer (a ring's edge also where the quad on one side is hidden) */
        for (int h = 0; h < 2; h++) {
            const int ra = r0 + h, rb = ra + 1 == SN_RINGS ? 0 : ra + 1, b0 = ra * SN_SIDES, b1 = rb * SN_SIDES;
            const uint8_t *ka = sn.kc[ra];
            for (int j = 0; j < SN_SIDES; j++) {
                const int jn = j + 1 == SN_SIDES ? 0 : j + 1;
                const int a = b0 + j, b = b0 + jn, d = b1 + j;   /* each edge whose two ends face the viewer */
                if (!sn.kf[a]) continue;
                if (sn.kf[b]) sn_kl(in, sn.kx[a], sn.ky[a], sn.kx[b], sn.ky[b], ka, (sn.kf[a] + sn.kf[b]) >> 1);
                if (sn.kf[d]) sn_kl(in, sn.kx[a], sn.ky[a], sn.kx[d], sn.ky[d], ka, (sn.kf[a] + sn.kf[d]) * 7 >> 4);
            }
        }
    }
    sn_onear();
    if (t > 35 * 4096)                                         /* the land's first rows (8 .. 23), two a frame, */
        for (int k = 0, d = 0; k < SN_GZ && d < 2; k++)        /* so its first frame has them */
            if (sn.thr[(8 + k) & (SN_GZ - 1)] != 8 + k) { sn_trow(8 + k); d++; }

    /* the scroller */
    sn_fade = fb;
    sn_quiet = 1;
    const int32_t yc = 121 << SN_Q, wa = 5 << SN_Q, cap = 19 << SN_Q, wph = t >> 1;
    {                                                          /* guide lines, fading towards the ends */
        int32_t gx[21], gy[21];                                /* 16-unit chords: 0.25 units off the wave */
        uint16_t gc[21][2];
        int ng = 0;
        for (int32_t x = 2 << SN_Q; x <= (318 << SN_Q); x += 16 << SN_Q, ng++) {
            gx[ng] = sn_u2p(x); gy[ng] = wa * sn_sin((x * 13 >> 4) - wph) >> 15;
            const int32_t d = x < (160 << SN_Q) ? x - (2 << SN_Q) : (318 << SN_Q) - x;
            const int32_t e = d > (90 << SN_Q) ? 4096 : d * 4096 / (90 << SN_Q);
            gc[ng][0] = sn_565(4, 0, 2048, 105 * e >> 12); gc[ng][1] = sn_565(4, 0, 2048, 60 * e >> 12);
        }
        for (int side = -1; side <= 1; side += 2)
            for (int gl = 0; gl < 2; gl++) {
                const int32_t off = yc + side * ((14 + 3 * gl) << SN_Q);
                int32_t py = sn_u2p(off + gy[0]);
                for (int i = 1; i < ng; i++) {
                    const int32_t qy = sn_u2p(off + gy[i]);
                    if (gc[i][gl]) sn_line(gx[i - 1], py, gx[i], qy, gc[i][gl], 0);
                    py = qy;
                }
            }
    }
    char tx[SN_TMAX + 1];
    int n = sn_len(sn_text);
    for (int i = 0; i < n; i++) tx[i] = sn_text[i];
    if (!n) tx[n++] = ' ';
    const int32_t W = sn_twid(tx, n), Wl = W > 440 ? W + 160 : 600;   /* the text, then a gap */
    const int32_t xs = t * 72 >> 12;                           /* design units scrolled */
    const int32_t right = 320 * 90 / 19, M = sn_fscale(cap);
    int32_t base = right - xs;
    while (base > -Wl) base -= Wl;
    for (; base < right; base += Wl) {
        int32_t x = base;
        int col = 0;                                           /* the letter's colour, as on the sphere */
        for (int i = 0; i < n; i++) {
            const int w = sn_fwid(tx[i]), gi = sn_csi(tx[i]);
            const int32_t xcd = x + w / 2;
            x += w + sn_gap(tx, i, n);
            if (!sn_inked(tx[i])) continue;
            const int lc = col++ & 3;
            if (xcd + w < 0 || xcd - w > right) continue;
            const int32_t xc = xcd * cap / 90, arg = (xc * 13 >> 4) - wph;      /* Q6 units */
            const int32_t sw = sn_sin(arg), y = yc + (wa * sw >> 15);
            const int32_t ang = 260 * sn_cos(arg) >> 15;           /* the wave's slope as an angle: 5 x 13/16 x 2 pi / 8192 */
            const int32_t ca = sn_cos(ang) >> 3, sa = sn_sin(ang) >> 3;      /* Q12 */
            const int32_t mm[4] = { M * ca >> 12, -(M * sa >> 12), M * sa >> 12, M * ca >> 12 };
            const int32_t d = xc < (160 << SN_Q) ? xc - (2 << SN_Q) : (318 << SN_Q) - xc;
            if (d <= 0) continue;
            const int32_t lum = (215 - (sw >> 10)) * (d > (48 << SN_Q) ? 4096 : d * 4096 / (48 << SN_Q)) >> 12;   /* the crest brighter */
            sn_fdraw(gi, sn_u2p(xc), sn_u2p(y), mm, M, sn_565(lc, lc, 0, lum));
        }
    }
}

/* ---- scene 3: a wireframe terrain flown over toward a striped sun (concept ig-10) ----
 * t: Q12 beats into the scene (0 .. 32): the mountains rise out of a flat grid over 2 beats and sink back in the
 * last 2. A grid of 35 x 16 points, 18-unit cells, the camera 22 units up (focal 110, horizon y 70), two rows a beat
 * towards the viewer with a surge on each beat; heights from smooth value noise on a 3 x 3 lattice (plus a little
 * grain) by world row and column, so a row keeps its shape all the way in; a valley down the middle. Drawn near to
 * far with a floating horizon (per panel column, the highest point the nearer rows reached): what a nearer ridge
 * hides stays hidden, the sun too. Lines blue (low) to lavender and white (high), fading with distance to nothing
 * at the far edge; the horizon line; the sun striped yellow to red, its stripes thinning towards the horizon and
 * sinking slowly; the demo text in the sky as an extruded sign of the bold letters. Lines are clipped to the box. */
static int32_t sn_tnoise(int i, int j) { uint32_t h = (uint32_t)i * 73856093u ^ (uint32_t)j * 19349663u; h *= 2654435761u; return (int32_t)(h >> 24); }
static int32_t sn_theight(int col, int32_t row)                /* Q4 units */
{
    static const int16_t w3[3] = { 0, 1061, 3035 };            /* smoothstep at 0, 1/3, 2/3, Q12 */
    const int c = col + 48, ci = c / 3, cf = c - 3 * ci;
    const int32_t ri = row / 3, rf = row - 3 * ri;
    const int32_t a = sn_tnoise(ci, ri), b = sn_tnoise(ci + 1, ri), cc = sn_tnoise(ci, ri + 1), d = sn_tnoise(ci + 1, ri + 1);
    const int32_t top = a + ((b - a) * w3[cf] >> 12), bot = cc + ((d - cc) * w3[cf] >> 12);
    const int32_t v = top + ((bot - top) * w3[rf] >> 12), v2 = v * v >> 8;
    const int ac = col < 0 ? -col : col;
    const int32_t env = ac <= 1 ? 0 : ac >= 4 ? 256 : (ac - 1) * 85;
    return ((2 + (78 * v2 >> 8)) * 16 + (sn_tnoise(col * 7 + 1, row * 3 + 2) >> 2) * 4) * env >> 8;
}
static const int16_t *sn_trow(int32_t row)                     /* a world row's heights, cached (sn.th) */
{
    if (!sn_tok) { for (int k = 0; k < SN_GZ; k++) sn.thr[k] = -1; sn_tok = 1; }
    const int slot = row & (SN_GZ - 1);
    if (sn.thr[slot] != row) {
        for (int c = 0; c < SN_GX; c++) sn.th[slot][c] = (int16_t)sn_theight(c - SN_GX / 2, row);
        sn.thr[slot] = row;
    }
    return sn.th[slot];
}
static int sn_hx0, sn_hx1;                                     /* columns the current row raised */
/* a terrain line behind the floating horizon: a pixel shows only at or above sn.hor (the nearer land's top; it starts
 * at the box's bottom row, and no ridge reaches above SN_TSKY, so the horizon clips y); x is clipped by skipping the
 * DDA's steps outside the box. upd: a row line, which also raises sn.hor2 (the next row's horizon). The colour from the
 * height and brightness, only for a line that shows. */
static uint16_t sn_tcol(int32_t h, int32_t lum);
static int32_t sn_rcpn(int n) { return n <= 400 ? sn.rcp[n] : (1 << 20) / n; }
static void sn_hl(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t h, int32_t lum, int upd)
{
    int x0 = ax >> 4, y0 = ay >> 4, x1 = bx >> 4, y1 = by >> 4;
    if (x0 > x1) { int u = x0; x0 = x1; x1 = u; u = y0; y0 = y1; y1 = u; }   /* left to right */
    if (x1 < sn_x0 || x0 > sn_x1 || (y0 > sn_y1 && y1 > sn_y1)) return;
    const int adx = x1 - x0, ady = y1 > y0 ? y1 - y0 : y0 - y1;
    if (adx >= ady) {                                             /* along x */
        const int32_t st = (y1 - y0) * sn_rcpn(adx);
        int i0 = x0 < sn_x0 ? sn_x0 - x0 : 0, i1 = x1 > sn_x1 ? sn_x1 - x0 : adx;
        int32_t acc = (y0 << 20) + (1 << 19) + i0 * st;
        const int16_t *hp = sn.hor + x0 + i0;
        if (!upd) {                                               /* all hidden: nothing to do */
            const int ym = (y0 < y1 ? y0 : y1);
            int i = i0;
            while (i <= i1 && hp[i - i0] < ym) i++;
            if (i > i1) return;
        }
        const uint16_t c = sn_tcol(h, lum);
        uint16_t *q = sn_fb + (sn_rows - 1 - x0 - i0) * 256;
        if (upd) {
            if (x0 + i0 < sn_hx0) sn_hx0 = x0 + i0;
            if (x0 + i1 > sn_hx1) sn_hx1 = x0 + i1;
            int16_t *h2 = sn.hor2 + x0 + i0;
            for (int i = i0; i <= i1; i++) {
                const int y = acc >> 20;
                if (y <= *hp) q[y] = c;
                if (y < *h2) *h2 = (int16_t)y;
                q -= 256; hp++; h2++; acc += st;
            }
        } else
            for (int i = i0; i <= i1; i++) {
                const int y = acc >> 20;
                if (y <= *hp) q[y] = c;
                q -= 256; hp++; acc += st;
            }
        return;
    }
    /* steep: y one a pixel, inside the box's rows, x stepping slowly (tested a pixel) */
    if (y0 > y1) { int u = x0; x0 = x1; x1 = u; u = y0; y0 = y1; y1 = u; }  /* top to bottom */
    const int32_t st = (x1 - x0) * sn_rcpn(ady);
    const int i0 = y0 < sn_y0 ? sn_y0 - y0 : 0, i1 = y1 > sn_y1 ? sn_y1 - y0 : ady;
    if (i1 < i0) return;
    int32_t xa = (x0 << 20) + (1 << 19) + i0 * st;
    uint16_t c = 0;
    int got = 0;
    for (int i = i0; i <= i1; i++, xa += st) {
        const int x = xa >> 20, y = y0 + i;
        if (x < sn_x0 || x > sn_x1) continue;
        if (y <= sn.hor[x]) {
            if (!got) { c = sn_tcol(h, lum); got = 1; }
            sn_fb[(sn_rows - 1 - x) * 256 + y] = c;
        }
        if (upd && y < sn.hor2[x]) {
            sn.hor2[x] = (int16_t)y;
            if (x < sn_hx0) sn_hx0 = x;
            if (x > sn_hx1) sn_hx1 = x;
        }
    }
}

static uint16_t sn_tcc[32];                                    /* sn_tcol by height / 8: the colour and its lum */
static int16_t sn_tcl[32];
static uint16_t sn_tcol(int32_t h, int32_t lum)                /* height 0 .. 224 -> blue, lavender, white */
{
    const int b = h >> 3;
    if (sn_tcl[b] == lum) return sn_tcc[b];
    sn_tcl[b] = (int16_t)lum;
    h = (b << 3) + 4;
    lum = lum * (256 + (h >> 1)) >> 8;                        /* ridges brighter */
    h = h * (lum + 40) >> 8;                                  /* far: bluer */
    return sn_tcc[b] = h < 96 ? sn_565(0, 4, h * 42, lum) : sn_565(4, 2, h >= 224 ? 4095 : (h - 96) << 5, lum);
}
static void sn_terrain(int32_t t, int32_t f)
{
    int32_t g = 4096;                                          /* risen 0 .. 1 over the first two beats, */
    if (t < 2 * 4096) g = sn_ease(t >> 1);                     /* sunk flat over the last two */
    else if (t > 30 * 4096) g = sn_ease((32 * 4096 - t) >> 1);
    const int32_t kick = sn_kick(f);
    sn_quiet = 1;
    sn_fade = sn_sf;
    const int32_t pos = (t + 4 * 4096) * 2 + (655 * sn_sin(f * 2) >> 15), frac = pos & 4095, row0 = pos >> 12;   /* Q12 rows, >= 0 */
    const int32_t yh = 70, zmax4 = (SN_TZ0 + SN_TD * (SN_GZ - 1)) << 4;
    if (!sn_sok && sn_live) {                                  /* read back: live only */
        sn_sign();
        if (sn_sf < 512) return;                               /* under 4 % lit: this frame only builds the sign */
    }   /* read back: live only */
    int32_t lum[SN_GZ];
    for (int k = 0; k < SN_GZ; k++) {
        const int32_t z4 = (SN_TZ0 << 4) + (SN_TD * ((k << 12) - frac) >> 8);   /* Q4 units, 2 .. 290 */
        const int32_t inv = (110 << 20) / z4;                               /* F / z, Q16 */
        const int32_t dd = (zmax4 - z4) * 4096 / (zmax4 - (SN_TZ0 << 4));       /* 1 near .. 0 at the far edge */
        int32_t l = 16 + (214 * ((dd * dd >> 12) * dd >> 12) >> 12) + (kick * 20 >> 12);
        if (zmax4 - z4 < (SN_TD << 4)) l = l * (zmax4 - z4) / (SN_TD << 4);       /* the farthest row fades in */
        lum[k] = z4 < (SN_TNEAR << 4) ? 0 : l;                                  /* under the camera: not drawn */
        /* the columns that can reach the box (x within +-176 units, one more for the lines out to the edge) */
        const int32_t cm = (176 << 12) / (SN_TD * (inv >> 4)) + 1;
        sn.tc[k] = (uint8_t)(cm > SN_GX / 2 ? SN_GX / 2 : cm);
        /* near the camera the land flattens (no giant ridges at the edges) and every peak stays below the sky sign:
         * a ridge top's y is yh - (h - SN_TH) F / z, kept >= SN_TSKY units: heights over half the cap are pressed
         * towards it, never onto it (no flat tops) */
        const int32_t hcap = (SN_TH << 4) + ((yh - SN_TSKY) << 4) * z4 / (110 << 4);   /* Q4 units */
        int32_t near = ((z4 - (SN_TNEAR << 4)) << 12) / ((SN_TFLAT - SN_TNEAR) << 4);
        near = near < 0 ? 0 : near > 4096 ? 4096 : near;
        const int16_t *th = sn_trow(row0 + k);
        const int32_t sc = g * near >> 12, knee = hcap >> 1, R = hcap - knee;
        for (int c = 0; c < SN_GX; c++) {
            const int col = c - SN_GX / 2, v = k * SN_GX + c;
            int32_t h4 = th[c] * sc >> 12;
            if (h4 > knee) {                                  /* above the knee: knee + R d / (d + R), under the cap */
                const int32_t d = h4 - knee, m = (d + R) >> 3;  /* and still rising, so a peak stays a peak */
                h4 = knee + (((R * d) >> 3) * (m <= 400 ? sn.rcp[m] : (1 << 20) / m) >> 20);
            }
            int32_t x = (160 << 4) + (col * SN_TD * 16 * (inv >> 4) >> 12);       /* Q4 units */
            int32_t y = (yh << 4) + (((SN_TH << 4) - h4) * (inv >> 4) >> 12);
            x = x < -(1000 << 4) ? -(1000 << 4) : x > (1300 << 4) ? 1300 << 4 : x;
            y = y > (1000 << 4) ? 1000 << 4 : y < -(200 << 4) ? -(200 << 4) : y;
            sn.gx[v] = (int16_t)sn_u2p(x << 2);
            sn.gy[v] = (int16_t)sn_u2p(y << 2);
            sn.gh[v] = (uint8_t)(h4 >= 896 ? 224 : h4 < 0 ? 0 : h4 >> 2);
        }
    }
    for (int x = 0; x < sn_rows; x++) sn.hor[x] = sn.hor2[x] = (int16_t)sn_y1;
    for (int b = 0; b < 32; b++) sn_tcl[b] = -1;                    /* colours: this frame's fade */
    sn_hx0 = 1000; sn_hx1 = -1;
    for (int k = 0; k < SN_GZ; k++) {                         /* near to far */
        const int32_t l = lum[k];
        if (l < 3) continue;
        /* the columns that can show; far rows (from SN_TLOD on, cells under ~10 px) every other column */
        const int st = k >= SN_TLOD ? 2 : 1;
        int cm = sn.tc[k];
        if (st == 2) cm = cm >= 16 ? 16 : (cm + 1) & ~1;      /* even world columns */
        const int ca = SN_GX / 2 - cm, cb = SN_GX / 2 + cm;
        if (k && lum[k - 1] >= 3) {                           /* lines in from the nearer row */
            const int32_t lb = (l + lum[k - 1]) >> 1;
            for (int c = ca; c <= cb; c += st) {
                const int v = k * SN_GX + c, w = v - SN_GX;
                sn_hl(sn.gx[w], sn.gy[w], sn.gx[v], sn.gy[v], (sn.gh[v] + sn.gh[w]) >> 1, lb, 0);
                if (st == 1 && c < cb && sn.gh[w] + sn.gh[v + 1] > 150)    /* the slopes as triangles */
                    sn_hl(sn.gx[w], sn.gy[w], sn.gx[v + 1], sn.gy[v + 1], (sn.gh[w] + sn.gh[v + 1]) >> 1, lb * 9 >> 4, 0);
            }
        }
        for (int c = ca; c < cb; c += st) {
            const int v = k * SN_GX + c;
            sn_hl(sn.gx[v], sn.gy[v], sn.gx[v + st], sn.gy[v + st], (sn.gh[v] + sn.gh[v + st]) >> 1, l, 1);
        }
        for (int x = sn_hx0; x <= sn_hx1; x++) sn.hor[x] = sn.hor2[x];
        sn_hx0 = 1000; sn_hx1 = -1;
    }
    /* the horizon and the sun behind the land */
    const int py = sn_u2p(yh << SN_Q) >> 4;
    for (int x = sn_x0; x <= sn_x1; x++) if (py <= sn.hor[x]) sn_fb[(sn_rows - 1 - x) * 256 + py] = sn_565(4, 4, 0, 120);
    const int32_t R = sn_u2p(36 << SN_Q), cxp = sn_u2p(160 << SN_Q), cyp = sn_u2p((yh + 5) << SN_Q);   /* Q4 pixels */
    const int ytop = (cyp - R + 8 + 15) >> 4;
    const int32_t sink = (t >> 3) & 4095;
    for (int y = ytop; y < py; y++) {
        const int32_t dy = cyp - (y * 16 + 8), w = (int32_t)sn_isqrt((uint32_t)(R * R - dy * dy));
        const int32_t u = ((y - ytop) << 12) / (py - ytop);               /* 0 top .. 1 at the horizon */
        if ((((u * 7) + sink) & 4095) > 4096 - (u * 3 >> 2)) continue;  /* stripes thinning downwards */
        const uint16_t c = sn_565(5, 3, u, 230 + (kick * 25 >> 12));
        int x0 = (cxp - w + 8 + 15) >> 4, x1 = (cxp + w - 8) >> 4;
        for (int x = x0; x <= x1; x++) if (y <= sn.hor[x] && y >= sn_y0) sn_fb[(sn_rows - 1 - x) * 256 + y] = c;
    }
    /* the sign: the demo text centred in the sky (cap 26 units, top y 6), each letter in its colour, its back face
     * (dimmer) toward the vanishing point; drawn once (sn_sign) and copied from the cache each frame, a pixel lower
     * on the kick */
    if (sn_sok) {
        uint16_t fc[4], bc[4];
        for (int i = 0; i < 4; i++) { fc[i] = sn_565(i, i, 0, 240); bc[i] = sn_565(i, 7, 2400, 150); }
        const int bob = (kick * 3 * sn_ps) >> 25;                   /* 0 .. 1.5 units, pixels */
        for (int x = sn_sx0; x <= sn_sx1; x++) {
            const uint8_t cc = sn.sc[x];
            const uint16_t f = fc[cc & 3], k = bc[cc >> 2];
            uint16_t *col = sn_fb + (sn_rows - 1 - x) * 256 + SN_SROW + bob;
            for (int w = 0; w < 3; w++, col += 16) {
                uint32_t m = sn.sm[x][w];
                for (uint16_t *q = col; m; m >>= 2, q++)
                    if (m & 3) *q = (m & 2) ? f : k;
            }
        }
    }
}

/* the sky sign into its cache (sn.sm, sn.sc) at the start of a terrain frame, on the cleared frame: drawn with marker
 * colours (back 1 + colour, front 0x11 + colour), read back and cleared. Again when the text or the panel changed or
 * another scene used the scratch. */
__attribute__((optimize("Os")))
static void sn_sign(void)
{
    const int n = sn_len(sn_text);
    sn_sok = 0;
    if (!n) return;
    int32_t cap = 26 << SN_Q;
    const int32_t W = sn_twid(sn_text, n);
    if (W * 26 > 296 * 90) cap = (296 * 90 << SN_Q) / W;
    const int32_t M = sn_fscale(cap), mm[4] = { M, 0, 0, M };
    const int32_t yc = (6 << SN_Q) + cap / 2;
    const int q0 = sn_quiet;
    sn_quiet = 1;
    for (int pass = 0; pass < 2; pass++) {
        int32_t x = (160 << SN_Q) - W * cap / 180;
        int col = 0;
        for (int i = 0; i < n; i++) {
            const int w = sn_fwid(sn_text[i]), gi = sn_csi(sn_text[i]);
            const int32_t xc = x + w * cap / 180;
            x += (w + sn_gap(sn_text, i, n)) * cap / 90;
            if (!sn_inked(sn_text[i])) continue;
            const int c = col++ & 3;
            if (!pass) sn_fdraw(gi, sn_u2p(xc + ((160 << SN_Q) - xc) / 24), sn_u2p(yc + (5 << (SN_Q - 1))), mm, M, (uint16_t)(1 + c));
            else sn_fdraw(gi, sn_u2p(xc), sn_u2p(yc), mm, M, (uint16_t)(0x11 + c));
        }
    }
    sn_quiet = q0;
    sn_sx0 = 1000; sn_sx1 = -1;
    for (int x = 0; x < 400; x++) {
        sn.sm[x][0] = sn.sm[x][1] = sn.sm[x][2] = 0; sn.sc[x] = 0;
        if (x < sn_x0 || x > sn_x1) continue;
        uint16_t *col = sn_fb + (sn_rows - 1 - x) * 256 + SN_SROW;
        for (int y = 0; y < 48; y++) {
            const uint16_t v = col[y];
            if (!v) continue;
            col[y] = 0;
            if (!(v >= 1 && v <= 4) && !(v >= 0x11 && v <= 0x14)) continue;   /* only the markers */
            const int front = v >= 0x11, c = v - (front ? 0x11 : 1);
            sn.sm[x][y >> 4] |= (uint32_t)(front ? 2 : 1) << ((y & 15) * 2);
            sn.sc[x] = (uint8_t)(front ? (sn.sc[x] & 0xC) | c : (sn.sc[x] & 3) | c << 2);
            if (x < sn_sx0) sn_sx0 = x;
            if (x > sn_sx1) sn_sx1 = x;
        }
    }
    sn_sok = 1;
}

/* the fade from black over a scene's first half beat and to black over its last (t Q12 beats into a scene of n
 * beats) into sn_sf; 0: black, nothing to draw */
static int32_t sn_sfade(int32_t t, int n)
{
    const int32_t a = t << 1, b = (n * 4096 - t) << 1;
    sn_sf = sn_ease(a < b ? a : b);
    return sn_sf;
}
static void sn_init(void *scr) { (void)scr; if (!sn_ready) sn_build(); sn_text_check(); }
static void sn_sphere(int32_t T, int32_t f, int beat, int32_t fly);
static void sn_torus(int32_t t, int32_t f);
static void sn_terrain(int32_t t, int32_t f);
static void sn_update(void *scr, int dt)
{
    op1_screen_draw(scr, dt);                                    /* the empty usbout.svg: the cleared frame */
    if (!sn_ready) sn_build();
    sn_text_check();
#ifndef OP1_HOST
    const uint32_t *r = op1_raster();
    sn_fb = (uint16_t *)(uintptr_t)r[0];
    sn_rows = op1_panel_rows(r);
    sn_live = op1_raster_live(r);
#else
    extern uint16_t host_frame565[400 * 256];
    sn_fb = host_frame565;
    sn_rows = op1_panel_rows_of(host_screen_scale, 400);
    sn_live = op1_raster_live(0);
#endif
    sn_ps = sn_rows * 4096 / 320;
    sn_x0 = (2 * sn_rows + 319) / 320; sn_x1 = 318 * sn_rows / 320 - 1;
    sn_y0 = (3 * sn_rows + 319) / 320; sn_y1 = 138 * sn_rows / 320 - 1;

    int32_t len;
    sn_time(dt, &len);
    /* the picture shows the beat SN_LEAD_MS ahead of the clock (see SN_LEAD_MS), in every mode; the state stays */
    int32_t T = sn_beats * 4096 + sn_acc / (len >> 12) + SN_LEAD * 441 / 10 * 4096 / (len >> 14);
    while (T >= SN_CYCLE * 4096) T -= SN_CYCLE * 4096;
    sn_shown = T;
    const int32_t f = T & 4095;                                  /* beat fraction, Q12 */
    op1_screen_hash(scr, (uint32_t)T ^ 0x50304E00u);
    if (sn_rows != sn_srows) { sn_srows = sn_rows; sn_sok = 0; }
    /* one scene a frame; they hand over through black on the beat: the dots fly out and fade (40..42), the knot and
     * the land fade in over the half beat after their first beat and out over the half beat before their last, the
     * dots fly back in out of black (110..112). A frame at black draws nothing. */
#define SN_SCENE(q) (sn_quiet = (q), sn_cy2 = SN_CY2, sn_fade = 4096)
    SN_SCENE(0);
    if (T < 40 * 4096) sn_sphere(T, f, T >> 12, 0);
    else if (T < 42 * 4096) { SN_SCENE(1); sn_sphere(T - 40 * 4096, f, (T >> 12) - 40, sn_ease((T - 40 * 4096) >> 1)); }
    else if (T < 78 * 4096) { if (sn_sfade(T - 42 * 4096, 36)) sn_torus(T - 42 * 4096, f); }
    else if (T < 110 * 4096) { if (sn_sfade(T - 78 * 4096, 32)) sn_terrain(T - 78 * 4096, f); }
    else { SN_SCENE(1); sn_sphere(T - 112 * 4096, f, -1, sn_ease((112 * 4096 - T) >> 1)); }
}

/* the sphere and its letters at sphere time T (Q12 beats; 0 .. 40, or a little either side while it flies out and
 * back in), beat fraction f, beat number (bursts on 0, 4, 8, 12), fly (Q12): 0, or how far the dots have flown out
 * (radius up to 4 x, faded) */
static void sn_sphere(int32_t T, int32_t f, int beat, int32_t fly)
{
    sn_fade = 4096 - fly;
    /* phase: u = 0 sphere .. 4096 letters, linear over each 4-beat morph; e its ease (the ring's fade); a dot's
     * own e starts after its delay (left to right) and takes 60 % of the morph; trails: u 0.15 and 0.3 beats ago */
    int32_t u, du;
    if (T < 16 * 4096) u = 0, du = 0;
    else if (T < 20 * 4096) u = (T - 16 * 4096) >> 2, du = -154;
    else if (T < 36 * 4096) u = 4096, du = 0;
    else u = (40 * 4096 - T) >> 2, du = 154;
    const int32_t e = sn_ease(u);
    const int morph = u > 0 && u < 4096;
    const int32_t inv = 4096 - f;
    const int32_t kick = inv * inv >> 12;                        /* (1 - f)^2: every beat */
    int32_t burst = 0;                                           /* 27/4 f (1 - f)^2 on a bar's downbeat, sphere only */
    if (beat >= 0 && beat < 16 && !(beat & 3)) burst = 27 * (f * kick >> 12) >> 2;
    const int32_t sscale = (4096 + (kick * 72 >> 12)) * (4096 + 3 * fly) >> 12;   /* sphere: +1.8 % on the beat */
    const int32_t lscale = 4096 + (kick * 41 >> 12);              /* letters: +1 % */
    const int32_t lumk = kick * 40 >> 12;                         /* brightness kick */

    /* rotations: the sphere spins 1 turn per 20 beats (spin 0 halfway through each morph) with a 14..26 degree tilt;
     * the letters sway +-13 degrees around Y (period 16 beats, 0 at the start and end of the hold), 6 degrees in X */
    const int32_t spin = (T - 18 * 4096) * 2 / 5 / 4;            /* 8192 per turn */
    const int32_t tilt = 455 + (137 * sn_sin(T * 8192 / (40 * 4096)) >> 15);
    const int32_t sway = 296 * sn_sin((T - 20 * 4096) * 8192 / (16 * 4096)) >> 15;
    const int32_t ltilt = 137 * sn_sin((T - 20 * 4096) * 8192 / (8 * 4096)) >> 15;
    const int32_t cs = sn_cos(spin), ss = sn_sin(spin), ct = sn_cos(tilt), st = sn_sin(tilt);
    const int32_t cw = sn_cos(sway), sw = sn_sin(sway), cl = sn_cos(ltilt), sl = sn_sin(ltilt);

    /* orbit ring: radius 1.5 R in a plane tilted 24 degrees more than the sphere's, dots crawling with the spin;
     * fades out over the morph. Far half before the dots, near half after. */
    const int32_t ringlum = ((4096 - e) * 200 >> 12) * (4096 - fly) >> 12;
    const uint16_t ringc = sn_565(6, 6, 0, ringlum + 40);
    const int32_t rt = tilt + 546;
    sn_ring(ringlum > 8, 1, spin / 2, sn_cos(rt), sn_sin(rt), ringc);

    int16_t head[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    for (int i = 0; i < SN_N; i++) {
        int32_t x = 0, y = 0, z = 0, x1 = 0, y1 = 0, z1 = 0;
        const int32_t ei = morph ? sn_ease((u - sn.del[i] * 16) * 6826 >> 12) : u;
        sn.ee[i] = (uint8_t)(ei >= 4096 ? 255 : ei >> 4);
        if (ei < 4096) {                                          /* sphere, spun and tilted, kicked and burst */
            const int32_t rs = sscale + (burst * sn.jit[i] * 21 >> 15);   /* burst up to +8 % x jit */
            const int32_t ox = sn.sx[i] * rs >> 12, oy = sn.sy[i] * rs >> 12, oz = sn.sz[i] * rs >> 12;
            const int32_t xz = (ox * cs - oz * ss) >> 15, zz = (ox * ss + oz * cs) >> 15;
            x = xz; y = (oy * ct - zz * st) >> 15; z = (oy * st + zz * ct) >> 15;
        }
        if (ei > 0 || morph) {                                   /* letters, swayed */
            const int32_t ox = sn.lx[i] * lscale >> 12, oy = sn.ly[i] * lscale >> 12, oz = sn.lz[i];
            const int32_t xz = (ox * cw - oz * sw) >> 15, zz = (ox * sw + oz * cw) >> 15;
            x1 = xz; y1 = (oy * cl - zz * sl) >> 15; z1 = (oy * sl + zz * cl) >> 15;
        }
        if (ei == 4096) { x = x1; y = y1; z = z1; }
        else if (morph) {                                        /* an eased path that swings 8 units forward */
            const int32_t x0 = x, y0 = y, z0 = z;
            x += (x1 - x0) * ei >> 12; y += (y1 - y0) * ei >> 12;
            z += ((z1 - z0) * ei >> 12) - ((ei * (4096 - ei) >> 12) * (32 << SN_Q) >> 12);
            for (int t = 1; t >= 0; t--) {                        /* trails: the dot a moment earlier, dim, under all */
                const int32_t ep = sn_ease((u + du * (t + 1) - sn.del[i] * 16) * 6826 >> 12);
                if (ep <= 0 || ep >= 4096) continue;
                const int32_t tx = x0 + ((x1 - x0) * ep >> 12), ty = y0 + ((y1 - y0) * ep >> 12),
                              tz = z0 + ((z1 - z0) * ep >> 12) - ((ep * (4096 - ep) >> 12) * (32 << SN_Q) >> 12);
                const int32_t dx = tx - x, dy = ty - y;
                if (dx * dx + dy * dy < (6 << SN_Q) * (6 << SN_Q)) continue;   /* only the fast ones */
                int32_t px, py;
                sn_project(tx, ty, tz, &px, &py);
                sn_dot(px, py, 1, sn_565(sn.col[i], sn.lcol[i] & 3, ep, 160 >> t));
            }
        }
        sn.px[i] = (int16_t)x; sn.py[i] = (int16_t)y; sn.pz[i] = (int16_t)z;
        int32_t n = ((56 << SN_Q) - z) * 73 >> 16;              /* depth bucket: nearness 0..7 over z +-56 units */
        if (n < 0) n = 0;
        if (n > 7) n = 7;
        sn.link[i] = head[n]; head[n] = (int16_t)i;
    }
    for (int bkt = 0; bkt < 8; bkt++)
        for (int i = head[bkt]; i >= 0; i = sn.link[i]) {
            const int32_t ei = sn.ee[i] << 4;                     /* sphere 90 .. 251, letters 150 .. 255 */
            const int32_t ls = 90 + bkt * 23, ll = 150 + bkt * 15;
            const int32_t lum = ls + ((ll - ls) * ei >> 12) + lumk;
            int size = bkt < 3 ? 1 : bkt < 7 ? 2 : 3;
            if (size == 1 && ei > 2048) size = 2;                  /* letters never shrink to 1 px */
            int32_t lu = lum;
            if (sn_shrunk && ei > 2048) {                         /* a shrunk text: under 0.6 x the front in 3 x 3 dots (they */
                if (sn.lcol[i] & 4) { size = 1; lu = lum * 9 >> 4; } /* sit further apart), the back a shadow */
                else if (sn_dense && bkt >= 2) size = 4;
            }
            int32_t px, py;
            sn_project(sn.px[i], sn.py[i], sn.pz[i], &px, &py);
            sn_dot(px, py, size, sn_565(sn.col[i], sn.lcol[i] & 3, ei, lu));
        }
    sn_ring(ringlum > 8, 0, spin / 2, sn_cos(rt), sn_sin(rt), ringc);
}
/* ---- the DEMO settings page (screens/settings.c draws its title, page dots and rule, then this) ----
 * Blue moves the cursor (to the append slot after the last character too), green picks the character at the cursor
 * (A-Z, 0-9, space, - ! . ?, wrapping; at the append slot it adds one), white push deletes it (one character stays),
 * red push puts back "OP-1". KeyHandler thread; the main loop saves the text half a second after the last change. */
#ifndef OP1_HOST
#define SN_BLOCKS (*(volatile uint32_t *)0xFF8016E0)    /* R246's frame_counter: one a 64-sample block */
#else
uint32_t sn_host_blocks;
#define SN_BLOCKS sn_host_blocks
#endif
#pragma GCC push_options
#pragma GCC optimize ("Os")
static void sn_changed(void) { sn_gen++; sn_dirty_at = SN_BLOCKS; sn_dirty = 1; }
void kn_demo_turn(int knob, int st)
{
    int n = sn_len(sn_text);
    if (knob == 0) {
        int c = sn_cur + st, hi = n < SN_TMAX ? n : SN_TMAX - 1;
        sn_cur = c < 0 ? 0 : c > hi ? hi : c;
    } else if (knob == 1) {
        if (sn_cur > n) sn_cur = n;
        int i = sn_cur < n ? sn_csi(sn_text[sn_cur]) : (st > 0 ? -1 : 0);
        if (i < 0 && sn_cur < n) i = 0;
        i = (i + st) % SN_NCS;
        if (i < 0) i += SN_NCS;
        sn_text[sn_cur] = sn_cs[i];
        if (sn_cur == n) sn_text[n + 1] = 0;
        sn_changed();
    }
}
void kn_demo_push(int knob)
{
    int n = sn_len(sn_text);
    if (knob == 2 && sn_cur < n && n > 1) {
        for (int i = sn_cur; i < n; i++) sn_text[i] = sn_text[i + 1];
        sn_changed();
    } else if (knob == 3) {
        sn_text[0] = 'O'; sn_text[1] = 'P'; sn_text[2] = '-'; sn_text[3] = '1'; sn_text[4] = 0;
        sn_cur = 0;
        sn_changed();
    }
}
#define SN_U(v) OP1_Q10(v)
static const uint8_t sn_cb[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, sn_cg[4] = { 0x00, 0xED, 0x95, 0xFF },
                     sn_cw[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, sn_cr[4] = { 0xFF, 0x4E, 0x3F, 0xFF },
                     sn_cgrey[4] = { 0x8C, 0x8C, 0x8C, 0xFF }, sn_cdim[4] = { 0x4A, 0x4A, 0x4A, 0xFF };
static int32_t sn_draw_char(void *r, int32_t x, int32_t y, int32_t s, char c, const uint8_t *col)   /* Q10 */
{
    int n; const uint8_t *g = sn_glyph(c, &n);
    for (int j = 0; j < n; j++, g += 4) sf_line(r, x + g[0] * s, y + g[1] * s, x + g[2] * s, y + g[3] * s, 0x600, col);
    return x + sn_adv(c) * s;
}
static void sn_draw_str(void *r, int32_t x, int32_t y, int32_t s, const char *t, const uint8_t *col)
{
    for (; *t; t++) x = sn_draw_char(r, x, y, s, *t, col);
}
/* a bold outline letter (soon_font.h, as the demo shows it) with its ink box's left at x, cap centre y, k Q10 units a
 * half design unit; returns the ink width in Q10 units */
static int32_t sn_bchar(void *r, int32_t x, int32_t y, int32_t k, char ch, const uint8_t *col)
{
    const int gi = sn_csi(ch);
    if (gi < 0) return 0;
    int16_t *q = sn_gq; uint8_t *st = sn_gst;
    const int n = sn_gpts(gi, q, st);
    const int32_t ys = ch == '-' ? sn_dys(24405 / k) : 256;       /* 3.5 px tall at least */
    for (int i = 1; i < n; i++)
        if (!st[i]) sf_line(r, x + q[2 * i - 2] * k, y + (q[2 * i - 1] * ys >> 8) * k, x + q[2 * i] * k, y + (q[2 * i + 1] * ys >> 8) * k, 0x500, col);
    return 2 * sn_fw[gi] * k;
}
void kn_demo_draw(void *r, int shift)                    /* Gfx: below settings.c's rule at y 28 (320 x 160 units) */
{
    char t[SN_TMAX + 1];
    const int n = sn_len(sn_text);
    for (int i = 0; i < n; i++) t[i] = sn_text[i];
    t[n] = 0;
    int cur = sn_cur > n ? n : sn_cur;
    /* the text in the demo's bold letters, cap 20 units (centre y 58), at most 300 wide; the append slot a space wide */
    const int full = n == SN_TMAX;
    int32_t W = sn_twid(t, n) + (full ? 0 : SN_GAP + sn_fwid(' '));            /* design units */
    int32_t kq = OP1_Q10(20) / 180;                                              /* Q10 units a half design unit */
    if (W * 2 * kq > OP1_Q10(300)) kq = OP1_Q10(300) / (2 * W);
    const int32_t y = SN_U(58);
    int32_t x = SN_U(160) - W * kq;
    for (int i = 0; i <= n && i < SN_TMAX; i++) {
        const int at = i == cur;
        const int32_t w = 2 * (i < n ? sn_fwid(t[i]) : sn_fwid(' ')) * kq;
        if (i < n) {
            if (t[i] == ' ') sf_line(r, x + w / 4, y + 90 * kq, x + w * 3 / 4, y + 90 * kq, 0x600, shift ? sn_cdim : sn_cgrey);
            sn_bchar(r, x, y, kq, t[i], shift ? sn_cdim : at ? sn_cg : sn_cw);
        }
        if (at) sf_line(r, x, y + 90 * kq + SN_U(6), x + w, y + 90 * kq + SN_U(6), SN_U(2), shift ? sn_cdim : sn_cb);
        if (i < n) x += w + 2 * sn_gap(t, i, n + 1) * kq;
    }
    char c[6]; int k = 0;                                /* "4/12" */
    if (n >= 10) c[k++] = (char)('0' + n / 10);
    c[k++] = (char)('0' + n % 10); c[k++] = '/'; c[k++] = '1'; c[k++] = '2'; c[k] = 0;
    int cw = 0;
    for (int i = 0; i < k; i++) cw += sn_adv(c[i]);
    sn_draw_str(r, SN_U(160) - (cw - 2) * SN_U(1.5) / 2, SN_U(84), SN_U(1.5), c, shift ? sn_cdim : sn_cgrey);
    static const char *const lab[4] = { "MOVE", "LETTER", "DELETE", "RESET" };
    static const uint8_t *const enc[4] = { sn_cb, sn_cg, sn_cw, sn_cr };
    for (int i = 0; i < 4; i++) {                        /* the legend: an encoder square and what it does */
        const int32_t lx = SN_U(14 + 76 * i), ly = SN_U(114);
        sf_line(r, lx, ly + SN_U(4), lx + SN_U(5), ly + SN_U(4), SN_U(5), shift ? sn_cdim : enc[i]);
        sn_draw_str(r, lx + SN_U(11), ly, SN_U(1.5), lab[i], shift ? sn_cdim : sn_cgrey);
    }
}

/* main loop: the saved text at boot ("demo.text" = "T" + the text: the column is INTEGER, so SQLite would store a
 * numeric text such as "007" or "5." as a number; ! and ? are stored as _ and :, which the settings store takes) */
void kn_soon_load(void)
{
    char b[24], t[SN_TMAX + 1];
    const int n = op1_setting_get_str("demo", "text", b, sizeof b) - 1;
    if (n < 1 || n > SN_TMAX || b[0] != 'T') return;
    for (int i = 0; i < n; i++) {
        const char c = b[i + 1] == '_' ? '!' : b[i + 1] == ':' ? '?' : b[i + 1];
        if (sn_csi(c) < 0) return;
        t[i] = c;
    }
    for (int i = 0; i < n; i++) sn_text[i] = t[i];
    sn_text[n] = 0;
    sn_gen++;
}
void kn_soon_service(void)                               /* main loop, every pass */
{
    if (!sn_dirty || ((SN_BLOCKS - sn_dirty_at) & 0x3FFFFF) < 345) return;
    sn_dirty = 0;
    char b[SN_TMAX + 2];
    const int n = sn_len(sn_text);
    b[0] = 'T';
    for (int i = 0; i < n; i++) b[i + 1] = sn_text[i] == '!' ? '_' : sn_text[i] == '?' ? ':' : sn_text[i];
    b[n + 1] = 0;
    op1_setting_set_str("demo", "text", b);
}

#pragma GCC pop_options
static const op1_screen_t SCREEN_soon = { sn_init, sn_update };
static void sn_push(int k) { (void)k; }
static void sn_turn(int knob, int delta) { (void)knob; (void)delta; }
const op1_page_t kn_soon_page = { 2, "usbout.svg", &SCREEN_soon, sn_push, sn_turn };   /* empty svg: drawn in code */

#ifdef OP1_HOST                              /* tests (harness/fake_core.c has the panel frame): reset the clock */
void sn_host_reset(void)
{
    sn_beats = 0; sn_acc = 0; sn_len_prev = 0; sn_clipped = 0;
    memset(&sn_r246, 0, sizeof sn_r246);
    sn_clk.ticks = sn_clk.origin = 0; sn_clk.playing = sn_clk.prev = 0; sn_clk.c_prev = 0;
    sn_clk.kstart[0] = sn_clk.kstart[1] = -1;
    for (int m = 0; m < 2; m++) {
        sn_clk.kpos[m] = 0; sn_clk.kseq[m] = 0;
        sn_clk.kact[m] = sn_clk.kexpl[m] = sn_clk.kbypos[m] = sn_clk.klock[m] = 0; sn_clk.kfresh[m] = 1;
    }
}
void sn_host_text(const char *t)                         /* tests: set the demo text directly */
{
    int n = 0;
    for (; t[n] && n < SN_TMAX; n++) sn_text[n] = t[n];
    sn_text[n] = 0; sn_cur = 0; sn_gen++;
}
void sn_host_cursor(int c) { sn_cur = c; }
#endif
