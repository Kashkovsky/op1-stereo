/* PINBOARD's screens: the owner's concept c1 "pin panel" (2026-11-13, OP1-Emulator run/aks-mini-2026-11-13/sketches,
 * docs/aks-mini-research-2026-11-13.md "Animation spec"), every part drawn in code; pinboard.svg is empty.
 * Geometry is the concept's pixels (1536 x 768) scaled by 1/4.8 to the 320 x 160 canvas and lifted 2 px (its bracket
 * reached y 139.6; ink stays inside y 19..138), one transform for everything (QX, QY).
 *
 * T1, main page: left the 8 x 8 pin board in brackets, the pattern's name above it (PATCH's red; CUSTOM on PATCH's
 * 65th step, the sound's own board) and its number at the right; the pins as shapes (owner's design C2, 2026-11-15: full = a solid
 * white dot, gentle = a green ring with a green centre dot, inverted = a red dot with a black bar, empty = the dim
 * hole); when the board changes the new pins pop in with a ring and the old ones shrink out; while a voice sounds a
 * pin swells with its source), right the scope (blue SHAPE: one and a
 * half cycles of osc 1's real shaper, fixed height), the filter lane (green FREQUENCY: the knee and the roll-off;
 * white RESPONSE: the resonance spike, the pass band sagging with it, three whistle strokes in the squealing last
 * fifth), the tilt dial (the accelerometer as the joystick, smoothed) and the trapezoid (lavender, T2's four times,
 * a white dot riding it while a voice sounds).
 * T1, Shift held: the main parts go navy and the Shift parts light: blue OSC 2 TUNE a second, thinner wave at the
 * interval (it snaps with a short overshoot), green NOISE a speckle cloud left of the knee (count with the level,
 * size red -> blue), white RING two linked rings in the trapezoid box (closer with the level, flickering while a
 * voice sounds), red OSC 3 RATE a dot orbiting the tilt dial at osc 3's rate (divided down above 8 Hz) with a dotted
 * trail.
 * T1, edit mode (orange's push, pinboard_edit.c; owner's design C2): the big board, source names down the left (the
 * cursor's row blue), destination abbreviations across the top (the cursor's column green), dim cables from each source
 * name along its row to its pins and from each pin up to its column's name, a white square round the cursor; on the
 * right a panel: the cursor's source (blue), "> " and its destination (green), the four pin choices OFF / FULL / GENTLE /
 * INVERT with the current one framed, and ORANGE: DONE (red). Drawn live, outside the static-prefix cache; ink within
 * x 3..317, y 5..137 (the 376 x 188 panels' margins).
 * T2 (the engine's own page): the trapezoid drawn large, its corners moving with ATTACK, ON, DECAY, OFF (blue, green,
 * white, red), OFF at the top = MANUAL; the stroke-font names under it.
 * The screens read the sound's words, the T2 words and pb_live (written by render); never the voices.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_plugin.h"
#include "pinboard.h"
#include "seq/seq_text.h"   /* sq_text / sq_line: whole px on the running panel's grid (docs/screen-art.md "Pixel grid") */
#pragma GCC push_options
#pragma GCC optimize("Os")

#ifdef OP1_HOST
extern uint8_t host_shift;
#define PB_SHIFT host_shift
#else
#define PB_SHIFT (*(volatile uint8_t *)0x01DD7F78)   /* R246's Shift byte */
#endif
#define QX(px) ((int32_t)((px) * 640 / 3))                /* concept px -> Q10 screen */
#define QY(py) ((int32_t)((py) * 640 / 3) - 2048)
#define QP(v) ((int32_t)((v) * 1024))
extern const op1_engine_ext2_t ENGINE_pinboard;
#define SINQ(a) ((int32_t)OP1_SINE_TABLE[(a) & 8191])     /* 8192 a turn, Q15 */

static const uint8_t C_BLUE[4] = { 0x69, 0x8E, 0xFF, 0xFF }, C_GREEN[4] = { 0x00, 0xED, 0x95, 0xFF },
                     C_WHITE[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, C_RED[4] = { 0xFF, 0x3A, 0x5D, 0xFF },
                     C_GREY[4] = { 0x65, 0x65, 0x79, 0xFF }, C_NAVY[4] = { 0x38, 0x35, 0x72, 0xFF },
                     C_LAV[4] = { 0xDE, 0xD7, 0xFF, 0xFF }, C_BLACK[4] = { 0, 0, 0, 0xFF },
                     C_DIM[4] = { 0x3C, 0x3C, 0x4C, 0xFF };

static void ln(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    sq_line(r, x0, y0, x1, y1, w, c);
}
/* a filled disc: five horizontal strokes (butt caps), overlapping */
static void dot(void *r, int32_t x, int32_t y, int32_t rad, const uint8_t *c)
{
    static const int16_t dy[5] = { -819, -410, 0, 410, 819 }, hw[5] = { 614, 942, 1024, 942, 614 };   /* Q10 of rad */
    const int32_t w = (rad * 472) >> 10;
    for (int i = 0; i < 5; i++) {
        const int32_t yy = y + ((rad * dy[i]) >> 10), h = (rad * hw[i]) >> 10;
        ln(r, x - h, yy, x + h, yy, w, c);
    }
}
static void circle(void *r, int32_t cx, int32_t cy, int32_t rad, int32_t w, int n, const uint8_t *c)
{
    int32_t px = cx + rad, py = cy;
    for (int i = 1; i <= n; i++) {
        const int32_t a = i * 8192 / n;
        const int32_t x = cx + ((rad >> 5) * SINQ(a + 2048) >> 10), y = cy + ((rad >> 5) * SINQ(a) >> 10);
        ln(r, px, py, x, y, w, c);
        px = x; py = y;
    }
}
static void dashed(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t dash, int32_t gap, int32_t w, const uint8_t *c)
{
    const int horiz = y0 == y1;
    const int32_t len = horiz ? x1 - x0 : y1 - y0;
    for (int32_t t = 0; t < len; t += dash + gap) {
        const int32_t e = t + dash > len ? len : t + dash;
        if (horiz) ln(r, x0 + t, y0, x0 + e, y0, w, c);
        else ln(r, x0, y0 + t, x0, y0 + e, w, c);
    }
}
static void box(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    const int32_t k = QP(2);                               /* the corners cut by 2 px: rounded at this size */
    ln(r, x0 + k, y0, x1 - k, y0, w, c); ln(r, x1 - k, y0, x1, y0 + k, w, c);
    ln(r, x1, y0 + k, x1, y1 - k, w, c); ln(r, x1, y1 - k, x1 - k, y1, w, c);
    ln(r, x1 - k, y1, x0 + k, y1, w, c); ln(r, x0 + k, y1, x0, y1 - k, w, c);
    ln(r, x0, y1 - k, x0, y0 + k, w, c); ln(r, x0, y0 + k, x0 + k, y0, w, c);
}

/* the concept's parts (concept px) */
#define PIN_X(i) QX(96 + (i) * 679 / 10)
#define PIN_Y(j) QY(148 + (j) * 679 / 10)
#define SC_X0 QX(680)
#define SC_X1 QX(1497)
#define SC_Y0 QY(99)
#define SC_Y1 QY(269)
#define SC_MID QY(188)
#define FL_Y0 QY(293)
#define FL_Y1 QY(470)
#define FL_PASS QY(370)
#define FL_LANE0 QX(690)
#define FL_LANE1 QX(1490)
#define TL_X QX(748)
#define TL_Y QY(583)
#define TL_R QX(72)
#define TR_X0 QX(860)
#define TR_X1 QX(1495)
#define TR_TOP QY(538)
#define TR_BASE QY(643)
#define TR_Y0 QY(500)
#define RG_X QX(1395)
#define RG_Y QY(575)

/* the static parts: brackets, frames, ticks, the empty pins (drawn once, kept by the core's static-prefix cache) */
static void pb_static(void *scr)
{
    (void)scr;
    void *r = op1_raster();
    const int32_t w = QP(1.1);
    /* brackets */
    ln(r, QX(40), QY(103), QX(40), QY(668), w, C_GREY); ln(r, QX(40), QY(103), QX(62), QY(103), w, C_GREY);
    ln(r, QX(40), QY(668), QX(62), QY(668), w, C_GREY);
    ln(r, QX(630), QY(103), QX(630), QY(668), w, C_GREY); ln(r, QX(608), QY(103), QX(630), QY(103), w, C_GREY);
    ln(r, QX(608), QY(668), QX(630), QY(668), w, C_GREY);
    for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++) circle(r, PIN_X(i), PIN_Y(j), QP(3.7), QP(1.0), 12, C_GREY);
    /* the scope */
    box(r, SC_X0, SC_Y0, SC_X1, SC_Y1, w, C_GREY);
    static const int16_t sct[4] = { 135, 170, 205, 236 };
    for (int i = 0; i < 4; i++) {
        ln(r, SC_X0, QY(sct[i]), SC_X0 + QP(2.5), QY(sct[i]), w, C_GREY);
        ln(r, SC_X1 - QP(2.5), QY(sct[i]), SC_X1, QY(sct[i]), w, C_GREY);
    }
    dashed(r, SC_X0 + QP(1.5), SC_MID, SC_X1 - QP(1.5), SC_MID, QP(3.6), QP(2.4), QP(0.9), C_GREY);
    /* the filter lane */
    box(r, SC_X0, FL_Y0, SC_X1, FL_Y1, w, C_GREY);
    static const int16_t flt[4] = { 342, 370, 400, 435 };
    for (int i = 0; i < 4; i++) ln(r, SC_X0, QY(flt[i]), SC_X0 + QP(2.5), QY(flt[i]), w, C_GREY);
    /* the trapezoid's frame: the top line and the ends */
    ln(r, TR_X0, TR_Y0, TR_X1, TR_Y0, w, C_GREY);
    ln(r, TR_X1, TR_Y0, TR_X1, TR_BASE, w, C_GREY);
    dashed(r, TR_X0, TR_Y0, TR_X0, TR_BASE, QP(2.4), QP(1.6), QP(0.9), C_GREY);
    /* the tilt dial */
    circle(r, TL_X, TL_Y, TL_R, QP(1.4), 32, C_NAVY);
    ln(r, TL_X - TL_R, TL_Y, TL_X + TL_R, TL_Y, QP(1.1), C_NAVY);
    ln(r, TL_X, TL_Y - TL_R, TL_X, TL_Y + TL_R, QP(1.1), C_NAVY);
}

/* ---- the oscillators as the voice makes them, for the scope: Q15 at phase ph (Q15 a cycle) ---- */
static int32_t sine_q15(int32_t ph) { return SINQ(ph >> 2); }              /* ph Q15 cycles -> 8192 a turn */
static int32_t osc1_at(int32_t p, int32_t d)
{
    p &= 32767;
    const int32_t pp = p < d ? p * 16384 / d : 16384 + (p - d) * 16384 / (32768 - d);
    return -sine_q15(pp + 8192);                        /* -cos */
}
static int32_t osc2_at(int32_t p, const pb_shape_t *s)
{
    p &= 32767;
    int32_t t = p * 2 - 32768;                          /* the voice's triangle from its phase */
    t = (t < 0 ? -t : t) * 2 - 32768;
    const int32_t dc = s->thr * 2 * (s->gain - 1024) / 15360;
    int32_t o = (((t >> 1) - s->thr) * s->gain >> 9) + dc;
    return o > 32767 ? 32767 : o < -32767 ? -32767 : o;
}

/* ---- state between frames ---- */
static uint16_t pin_now[PB_NSRC], pin_old[PB_NSRC];
static int32_t pin_ms = 1000;                           /* since the last PATCH step */
static int seen_slot = -1, seen_tune = -1;
static uint32_t seen_gen;
static int16_t seen_engine, seen_w[8];
static int32_t tune_ms = 1000, orbit, scat_seed = 1, flick, dotx, doty, ride;

/* a solid disc for the pins: seven horizontal strokes (butt caps), overlapping by a third of their width, so no seam
 * shows at any position */
static void disc(void *r, int32_t x, int32_t y, int32_t rad, const uint8_t *c)
{
    static const int16_t dy[7] = { -878, -585, -293, 0, 293, 585, 878 }, hw[7] = { 478, 811, 981, 1024, 981, 811, 478 };
    const int32_t w = (rad * 420) >> 10;
    for (int i = 0; i < 7; i++) {
        const int32_t yy = y + ((rad * dy[i]) >> 10), h = (rad * hw[i]) >> 10;
        ln(r, x - h, yy, x + h, yy, w, c);
    }
}
/* one pin as its shape at (x, y), radius rad (+ sw, the swell); col: one colour for every shape (Shift's navy), or 0 */
static void pin_shape(void *r, int32_t x, int32_t y, int p, int32_t rad, int32_t sw, const uint8_t *col)
{
    disc(r, x, y, rad + QP(0.5), C_BLACK);                 /* over the hole */
    if (p == PB_P_WHITE) disc(r, x, y, rad + sw, col ? col : C_WHITE);
    else if (p == PB_P_GREEN) {
        circle(r, x, y, rad - QP(0.4), QP(1.3), 14, col ? col : C_GREEN);
        dot(r, x, y, (rad * 2) / 5 + sw, col ? col : C_GREEN);
    } else {
        disc(r, x, y, rad + sw, col ? col : C_RED);
        const int32_t h = (rad * 5) / 8;
        ln(r, x - h, y, x + h, y, QP(1.3), C_BLACK);
    }
}
static const uint8_t *pin_colour(int p) { return p == PB_P_WHITE ? C_WHITE : p == PB_P_GREEN ? C_GREEN : C_RED; }

static void pins(void *r, int shift, int playing)
{
    for (int j = 0; j < PB_NSRC; j++)
        for (int i = 0; i < PB_NDST; i++) {
            const int p = pb_pin(pin_now, j, i), o = pb_pin(pin_old, j, i);
            const int32_t x = PIN_X(i), y = PIN_Y(j);
            if (p != o && o && pin_ms < 90) {              /* the old pin shrinks out */
                dot(r, x, y, QP(4.2) * (90 - pin_ms) / 90, shift ? C_NAVY : pin_colour(o));
                if (!p) continue;
            }
            if (!p) continue;
            int32_t sw = 0;
            if (playing && !shift) {
                int32_t s = pb_live.src[j];
                s = s < 0 ? -s : s;
                sw = (s * 820) >> 15;                   /* up to 0.8 px with its source */
            }
            pin_shape(r, x, y, p, QP(4.2), sw, shift ? C_NAVY : 0);
            if (p != o && pin_ms < 60)                  /* pops in */
                circle(r, x, y, QP(3) + QP(3) * pin_ms / 60, QP(1.0), 14, shift ? C_NAVY : pin_colour(p));
        }
}

/* the scope's wave in whole device pixels: one 1 px column per panel pixel from x0 to x1, lit from the curve's highest to
 * its lowest point across the column, widened to w (whole px, at least 2) about the curve. The 96 raster segments it
 * replaced overlapped at their joins (a doubled edge), snapped the near-flat ones at the peaks as horizontal lines
 * (a stepped bump) and ended in a butt cap at the frame (owner photo 2026-11-18) */
static int32_t wave_y(int32_t ph, const pb_shape_t *s, int both, int32_t amp)
{
    int32_t v = osc1_at(ph, s->d);
    if (both > 0) v = (int32_t)(((int64_t)v * 32767 + (int64_t)osc2_at(ph, s) * s->lv2) / (32767 + s->lv2));
    else if (both < 0) v = osc2_at(ph, s);
    return (SC_MID - ((amp >> 5) * v >> 10)) * op1_dev_scale() >> 10;     /* Q10 device px */
}
static void wave(void *r, int32_t cycles_q12, int32_t amp, const pb_shape_t *s, int both, int32_t w, const uint8_t *c)
{
    const int32_t x0 = SC_X0 + QP(1.5), x1 = SC_X1 - QP(3);
    const int32_t c0 = sq_snap(x0, 0, 1), c1 = sq_snap(x1, 0, 1);              /* column edges, Q10 device px */
    int32_t n = (w + 512) >> 10;
    if (n < 2) n = 2;
    const int32_t h = n << 9;                           /* half the width */
    int32_t py = 0;
    for (int32_t e = c0; e <= c1; e += 1024) {         /* each column edge: the curve's y there */
        const int32_t ph = (int32_t)((int64_t)(sq_unit(e, 1) - x0) * cycles_q12 * 8 / (x1 - x0));   /* Q15 cycles */
        const int32_t y = wave_y(ph, s, both, amp);
        if (e > c0) {
            const int32_t lo = (y < py ? y : py) - h, hi = (y < py ? py : y) + h;
            const int32_t t = (lo + 512) & ~1023;
            int32_t b = (hi + 512) & ~1023;
            if (b - t < n << 10) b = t + (n << 10);
            const int32_t x = sq_unit(e - 512, 1);
            sq_rline(r, x, sq_unit(t, 0), x, sq_unit(b, 0), 1024, c);
        }
        py = y;
    }
}

/* the filter lane: the pass band at FL_PASS (sagging with the response), the knee, the roll-off, the spike */
static void filter(void *r, int32_t kcut, int32_t kres, int32_t kraw, int shift, int playing)
{
    const int32_t knee = FL_LANE0 + QP(8) + (int32_t)((int64_t)(QP(150) - QP(8)) * kcut >> 15);
    const int32_t res = kres > 32767 ? 32767 : kres;
    const int32_t sag = (QP(4) * res) >> 15;
    const int32_t pass = FL_PASS + sag;
    const int32_t floor = FL_Y1 - QP(2.6);
    const uint8_t *g = shift ? C_NAVY : C_GREEN, *wc = shift ? C_NAVY : C_WHITE;
    ln(r, FL_LANE0, pass, knee, pass, QP(1.8), g);
    /* the roll-off: (floor - pass) * (1 - 1 / (1 + (d / 12 px)^2)) */
    int32_t px = knee, py = pass;
    for (int i = 1; i <= 24; i++) {
        const int32_t x = knee + (int32_t)((int64_t)(FL_LANE1 - knee) * i / 24);
        if (x <= knee) break;
        const int32_t d = (x - knee) >> 10, t = d * d * 1024 / 144;           /* (d / 12)^2, Q10 */
        const int32_t y = pass + (int32_t)((int64_t)(floor - pass) * t / (1024 + t));
        ln(r, px, py, x, y, QP(1.8), g);
        px = x; py = y;
    }
    ln(r, knee, pass - QP(3.6), knee, pass + QP(3.6), QP(1.4), g);           /* the knee tick */
    if (!shift) dashed(r, knee, pass + QP(4), knee, FL_Y1 - QP(1), QP(1.6), QP(1.4), QP(0.8), C_GREY);
    /* the spike: height 0 .. 13 px with the response, narrower as it grows */
    const int32_t h = (QP(13) * res) >> 15;
    if (h > QP(0.6)) {
        const int32_t hw = QP(9) - (QP(6) * res >> 15), cx = knee + QP(2);
        int32_t qx = cx - hw, qy = pass;
        for (int i = -7; i <= 7; i++) {
            const int32_t x = cx + hw * i / 7, a = i < 0 ? -i : i;
            const int32_t y = pass - (int32_t)((int64_t)h * (49 - a * a) * (49 - a * a) / 2401);
            if (i > -7) ln(r, qx, qy, x, y, QP(1.5), wc);
            qx = x; qy = y;
        }
        if (kraw > 26214 && !shift) {                    /* the squealing last fifth of RESPONSE: three whistle strokes */
            const int32_t on = (kraw - 26214) * 5 > 32767 ? 32767 : (kraw - 26214) * 5;   /* 0 .. 32767 */
            for (int k = 0; k < 3; k++) {
                const int32_t pulse = playing ? (SINQ(flick * 1100 + k * 2730) >> 6) : 256;   /* -512 .. 512 */
                const int32_t len = (QP(2) + (QP(3) * on >> 15)) * (768 + pulse) >> 10;
                const int32_t ax = cx - QP(6) + k * QP(6), ay = pass - h - QP(2.5) + (k == 1 ? -QP(1.5) : 0);
                ln(r, ax + (k - 1) * QP(1), ay, ax + (k - 1) * QP(1) + (k - 1) * len / 2, ay - len, QP(1.2), C_WHITE);
            }
        }
    }
}

/* the trapezoid, laid out from T2's words: x widths of attack, on, decay, off in a lane */
static void trap_layout(const volatile int16_t *t2, int32_t lane, int32_t *wa, int32_t *wo, int32_t *wd, int32_t *wf, int *manual)
{
    int32_t x[4];
    for (int i = 0; i < 4; i++) x[i] = pb_t2_norm(t2[i], i);
    *manual = x[3] >= PB_OFF_MANUAL;
    const int32_t u = lane / 8;                         /* each segment 1/32 .. 1/4 of the lane */
    *wa = u / 4 + (int32_t)((int64_t)(u * 7 / 4) * x[0] >> 15);
    *wo = u / 4 + (int32_t)((int64_t)(u * 7 / 4) * x[1] >> 15);
    *wd = u / 4 + (int32_t)((int64_t)(u * 7 / 4) * x[2] >> 15);
    *wf = *manual ? lane - *wa - *wo - *wd : u / 4 + (int32_t)((int64_t)(u * 7 / 4) * x[3] >> 15);
}
static void trapezoid(void *r, int32_t x0, int32_t lane, int32_t top, int32_t base, const volatile int16_t *t2,
                      int32_t w, const uint8_t *c, int seps, int32_t *corner_x)
{
    int32_t wa, wo, wd, wf;
    int manual;
    trap_layout(t2, lane, &wa, &wo, &wd, &wf, &manual);
    const int32_t xa = x0 + wa, xo = xa + wo, xd = xo + wd, xf = manual ? x0 + lane : xd + wf;
    ln(r, x0, base, xa, top, w, c);
    ln(r, xa, top, xo, top, w, c);
    ln(r, xo, top, xd, base, w, c);
    ln(r, xd, base, xf, base, w, c);
    if (xf < x0 + lane) ln(r, xf, base, x0 + lane, base, QP(1.1), C_GREY);
    if (seps) {
        dashed(r, xa, top - QP(7), xa, base, QP(2.4), QP(1.6), QP(0.9), C_GREY);
        dashed(r, xo, top - QP(7), xo, base, QP(2.4), QP(1.6), QP(0.9), C_GREY);
        dashed(r, xd, top - QP(7), xd, base, QP(2.4), QP(1.6), QP(0.9), C_GREY);
    }
    if (corner_x) { corner_x[0] = xa; corner_x[1] = xo; corner_x[2] = xd; corner_x[3] = xf; }
}
/* where the riding dot is: along the stage the last voice is in, at its level */
static void ride_point(const int32_t *cx, int32_t x0, int32_t top, int32_t base, int32_t *x, int32_t *y)
{
    const int32_t env = pb_live.env, st = pb_live.stage;
    const int32_t y_ = base - (int32_t)((int64_t)(base - top) * env >> 15);
    if (st == PB_ST_ATTACK) *x = x0 + (int32_t)((int64_t)(cx[0] - x0) * env >> 15);
    else if (st == PB_ST_ON || st == PB_ST_HOLD) {
        ride = st == PB_ST_HOLD ? 32767 : ride + 2048 > 32767 ? 32767 : ride + 2048;
        *x = cx[0] + (int32_t)((int64_t)(cx[1] - cx[0]) * ride >> 15);
    } else if (st == PB_ST_DECAY) *x = cx[2] - (int32_t)((int64_t)(cx[2] - cx[1]) * env >> 15);
    else *x = cx[2] + ((cx[3] - cx[2]) >> 1);
    if (st != PB_ST_ON && st != PB_ST_HOLD) ride = 0;
    *y = y_;
}

/* ---- edit mode: the big board and the panel (canvas units: the mockup's pixels / 1.25, fitted into x 3..317,
 * y 5..137) ---- */
#define ED_X(i) QP(62 + (i) * 17)                           /* the columns' centres */
#define ED_Y(j) QP(24 + (j) * 15)                           /* the rows' centres */
#define ED_PIN QP(4.2)
#define ED_TOP QP(13.5)                                     /* the cables' top: under the names */
#define ED_CABLE0 QP(50)                                    /* the cables' left end: after the longest name */
static const char *const PB_SRC_NAME[PB_NSRC] = { "OSC 3", "ENVELOPE", "TILT X", "TILT Y", "NOISE", "OSC 2", "KEY", "RANDOM" };
static const char *const PB_DST_ABBR[PB_NDST] = { "P1", "P2", "FLT", "RES", "SHP", "RNG", "NSE", "LVL" };
static const char *const PB_DST_NAME[PB_NDST] = { "OSC 1 PITCH", "OSC 2 PITCH", "FILTER", "RESPONSE", "SHAPE", "RING", "NOISE", "LEVEL" };
static const char *const PB_PIN_NAME[4] = { "OFF", "FULL", "GENTLE", "INVERT" };
static int32_t text_w(const char *t, int32_t s)             /* the stroke font's ink width */
{
    int32_t w = 0;
    for (; *t; t++) w += (*t == '1' || *t == '.' ? 4 : 6) * s;
    return w - 2 * s;
}

static void pb_edit_page(void *scr, int dt, const int16_t *w)
{
    op1_screen_draw(scr, dt);                           /* the empty SVG; no cached prefix here */
    void *r = op1_raster();
    uint16_t b[PB_NSRC];
    (void)w;
    pb_board_custom(b);                                 /* edit mode edits the custom board */
    const int cr = pb_ui.row & 7, cc = pb_ui.col & 7;
    /* cables: each row with pins from its name to its last pin; each column with pins from its name to its last pin */
    for (int j = 0; j < PB_NSRC; j++) {
        int last = -1;
        for (int i = 0; i < PB_NDST; i++) if (pb_pin(b, j, i)) last = i;
        if (last >= 0) ln(r, ED_CABLE0, ED_Y(j), ED_X(last), ED_Y(j), QP(0.9), C_DIM);
    }
    for (int i = 0; i < PB_NDST; i++) {
        int last = -1;
        for (int j = 0; j < PB_NSRC; j++) if (pb_pin(b, j, i)) last = j;
        if (last >= 0) ln(r, ED_X(i), ED_TOP, ED_X(i), ED_Y(last), QP(0.9), C_DIM);
    }
    /* the names */
    for (int j = 0; j < PB_NSRC; j++)
        sq_text(r, QP(4), ED_Y(j) - QP(2.9), QP(0.95), PB_SRC_NAME[j], QP(1.1), j == cr ? C_BLUE : C_GREY);
    for (int i = 0; i < PB_NDST; i++)
        sq_text(r, ED_X(i) - text_w(PB_DST_ABBR[i], QP(0.8)) / 2, QP(5.5), QP(0.8), PB_DST_ABBR[i], QP(1.0),
                i == cc ? C_GREEN : C_GREY);
    /* the holes and the pins */
    for (int j = 0; j < PB_NSRC; j++)
        for (int i = 0; i < PB_NDST; i++) {
            const int p = pb_pin(b, j, i);
            if (p) pin_shape(r, ED_X(i), ED_Y(j), p, ED_PIN, 0, 0);
            else circle(r, ED_X(i), ED_Y(j), QP(3.0), QP(0.9), 10, C_GREY);
        }
    /* the cursor */
    {
        const int32_t x = ED_X(cc), y = ED_Y(cr), h = QP(6.4);
        ln(r, x - h, y - h, x + h, y - h, QP(1.0), C_WHITE); ln(r, x + h, y - h, x + h, y + h, QP(1.0), C_WHITE);
        ln(r, x + h, y + h, x - h, y + h, QP(1.0), C_WHITE); ln(r, x - h, y + h, x - h, y - h, QP(1.0), C_WHITE);
    }
    /* the panel */
    const int32_t px0 = QP(192), px1 = QP(316);
    box(r, px0, QP(18), px1, QP(136), QP(1.0), C_GREY);
    sq_text(r, QP(199), QP(25), QP(1.25), PB_SRC_NAME[cr], QP(1.4), C_BLUE);
    ln(r, QP(199), QP(40.5), QP(202.5), QP(43.75), QP(1.4), C_GREEN);   /* ">" (the font has none) */
    ln(r, QP(202.5), QP(43.75), QP(199), QP(47), QP(1.4), C_GREEN);
    sq_text(r, QP(208), QP(40), QP(1.25), PB_DST_NAME[cc], QP(1.4), C_GREEN);
    const int cur = pb_pin(b, cr, cc);
    for (int k = 0; k < 4; k++) {
        const int32_t y = QP(64 + k * 15);
        if (k) pin_shape(r, QP(207), y, k, QP(3.6), 0, 0);
        else circle(r, QP(207), y, QP(3.0), QP(0.9), 10, C_GREY);
        sq_text(r, QP(217), y - QP(3), QP(1.0), PB_PIN_NAME[k], QP(1.2), k == cur ? C_WHITE : C_GREY);
        if (k == cur) {
            const int32_t fy0 = y - QP(6.5), fy1 = y + QP(6.5), fx0 = QP(198), fx1 = QP(308);
            ln(r, fx0, fy0, fx1, fy0, QP(1.0), C_WHITE); ln(r, fx1, fy0, fx1, fy1, QP(1.0), C_WHITE);
            ln(r, fx1, fy1, fx0, fy1, QP(1.0), C_WHITE); ln(r, fx0, fy1, fx0, fy0, QP(1.0), C_WHITE);
        }
    }
    sq_text(r, QP(199), QP(124), QP(1.0), "ORANGE: DONE", QP(1.2), C_RED);
}

static void pb_screen_init(void *scr)
{
    (void)scr;
    const op1_engine_t *e = &ENGINE_pinboard.ext.voice;
    op1_engine_knob_steps(e, 3, PB_STEPS);                  /* orange: the 64 patterns and CUSTOM, one a detent */
    op1_engine_shift(e, 0, 8);                              /* Shift + blue: OSC 2 TUNE, 8 steps (word 5) */
    op1_engine_shift(e, 1, 1);                              /* Shift + green: NOISE (word 6) */
    op1_engine_shift(e, 2, 1);                              /* Shift + white: RING (word 7 bits 0..6) */
    op1_engine_shift(e, 3, 1);                              /* Shift + orange: OSC 3 RATE (word 7 bits 8..14) */
}

static void pb_screen_update(void *scr, int dt)
{
    const int slot = OP1_SCREEN_SLOT & 7;
    const int16_t *w = op1_synth_knobs(slot);
    int16_t kn[4];
    op1_synth_knobs_live(slot, kn);
    int32_t k[4];
    for (int i = 0; i < 4; i++) k[i] = kn[i] < 0 ? 0 : kn[i];
    if (dt < 0) dt = 0;
    if (dt > 200) dt = 200;
    const int shift = PB_SHIFT != 0;
    const int playing = pb_live.voices > 0 && pb_live.stage != PB_ST_DONE;

    /* the board: the sound's own (its data) or the PATCH pattern; the data read on a change (a new sound, a word, the
     * editor's gen) and every eighth frame (a preset with the same words) */
    const int pattern = pb_pattern_of(w);
    const int sound = slot != seen_slot || w[4] != seen_engine;
    int moved = sound;
    for (int i = 0; i < 8 && !moved; i++) moved = w[i] != seen_w[i];
    if (moved || pb_board.gen != seen_gen || !(flick & 7)) pb_board_sync(slot);
    seen_gen = pb_board.gen;
    if (sound) pb_ui.edit = 0;                          /* another sound: edit mode ends */
    {
        uint16_t now[PB_NSRC];
        pb_board_now(w, now);
        int same = 1;
        for (int i = 0; i < PB_NSRC; i++) same &= now[i] == pin_now[i];
        if (!same || sound) {                           /* the board changed: pop in, shrink out (not for a new sound) */
            for (int i = 0; i < PB_NSRC; i++) { pin_old[i] = sound ? now[i] : pin_now[i]; pin_now[i] = now[i]; }
            pin_ms = sound ? 1000 : 0;
        }
    }
    for (int i = 0; i < 8; i++) seen_w[i] = w[i];
    seen_slot = slot;
    seen_engine = w[4];
    pin_ms += dt;
    const int tune = pb_tune_of(w);
    if (tune != seen_tune) { tune_ms = seen_tune < 0 ? 1000 : 0; seen_tune = tune; }
    tune_ms += dt;
    flick++;
    if (pb_ui.edit) { pb_edit_page(scr, dt, w); return; }

    op1_screen_cached_extra(pb_static);
    op1_screen_draw_cached(scr, dt, 0);
    void *r = op1_raster();

    pins(r, shift, playing);
    /* the pattern's name above the board (PATCH's colour), its number at the right; CUSTOM for the sound's own */
    {
        const uint8_t *nc = shift ? C_NAVY : C_RED;
        sq_text(r, QX(40), QP(6), QP(1.0), pattern == PB_CUSTOM ? "CUSTOM" : PB_PATTERN_NAME[pattern], QP(1.2), nc);
        if (pattern != PB_CUSTOM) {
            char num[3] = { (char)('0' + (pattern + 1) / 10), (char)('0' + (pattern + 1) % 10), 0 };
            sq_text(r, QX(630) - QP(10), QP(6), QP(1.0), num[0] == '0' ? num + 1 : num, QP(1.2), shift ? C_NAVY : C_GREY);
        }
    }

    /* the scope: blue, one and a half cycles of osc 1's shaper */
    pb_shape_t s;
    pb_shape(k[0], &s);
    wave(r, 6144, QP(12.5), &s, 0, QP(1.9), shift ? C_NAVY : C_BLUE);
    if (shift) {                                        /* osc 2 at its interval: cycles x the ratio, a short overshoot */
        const int32_t q = PB_TUNE_Q12[tune];
        int32_t ratio = 4096;                           /* 2^(q / 4096), Q12, from the sine table's neighbour: a few steps */
        {
            int32_t o = q;
            while (o >= 4096) { ratio <<= 1; o -= 4096; }
            while (o < 0) { ratio >>= 1; o += 4096; }
            ratio += (int32_t)(((int64_t)ratio * o * 2839) >> 24) + (int32_t)(((int64_t)ratio * o * o / 4096 * 984) >> 24);
        }
        if (tune_ms < 50) ratio += ratio / 10;
        pb_shape_t s2;
        s2.d = s.d; s2.lv2 = 0; s2.gain = s.gain; s2.thr = s.thr;
        wave(r, (6144 * ratio) >> 12, QP(12.5), &s2, -1, QP(1.5), C_BLUE);
    }

    /* the filter lane */
    filter(r, k[1], k[2] * 5 / 4 > 32767 ? 32767 : k[2] * 5 / 4, k[2], shift, playing);
    if (shift) {                                        /* NOISE: speckles left of the knee */
        const int32_t nv = pb_noise_of(w);
        const int count = 4 + (int)((nv * 56) >> 15);
        const int32_t knee = FL_LANE0 + QP(8) + (int32_t)((int64_t)(QP(150) - QP(8)) * k[1] >> 15);
        const int32_t size = QP(1.5) - (QP(1) * nv >> 15);      /* radius 1.5 (red) .. 0.5 px (blue) */
        uint32_t rs = playing ? (uint32_t)(scat_seed = scat_seed * 1103515245 + 12345) : 0x2545F491u;
        {
            for (int i = 0; i < count; i++) {
                rs = rs * 1664525u + 1013904223u;
                const int32_t x = FL_LANE0 + QP(1) + (int32_t)(((rs >> 16) * (uint32_t)(knee - FL_LANE0 - QP(4))) >> 16);
                rs = rs * 1664525u + 1013904223u;
                const int32_t y = FL_Y0 + QP(5) + (int32_t)(((rs >> 16) * (uint32_t)(FL_Y1 - FL_Y0 - QP(9))) >> 16);
                dot(r, x, y, size, C_GREEN);
            }
        }
    }

    /* the trapezoid */
    const volatile int16_t *t2 = op1_t2_words(slot);
    int32_t cx[4];
    trapezoid(r, TR_X0 + QP(0.6), TR_X1 - TR_X0 - QP(1), TR_TOP, TR_BASE, t2, QP(1.6), shift ? C_NAVY : C_LAV, !shift, cx);
    if (playing && !shift) {
        int32_t x, y;
        ride_point(cx, TR_X0, TR_TOP, TR_BASE, &x, &y);
        dot(r, x, y, QP(2.6), C_WHITE);
    }
    if (shift) {                                        /* RING: two linked rings */
        const int32_t rv = pb_ring_of(w);
        const int32_t sep = QP(15) - (QP(13.5) * rv) / 127;
        const int32_t wr = playing && rv && (flick & 1) ? QP(1.0) : QP(1.5);
        circle(r, RG_X - sep / 2, RG_Y, QP(7.5), wr, 24, C_WHITE);
        circle(r, RG_X + sep / 2, RG_Y, QP(7.5), wr, 24, C_WHITE);
    }

    /* the tilt dial: the joystick dot (smoothed), or the osc 3 orbit with Shift */
    dotx += ((pb_live.tiltx * 10 >> 5) - dotx) >> 2;    /* +-10 px (Q10 / 32) */
    doty += ((-pb_live.tilty * 10 >> 5) - doty) >> 2;
    dot(r, TL_X + dotx, TL_Y + doty, QP(2.6), shift ? C_NAVY : C_LAV);
    if (shift) {
        const int32_t rate = pb_rate_of(w);
        /* osc 3's rate (0.025 Hz * 2^(14.3 v / 127)), divided by 2 until it is under 8 Hz: turns a ms, Q24 */
        int32_t oct = rate * 461;                         /* Q12 octaves over 0.025 Hz; 8 Hz = 8.32 octaves */
        while (oct > 34079) oct -= 4096;
        const int32_t hz_q16 = (int32_t)((1638LL * (4096 + (oct & 4095))) >> 12) << (oct >> 12);   /* 0.025 Hz = 1638 */
        orbit += (int32_t)(((int64_t)hz_q16 * dt * 8192) / 65536000);
        const int32_t rr = QP(11);
        const int32_t trail = 819 + (int32_t)((7372LL * rate) / 127);   /* 10 % .. 90 % of the turn */
        for (int i = 1; i <= 10; i++) {
            const int32_t a = orbit - trail * i / 10;
            dot(r, TL_X + ((rr >> 5) * SINQ(a + 2048) >> 10), TL_Y + ((rr >> 5) * SINQ(a) >> 10), QP(0.7), C_RED);
        }
        dot(r, TL_X + ((rr >> 5) * SINQ(orbit + 2048) >> 10), TL_Y + ((rr >> 5) * SINQ(orbit) >> 10), QP(2.6), C_RED);
    }
}

const op1_screen_t SCREEN_pinboard = { pb_screen_init, pb_screen_update };

/* ---- T2: the trapezoid, large ---- */
static void pb_t2_init(void *scr) { (void)scr; }
static void pb_t2_update(void *scr, int dt)
{
    pb_ui.edit = 0;                                     /* T2: edit mode ends */
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
    const int slot = OP1_SCREEN_SLOT & 7;
    const volatile int16_t *t2 = op1_t2_words(slot);
    const int32_t x0 = QP(14), lane = QP(292), top = QP(36), base = QP(112);
    int32_t cx[4];
    ln(r, x0, QP(24), x0 + lane, QP(24), QP(1.1), C_GREY);
    trapezoid(r, x0, lane, top, base, t2, QP(3), C_LAV, 1, cx);
    const uint8_t *cols[4] = { C_BLUE, C_GREEN, C_WHITE, C_RED };
    const int32_t cy[4] = { top, top, base, base };
    for (int i = 0; i < 4; i++) dot(r, cx[i], cy[i], QP(3.2), cols[i]);
    const int playing = pb_live.voices > 0 && pb_live.stage != PB_ST_DONE;
    if (playing) {
        int32_t x, y;
        ride_point(cx, x0, top, base, &x, &y);
        dot(r, x, y, QP(3.4), C_WHITE);
    }
    int32_t wa, wo, wd, wf;
    int manual;
    trap_layout(t2, lane, &wa, &wo, &wd, &wf, &manual);
    static const char *const name[4] = { "ATTACK", "ON", "DECAY", "OFF" };
    const int32_t mid[4] = { x0 + wa / 2, cx[0] + wo / 2, cx[1] + wd / 2, cx[2] + (cx[3] - cx[2]) / 2 };
    int32_t prev_end = 0;
    for (int i = 0; i < 4; i++) {
        const char *t = i == 3 && manual ? "MANUAL" : name[i];
        int n = 0;
        while (t[n]) n++;
        const int32_t s = QP(1.15), wdt = n * 6 * s - 2 * s;
        int32_t x = mid[i] - wdt / 2;
        if (x < prev_end + QP(3)) x = prev_end + QP(3);
        if (x + wdt > QP(306)) x = QP(306) - wdt;
        prev_end = sq_text(r, x, QP(122), s, t, QP(1.3), cols[i]);
    }
}
const op1_screen_t SCREEN_pinboard_t2 = { pb_t2_init, pb_t2_update };
#pragma GCC pop_options
