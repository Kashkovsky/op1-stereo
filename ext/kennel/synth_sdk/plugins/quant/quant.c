/* QUANT: a quantizing loop sequencer (a sequencer type, op1_feature_seq.h; spec: OP1-Emulator
 * docs/design/quant/spec.md, the idea is u/Infamous_Call_6492's). Play a part after a bar of count-in; it is kept as
 * played and loops at once, placed on the grid as it plays (grid, strength, swing and the velocity mode are applied
 * at play time, so every change can be undone by turning back). Overdub adds a pass, undo removes the last one.
 * Encoders: blue bars (push undo, Shift + push clear), green grid (Shift: swing), white strength (Shift: velocity as
 * played / fixed; push overdub), orange push play / stop (Shift + push a new take). REC + Shift + the high C# (key 20)
 * starts QUANT at tick 0 with the tape (as Euclid). Keys play along while it loops. Synth and drums each keep their
 * own loop and settings, saved in the table quantseq.
 * Synth notes are taken from the note pipeline at priority 150, after Scale (100) and before Chord (200), drum notes
 * by a note input observer: the stored synth pitch is the scale's, so the loop plays through op1_seq_note_on_quantized (Scale skipped, Chord applied once).
 * Synth pitches are stored at octave 0 (the live octave taken off; op1_seq_note_on adds it back), drum notes as pads.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../op1_feature_seq.h"
#include "../../op1_feature_midi.h"
#include "../../op1_feature_tape.h"
#include "../../op1_synth.h"
#include "../../seq/seq_text.h"
#include "quant_model.h"
static qt_state bank[2];
static uint8_t loaded;
static int accum[2][8];
#ifdef OP1_HOST /* harness/quant_fc_test.c: R246's bank, Shift, octaves and tape state as host data */
extern int32_t host_bank, host_drum_oct, host_synth_oct, host_tape_ui; extern uint8_t host_shift;
#define MODE() (host_bank == 1)
#define SHIFT() (host_shift)
#define OCTAVE(m) ((m) ? host_drum_oct : host_synth_oct)
#define TAPE_UI() host_tape_ui
static uint32_t irq_off(void) { return 0; }
static void irq_on(uint32_t m) { (void)m; }
#else
#define MODE() (*(volatile int *)0x01DE4C40 == 1)
#define SHIFT() (*(volatile uint8_t *)0x01DD7F78)
#define OCTAVE(m) (((const int *)((m) ? 0x01DFE500 : 0x01DFE4E0))[*(volatile int *)((m) ? 0xFF8016D8 : 0xFF8016D4) & 7])
#define TAPE_UI() (*(volatile int *)0x018C17D4)          /* tape state: 3 / 6 = REC held (armed) */
/* the player tick (sequencer interrupt) and the key thread both change a part: changes run with interrupts off */
static uint32_t irq_off(void) { uint32_t m; __asm__ volatile ("cli %0;" : "=d"(m)); return m; }
static void irq_on(uint32_t m) { __asm__ volatile ("sti %0;" : : "d"(m)); }
#endif
#define HIGH_CS 20                                       /* the high C#: 0x35 + 20 = 73 */

/* ---- model callbacks ---- */
int qt_note_on(int mode, int pitch, int vel)
{
    if (!mode) return op1_seq_note_on_quantized(0, pitch, 0, vel);
    if ((unsigned)pitch > 23) return -1;
    return op1_seq_note_on(1, pitch + 0x35 + 12 * OCTAVE(1), pitch, vel);
}
void qt_note_off(int id) { op1_seq_note_off(id); }
int qt_click_start(void) { return !op1_countin_pending() && op1_countin_start(); }
void qt_click_cancel(void) { op1_countin_cancel(); }

/* ---- saved rows (table quantseq): up to 1048 numbers of 4 digits; static, never on the saver thread's stack ---- */
static int words[QT_WORDS];
static int serialize(int m, char *out, int n) { return sq_join(out, n, words, qt_serialize(&bank[m].lp, words, QT_WORDS)); }
static int parse(int m, const char *text, int len) { return qt_parse(&bank[m].lp, words, sq_split(text, len, words, QT_WORDS)); }
#define QT_TEXT_MAX (QT_WORDS * 5)                       /* 5240 */
static char sql[QT_TEXT_MAX + 64];
static sq_store_t store = { .name = "quantseq", .ser = serialize, .parse = parse, .sql = sql, .cap = sizeof sql, .maxlen = QT_TEXT_MAX + 1 };
static void initialize(void)
{
    if (loaded) return;
    qt_init(&bank[0]); qt_init(&bank[1]); loaded = 1; sq_store_load(&store);
}

/* ---- controls ---- */
static void turn(int m, int knob, int delta, int shift)
{
    if ((unsigned)m > 1 || (unsigned)knob > 3) return;
    initialize();
    qt_state *s = &bank[m]; qt_loop *lp = &s->lp;
    int *a = &accum[m][knob + (shift ? 4 : 0)]; *a += delta; int d = *a / 1024; *a -= d * 1024;
    if (!d) return;
    uint32_t im = irq_off();
    if (knob == 0 && !shift) qt_set_bars(s, lp->bars + d);
    if (knob == 1 && !shift) { int g = lp->grid + d; lp->grid = (uint8_t)(g < 0 ? 0 : g >= QT_GRIDS ? QT_GRIDS - 1 : g); }
    if (knob == 1 && shift) { int w = lp->swing + 5 * d; lp->swing = (uint8_t)(w < 0 ? 0 : w > 75 ? 75 : w); }
    if (knob == 2 && !shift) { int t = lp->strength + 5 * d; lp->strength = (uint8_t)(t < 0 ? 0 : t > 100 ? 100 : t); }
    if (knob == 2 && shift) lp->velfix = d > 0;
    if (knob == 1 || (knob == 2 && !shift)) qt_recompute(lp);
    s->changed = 1;
    irq_on(im);
}
static void press(int m, int knob, int shift)
{
    if ((unsigned)m > 1) return;
    initialize();
    qt_state *s = &bank[m];
    uint32_t im = irq_off();
    int toast = 0;
    if (knob == 0 && !shift) toast = qt_undo(s) ? 1 : 0;
    if (knob == 0 && shift) { qt_clear(s); toast = 2; }
    if (knob == 2 && !shift) qt_overdub(s);
    if (knob == 3 && !shift) qt_play(s, !s->playing && s->rec == QT_IDLE);
    if (knob == 3 && shift) qt_take(s);
    irq_on(im);
    if (toast == 1) op1_toast("last pass undone");
    if (toast == 2) op1_toast("loop cleared");
}
/* the player's key_down: keys play as usual (not consumed); Shift + the high C# starts QUANT at tick 0, and with REC
 * held the core presses PLAY after this key event, so the tape records from QUANT's first tick */
static int down(void *self, int key)
{
    (void)self;
    if (key != HIGH_CS || !SHIFT()) return 0;
    int m = MODE(); initialize();
    uint32_t im = irq_off();
    qt_restart(&bank[m]);
    irq_on(im);
    int tape = TAPE_UI();
    if (tape == 3 || tape == 6) op1_seq_press_play();
    return 1;
}
static int shift_wants(int key) { return key == HIGH_CS; }
static int up(void *self, int key) { (void)self; (void)key; return 1; }
static int nop(void *self) { (void)self; return 0; }
/* R246 calls stop on SEQ off and on every synth <-> drum switch, reset after it: sounding notes off, a count-in
 * dropped (the provider would press PLAY at its end), the loop's play state kept */
static void quiet(qt_state *s) { if (s->rec == QT_COUNT || s->dub) qt_cancel(s); qt_release(s); }
static void stop(void *self) { (void)self; quiet(&bank[0]); quiet(&bank[1]); }
static void reset(void *self) { (void)self; quiet(&bank[MODE()]); }
static void tick(void *self, int counter)
{
    (void)self;
    const int m = MODE();
    qt_state *s = &bank[m];
    qt_tick(s, m);
    int L = qt_len(&s->lp);
    op1_seq_position(m, counter, s->playing ? (s->pos ? s->pos - 1 : L - 1) : -1);
}
static const uintptr_t vt[16] = { 0, 0, 0, (uintptr_t)nop, 0, (uintptr_t)down, 0, (uintptr_t)up, 0, (uintptr_t)reset, 0,
                                  (uintptr_t)tick, 0, (uintptr_t)nop, 0, (uintptr_t)stop };
static struct { const uintptr_t *vt; uint32_t pad[7]; } player = { vt, { 0 } };
static void *get_player(void) { initialize(); return &player; }
static void midi_start(void)
{
    for (int m = 0; m < 2; m++) if (bank[m].playing) { uint32_t im = irq_off(); qt_restart(&bank[m]); irq_on(im); }
}

/* ---- capture, keyboard and MIDI only. Synth: a pipeline stage after Scale (pitches as they sound, before Chord).
 * Drums: a note input observer (drum notes don't pass the synth pipeline; VoiceCtl's note is 0x35 + the pad, as
 * Chord's drum chords read it) ---- */
static void capture(int m, const op1_note *n, int on)
{
    if (!loaded || MODE() != m) return;
    int src = OP1_SRC_KIND(op1_note_source());
    if (src != OP1_SRC_KEYS && src != OP1_SRC_MIDI) return;
    qt_state *s = &bank[m];
    if (s->rec == QT_IDLE || n->note < 0 || n->note > 127) return;
    int pitch = m ? n->note - 0x35 : n->note - 12 * OCTAVE(0);
    if (m && (unsigned)pitch > 23) return;
    uint32_t im = irq_off();
    qt_capture(s, on, pitch, n->velocity);
    irq_on(im);
}
static void stage_on(const op1_note *n, int next) { capture(0, n, 1); op1_note_on(next, n); }
static void stage_off(const op1_note *n, int next) { capture(0, n, 0); op1_note_off(next, n); }
static void in_down(const op1_note *n, int param) { (void)param; capture(1, n, 1); }
static void in_up(const op1_note *n) { capture(1, n, 0); }
static const op1_note_input note_in = { in_down, in_up };

static int input(const op1_input *in)
{
    if (loaded && in->type == OP1_IN_KEY && in->pressed && in->code == 0x23)   /* STOP: QUANT stops too */
        for (int m = 0; m < 2; m++) { uint32_t im = irq_off(); qt_play(&bank[m], 0); irq_on(im); }
    return 0;
}
static void event(int id, int32_t arg)
{
    (void)arg;
    if (!loaded) return;
    if (id == OP1_EV_NOTES_RESET) for (int m = 0; m < 2; m++) bank[m].n_act = 0;   /* R246 ended every voice */
    if (id == OP1_EV_SLOT) { uint32_t im = irq_off(); qt_release(&bank[0]); irq_on(im); }
    if (id == OP1_EV_DISK) for (int m = 0; m < 2; m++) { uint32_t im = irq_off(); qt_play(&bank[m], 0); irq_on(im); }
    if (id == OP1_EV_SERVICE) {                          /* only the main loop tells the saver (never the tick) */
        int changed = 0, full = 0;
        for (int m = 0; m < 2; m++) {
            if (bank[m].changed && bank[m].rec == QT_IDLE) { bank[m].changed = 0; changed = 1; }
            if (bank[m].full) { bank[m].full = 0; full = 1; }
        }
        if (changed) sq_store_dirty(&store);
        if (full) op1_toast("loop full: 256 notes");
    }
}

/* ---- screen (owner's concept A, 2026-11-17, docs/design/quant: a piano roll left, readouts right; white notes with
 * a grey ghost where they were played, beats as lines and the grid as short ticks, 320 x 160 units). Drawn in code on
 * an empty SVG. R246's line rasterizer keeps a TE heap buffer as wide as the widest line it has drawn (lineclock.c),
 * so every line is cut into pieces of at most 12 units. Ink x 2..318, y 3..138. ---- */
static const uint8_t white[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, blue[4] = { 0x69, 0x8E, 0xFF, 0xFF },
    green[4] = { 0x00, 0xED, 0x95, 0xFF }, grey[4] = { 0x65, 0x65, 0x79, 0xFF }, dim[4] = { 0x3A, 0x3C, 0x56, 0xFF },
    keyw[4] = { 0xB0, 0xB0, 0xBC, 0xFF }, orange[4] = { 0xFF, 0x5B, 0x37, 0xFF }, red[4] = { 0xFF, 0x3A, 0x5D, 0xFF };
#define X0 24                                           /* the roll */
#define X1 228
#define Y0 30
#define Y1 136
#define RX 238                                          /* the readouts */
#define T_TITLE 1536
#define T_LABEL 1331
#define T_VALUE 2048
#define T_SMALL 1024
#define PIECE OP1_Q10(12)
static void seg(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    int32_t dx = x1 - x0, dy = y1 - y0, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, len = ax > ay ? ax : ay;
    int n = (int)(len / PIECE) + 1;
    int32_t px = x0, py = y0;
    for (int k = 1; k <= n; k++) {
        int32_t qx = x0 + dx * k / n, qy = y0 + dy * k / n;
        sq_line(r, px, py, qx, qy, w, c);
        px = qx; py = qy;
    }
}
static void text(void *r, int x, int y, int scale, const char *s, const uint8_t *c) { sq_text(r, OP1_Q10(x), OP1_Q10(y), scale, s, scale * 3 / 4, c); }
static void readout(void *r, int y, const char *label, const char *value, const uint8_t *c)
{
    text(r, RX, y, T_LABEL, label, c);
    seg(r, OP1_Q10(RX), OP1_Q10(y + 12), OP1_Q10(314), OP1_Q10(y + 12), OP1_Q10(1), c);
    text(r, RX, y + 16, T_VALUE, value, c);
}
static const char *const grid_name[QT_GRIDS] = { "1/8", "1/16", "1/32", "1/8T", "1/16T", "OFF" };
static int black_key(int pitch) { int k = ((pitch % 12) + 12) % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }
static void screen_init(void *scr) { (void)scr; }
static void screen_update(void *scr, int dt)
{
    op1_screen_draw_cached(scr, dt, 0);
    void *r = op1_raster(); int m = MODE(); initialize();
    qt_state *s = &bank[m]; qt_loop *lp = &s->lp;
    int sh = SHIFT() != 0, L = qt_len(lp), n = lp->n, bars = 1 << (lp->bars & 3);
    int32_t W = OP1_Q10(X1 - X0);
#define XT(t) (OP1_Q10(X0) + W * (t) / L)                 /* < 2^31: 204 x 1024 x 3072 */
    /* grid: bar lines, beat lines, the grid's steps as short ticks (when they are 3 units apart or more) */
    for (int b = 0; b <= bars * 4; b++) {
        int32_t x = XT(b * QT_TPB);
        seg(r, x, OP1_Q10(Y0), x, OP1_Q10(Y1), OP1_Q10(1), b % 4 ? dim : grey);
    }
    int g = qt_grid_ticks(lp->grid);
    if (g && (X1 - X0) * g >= 3 * L)
        for (int t = 0; t < L; t += g) if (t % QT_TPB) {
            int32_t x = XT(t);
            sq_line(r, x, OP1_Q10(Y0), x, OP1_Q10(Y0 + 4), OP1_Q10(1), grey);
            sq_line(r, x, OP1_Q10(Y1 - 4), x, OP1_Q10(Y1), OP1_Q10(1), grey);
        }
    seg(r, OP1_Q10(X0), OP1_Q10(Y0), OP1_Q10(X1), OP1_Q10(Y0), OP1_Q10(1), grey);
    seg(r, OP1_Q10(X0), OP1_Q10(Y1), OP1_Q10(X1), OP1_Q10(Y1), OP1_Q10(1), grey);
    char val[24];
    for (int b = 0; b < bars; b++) {                     /* bar numbers (every second one at 8 bars) */
        if (bars == 8 && (b & 1)) continue;
        sq_num(val, (uint32_t)(b + 1), 1);
        sq_text(r, XT(b * QT_BAR) + OP1_Q10(2), OP1_Q10(21), T_SMALL, val, 768, grey);
    }
    /* rows: the loop's pitch range, at least an octave */
    int lo = 127, hi = -128;
    for (int i = 0; i < n; i++) { int p = lp->note[i].pitch; if (p < lo) lo = p; if (p > hi) hi = p; }
    if (n == 0) { lo = m ? 0 : 0x35 + 7; hi = lo + 11; }
    if (hi - lo < 11) { int c = (lo + hi) / 2; lo = c - 5; hi = lo + 11; }
    int rows = hi - lo + 1;
    int32_t rh = OP1_Q10(Y1 - Y0) / rows, th = rh * 6 / 10;
    if (th > OP1_Q10(4)) th = OP1_Q10(4);
    if (th < OP1_Q10(1)) th = OP1_Q10(1);
#define YP(p) (OP1_Q10(Y1) - rh * ((p) - lo) - rh / 2)
    if (rows <= 36)                                      /* the keys at the left */
        for (int p = lo; p <= hi; p++) seg(r, OP1_Q10(6), YP(p), OP1_Q10(18), YP(p), th, m ? grey : black_key(p) ? grey : keyw);
    int lim = qt_pass_notes(s);
    for (int pass = 0; pass < 2; pass++)                 /* ghosts first, the notes over them */
        for (int i = 0; i < n; i++) {
            const qt_note *e = &lp->note[i];
            if (e->start >= L) continue;
            int32_t y = YP(e->pitch), len = e->len < 2 ? 2 : e->len;
            if (pass == 0) {                             /* where it was played: grey, under the white */
                int t1 = e->start + len;
                if (t1 > L) { seg(r, XT(0), y, XT(t1 - L), y, th, grey); t1 = L; }
                seg(r, XT(e->start), y, XT(t1), y, th, grey);
            } else if (i < lim) {                        /* where it plays (the pass being recorded: ghosts only) */
                int t0 = lp->eff[i], t1 = t0 + len;
                if (t1 > L) { seg(r, XT(0), y, XT(t1 - L), y, th, white); t1 = L; }
                seg(r, XT(t0), y, XT(t1), y, th, white);
            }
        }
    if (s->playing) {                                    /* the playhead */
        int32_t x = XT(s->pos ? s->pos - 1 : L - 1);
        seg(r, x, OP1_Q10(Y0 - 2), x, OP1_Q10(Y1 + 1), OP1_Q10(1), orange);
    }
    text(r, 6, 6, T_TITLE, "QUANT", white);
    if (s->full || n >= QT_MAX) text(r, 280, 8, T_SMALL, "FULL", red);
    else if (lp->passes) {
        char *p = sq_num(val, lp->passes, 1); sq_cat(p, lp->passes == 1 ? " PASS" : " PASSES");
        text(r, 312 - sq_width(T_SMALL, val) / 1024, 8, T_SMALL, val, grey);
    }
    sq_num(val, (uint32_t)bars, 1);
    readout(r, 26, "BARS", val, blue);
    if (!sh) readout(r, 58, "GRID", grid_name[lp->grid % QT_GRIDS], green);
    else { char *p = sq_num(val, lp->swing, 1); sq_cat(p, "%"); readout(r, 58, "SWING", val, green); }
    if (!sh) { char *p = sq_num(val, lp->strength, 1); sq_cat(p, "%"); readout(r, 90, "STRENGTH", val, white); }
    else readout(r, 90, "VEL", lp->velfix ? "FIXED" : "PLAYED", white);
    const char *st = s->playing ? "PLAY" : "STOP";
    if (s->rec == QT_COUNT) { char *p = sq_cat(val, "COUNT "); sq_num(p, (uint32_t)(4 - s->count / QT_TPB), 1); st = val; }
    else if (s->rec == QT_REC) st = s->base ? "DUB" : "REC";
    else if (s->dub) st = "DUB SOON";
    if (sh && s->rec == QT_IDLE && !s->dub) st = "NEW TAKE";
    text(r, RX, 124, T_LABEL, st, s->rec != QT_IDLE ? red : orange);
#undef XT
#undef YP
}
const op1_screen_t SCREEN_quant = { screen_init, screen_update };
static const op1_seq_type_t type = { .name = "quant", .player = get_player, .svg = "quant.svg", .screen = &SCREEN_quant,
                                     .press = press, .turn = turn, .shift_wants = shift_wants, .midi_start = midi_start };
const op1_feature_t FEATURE_quant = { .api = OP1_FEATURE_API, .priority = 150, .name = "quant", .seq = &type,
                                      .note_on = stage_on, .note_off = stage_off, .note_in = &note_in, .input = input, .event = event };
