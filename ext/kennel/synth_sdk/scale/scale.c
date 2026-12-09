/* Scale mode: locks the keyboard to a key and scale, as Maiko Pruett's #249 scale utility does. A clean
 * re-implementation from the behaviour documented in hundekraft's OP1-Emulator repo (docs/maiko249-audit.md, the
 * manual's Scale mode section, emulator screenshots); no #249 code or bytes.
 *
 * Rule: each white key plays the scale note with its letter (C lydian: the F key plays F#; D major: the C key plays
 * C#), the key spelled from the root (Db, Eb, F#, Ab, Bb for black roots), so the seven white keys of an octave
 * play the seven degrees. A black key plays if it is in the scale, else it is silent. OFF passes every note.
 *
 * A stage of the core's note pipeline (op1_feature.h, priority 100: before chord), so it also shapes MIDI in and the
 * sequencers, which reach VoiceCtl through the same calls. Shift + key sequencer shortcuts read the key before
 * VoiceCtl, so they should stay untouched (#249 snapped the key index itself, workshop issue #1).
 * Types 10..12 (pentatonic major / minor, blues) and the note modes (scale.mode) are after op1r 44's scale mode (sc_core.c,
 * Copyright (C) 2026 Hundekraft; ideas only, no code copied). Modes: 0 LETTER (the rule above; the default, and what
 * saved settings meant before modes), 1 SNAP (a key outside the scale plays the scale note below it), 2 WHITE (the
 * white keys play the scale's degrees in order, C = the root, black keys silent), 3 MUTE (keys in the scale as they
 * are, the rest silent). A scale of five or six notes has no letter rule: LETTER acts as MUTE there.
 * Settings: the core's settings service (scale.root, scale.type, scale.mode), read at boot. Controls: the input filter (#249:
 * synth T2 with Shift held, white = key, orange = scale); the key is published to the music context (op1_music).
 * Behaviour spec: docs/maiko-rebuild.md.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../op1_synth.h"
#include "../op1_feature.h"
#include "../screens/stroke_font.h"
#include "scale.h"
#include "../kn_mem.h"

#ifdef OP1_HOST
extern void (*host_vc_note_on)(const op1_note *), (*host_vc_note_off)(const op1_note *);
extern uint8_t host_shift;
void host_text_align(void *t, int a);
#define SC_NOTE_ON(next, n)   host_vc_note_on(n)
#define SC_NOTE_OFF(next, n)  host_vc_note_off(n)
#define SC_SHIFT              host_shift
#define T_SET_ALIGN(t, a)     host_text_align((t), (a))
uintptr_t sc_host_pm28;                                          /* host tests: what sits in screen slot 0x28 */
#define SC_PM28               sc_host_pm28
#define SC_IRQ_OFF()          0u
#define SC_IRQ_ON(m)          ((void)(m))
#else
#define SC_NOTE_ON(next, n)   op1_note_on(next, n)
#define SC_NOTE_OFF(next, n)  op1_note_off(next, n)
#define SC_SHIFT              (*(volatile uint8_t *)0x01DD7F78)
#define T_SET_ALIGN(t, a)     (*(int32_t *)((uint8_t *)(t) + 0x60) = (a))    /* 1 = centred on x (screens/oblique.c) */
#define SC_PM28               ((uintptr_t)((void **)0x01DF4E54)[0x28])        /* screen table slot 0x28 (playmode) */
static inline uint32_t sc_irq_off(void) { uint32_t m; __asm__ volatile ("cli %0;" : "=d"(m) : : "memory"); return m; }
static inline void sc_irq_on(uint32_t m) { __asm__ volatile ("sti %0;" : : "d"(m) : "memory"); }
#define SC_IRQ_OFF()          sc_irq_off()
#define SC_IRQ_ON(m)          sc_irq_on(m)
#endif
/* A plugin (sampler+'s Shift + T2 page) has its own object in the playmode slot: its page, controls and drawing win.
 * Plugin objects live in the plugin arena (kn_boot.c kn_arena_lo..kn_arena_hi: a heap-0 block, or the fixed
 * KN_ARENA_LO..KN_ARENA_HI); stock objects never do. Host tests: the fixed range. */
#ifdef OP1_HOST
#define SC_ARENA_LO           KN_ARENA_LO
#define SC_ARENA_HI           KN_ARENA_HI
#else
extern volatile uint32_t kn_arena_lo, kn_arena_hi;
#define SC_ARENA_LO           kn_arena_lo
#define SC_ARENA_HI           kn_arena_hi
#endif
#define SC_SLOT_TAKEN()       ((SC_PM28 >= SC_ARENA_LO && SC_PM28 < SC_ARENA_HI) || \
                               (SC_PM28 >= KN_ARENA_LO && SC_PM28 < KN_ARENA_HI))   /* or the cold tier (kn_mem.h) */

/* semitones of the seven degrees above the root; index = scale_type - 1 */
static const uint8_t degrees[SCALE_HEPTA - 1][7] = {
    { 0, 2, 4, 5, 7, 9, 11 },   /* major */
    { 0, 2, 3, 5, 7, 8, 10 },   /* minor */
    { 0, 2, 3, 5, 7, 9, 10 },   /* dorian */
    { 0, 1, 3, 5, 7, 8, 10 },   /* phrygian */
    { 0, 2, 4, 6, 7, 9, 11 },   /* lydian */
    { 0, 2, 4, 5, 7, 9, 10 },   /* mixolydian */
    { 0, 1, 3, 5, 6, 8, 10 },   /* locrian */
    { 0, 2, 3, 5, 7, 8, 11 },   /* harmonic minor */
    { 0, 2, 3, 5, 7, 9, 11 },   /* melodic minor */
};
static const uint16_t extra_mask[SCALE_TYPES - SCALE_HEPTA] = {   /* bit n = semitone n above the root */
    0x295,                      /* pentatonic major: 0 2 4 7 9 */
    0x4A9,                      /* pentatonic minor: 0 3 5 7 10 */
    0x4E9,                      /* blues: 0 3 5 6 7 10 */
};
static const int8_t white_letter[12] = { 0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6 };   /* C..B = 0..6, black -1 */
static const uint8_t root_letter[12] = { 0, 1, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6 };       /* C Db D Eb E F F# G Ab A Bb B */

static volatile uint8_t sc_root, sc_type, sc_mode;  /* 0..11; 0 = OFF, 1..9 = degrees[], 10..12 = extra_mask[]; SCALE_MODES */
static uint8_t held[128];                       /* per input note: emitted note + 1, 0 = none (silent or not held) */
static uint8_t count[128];                      /* inputs holding each output note (F and F# keys -> F# in D major) */

static uint16_t type_mask(int type)         /* bit n = semitone n above the root; 0xFFF for OFF */
{
    if (type <= 0 || type >= SCALE_TYPES) return 0xFFF;
    if (type >= SCALE_HEPTA) return extra_mask[type - SCALE_HEPTA];
    uint16_t m = 0;
    for (int d = 0; d < 7; d++) m |= (uint16_t)(1u << degrees[type - 1][d]);
    return m;
}

int scale_map_mode(int n, int root, int type, int mode)
{
    if (n < 0 || n > 127 || type <= 0 || type >= SCALE_TYPES) return n;
    uint16_t m = type_mask(type);
    int pc = n % 12, rel = (pc - root + 12) % 12;
    if (mode == SCALE_SNAP) {                       /* the scale note at or below */
        int d = 0;
        while (!(m >> ((rel - d + 12) % 12) & 1)) d++;
        return n - d >= 0 ? n - d : -1;
    }
    if (mode == SCALE_WHITE) {                      /* white keys = the degrees in order, C of the octave from 60 = the root */
        if (white_letter[pc] < 0) return -1;
        int deg[12], cnt = 0;
        for (int i = 0; i < 12; i++) if (m >> i & 1) deg[cnt++] = i;
        int d = n / 12 * 7 + white_letter[pc] - 35;
        int q = d >= 0 ? d / cnt : -((-d + cnt - 1) / cnt);     /* floor */
        int out = 60 + root + q * 12 + deg[d - q * cnt];
        return out >= 0 && out <= 127 ? out : -1;
    }
    if (mode == SCALE_MUTE || type >= SCALE_HEPTA)  /* no letter rule for five or six notes */
        return m >> rel & 1 ? n : -1;
    const uint8_t *iv = degrees[type - 1];
    if (white_letter[pc] < 0) {
        for (int d = 0; d < 7; d++)
            if (iv[d] == rel) return n;
        return -1;
    }
    int target = (root + iv[(white_letter[pc] - root_letter[root] + 7) % 7]) % 12;
    int out = n + (target - pc + 18) % 12 - 6;  /* nearest note with that pitch class */
    return out < 0 || out > 127 ? -1 : out;
}

int scale_map(int n, int root, int type) { return scale_map_mode(n, root, type, SCALE_LETTER); }

void scale_set(int root, int type)
{
    sc_root = (uint8_t)(((root % 12) + 12) % 12);
    sc_type = (uint8_t)(type > 0 && type < SCALE_TYPES ? type : 0);
}
int scale_root(void) { return sc_root; }
int scale_type(void) { return sc_type; }
void scale_set_mode(int mode) { sc_mode = (uint8_t)(mode > 0 && mode < SCALE_MODES ? mode : 0); }
int scale_mode(void) { return sc_mode; }

#define SC_SILENT 0xFF                          /* held[]: a key this stage silenced (outputs are 1..128) */
/* The key thread and the audio interrupt (stock sequencer ticks, sequencer features) both run this stage: held[] and
 * count[] change with interrupts off, else a count can be lost and a note never released (op1r 45's audit fix).
 * The next stage is called with interrupts on again. */
static void sc_note_on(const op1_note *n, int next)
{
    (void)next;
    int k = n->note, out = -1, play = 0;
    if (k < 0 || k > 127) { SC_NOTE_ON(next, n); return; }                 /* out of range: as is */
    uint32_t im = SC_IRQ_OFF();
    if (held[k] == SC_SILENT) play = 0;                                     /* silenced and held: stays silent */
    else if (held[k]) { out = k; play = 2; }                                /* already held: as is */
    else {
        out = scale_map_mode(k, sc_root, sc_type, sc_mode);
        if (out < 0) held[k] = SC_SILENT;                                   /* silent: its note off is dropped too */
        else { held[k] = (uint8_t)(out + 1); play = !count[out]++; }
    }
    SC_IRQ_ON(im);
    if (play == 2) { SC_NOTE_ON(next, n); return; }
    if (!play) return;
    op1_note copy = *n;
    copy.note = out;
    SC_NOTE_ON(next, &copy);
}

static void sc_note_off(const op1_note *n, int next)
{
    (void)next;
    int k = n->note, out = -1, pass = 0, end = 0;
    /* not ours: as is. A silenced key's off is dropped: passed on, it would end a note another key or a later
     * stage (chord) sounds at that pitch. */
    if (k < 0 || k > 127) { SC_NOTE_OFF(next, n); return; }
    uint32_t im = SC_IRQ_OFF();
    if (!held[k]) pass = 1;
    else if (held[k] == SC_SILENT) held[k] = 0;
    else { out = held[k] - 1; held[k] = 0; end = !--count[out]; }
    SC_IRQ_ON(im);
    if (pass) { SC_NOTE_OFF(next, n); return; }
    if (!end) return;
    op1_note copy = *n;
    copy.note = out;
    SC_NOTE_OFF(next, &copy);
}

/* ---- controls (#249: synth T2 with Shift held, white turns the key, orange the scale) ----
 * The input filter takes white and orange turns on that view; each detent changes the setting, saves it, publishes
 * the key to the music context and shows it as a toast; the overlay below shows the whole key while Shift is held. */
#define SC_SCREEN 40                /* synth T2 with Shift held: playmode.svg (docs/firmware/ui.md); emulator check open */
#define SC_MODE_KEY 0x3E            /* orange (scale) encoder push (kn_pages.c: pushes are keys 0x3B..0x3E) */
#define DETENT 1024                 /* encoder delta per tick (2 quadrature edges, docs/firmware/input.md): stock's unit */
static const char *const root_names[12] = {"c", "db", "d", "eb", "e", "f", "f#", "g", "ab", "a", "bb", "b"};
static const char *const type_names[SCALE_TYPES] = {"off", "major", "minor", "dorian", "phrygian", "lydian",
    "mixolydian", "locrian", "harm minor", "mel minor", "penta major", "penta minor", "blues"};
static const char *const mode_names[SCALE_MODES] = {"letter", "snap", "white keys", "mute"};

static uint16_t sc_mask(void) { return sc_type ? type_mask(sc_type) : 0; }

static void sc_show(void)
{
    char t[32];
    int k = 0;
    for (const char *s = "scale "; *s; s++) t[k++] = *s;
    if (sc_type) { for (const char *s = root_names[sc_root]; *s; s++) t[k++] = *s; t[k++] = ' '; }
    for (const char *s = type_names[sc_type]; *s; s++) t[k++] = *s;
    t[k] = 0;
    op1_toast(t);
}

/* the user changed the key or scale: save, publish, show */
static void sc_changed(void)
{
    op1_setting_set("scale", "root", sc_root);
    op1_setting_set("scale", "type", sc_type);
    op1_setting_set("scale", "mode", sc_mode);
    op1_music_publish("scale", sc_type != 0, sc_root, sc_mask());
    sc_show();
}

void scale_next_mode(void)                  /* orange push: letter -> snap -> white keys -> mute -> letter */
{
    scale_set_mode(sc_mode + 1 >= SCALE_MODES ? 0 : sc_mode + 1);
    sc_changed();
    char t[32];
    int k = 0;
    for (const char *s = "scale mode "; *s; s++) t[k++] = *s;
    for (const char *s = mode_names[sc_mode]; *s; s++) t[k++] = *s;
    t[k] = 0;
    op1_toast(t);
}

static int32_t knob_acc[2];
int scale_turn(int knob, int delta)         /* knob 2 white (key), 3 orange (scale); 1 = a step was taken */
{
    int32_t *acc = &knob_acc[knob - 2];
    if ((*acc > 0 && delta < 0) || (*acc < 0 && delta > 0)) *acc = 0;   /* direction change: start over */
    *acc += delta;
    if (*acc > -DETENT && *acc < DETENT) return 0;
    int st = *acc > 0 ? 1 : -1;
    *acc = 0;
    if (knob == 2) scale_set(sc_root + st, sc_type);
    else {
        int t = sc_type + st;
        scale_set(sc_root, t < 0 ? 0 : t >= SCALE_TYPES ? SCALE_TYPES - 1 : t);
    }
    sc_changed();
    return 1;
}

static int sc_input(const op1_input *in)
{
    if (in->screen == SC_SCREEN && SC_SLOT_TAKEN()) return 0;
    if (in->type == OP1_IN_KEY && in->shift && in->screen == SC_SCREEN && in->code == SC_MODE_KEY) {
        if (in->pressed) scale_next_mode();
        return 1;                           /* the release too: stock never sees half a push */
    }
    if (in->type != OP1_IN_KNOB || !in->shift || in->screen != SC_SCREEN || in->code < 2 || in->code > 3) return 0;
    scale_turn(in->code, in->delta);
    return 1;                               /* consumed: stock does nothing with these on that view */
}

/* ---- the scale view: drawn under the stock PLAYMODE / PORTAMENTO text of synth T2 with Shift held (Gfx thread) ----
 * As #249: stock keeps the top of the screen (its text ends at y 70; blue and green still turn play mode and
 * portamento), we draw below it in the chord page's style (chord/chord.c, same shapes, strokes and colours; kept in
 * step by hand: chord.c's drawing is static): a two-octave keyboard from F (the OP-1's lowest key), a mark on each key
 * that sounds (green dot: its own pitch; hollow green ring: another pitch; nothing: silent), a blue triangle under
 * the keys whose own pitch is the root, whatever they sound; then a lavender title where the blue and green lanes would be (they are stock) and the
 * KEY (white) and SCALE (red) lanes with the note mode as a small red word after the SCALE label.
 * Vertical budget: stock text to y 70, keyboard y 74..100, triangles to 108, lanes y 113..137 (as chord; the
 * labels' strokes end at 137, inside the OLED bottom margin, docs/screen-art.md). */
#define STROKE 0x600                /* 1.5 px */
#define PART 0x800                  /* 2 px knob parts */
static const uint8_t c_white[4] = {0xff, 0xff, 0xff, 255}, c_lavender[4] = {0xae, 0xb1, 0xdc, 255},
    c_grey[4] = {0x7c, 0x79, 0x90, 255}, c_blue[4] = {0x69, 0x8e, 0xff, 255},
    c_green[4] = {0x00, 0xed, 0x95, 255}, c_red[4] = {0xff, 0x3a, 0x5d, 255}, c_red_dim[4] = {0x66, 0x17, 0x25, 255},
    c_fill[4] = {0x01, 0x01, 0x01, 255};
static const int32_t ident[9] = {1024, 0, 0, 0, 1024, 0, 0, 0, 1024};
static const uint8_t strip_pc[14] = {5, 7, 9, 11, 0, 2, 4, 5, 7, 9, 11, 0, 2, 4};     /* white keys F..E, F..E */
static const char *const type_lower[SCALE_TYPES] = {"off", "major", "minor", "dorian", "phrygian", "lydian",
    "mixolyd", "locrian", "h.minor", "m.minor", "p.major", "p.minor", "blues"};       /* <= 7 characters: the lane is 70 px (as chord) */
/* The firmware font has one case, so "db" would read DB: the root is its letter (Text) and a sharp or flat in
 * strokes after it as a superscript (lane() below). */
static const char *const mode_label[SCALE_MODES] = {"", "SNAP", "WHITE", "MUTE"};     /* LETTER: no word */
static const char *const root_letter_s[7] = {"c", "d", "e", "f", "g", "a", "b"};
static int root_acc(int root) { return (root - (int)degrees[0][root_letter[root]] + 18) % 12 - 6; }   /* -1, 0, 1 */
#define LANE_CW 8
#define LANE_WHITE 200              /* chord's lane x (40 + 80 k) under the white encoder */
#define LANE_RED 268                /* 12 px left of the red encoder's lane: room for the mode word after SCALE */

enum { T_TITLE, T_KEY, T_SCALE, T_COUNT };
static uint32_t sc_txt[T_COUNT][OP1_TEXT_SIZE / 4];
static char sc_shown[T_COUNT][16];
static int sc_made;
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static void tx(int i, const char *s, void *r)               /* set only on change: op1_text_set reallocates */
{
    if (!same(sc_shown[i], s)) {
        int k = 0;
        for (; s[k] && k < 15; k++) sc_shown[i][k] = s[k];
        sc_shown[i][k] = 0;
        op1_text_set(sc_txt[i], sc_shown[i]);
    }
    op1_text_draw(sc_txt[i], r, ident);
}

static void ln(void *r, int x0, int y0, int x1, int y1, int w, const uint8_t *c) { sf_line(r, x0, y0, x1, y1, w, c); }
static void fill(void *r, int x0, int y0, int x1, int y1, const uint8_t *c)   /* px, butt-capped band */
{
    if (x1 - x0 > y1 - y0) ln(r, x0 << 10, ((y0 + y1) << 10) / 2, x1 << 10, ((y0 + y1) << 10) / 2, (y1 - y0) << 10, c);
    else ln(r, ((x0 + x1) << 10) / 2, y0 << 10, ((x0 + x1) << 10) / 2, y1 << 10, (x1 - x0) << 10, c);
}
static void box(void *r, int x, int y, int w, int h, const uint8_t *c)        /* Q10 */
{
    ln(r, x, y, x + w, y, STROKE, c); ln(r, x + w, y, x + w, y + h, STROKE, c);
    ln(r, x + w, y + h, x, y + h, STROKE, c); ln(r, x, y + h, x, y, STROKE, c);
}
/* 16-gon (chord.c); filled = one ring at half the radius as wide as the radius (AGG block budget) */
static const int16_t ring_x[17] = {1024, 946, 724, 392, 0, -392, -724, -946, -1024, -946, -724, -392, 0, 392, 724, 946, 1024};
static void ring(void *r, int cx, int cy, int rad, int w, const uint8_t *c)   /* Q10 */
{
    for (int i = 0; i < 16; i++) {
        int j = (i + 4) % 16, k = (i + 5) % 16;
        ln(r, cx + ring_x[i] * (rad >> 10), cy + ring_x[j] * (rad >> 10), cx + ring_x[i + 1] * (rad >> 10), cy + ring_x[k] * (rad >> 10), w, c);
    }
}
static void circle(void *r, int cx, int cy, int rad, int filled, const uint8_t *c)
{
    if (filled) ring(r, cx, cy, rad / 2, rad + (1 << 9), c);
    else ring(r, cx, cy, rad, STROKE, c);
}
/* a sharp (acc > 0) or flat h px tall, centred on cx, its foot at y (px) */
static void accidental(void *r, int cx, int y, int h, int acc, const uint8_t *c)
{
    int u = (h << 10) / 8;                                  /* Q10: an 8-unit glyph */
    int32_t X = cx << 10, Y = y << 10;
    if (acc > 0) {
        ln(r, X - u, Y - 8 * u, X - u, Y, STROKE, c); ln(r, X + u, Y - 8 * u, X + u, Y, STROKE, c);
        ln(r, X - 3 * u, Y - 5 * u, X + 3 * u, Y - 6 * u, STROKE, c); ln(r, X - 3 * u, Y - 2 * u, X + 3 * u, Y - 3 * u, STROKE, c);
    } else if (acc < 0) {
        ln(r, X - 2 * u, Y - 9 * u, X - 2 * u, Y, STROKE, c);
        ln(r, X - 2 * u, Y - 4 * u, X + u, Y - 5 * u, STROKE, c); ln(r, X + u, Y - 5 * u, X + 2 * u, Y - 3 * u, STROKE, c);
        ln(r, X + 2 * u, Y - 3 * u, X - 2 * u, Y, STROKE, c);
    }
}

/* the keyboard, chord's shapes: every white key a box, black keys 14 px wide over them, a blue triangle under the keys
 * whose own pitch is the root (chord.c root_mark). The mark on a key is what it plays: a dot when it sounds its own pitch, a
 * hollow ring when another one (Letter's E playing Eb, Snap's moved keys, White's remapped keys), nothing when silent. */
#define KEY_X 6
#define KEY_W 22
#define KEY_TOP 74                  /* 4 px under the stock text (it ends at y 70) */
#define KEY_BOT 100
#define BLACK_BOT 91
#define BLACK_HW 7                  /* black key half width */
static void mark(void *r, int cx, int cy, int own)   /* px; own: sounds its own pitch */
{
    circle(r, cx << 10, cy << 10, 2 << 10, own, c_green);
}
static void root_mark(void *r, int cx)                      /* chord.c root_mark */
{
    ln(r, (cx - 4) << 10, 108 << 10, cx << 10, 103 << 10, PART, c_blue);
    ln(r, cx << 10, 103 << 10, (cx + 4) << 10, 108 << 10, PART, c_blue);
    ln(r, (cx + 4) << 10, 108 << 10, (cx - 4) << 10, 108 << 10, PART, c_blue);
}
static void keyboard(void *r, int root, int type, int mode)
{
    for (int i = 0; i < 14; i++) {                          /* white keys F..E, F..E */
        int x0 = KEY_X + i * KEY_W, pc = strip_pc[i], o = scale_map_mode(60 + pc, root, type, mode);
        box(r, x0 << 10, KEY_TOP << 10, KEY_W << 10, (KEY_BOT - KEY_TOP) << 10, c_grey);
        if (o >= 0) mark(r, x0 + KEY_W / 2, KEY_BOT - 6, o == 60 + pc);
        if (type && pc == root) root_mark(r, x0 + KEY_W / 2);
    }
    for (int i = 0; i < 13; i++) {                          /* black keys between white keys i and i + 1 */
        int pc = (strip_pc[i] + 1) % 12;
        if (white_letter[pc] >= 0) continue;               /* E-F, B-C: no black key */
        int cx = KEY_X + (i + 1) * KEY_W, o = scale_map_mode(60 + pc, root, type, mode);
        fill(r, cx - BLACK_HW, KEY_TOP, cx + BLACK_HW, BLACK_BOT, c_fill);
        box(r, (cx - BLACK_HW) << 10, KEY_TOP << 10, 2 * BLACK_HW << 10, (BLACK_BOT - KEY_TOP) << 10, c_grey);
        if (o >= 0) mark(r, cx, BLACK_BOT - 6, o == 60 + pc);
        if (type && pc == root) root_mark(r, cx);
    }
}

/* a lane under its encoder (chord's setting()): ring icon (filled = on), the value (size-12 Text as chord's: size 16
 * ran "mixolyd" off the screen), the grey label under it; returns the x after the label. LANE_CW: an estimate of the
 * size-12 character width, to place the root's sign (check on the unit) */
#define LANE_Y 114                  /* value top */
static int32_t lane(void *r, int lx, int t, const uint8_t *c, int filled, const char *value, int acc, const char *label)
{
    if (filled) circle(r, (lx - 30) << 10, 120 << 10, 7 << 10, 1, c);
    else ring(r, (lx - 30) << 10, 120 << 10, 6 << 10, PART, c);
    tx(t, value, r);
    if (acc) accidental(r, lx - 19 + LANE_CW + 3, LANE_Y + 6, 7, acc, c);   /* superscript: top at the cap top */
    return sf_text(r, (lx - 19) << 10, 130 << 10, 1229, label, STROKE, c_grey);   /* 7 px capitals, ends at y 137 */
}

void scale_draw(void *r)
{
    if (!sc_made) {                                         /* once, on the first frame (as the core's toast) */
        op1_text_ctor(sc_txt[T_TITLE], OP1_Q10(8), LANE_Y, 12, c_lavender);
        op1_text_ctor(sc_txt[T_KEY], OP1_Q10(LANE_WHITE - 19), LANE_Y, 12, c_white);
        op1_text_ctor(sc_txt[T_SCALE], OP1_Q10(LANE_RED - 19), LANE_Y, 12, c_red);
        sc_made = 1;
    }
    int root = sc_root, type = sc_type, mode = sc_mode;
    keyboard(r, root, type, mode);
    tx(T_TITLE, "scale", r);                                /* where the blue and green lanes would be: stock's */
    lane(r, LANE_WHITE, T_KEY, c_white, 0, root_letter_s[root_letter[root]], root_acc(root), "KEY");
    int32_t after = lane(r, LANE_RED, T_SCALE, c_red, type != 0, type_lower[type], 0, "SCALE");
    if (mode)                                               /* small red word after the label (chord's LEAD / BASS); the default mode has none */
        sf_text(r, after + (2 << 10), 130 << 10, 1024, mode_label[mode], STROKE, type ? c_red : c_red_dim);
}

static void sc_overlay(void *r, int32_t screen)
{
    if (screen == SC_SCREEN && SC_SHIFT && !SC_SLOT_TAKEN()) scale_draw(r);
}

static void sc_event(int id, int32_t arg)   /* main loop */
{
    (void)arg;
    if(id==OP1_EV_NOTES_RESET){for(int i=0;i<128;i++){held[i]=0;count[i]=0;}}
    if (id == OP1_EV_BOOT_DONE) {
        scale_set(op1_setting_get("scale", "root", 0), op1_setting_get("scale", "type", 0));
        scale_set_mode(op1_setting_get("scale", "mode", 0));
        op1_music_publish("scale", sc_type != 0, sc_root, sc_mask());
    }
}

static const char *const sc_claims[] = { "key:synth:shift+t2", 0 };    /* white / orange turns on that view */
const op1_feature_t FEATURE_scale = {
    .api = OP1_FEATURE_API, .priority = 100, .name = "scale",
    .note_on = sc_note_on, .note_off = sc_note_off, .event = sc_event, .input = sc_input,
    .claims = sc_claims, .overlay = sc_overlay,
};
