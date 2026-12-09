/* The panel frame shared by Composer and Trail (2026-11-17 redesign, root docs/design/composer-trail/spec.md, concept B):
 * a header line (title, the part, the pages as tabs with the shown one underlined or SHIFT lit, a play mark ringed when
 * latched, the song form as blocks, the section and bar at the right), a notes area, and a footer of four columns in the
 * encoder colours: name, value (one size), a bar for amounts or one pip per choice, and the push as a mark and one word.
 * Everything is live drawing through sq_text / sq_line, so it is pixel-snapped on every panel (docs/screen-art.md
 * "Pixel grid"). Ink stays within x 2..318, y 3..138. Header only (static inline): each plugin file has its own copy.
 * Coordinates are canvas units (320 x 160); the *q helpers take Q10 units.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef SEQ_PANEL_H
#define SEQ_PANEL_H
#include "seq_text.h"

#define SP_T_TITLE 1126                                /* title: 6.6 units tall */
#define SP_T_HEAD 1024                                 /* header words, labels and pushes: 6 units tall */
#define SP_T_VALUE 1229                                /* values: 7.2 tall, 10 characters in 70 units */
#define SP_HEAD_Y 5                                    /* header text top (title one unit higher) */
#define SP_LINE_Y 14                                   /* tab underline, the form's bar-progress line */
#define SP_AREA_Y0 18                                  /* the notes area */
#define SP_AREA_Y1 84
#define SP_LABEL_Y 90                                  /* footer rows: name, value, bar or pips (centre), push */
#define SP_VALUE_Y 100
#define SP_BAR_Y 115
#define SP_PUSH_Y 123
#define SP_COL_X(i) (9 + 80 * (i))                     /* the four columns */
#define SP_COL_W 66                                    /* bar / pips width */
#define SP_RIGHT 317                                   /* right edge of right-aligned text */

static const uint8_t sp_white[4] = {232, 232, 232, 255}, sp_blue[4] = {105, 142, 255, 255}, sp_green[4] = {0, 223, 160, 255},
                     sp_orange[4] = {255, 91, 55, 255}, sp_dim[4] = {88, 100, 94, 255}, sp_tdim[4] = {150, 160, 155, 255},
                     sp_track[4] = {44, 50, 47, 255}, sp_black[4] = {0, 0, 0, 255};
static const uint8_t *const sp_enc[4] = {sp_blue, sp_green, sp_white, sp_orange};

static __attribute__((unused)) void sp_text(void *r, int x, int y, int scale, const char *s, const uint8_t *c)
{
    sq_text(r, OP1_Q10(x), OP1_Q10(y), scale, s, scale * 3 / 4, c);
}
/* ink width in units ('1', '.', '*' take 4 grid units, the rest 6; the last gap not counted) */
static __attribute__((unused)) int sp_width(const char *s, int scale)
{
    int u = 0;
    for (; *s; s++) u += *s == '1' || *s == '.' || *s == '*' ? 4 : 6;
    return u ? (u - 2) * scale / 1024 : 0;
}
/* a filled rectangle x0..x1, y0..y1 (Q10 units): one horizontal raster line as thick as the rectangle is tall, in
 * whole pixels of the running panel (sq_line snaps it; at least 2 px) */
static __attribute__((unused)) void sp_rectq(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, const uint8_t *c)
{
    int32_t h = (y1 - y0) * op1_dev_scale() / 1024;  /* Q10 px */
    sq_line(r, x0, (y0 + y1) / 2, x1, (y0 + y1) / 2, h, c);
}
static __attribute__((unused)) void sp_hline(void *r, int x0, int x1, int y, int px, const uint8_t *c)
{
    sq_line(r, OP1_Q10(x0), OP1_Q10(y), OP1_Q10(x1), OP1_Q10(y), px << 10, c);
}
/* one pixel column of the running panel: column edge cx (Q10 device px), rows top .. top + h - 1 (top a Q10 device px
 * edge, h whole px); a 1 px raster line on the column's centre, its ends on pixel edges: lights exactly those pixels */
static __attribute__((unused)) void sp_pxcol(void *r, int32_t cx, int32_t top, int32_t h, const uint8_t *c)
{
    int32_t x = sq_unit(cx + 512, 1);
    sq_rline(r, x, sq_unit(top, 0), x, sq_unit(top + (h << 10), 0), 1024, c);
}
/* the play mark at x (11 units wide): stopped a dim square, playing a white triangle, latched the triangle ringed red.
 * The triangle is drawn in whole device pixels (7 rows, 6 columns: 7 5 5 3 3 1 px tall, centred on one row), centred
 * between the ring's snapped sides, so it is the same clean shape on every panel (owner photo 2026-11-18: the three
 * unit slices snapped separately into a notched block) */
static __attribute__((unused)) void sp_mark(void *r, int x, int running, int latched)
{
    int32_t q = OP1_Q10(x);
    if (!running) { sp_rectq(r, q + 3 * 1024, OP1_Q10(6), q + 9 * 1024, OP1_Q10(12), sp_dim); return; }
    int32_t x0 = q + 512, x1 = q + 11 * 1024 - 512, y0 = 4505, y1 = 13926;
    if (latched) {                                    /* the ring: 2 px sides around x .. x + 11, y 4.4 .. 13.6 */
        sq_line(r, x0, y0, x1, y0, 2048, sp_orange); sq_line(r, x0, y1, x1, y1, 2048, sp_orange);
        sq_line(r, x0, y0, x0, y1, 2048, sp_orange); sq_line(r, x1, y0, x1, y1, 2048, sp_orange);
    }
    static const uint8_t tri[6] = {7, 5, 5, 3, 3, 1};
    int32_t l = sq_snap(x0, 0, 1) + 1024, rr = sq_snap(x1, 0, 1) - 1024;      /* inside the ring's 2 px sides */
    int32_t t = sq_snap(y0, 0, 0) + 1024, b = sq_snap(y1, 0, 0) - 1024;
    l += ((rr - l - 6 * 1024) >> 11) << 10;           /* whole px: centred, any odd pixel to the right */
    t += ((b - t - 7 * 1024) >> 11) << 10;
    for (int k = 0; k < 6; k++) sp_pxcol(r, l + (k << 10), t + ((7 - tri[k]) << 9), tri[k], sp_white);
}
/* the title and the tabs (pages, the shown one green and underlined; Shift: SHIFT lit instead); returns the x after */
static __attribute__((unused)) int sp_header(void *r, const char *title, const char *part, const char *const *tabs, int ntabs,
                                             int shown, int shift)
{
    sp_text(r, 3, SP_HEAD_Y, SP_T_HEAD, title, sp_white);   /* the header words' size and top: one baseline (owner
                                                       * photo 2026-11-18: the taller title stood above LEAD) */
    int x = 3 + sp_width(title, SP_T_HEAD) + 6;       /* a character's width between title, part and tabs */
    if (part) { sp_text(r, x, SP_HEAD_Y, SP_T_HEAD, part, sp_orange); x += sp_width(part, SP_T_HEAD) + 6; }
    for (int i = 0; i < (shift ? 1 : ntabs); i++) {
        const char *t = shift ? "SHIFT" : tabs[i];
        int w = sp_width(t, SP_T_HEAD), lit = shift || i == shown;
        sp_text(r, x, SP_HEAD_Y, SP_T_HEAD, t, lit ? sp_green : sp_tdim);
        if (lit) sp_hline(r, x, x + w, SP_LINE_Y, 2, sp_green);
        x += w + 5;
    }
    return x + 1;
}
/* the song form between x0 and x1, one cell per section (up to 7 units wide): the section's letter (cell[i]: V, C or D,
 * B) at the header size when a cell is at least 6 units wide (owner 2026-11-18: name the sections), else a block (the
 * 2026-11-17 form); the playing cell red, the others dim. Under the playing cell a dim track as wide as the cell with
 * the white bar progress on it (prog 0..1024; alone, its first eighth read as a stray mark) */
static __attribute__((unused)) void sp_form(void *r, int x0, int x1, const char *cell, int n, int lit, int prog)
{
    if (n <= 0 || x1 <= x0) return;
    int32_t w = OP1_Q10(x1 - x0) / n;
    if (w > 7 * 1024) w = 7 * 1024;
    for (int i = 0; i < n; i++) {
        int32_t a = OP1_Q10(x0) + i * w, b = a + w - (w >= 5120 ? 2048 : 1024);   /* narrow cells: a 1-unit gap */
        const uint8_t *c = i == lit ? sp_orange : (w >= 6 * 1024 ? sp_tdim : sp_dim);
        if (w >= 6 * 1024) {
            char one[2] = {cell[i], 0};
            b = a + 4 * 1024;                          /* the letter's ink: 4 units */
            sq_text(r, a, OP1_Q10(SP_HEAD_Y), SP_T_HEAD, one, SP_T_HEAD * 3 / 4, c);
        } else
            sp_rectq(r, a, OP1_Q10(5), b, OP1_Q10(11), c);
        if (i == lit) {
            sq_line(r, a, OP1_Q10(SP_LINE_Y), b, OP1_Q10(SP_LINE_Y), 2048, sp_track);
            sq_line(r, a, OP1_Q10(SP_LINE_Y), a + (b - a) * (prog < 24 ? 24 : prog) / 1024, OP1_Q10(SP_LINE_Y), 2048, sp_white);
        }
    }
}
/* a footer column i: name (the encoder colour, tdim when the knob does nothing now), value (white / tdim), and
 * kind 0 nothing, 1 an amount bar (pos of n), 2 one pip per choice (pos of n; n <= 12), 3 a position marker (pos of
 * n choices); push: the word after a mark (0 none), push_live 0 draws it tdim */
enum { SP_NONE, SP_BAR, SP_PIPS, SP_POS };
static __attribute__((unused)) void sp_column(void *r, int i, const char *label, const char *value, int kind, int pos, int n,
                                              int live, const char *push, int push_live)
{
    int x = SP_COL_X(i);
    const uint8_t *c = live ? sp_enc[i] : sp_tdim;
    sp_text(r, x, SP_LABEL_Y, SP_T_HEAD, label, c);
    int vs = SP_T_VALUE, w = sp_width(value, vs), cap = i == 3 ? SP_RIGHT - x : 76;
    if (w > cap) vs = vs * cap / w;                   /* never for the known values (composer_fc_test, trail_fc_test) */
    sp_text(r, x, SP_VALUE_Y, vs, value, live ? sp_white : sp_tdim);
    int32_t x0 = OP1_Q10(x), y0 = OP1_Q10(SP_BAR_Y) - 1331, y1 = OP1_Q10(SP_BAR_Y) + 1331, W = OP1_Q10(SP_COL_W);
    if (kind == SP_BAR && n > 0) {
        int32_t f = W * (pos < 0 ? 0 : pos > n ? n : pos) / n;
        if (f < W) sp_rectq(r, x0 + f, y0, x0 + W, y1, sp_track);
        if (f > 0) sp_rectq(r, x0, y0, x0 + f, y1, c);
    } else if (kind == SP_PIPS && n > 0) {
        int32_t g = 2048, p = (W - (n - 1) * g) / n;
        for (int k = 0; k < n; k++) sp_rectq(r, x0 + k * (p + g), y0, x0 + k * (p + g) + p, y1, k == pos ? c : sp_track);
    } else if (kind == SP_POS && n > 1) {
        int32_t m = OP1_Q10(6), at = (W - m) * pos / (n - 1);
        sp_rectq(r, x0, y0, x0 + W, y1, sp_track);
        sp_rectq(r, x0 + at, y0 - 512, x0 + at + m, y1 + 512, c);
    }
    if (push && *push) {
        const uint8_t *pc = push_live ? sp_enc[i] : sp_tdim;
        sp_rectq(r, x0, OP1_Q10(SP_PUSH_Y + 1), x0 + OP1_Q10(4), OP1_Q10(SP_PUSH_Y + 5), pc);
        sp_text(r, x + 7, SP_PUSH_Y, SP_T_HEAD, push, pc);
    }
}
/* dotted vertical line (bar lines in the notes area): 1-unit dots every 4 units */
static __attribute__((unused)) void sp_dots(void *r, int x, int y0, int y1, const uint8_t *c)
{
    for (int y = y0; y < y1; y += 4) sq_line(r, OP1_Q10(x), OP1_Q10(y), OP1_Q10(x), OP1_Q10(y + 1), 2048, c);
}
#endif
