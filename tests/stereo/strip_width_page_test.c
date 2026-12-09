/* Host test: the strip's WIDTH stop and the tape rows that keep it (plugins/strip/strip.c), driven like a player
 * through the feature's input, event and overlay callbacks.
 *   cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I tests/stereo \
 *      -I ext/kennel/synth_sdk -I ext/kennel/synth_sdk/plugins/strip tests/stereo/strip_width_page_test.c \
 *      -o /tmp/strip_width_page_test && /tmp/strip_width_page_test
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../ext/kennel/synth_sdk/plugins/strip/strip.c"
#include <stdio.h>
#include <string.h>

int16_t host_sine[8192], host_voice_vel[6];
uint8_t host_voice_mem[6 * 0x24];
uint8_t host_shift;
int host_play_mode, fc_mode = MIXER_MODE, host_synth_page, host_drum_page, host_mixer_page, host_sel_track;

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the core, as far as the strip sees it ---- */
static volatile uint16_t tape_kw[4][8];
static char toast[64];
static struct { char key[32], val[200]; } store[16];
static int nstore, tape_now;
void op1_toast(const char *t) { snprintf(toast, sizeof toast, "%s", t); }
int op1_tape_current(void) { return tape_now; }
volatile uint16_t (*op1_tape_words(void))[8] { return tape_kw; }
void op1_tape_changed(void) { }
int op1_tape_insert(op1_tape_insert_fn fn) { (void)fn; return 0; }
int op1_tape_stereo(void) { return 1; }
int op1_bus_insert(op1_bus_insert_fn fn) { (void)fn; return 0; }
void op1_bus_gate(const volatile uint8_t *ui, const volatile uint8_t *au) { (void)ui; (void)au; }
void op1_bus_post(int pos, int post) { (void)pos; (void)post; }
static int find(const char *f, const char *k)
{
    char key[32]; snprintf(key, sizeof key, "%s.%s", f, k);
    for (int i = 0; i < nstore; i++) if (!strcmp(store[i].key, key)) return i;
    snprintf(store[nstore].key, sizeof store[nstore].key, "%s", key);
    store[nstore].val[0] = 0;
    return nstore++;
}
int op1_setting_get_str(const char *f, const char *k, char *out, int size)
{
    const char *v = store[find(f, k)].val;
    const int n = (int)strlen(v);
    if (!n || n >= size) return 0;
    memcpy(out, v, (size_t)n + 1);
    return n;
}
void op1_setting_set_str(const char *f, const char *k, const char *v)
{
    if (strlen(v) <= 160) snprintf(store[find(f, k)].val, sizeof store[0].val, "%s", v);
}
static int nlines, longest;                                   /* the overlay's lines and the longest, in 1/1024 px */
void host_raster_line(void *r, const void *p0, const void *p1, int32_t w, const uint8_t *c)
{
    (void)r; (void)w; (void)c;
    const op1_pt *a = p0, *b = p1;
    const double dx = b->x - a->x, dy = b->y - a->y, l = __builtin_sqrt(dx * dx + dy * dy);
    nlines++;
    if (l > longest) longest = (int)l;
}

/* ---- a player ---- */
static void key(int code, int shift)
{
    op1_input in = { OP1_IN_KEY, (uint8_t)code, 1, (uint8_t)shift, 0, MIXER_MODE, EQ_SCREEN };
    host_shift = (uint8_t)shift;
    FEATURE_strip.input(&in);
    in.pressed = 0;
    FEATURE_strip.input(&in);
    host_shift = 0;
}
static void turn(int knob, int detents, int shift)
{
    op1_input in = { OP1_IN_KNOB, (uint8_t)knob, 0, (uint8_t)shift, (int16_t)(1024 * detents), MIXER_MODE, EQ_SCREEN };
    FEATURE_strip.input(&in);
}
#define WIDTH(t) ((tape_kw[t][7] & OP1_TAPE_WIDTH) >> OP1_TAPE_WIDTH_SH)
#define TIMEF(t) ((tape_kw[t][7] & OP1_TAPE_TIME) >> OP1_TAPE_TIME_SH)
static void draw(void) { nlines = longest = 0; FEATURE_strip.overlay(0, EQ_SCREEN); }

int main(void)
{
    /* a 3.4 row on tape 1: track 1 ON with an HPF; read as before, no width */
    char row[TROW + 1], *q = row;
    *q++ = '3'; *q++ = ':';
    for (int k = 0; k < 4; k++) { for (int c = 0; c < CS_NP; c++) q += snprintf(q, 5, "%04x", c == CS_HPF && k == 0 ? 0x1000 : cs_defaults[c]); *q++ = k == 0 ? '1' : '0'; }
    *q = 0;
    op1_setting_set_str("strip", "tp1", row);
    FEATURE_strip.event(OP1_EV_BOOT_DONE, 0);
    CHECK(tape_kw[0][CS_HPF] == 0x1000 && tape_kw[0][7] == OP1_TAPE_ON && strip_tape_bank.stereo, "a 3.4 row loads as before");

    /* Shift + T2 on the mixer's EQ page: synth, drum, tape, then the WIDTH stop on the selected track */
    host_sel_track = 1;
    for (int i = 0; i < 4; i++) key(KEY_T2, 1);
    turn(0, 3, 0);
    CHECK(WIDTH(1) == 6 && tape_kw[1][CS_HPF] == 0, "blue on the WIDTH stop sets the width (%d), not the HPF", WIDTH(1));
    turn(1, 2, 0);
    CHECK(tw_pos(tape_kw[1][7]) == 34 && TIMEF(1) == (34 ^ 32), "green sets the time (position %d)", tw_pos(tape_kw[1][7]));
    turn(0, -10, 0);
    CHECK(WIDTH(1) == 0, "the width stops at 0");
    for (int i = 0; i < 10; i++) turn(0, 10, 0);
    CHECK(WIDTH(1) == 127, "the width stops at 127");
    turn(2, 5, 0); turn(3, 5, 0);
    CHECK(tape_kw[1][CS_FREQ] == cs_defaults[CS_FREQ] && tape_kw[1][CS_GAIN] == cs_defaults[CS_GAIN], "white and red do nothing there");

    /* Shift + green turns the strip ON, the cap holds across both stops */
    turn(1, 1, 1);
    CHECK(tape_kw[1][7] & OP1_TAPE_ON, "Shift + green: ON");
    key(KEY_T1 + 2, 0); turn(1, 1, 1);
    CHECK(!(tape_kw[2][7] & OP1_TAPE_ON) && !strcmp(toast, "2 tape strips at most"), "a third ON is refused");

    /* the page draws, every line at most 16 px (R246's rasterizer) */
    key(KEY_T1 + 1, 0);
    draw();
    CHECK(nlines > 20 && longest <= 16 * 1024 + 8, "WIDTH page: %d lines, longest %.2f px", nlines, longest / 1024.0);
    host_shift = 1; draw(); host_shift = 0;
    CHECK(nlines > 20 && longest <= 16 * 1024 + 8, "WIDTH page, Shift: longest %.2f px", longest / 1024.0);

    /* pushes: blue back to mono, green back to 20 ms */
    key(KEY_PUSH0 + 1, 0);
    CHECK(TIMEF(1) == 0 && tw_delay(tw_pos(tape_kw[1][7])) == 908, "green push: 20.6 ms");
    turn(1, 3, 0);

    /* saved on the main loop once the page is closed: a "4:" row, read back after a tape switch */
    key(KEY_T2, 1);                                            /* master */
    key(KEY_T2, 1);                                            /* closed */
    FEATURE_strip.event(OP1_EV_SERVICE, 0);
    const char *saved = store[find("strip", "tp1")].val;
    CHECK(saved[0] == '4' && strlen(saved) == TROW4, "a row with a width saves as 4: (%c, %d chars)", saved[0], (int)strlen(saved));
    const uint16_t before = tape_kw[1][7];
    FEATURE_strip.event(OP1_EV_TAPE_SWITCH, 0 | 1 << 8 | 1 << 16);
    FEATURE_strip.event(OP1_EV_TAPE_SWITCH, 0 | 1 << 8);
    CHECK(tape_kw[1][7] == 0 && tape_kw[0][7] == 0, "tape 2 has no row: flat, OFF, mono");
    FEATURE_strip.event(OP1_EV_TAPE_SWITCH, 1 | 0 << 8 | 1 << 16);
    FEATURE_strip.event(OP1_EV_TAPE_SWITCH, 1 | 0 << 8);
    CHECK(tape_kw[1][7] == before && tape_kw[0][CS_HPF] == 0x1000, "tape 1's 4: row reads back (%04x, expected %04x)", tape_kw[1][7], before);

    /* every width and time back to 0: the row is a 3: row again (3.4 reads it) */
    tape_kw[1][7] &= OP1_TAPE_ON | OP1_TAPE_FOLLOW;
    key(KEY_T2, 0);                                            /* (not on the page: nothing) */
    for (int i = 0; i < 4; i++) key(KEY_T2, 1);
    turn(0, 1, 0); turn(0, -1, 0);                             /* an edit, back to 0 */
    for (int i = 0; i < 2; i++) key(KEY_T2, 1);
    FEATURE_strip.event(OP1_EV_SERVICE, 0);
    saved = store[find("strip", "tp1")].val;
    CHECK(saved[0] == '3' && strlen(saved) == TROW, "no width: saved as 3: (%c, %d chars)", saved[0], (int)strlen(saved));

    /* a TIME with every width 0 is not heard: still a 3: row */
    for (int i = 0; i < 4; i++) key(KEY_T2, 1);
    turn(1, 3, 0);
    for (int i = 0; i < 2; i++) key(KEY_T2, 1);
    FEATURE_strip.event(OP1_EV_SERVICE, 0);
    saved = store[find("strip", "tp1")].val;
    CHECK(TIMEF(1) && !WIDTH(1) && saved[0] == '3' && strlen(saved) == TROW, "a TIME alone: saved as 3: (%c, %d chars)", saved[0], (int)strlen(saved));

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
