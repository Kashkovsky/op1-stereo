/* STEFAN's tape screen and its settings switch (after op1r-src screens/tfscreen.c by xoza, origin/main 3ec1f3e, 2a3c807;
 * GPL-3.0-or-later with the OP-1 firmware permission, PROVENANCE.md). Kennel's form, ARCHITECTURE.md "STEFAN":
 *
 * Screen: an iter-class screen object (empty usbout.svg, drawn in code with the stroke font) built at boot with the
 * other screens (tfs_ctor: SCREEN_CTOR writes the table entry for a moment, so never later, see kn_tapeview_ctor) and
 * put into the tape screen's slot (21) while STEFAN is on; R246's object back when it is off. The SEQ + TAPE view
 * (kennel/kn_midi.c) takes the slot over STEFAN's and gives it back to kn_tape_alt_obj (this one while on).
 *   top-left: the active track's number in a box, its state (playing / stopped / recording); top: the active head as
 *   m:ss:ms (never R246's transport position: STEFAN moves that back 3 min past 5:00, tape/tm.c); top-right: its speed
 *   and REV; right edge: record level and input meter; middle: +-8 s around the active head (clips, its loop, bar
 *   marks, the tape markers); bottom: the four tracks around their own heads.
 * Keys on this screen (KeyHandler, after the features and the tape hooks): T1..T4 select, Shift + T mute; Shift + STOP
 * / PLAY stop / start the active track; STOP while stopped: the active head to its loop in (or 0); s1 / s2 / s3 loop
 * in / out / on, Shift + s3 the clip under the head as loop; Shift + s5 reverse; < / > scrub, Shift + < / > bar jumps;
 * lift / drop / scissors at the active head (R246's clipboard, kennel's split wrapper: undo sees them); white speed
 * (ratios, Shift fine), red record level. This screen is the tape page for the features (dispatcher.c tape_page, as
 * op1r's): they get the keys first, and while STEFAN is on their playhead and loop are the active head and its loop
 * (kn_tape_alt below): the markers feature's red press / Shift + red press / Shift + red turn add, remove and jump at the
 * active head; undo's Tape + < / > (undo / redo), Shift + drop (merge), Tape + drop (paste), Tape + lift (copy) and
 * Tape + Shift + drop (bounce) act on the active track at its head / loop; Tape + T1..T4 is the tapes feature's. Their
 * popups (undo's progress, the tape switch) are drawn over this screen. Taken and ignored: Shift + lift and Shift +
 * scissors (R246's act at its transport position, which is not the head shown here). Every other key stays R246's.
 * Switch: a core switch "STEFAN" on the settings page (kn_setting_core, core page 1 white). Turned on the KeyHandler only asks; the main
 * loop (tfs_service) calls kn_stefan_set, shows a toast on -1 / -2 / -3 and saves the row stefan / on only with the
 * result (failed: stays off and saved off). At boot (the main loop pass after BOOT_DONE) a saved on turns STEFAN on
 * when heap 0 allows; if not, a toast after the boot toast and the row saved off.
 * Off costs a few byte tests per main-loop pass; no Gfx, audio or key work.
 * Copyright (C) 2026 Hundekraft, xoza. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#define KN_CORE_TAPE_ALT                                         /* kn_tape_alt_t (op1_feature_tape.h) */
#include "../op1_synth.h"
#include "../op1_feature_tape.h"
#define SF_SHARED                                       /* sf_text: kennel/kn_text.c's copy (the core image is full) */
#include "stroke_font.h"
#include "../tape/tm.h"

extern volatile int16_t tm_in_peak;                              /* tape/tm.c */
extern volatile uint8_t tm_reload_after_clip;
extern int32_t tm_pos[];                                         /* kennel/kn_tape.c: the tape markers (sorted samples) */
extern int tm_n;
int kn_tape_split(int track, int32_t pos, int flag);             /* kennel/kn_tape.c: R246's split, with undo's events */
int op1_tape_view_open(void);                                    /* kennel/kn_midi.c */
extern void *volatile kn_tape_alt_obj;
#include "../kennel/kn_setpage.h"                              /* kn_setting_core */
int kn_toast_idle(void);                                         /* kennel/kn_core.c */
void kn_tape_draw_hooks(void);                                   /* kennel/kn_tape.c: the tape `draw` hooks (popups) */

#define NCLIPS     512
#define SR         44100
#define TM_MAXPOS  (TM_CHUNKS * 0x8000)                          /* STEFAN's tape end (tape/tm.c's last chunk) */

#ifdef OP1_HOST
/* host (harness/stefan_ui_test.c): R246's state as plain data */
int32_t host_tfs_clips[NCLIPS * 3]; uint8_t host_tfs_used[NCLIPS];
int32_t host_tfs_tmode, host_tfs_tspeed, host_tfs_ui, host_tfs_take[2], host_tfs_sel, host_tfs_mode = 2;
int16_t host_tfs_level = 0x4000; uint8_t host_tfs_shift; uint32_t host_tfs_bpm = 0x42F00000u;   /* 120.0f */
int host_tfs_shown, host_tfs_setmode;
int32_t host_tfs_drop[3], host_tfs_lift[4];
#define CLIPS          host_tfs_clips
#define CLIP_USED      host_tfs_used
#define T_MODE         host_tfs_tmode
#define TSPEED_RAW     host_tfs_tspeed
#define UI_STATE       host_tfs_ui
#define TAKE_A         host_tfs_take[0]
#define TAKE_B         host_tfs_take[1]
#define SEL_TRACK      host_tfs_sel
#define REC_LEVEL      host_tfs_level
#define SHIFT          host_tfs_shift
#define BPM_BITS       host_tfs_bpm
#define CUR_MODE_ID    host_tfs_mode
#define SET_MODE()     (host_tfs_setmode++)
#define CLIP_DROP(t, h, f)       (host_tfs_drop[0] = (t), host_tfs_drop[1] = (h), host_tfs_drop[2] = 1)
#define CLIP_LIFT(t, a, b, i)    (host_tfs_lift[0] = (t), host_tfs_lift[1] = (a), host_tfs_lift[2] = (b), host_tfs_lift[3] = 1)
#else
#define SCREEN_TABLE   ((void **)0x01DF4E54)
#define CUR_SCREEN     (*(volatile int *)0x018B65C8)
#define SCREEN_CTOR    ((void *(*)(void *, int, const char *))0x01A3BAB0)
#define ITER_SCREEN_VT ((const uint32_t *)0x019103FC)
#define SVG_LOAD       ((void *(*)(void *))0x01A503D8)
#define CLIPS          ((const volatile int32_t *)0x01AA8D70)     /* db2::Clips: [i * 3] track, + 1 start, + 2 stop */
#define CLIP_USED      ((const volatile uint8_t *)0x01AAA570)
#define T_MODE         (*(volatile int32_t *)0xFF802960)          /* 0 stop, 1 rec, 2 play, 3 wind */
#define TSPEED_RAW     (*(volatile int32_t *)0xFF802968)
#define UI_STATE       (*(volatile int32_t *)0x018C17D4)          /* 6 = record armed */
#define TAKE_A         (*(volatile int32_t *)0xFF8029E4)          /* the take being recorded (STEFAN's recording sets it) */
#define TAKE_B         (*(volatile int32_t *)0xFF8029E8)
#define SEL_TRACK      (*(volatile int32_t *)0xFF802964)
#define REC_LEVEL      (*(volatile int16_t *)0x01B4EF6E)          /* R246's tape record level */
#define SHIFT          (*(volatile uint8_t *)0x01DD7F78)
#define BPM_BITS       (*(volatile uint32_t *)0x018C1878)         /* tempo, float (read as bits) */
#define CUR_MODE_ID    (*(volatile int *)0xFF907D58)              /* tape = 2 */
#define SET_MODE()     ((void (*)(void))0x01A581F4)()             /* TapeController::set_mode */
#define CLIP_DROP(t, h, f)       ((void (*)(int, int32_t, int))0x0191BEA8)((t), (h), (f))   /* queued: kn_clip_* see it */
#define CLIP_LIFT(t, a, b, i)    ((void (*)(int, int32_t, int32_t, int))0x0191BBD0)((t), (a), (b), (i))
#endif

static int32_t bpm_q8(void)                                      /* float bits -> Q8, 120 if odd */
{
    const uint32_t b = BPM_BITS; const int e = (int)((b >> 23) & 0xFF) - 127;
    if ((b >> 31) || e < 5 || e > 7) return 120 << 8;
    return (int32_t)(((b & 0x7FFFFF) | 0x800000) >> (15 - e));
}
static int32_t head_of(int t) { const int32_t h = tm_head_pos(t); return h < 0 ? 0 : h; }

/* ---- the screen object and the slot ---- */
static uint32_t tfs_scr[32], tfs_vt[10];
static void *tfs_stock;                                          /* R246's tape screen object (slot 21) */
static uint8_t tfs_ready;
static uint8_t sel;                                              /* the active track (= tm_sel while on) */
static int8_t wind;                                              /* -1 / +1 while < / > is held here */
static volatile uint8_t rec_held;

static void tfs_update(void *scr, int dt);
static void tfs_init(void *scr) { (void)scr; }
void tfs_ctor(void)                                              /* dispatcher.c, with the other screens (before Gfx) */
{
#ifndef OP1_HOST
    void *saved = SCREEN_TABLE[21];
    SCREEN_CTOR(tfs_scr, 21, "usbout.svg");
    SCREEN_TABLE[21] = saved;
    for (int i = 0; i < 10; i++) tfs_vt[i] = ITER_SCREEN_VT[i];
    tfs_vt[3 * 2 + 1] = (uint32_t)tfs_update;
    tfs_vt[4 * 2 + 1] = (uint32_t)tfs_init;
    tfs_scr[3] = (uint32_t)tfs_vt;
#endif
}
void tfs_load(void)                                              /* dispatcher.c screens_load_body */
{
#ifndef OP1_HOST
    if (!tfs_scr[2] || !SCREEN_TABLE[21]) return;
    tfs_scr[0] = (uint32_t)SVG_LOAD((void *)tfs_scr[2]);
    if (!tfs_scr[0]) return;
    tfs_stock = SCREEN_TABLE[21];
#endif
    tfs_ready = 1;
}
static void slot_sync(void)                                      /* main loop: STEFAN's object while on (not under the view) */
{
    if (!tfs_ready) return;
    kn_tape_alt_obj = tm_on ? (void *)tfs_scr : 0;               /* what the SEQ + TAPE view gives back */
#ifdef OP1_HOST
    host_tfs_shown = tm_on && !op1_tape_view_open();
#else
    uint32_t m; __asm__ volatile ("cli %0;" : "=d"(m) : : "memory");   /* the view writes the slot from the key thread */
    void *cur = SCREEN_TABLE[21];
    if (tm_on && !op1_tape_view_open()) { if (cur == tfs_stock) SCREEN_TABLE[21] = tfs_scr; }
    else if (cur == (void *)tfs_scr) SCREEN_TABLE[21] = tfs_stock;
    __asm__ volatile ("sti %0;" : : "d"(m) : "memory");
#endif
}
/* the features' playhead and loop while STEFAN is on (kennel/kn_tapesvc.c kn_tape_alt): the active track's head and
 * its own loop, so markers and undo's merge / paste / bounce / copy act where this screen shows them */
static int32_t alt_pos_get(void) { return head_of(sel); }
static void alt_pos_set(int32_t s) { tm_set_head(sel, s < 0 ? 0 : s > TM_MAXPOS ? TM_MAXPOS : s); }
static int alt_loop_get(int *on, int32_t *in, int32_t *out)
{
    volatile tm_track *tr = &tm_tr[sel];
    if (in) *in = tr->lin;
    if (out) *out = tr->lout;
    if (on) *on = tr->lon != 0;
    return tr->lon != 0;
}
static int alt_loop_set(int on, int32_t in, int32_t out)
{
    volatile tm_track *tr = &tm_tr[sel];
    tr->lon = 0; tr->lin = in; tr->lout = out > TM_MAXPOS ? TM_MAXPOS : out; tr->lset = 1;
    tr->lon = (uint8_t)(on && tr->lout > tr->lin);
    return 0;
}
static const kn_tape_alt_t tfs_alt = { alt_pos_get, alt_pos_set, alt_loop_get, alt_loop_set };

int tfs_view_open(void)                                          /* STEFAN's screen is the one shown */
{
#ifdef OP1_HOST
    return host_tfs_shown && CUR_MODE_ID == 2;
#else
    return tfs_ready && CUR_MODE_ID == 2 && CUR_SCREEN == 21 && SCREEN_TABLE[21] == (void *)tfs_scr;
#endif
}

/* ---- drawing (the stroke font: monospaced digits, in fixed cells) ---- */
static const uint8_t c_blue[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, c_green[4] = { 0x00, 0xED, 0x95, 0xFF },
                     c_white[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, c_red[4] = { 0xFF, 0x3A, 0x5D, 0xFF },
                     c_grey[4] = { 0x6F, 0x71, 0x73, 0xFF }, c_dim[4] = { 0x40, 0x42, 0x44, 0xFF },
                     c_dgreen[4] = { 0x00, 0x77, 0x4A, 0xFF };
static const int32_t ratios[] = { 0x4000, 0x5555, 0x8000, 0xAAAB, 0xC000, 0x10000, 0x15555, 0x18000, 0x20000, 0x30000, 0x40000 };
static const char *const ratio_txt[] = { "1:4", "1:3", "1:2", "2:3", "3:4", "1:1", "4:3", "3:2", "2:1", "3:1", "4:1" };
#define NR ((int)(sizeof ratios / sizeof ratios[0]))
static void ln(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c) { if (x0 != x1 || y0 != y1) sf_line(r, x0, y0, x1, y1, w, c); }
static char *put_u(char *q, uint32_t v, int w) { char b[10]; int n = 0; do b[n++] = (char)('0' + v % 10); while ((v /= 10) || n < w); while (n) *q++ = b[--n]; *q = 0; return q; }
static void fmt_speed(char *q, int32_t sp)                       /* "1:2", "1.37" */
{
    if (sp < 0) sp = -sp;
    for (int i = 0; i < NR; i++) if (ratios[i] == sp) { const char *s = ratio_txt[i]; while (*s) *q++ = *s++; *q = 0; return; }
    const uint32_t c = (uint32_t)(((int64_t)sp * 100 + 0x8000) >> 16);
    q = put_u(q, c / 100, 1); *q++ = '.'; put_u(q, c % 100, 2);
}
static int32_t text_w(const char *t, int32_t s) { int32_t w = 0; for (; *t; t++) w += (*t == '1' || *t == '.' ? 4 : 6) * s; return w - 2 * s; }
static void glyph(void *r, int32_t cx, int32_t y, int32_t s, char ch, int32_t w, const uint8_t *c)   /* centred in a cell */
{
    const char t[2] = { ch, 0 };
    sf_text(r, cx - text_w(t, s) / 2, y, s, t, w, c);
}

static void lane(void *r, int t, int32_t y, int32_t x0, int32_t x1, int32_t head, int32_t win, int32_t thick, int on, int big, int red)
{
    const int32_t cx = (x0 + x1) / 2, half = (x1 - x0) / 2, span = win * SR;
    #define XOF(v) (cx + (int32_t)((int64_t)((v) - head) * half / span))
    #define CLAMP(v) ((v) < x0 ? x0 : (v) > x1 ? x1 : (v))
    ln(r, x0, y, x1, y, 0x400, c_dim);
    for (int i = 0; i < NCLIPS; i++) {
        if (!CLIP_USED[i] || CLIPS[i * 3] != t) continue;
        const int32_t a = XOF(CLIPS[i * 3 + 1]), b = XOF(CLIPS[i * 3 + 2]);
        if (b <= x0 || a >= x1) continue;
        const int under = on && CLIPS[i * 3 + 1] <= head && head < CLIPS[i * 3 + 2];
        ln(r, CLAMP(a), y, CLAMP(b), y, thick, tm_tr[t].mute || tm_tr[t].stop ? c_dim : on ? (red || under ? c_red : c_blue) : c_grey);
    }
    if (on && T_MODE == 1 && tm_live && TAKE_B >= TAKE_A) {      /* STEFAN's own take (its recording sets the range) */
        const int32_t a = XOF(TAKE_A), b = XOF(TAKE_B);
        if (b > x0 && a < x1) ln(r, CLAMP(a), y, CLAMP(b) == CLAMP(a) ? CLAMP(a) + OP1_Q10(1) : CLAMP(b), y, thick, c_red);
    }
    const int lp = tm_tr[t].lon && tm_tr[t].lout > tm_tr[t].lin;
    if (lp || tm_tr[t].lset) {                                   /* loop in: a line (a ring above on the big lane) */
        const int32_t a = XOF(tm_tr[t].lin), h = thick / 2 + OP1_Q10(big ? 3 : 2), g = big ? 0x800 : 0x4CC;
        const uint8_t *c = on ? c_green : c_dgreen;
        if (a >= x0 && a <= x1) {
            ln(r, a, y - h, a, y + h, g, c);
            if (big) { const int32_t cy = y - h - OP1_Q10(3), q = OP1_Q10(2);
                static const int8_t ox[9] = { 2, 1, -1, -2, -2, -1, 1, 2, 2 }, oy[9] = { 1, 2, 2, 1, -1, -2, -2, -1, 1 };
                for (int k = 0; k < 8; k++) ln(r, a + ox[k] * q / 2, cy + oy[k] * q / 2, a + ox[k + 1] * q / 2, cy + oy[k + 1] * q / 2, 0x300, c); }
        }
        if (lp) {                                                /* loop out: a line (a dot above), the span joined */
            const int32_t b = XOF(tm_tr[t].lout);
            if (b >= x0 && b <= x1) {
                ln(r, b, y - h, b, y + h, g, c);
                if (big) { const int32_t cy = y - h - OP1_Q10(3);
                    static const int8_t hw[5] = { 1, 2, 2, 2, 1 };
                    for (int k = 0; k < 5; k++) ln(r, b - hw[k] * OP1_Q10(1), cy + (k - 2) * OP1_Q10(1), b + hw[k] * OP1_Q10(1), cy + (k - 2) * OP1_Q10(1), 0x480, c); }
            }
            if (big && b > x0 && a < x1) ln(r, CLAMP(a), y - h, CLAMP(b), y - h, g, c);
        }
    }
    #undef XOF
    #undef CLAMP
}

#define CS     OP1_Q10(5) / 2                                    /* counter: 10 x 15 px characters, as the settings page */
#define CW     0x600
static void tfs_update(void *scr, int dt)
{
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
    const int32_t head = head_of(sel);
    const int rev = tm_tr[sel].speed < 0, mode = T_MODE, armed = UI_STATE == 6 || rec_held;
    const int red = mode == 1 || armed;
    /* the active track's number in a box, grey while muted */
    const uint8_t *cn = tm_tr[sel].mute ? c_grey : c_white;
    ln(r, OP1_Q10(4), OP1_Q10(6), OP1_Q10(24), OP1_Q10(6), 0x500, cn); ln(r, OP1_Q10(24), OP1_Q10(6), OP1_Q10(24), OP1_Q10(26), 0x500, cn);
    ln(r, OP1_Q10(24), OP1_Q10(26), OP1_Q10(4), OP1_Q10(26), 0x500, cn); ln(r, OP1_Q10(4), OP1_Q10(26), OP1_Q10(4), OP1_Q10(6), 0x500, cn);
    glyph(r, OP1_Q10(14), OP1_Q10(10), OP1_Q10(2), (char)('1' + sel), 0x500, cn);
    {                                                            /* its state: recording / armed a red dot, playing a triangle, else a square */
        const int32_t x = OP1_Q10(29), y = OP1_Q10(16);
        if (red) {
            static const int8_t hw[7] = { 2, 3, 4, 4, 4, 3, 2 };
            for (int k = 0; k < 7; k++) ln(r, x + OP1_Q10(4) - hw[k] * OP1_Q10(1), y + (k - 3) * OP1_Q10(1), x + OP1_Q10(4) + hw[k] * OP1_Q10(1), y + (k - 3) * OP1_Q10(1), 0x480, c_red);
        } else if ((mode == 2 || mode == 3) && !tm_tr[sel].stop) {
            const int32_t xb = rev ? x + OP1_Q10(8) : x, xt = rev ? x : x + OP1_Q10(8);
            ln(r, xb, y - OP1_Q10(5), xb, y + OP1_Q10(5), 0x700, c_green);
            ln(r, xb, y - OP1_Q10(5), xt, y, 0x700, c_green);
            ln(r, xb, y + OP1_Q10(5), xt, y, 0x700, c_green);
        } else {
            ln(r, x, y - OP1_Q10(4), x + OP1_Q10(8), y - OP1_Q10(4), 0x700, c_white); ln(r, x + OP1_Q10(8), y - OP1_Q10(4), x + OP1_Q10(8), y + OP1_Q10(4), 0x700, c_white);
            ln(r, x + OP1_Q10(8), y + OP1_Q10(4), x, y + OP1_Q10(4), 0x700, c_white); ln(r, x, y + OP1_Q10(4), x, y - OP1_Q10(4), 0x700, c_white);
        }
    }
    {                                                            /* the active head, m:ss:ms, one 13 px cell per character */
        const uint32_t sec = (uint32_t)head / SR, ms = (uint32_t)head % SR * 1000 / SR;
        const char d[8] = { (char)('0' + sec / 60 % 10), ':', (char)('0' + sec % 60 / 10), (char)('0' + sec % 10), ':',
                            (char)('0' + ms / 100), (char)('0' + ms / 10 % 10), (char)('0' + ms % 10) };
        for (int i = 0; i < 8; i++) glyph(r, OP1_Q10(110 + 13 * i), OP1_Q10(8), CS, d[i], CW, c_white);
    }
    {                                                            /* its speed, REV under it */
        char b[12]; fmt_speed(b, tm_tr[sel].speed);
        const int32_t s = OP1_Q10(2);
        sf_text(r, OP1_Q10(298) - text_w(b, s), OP1_Q10(6), s, b, 0x500, c_blue);
        if (rev) sf_text(r, OP1_Q10(298) - text_w("REV", s), OP1_Q10(22), s, "REV", 0x500, c_red);
    }
    {                                                            /* right edge: input meter (-24 .. 0 dB) and record level */
        const int32_t x = OP1_Q10(310), y0 = OP1_Q10(8), y1 = OP1_Q10(100), hgt = y1 - y0;
        ln(r, x, y0, x, y1, 0x500, c_dim);
        int32_t pk = tm_in_peak < 0 ? -tm_in_peak : tm_in_peak, db8 = -24 * 256;
        if (pk > 0) {                                            /* 20 log10(pk / 32768) = 6.0206 (log2 pk - 15) */
            int e = 0; while ((pk >> e) > 1) e++;
            const int32_t fr = ((pk << 8) >> e) - 256;
            const int32_t l2 = (e - 15) * 256 + (fr * (362 - (fr * 106 >> 8)) >> 8);
            db8 = l2 * 1541 >> 8;
            if (db8 < -24 * 256) db8 = -24 * 256;
        }
        const int32_t py = y1 - (int32_t)((int64_t)hgt * (db8 + 24 * 256) / (24 * 256));
        if (py < y1) ln(r, x, py, x, y1, 0xA00, c_red);
        const int32_t ly = y1 - (int32_t)((int64_t)hgt * (REC_LEVEL < 0 ? 0 : REC_LEVEL) >> 15);
        static const int8_t hw[7] = { 2, 3, 4, 4, 4, 3, 2 };
        for (int k = 0; k < 7; k++) ln(r, x - hw[k] * OP1_Q10(1), ly + (k - 3) * OP1_Q10(1), x + hw[k] * OP1_Q10(1), ly + (k - 3) * OP1_Q10(1), 0x480, c_red);
    }
    {                                                            /* bar marks around the active head (R246's tempo, from 0) */
        const int64_t bar_q8 = (int64_t)4 * 60 * SR * 256 * 256 / bpm_q8();
        const int64_t a = (int64_t)(head - 8 * SR) * 256, b = (int64_t)(head + 8 * SR) * 256;
        for (int64_t k = a <= 0 ? 0 : (a + bar_q8 - 1) / bar_q8; k * bar_q8 <= b && k < 4096; k++) {
            const int32_t x = OP1_Q10(155) + (int32_t)(((k * bar_q8 >> 8) - head) * OP1_Q10(145) / (8 * SR));
            ln(r, x, OP1_Q10(76), x, OP1_Q10(82), 0x800, c_grey);
        }
    }
    lane(r, sel, OP1_Q10(68), OP1_Q10(10), OP1_Q10(300), head, 8, OP1_Q10(9), 1, 1, red);
    for (int i = 0; i < tm_n; i++) {                             /* the tape markers (positions on the tape, as the heads) */
        const int64_t d = (int64_t)(tm_pos[i] - head) * OP1_Q10(145) / (8 * SR);
        if (d < -OP1_Q10(145) || d > OP1_Q10(145)) continue;
        const int32_t x = OP1_Q10(155) + (int32_t)d;
        const uint8_t *col = d > -OP1_Q10(2) && d < OP1_Q10(2) ? c_white : c_green;
        ln(r, x, OP1_Q10(58), x, OP1_Q10(78), 0x400, c_grey);
        ln(r, x - OP1_Q10(3), OP1_Q10(50), x, OP1_Q10(55), 0x600, col);
        ln(r, x + OP1_Q10(3), OP1_Q10(50), x, OP1_Q10(55), 0x600, col);
    }
    const uint8_t *hc = red ? c_red : c_white;                   /* the head, its flag the play direction */
    ln(r, OP1_Q10(155), OP1_Q10(48), OP1_Q10(155), OP1_Q10(88), 0x600, hc);
    ln(r, OP1_Q10(155), OP1_Q10(48), OP1_Q10(rev ? 149 : 161), OP1_Q10(48), 0x600, hc);
    for (int t = 0; t < 4; t++) {                                /* all four, each around its own head */
        const int32_t y = OP1_Q10(104 + 8 * t);
        lane(r, t, y, OP1_Q10(10), OP1_Q10(300), head_of(t), 20, OP1_Q10(3), t == sel, 0, red);
        ln(r, OP1_Q10(155), y - OP1_Q10(3), OP1_Q10(155), y + OP1_Q10(3), 0x400, t == sel ? c_white : c_grey);
    }
    kn_tape_draw_hooks();                                        /* the features' popups (undo / redo progress, the tape
                                                                  * switch); markers skip it (op1_tape_stefan) */
}
const op1_screen_t SCREEN_stefan = { tfs_init, tfs_update };     /* (host: the golden frame) */

/* ---- keys and knobs (KeyHandler thread) ---- */
static int clip_under(int t, int32_t h)
{
    for (int i = 0; i < NCLIPS; i++)
        if (CLIP_USED[i] && CLIPS[i * 3] == t && CLIPS[i * 3 + 1] <= h && h < CLIPS[i * 3 + 2]) return i;
    return -1;
}
int tfs_key(int code, int pressed)                               /* dispatcher.c key_event_hook: 1 = consumed */
{
    if (!tfs_view_open()) return 0;
    if (code == 0x21) rec_held = (uint8_t)pressed;               /* REC: shown as armed while held; R246 handles it */
    if ((code == 0x22 || code == 0x23) && SHIFT) {               /* Shift + PLAY / STOP: the active track alone */
        if (pressed) tm_tr[sel].stop = (uint8_t)(code == 0x23);
        return 1;
    }
    if (code == 0x23 && T_MODE == 0 && pressed) {                /* STOP while stopped: the active head to its loop in / 0
                                                                  * (R246's would locate the transport: every head); the
                                                                  * press only, R246's release turns state 1 into 0 */
        tm_set_head(sel, tm_tr[sel].lset ? tm_tr[sel].lin : 0);
        if (UI_STATE == 1) { UI_STATE = 0; SET_MODE(); }         /* R246's second STOP: state 1 -> 0 (REC arms from 0) */
        return 1;
    }
    if (code >= 0x06 && code <= 0x09) {                          /* T: select (R246 records there too); Shift + T: mute */
        if (pressed) { if (SHIFT) tm_tr[code - 0x06].mute ^= 1; else { sel = (uint8_t)(code - 0x06); tm_sel = sel; SEL_TRACK = sel; } }
        return 1;
    }
    if (code == 0x0C) {                                          /* scissors: split the active track's clip at its head */
        if (pressed && !SHIFT && T_MODE != 1) { kn_tape_split(sel, head_of(sel), 0); tm_reload_after_clip = 1; }
        return 1;
    }
    if (code == 0x0A || code == 0x0B) {                          /* lift / drop at the active head (R246's clipboard queue) */
        if (pressed && !SHIFT) {
            const int32_t h = head_of(sel);
            if (code == 0x0B) CLIP_DROP(sel, h, 0);
            else { const int i = clip_under(sel, h);
                   if (i >= 0) { CLIP_LIFT(sel, CLIPS[i * 3 + 1], CLIPS[i * 3 + 2], i); tm_set_head(sel, CLIPS[i * 3 + 1]); } }
            tm_reload_after_clip = 1;
        }
        return 1;
    }
    if (code == 0x3E) return 1;                                  /* red press: the markers feature took it first (at the
                                                                  * active head, kn_tape_alt); without it, nothing */
    if (code == 0x11) {                                          /* Shift + s5: reverse the active track */
        static uint8_t sw;
        if (pressed && SHIFT) { tm_tr[sel].speed = -tm_tr[sel].speed; sw = 1; return 1; }
        if (!pressed && sw) { sw = 0; return 1; }
        return 0;
    }
    if (code == 0x24 || code == 0x25) {                          /* < / >: scrub the active track; Shift: bar jumps */
        if (pressed && SHIFT) {
            const int64_t bar_q8 = (int64_t)4 * 60 * SR * 256 * 256 / bpm_q8(), h = (int64_t)head_of(sel) << 8, m = 2000 << 8;
            const int64_t k = code == 0x25 ? (h + m) / bar_q8 + 1 : (h - m <= 0 ? 0 : (h - m - 1) / bar_q8);
            const int32_t v = (int32_t)(k * bar_q8 >> 8);
            tm_set_head(sel, v < 0 ? 0 : v > TM_MAXPOS ? TM_MAXPOS : v);
            return 1;
        }
        wind = pressed && !SHIFT ? (code == 0x24 ? -1 : 1) : 0;
        tm_scrub_track = sel; tm_scrub = wind;
        return 1;
    }
    if (code < 0x2D || code > 0x2F) return 0;
    if (!pressed) return 1;
    volatile tm_track *tr = &tm_tr[sel];
    const int32_t h = head_of(sel);
    if (code == 0x2D) { tr->lin = h; tr->lset = 1; if (tr->lout <= tr->lin) tr->lon = 0; }   /* s1: in */
    else if (code == 0x2E) {                                     /* s2: out, the loop on */
        tr->lout = h;
        if (tr->lout < tr->lin) { const int32_t x = tr->lin; tr->lin = tr->lout; tr->lout = x; }
        tr->lon = tr->lout > tr->lin;
    } else if (SHIFT) {                                          /* Shift + s3: the loop = the clip under the head */
        const int i = clip_under(sel, h);
        if (i >= 0) {
            tr->lin = CLIPS[i * 3 + 1]; tr->lout = CLIPS[i * 3 + 2] > TM_MAXPOS ? TM_MAXPOS : CLIPS[i * 3 + 2];
            tr->lset = 1; tr->lon = tr->lout > tr->lin;
        }
    } else tr->lon = (uint8_t)(!tr->lon && tr->lout > tr->lin);   /* s3: on / off */
    return 1;
}

static int32_t acc[8];
static int step_of(int k, int delta, int per)                    /* detents (1024 per event on the device) */
{
    if ((acc[k] > 0 && delta < 0) || (acc[k] < 0 && delta > 0)) acc[k] = 0;
    acc[k] += delta;
    const int st = acc[k] / per; acc[k] -= st * per;
    return st;
}
int tfs_knob(int knob, int delta)                                /* dispatcher.c knob_event_hook: white, red (1 = consumed) */
{
    if (!tfs_view_open() || knob < 0 || knob > 7) return 0;
    const int k = knob & 3, fine = knob > 3 || SHIFT;
    if (k != 2 && k != 3) return 0;                              /* blue / green: R246's */
    volatile tm_track *tr = &tm_tr[sel];
    if (k == 3) {
        if (fine) {                                              /* Shift + red: next / previous marker for the active head (wraps) */
            const int st = step_of(7, delta, 1024); if (!st) return 1;
            const int32_t h = head_of(sel), m = 2000;
            int32_t best = -1;
            for (int i = 0; i < tm_n; i++) {
                const int32_t v = tm_pos[i];
                if (st > 0 ? (v > h + m && (best < 0 || v < best)) : (v < h - m && (best < 0 || v > best))) best = v;
            }
            if (best < 0)
                for (int i = 0; i < tm_n; i++) if (best < 0 || (st > 0 ? tm_pos[i] < best : tm_pos[i] > best)) best = tm_pos[i];
            if (best >= 0) tm_set_head(sel, best > TM_MAXPOS ? TM_MAXPOS : best);
            return 1;
        }
        const int st = step_of(3, delta, 1024); if (!st) return 1;   /* red: record level, 32 clicks over the range */
        const int32_t v = REC_LEVEL + st * 0x400;
        REC_LEVEL = (int16_t)(v < 0 ? 0 : v > 0x7FFF ? 0x7FFF : v);
        return 1;
    }
    const int neg = tr->speed < 0;                               /* white: speed in ratios, Shift: fine */
    int32_t sp = neg ? -tr->speed : tr->speed;
    if (fine) { const int st = step_of(6, delta, 512); if (!st) return 1;
        sp += st * (sp >> 7); if (sp < 0x2000) sp = 0x2000; if (sp > 0x40000) sp = 0x40000; }
    else { const int st = step_of(2, delta, 2048); if (!st) return 1;
        int i = 0; while (i < NR - 1 && ratios[i] < sp) i++;
        if (ratios[i] != sp && st < 0) i++;
        i += st; i = i < 0 ? 0 : i >= NR ? NR - 1 : i; sp = ratios[i]; }
    tr->speed = neg ? -sp : sp;
    return 1;
}

/* ---- the tracks across reboots (op1r-src cb1de26, xoza: "state across reboots"; with dd24caf's clamp) ----
 * Per track its head, loop in / out, speed and flags (loop on | in set << 1 | mute << 2 | stop << 3), and the active
 * track, as settings rows stefan / t<N>h, t<N>i, t<N>o, t<N>s, t<N>f and stefan / sel. Saved at key events
 * (dispatcher.c, with the settings page's rows, KeyHandler) while STEFAN is on, only what changed, heads only while
 * the tape stands still; loaded once at boot (tfs_service, before a saved on turns STEFAN on), with tm_hold_heads set
 * (tape/tm.c: no resync to R246's transport before the first play). A tape switch resets the tracks (tm_tape_switch):
 * the next flush saves that. */
static int32_t sv[4][5]; static int32_t sv_sel = -1; static uint8_t sv_have;
static char *sv_key(char *k, int t, char c) { k[0] = 't'; k[1] = (char)('0' + t); k[2] = c; k[3] = 0; return k; }
void tfs_state_load(void)
{
    char k[4];
    for (int t = 0; t < 4; t++) {
        volatile tm_track *tr = &tm_tr[t];
        const int32_t h = op1_setting_get("stefan", sv_key(k, t, 'h'), -1), li = op1_setting_get("stefan", sv_key(k, t, 'i'), -1),
                      lo = op1_setting_get("stefan", sv_key(k, t, 'o'), -1), sp = op1_setting_get("stefan", sv_key(k, t, 's'), 0),
                      fl = op1_setting_get("stefan", sv_key(k, t, 'f'), -1);
        if (h >= 0) tm_set_head(t, h > TM_MAXPOS ? TM_MAXPOS : h);
        if (li >= 0 && lo >= 0) { tr->lin = li > TM_MAXPOS ? TM_MAXPOS : li; tr->lout = lo > TM_MAXPOS ? TM_MAXPOS : lo; }
        if ((sp >= 0x2000 && sp <= 0x40000) || (sp <= -0x2000 && sp >= -0x40000)) tr->speed = sp;   /* 1/8 .. 4x, either way */
        if (fl >= 0 && fl <= 15) {
            tr->lon = (uint8_t)(fl & 1 && tr->lout > tr->lin); tr->lset = (uint8_t)(fl >> 1 & 1);
            tr->mute = (uint8_t)(fl >> 2 & 1); tr->stop = (uint8_t)(fl >> 3 & 1);
        }
        sv[t][0] = h; sv[t][1] = li; sv[t][2] = lo; sv[t][3] = sp; sv[t][4] = fl;
    }
    const int32_t sl = op1_setting_get("stefan", "sel", -1);
    if (sl >= 0 && sl <= 3) { tm_sel = (uint8_t)sl; sel = (uint8_t)sl; SEL_TRACK = sl; }
    sv_sel = sl; sv_have = 1;
    tm_hold_heads = 1;
}
void tfs_state_flush(void)                                       /* dispatcher.c key_event_hook (KeyHandler) */
{
    if (!tm_on || !sv_have) return;
    const int still = T_MODE == 0 && TSPEED_RAW == 0;
    static const char key[5] = { 'h', 'i', 'o', 's', 'f' };
    char k[4];
    for (int t = 0; t < 4; t++) {
        const volatile tm_track *tr = &tm_tr[t];
        const int32_t v[5] = { still ? tm_head_pos(t) : sv[t][0], tr->lin, tr->lout, tr->speed,
                               tr->lon | tr->lset << 1 | tr->mute << 2 | tr->stop << 3 };
        for (int j = 0; j < 5; j++) if (v[j] != sv[t][j]) { op1_setting_set("stefan", sv_key(k, t, key[j]), v[j]); sv[t][j] = v[j]; }
    }
    if (tm_sel != sv_sel) { op1_setting_set("stefan", "sel", tm_sel); sv_sel = tm_sel; }
}

/* ---- the switch, boot and the toasts (main loop) ---- */
static volatile uint8_t ui_req;                                  /* 1 on, 2 off: asked on the settings page */
static const char *toast_wait;                                   /* shown when no other toast is up */
static uint8_t booted;
const char *tfs_toast_text(int r)                                /* kn_stefan_set's errors */
{
    return r == KN_STEFAN_ENOMEM ? "STEFAN needs more memory"
         : r == KN_STEFAN_EL1    ? "STEFAN can't run on this firmware"
         : r == KN_STEFAN_EWRITE ? "STEFAN could not start"
         : r == KN_STEFAN_EREC   ? "stop recording first" : 0;
}
static int32_t sw_get(void) { return kn_stefan[0] != 0; }
static void sw_set(int32_t on) { ui_req = on ? 1 : 2; }         /* KeyHandler: only asks */
static const kn_setting_core_t sw_row = { .label = "STEFAN", .type = KN_SET_ONOFF, .max = 1, .step = 1, .get = sw_get, .set = sw_set };
static void apply(int on, int save)
{
    const int r = kn_stefan_set(on);
    kn_stefan_res = r;
    if (r == KN_STEFAN_EREC) { toast_wait = tfs_toast_text(r); return; }   /* refused: nothing changed, nothing saved */
    if (r) { toast_wait = tfs_toast_text(r); on = 0; }
    if (save) op1_setting_set("stefan", "on", on && !r);
    if (tm_on && !tm_sel_own) { tm_sel = (uint8_t)(SEL_TRACK & 3); sel = tm_sel; }   /* turned on: R246's selected track */
    tm_sel_own = tm_on;                                          /* STEFAN's screen owns the active track while on */
    kn_tape_alt = tm_on ? &tfs_alt : 0;                          /* the features' playhead and loop: the active head's */
    slot_sync();
}
void tfs_service(void)                                           /* kennel/kn_tape.c ci_service, every main-loop pass */
{
    if (booted < 2 && ++booted == 2) {                           /* the pass after BOOT_DONE: the features' switches first */
        kn_setting_core("core", 2, &sw_row);                     /* core page 1, white */
        tfs_state_load();                                        /* the tracks as saved (on or off: RAM only until on) */
        if (op1_setting_get("stefan", "on", 0) == 1) apply(1, 1);   /* not possible now: toast, saved off */
    }
    if (kn_stefan_req) {                                         /* the test poke: not saved */
        const uint8_t q = kn_stefan_req; kn_stefan_req = 0;
        apply(q == 1, 0);
    }
    if (ui_req) { const uint8_t q = ui_req; ui_req = 0; apply(q == 1, 1); }
    if (toast_wait && kn_toast_idle()) { op1_toast(toast_wait); toast_wait = 0; }
#ifdef OP1_HOST
    if (!tm_on && !kn_tape_alt_obj) return;                      /* off: nothing more */
#else
    if (!tm_on && !kn_tape_alt_obj && SCREEN_TABLE[21] != (void *)tfs_scr) return;   /* off: nothing more, unless the update
                                                                  * prompt put our object back after STEFAN went off under it
                                                                  * (harness/tapeslot_test.c, op1r PR #71's case y8d) */
#endif
    slot_sync();
    if (!tfs_view_open() && wind) { wind = 0; tm_scrub = 0; }    /* < / > released elsewhere */
}
