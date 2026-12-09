/* PINBOARD's Blackfin kernels against its C passes on bcore (kern_check.py): pinboard.c built twice, with
 * pinboard_kern.S and with PINBOARD_C_LOOP (the C passes, symbols renamed ref_*), driven with the same calls and
 * compared sample by sample. Scenarios: random knob words (negative ones and the extremes too, words 5..7 included, so
 * every pattern, interval, noise colour, ring level and osc 3 rate), T2 words (op1_t2_words) of a random slot, tilt
 * words, boards (pb_board: the PATCH pattern, or a random custom board as pinboard_edit.c would set it), notes struck and
 * released on random voices, voices rendered out of order or skipped, and pitch words steady, gliding, random over
 * the whole 32-bit range and near the top. Prints "KERN ok blocks=N loud=M" (M: blocks with a sample over 1000) or
 * the first difference.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
typedef struct {
    void (*note_on)(void *, const int16_t *);
    void (*render)(void *, int16_t *, const int16_t *);
    void (*note_off)(void *);
    uint8_t press[4];
} eng;
typedef struct { eng voice; int (*finished)(void *); } eng_ext;   /* the prefix of op1_engine_ext2_t */
extern const eng_ext ENGINE_pinboard, ref_ENGINE_pinboard;
const uint32_t SCREEN_pinboard_t2[16];
void t2_write(const char *, int);
uint32_t t2_r246_calls[2];
volatile uint8_t op1_eng_page[4];
void *op1_l1_claim_state(int part, void *home, uint32_t state_bytes, uint32_t bytes, int *fresh)
{ (void)part; (void)home; (void)state_bytes; (void)bytes; if (fresh) *fresh = 0; return 0; }
/* pinboard_edit.c's side, shared by both builds (pinboard.h pb_board_t): the board in use, set by board() */
struct { volatile uint32_t gen; volatile int32_t custom; volatile uint16_t rows[8]; } pb_board;
void pb_board_sync(int slot) { (void)slot; }
int pb_input(int page, int ev, int a, int b) { (void)page; (void)ev; (void)a; (void)b; return 0; }

static unsigned blocks, loud, bad;
static char line[96];
static int n;
static void put(const char *p) { while (*p) line[n++] = *p++; }
static void num(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do b[--i] = '0' + v % 10; while (v /= 10); put(b + i); }
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }
static void *voice(int v) { return (void *)(uintptr_t)(0xFFB00000u + 0x24u * (uint32_t)v); }
#define PITCH ((volatile uint32_t *)0xFF801950)
#define ACCEL ((volatile int16_t *)0xFF801054)
#define SLOT (*(volatile int *)0x01AAAC0C)
#define T2W(s) ((volatile int16_t *)(0x01B60EF0 + ((s) & 7) * 16))

static void fail(const char *what, unsigned i)
{
    bad = 1;
    put("KERN differ "); put(what); put(" block="); num(blocks); put(" i="); num(i); put("\n");
}

static void render_both(int v, const int16_t *k)
{
    int16_t a[128], b[128];
    ENGINE_pinboard.voice.render(voice(v), a, k);
    ref_ENGINE_pinboard.voice.render(voice(v), b, k);
    blocks++;
    int big = 0;
    for (int i = 0; i < 128 && !bad; i++) {
        if (a[i] != b[i]) fail("render", (unsigned)i);
        if (a[i] > 1000 || a[i] < -1000) big = 1;
    }
    loud += big;
    if (!bad && ENGINE_pinboard.finished(voice(v)) != ref_ENGINE_pinboard.finished(voice(v))) fail("finished", 0);
}

static int16_t knob(void)
{
    uint32_t r = rnd() >> 16;
    switch (r & 7) {
    case 0: return 0;
    case 1: return 32767;
    case 2: return (int16_t)-(int32_t)(r >> 4);
    case 3: return (int16_t)r;
    default: return (int16_t)(r >> 1);
    }
}

static void t2_words(void)
{
    const int s = (int)(rnd() & 7);
    SLOT = s;
    for (int i = 0; i < 4; i++) {
        uint32_t r = rnd() >> 16;
        T2W(s)[i] = (int16_t)((r & 3) == 0 ? 64 : (r & 3) == 1 ? 16320 : (r & 3) == 2 ? (int16_t)r : (int16_t)(r >> 2));
    }
    if ((rnd() & 3) == 0) T2W(s)[1] = 64;                             /* short ON: the trapezoid cycles */
}

static void board(void)
{
    pb_board.custom = (int32_t)(rnd() % 3 != 0);          /* a third the pattern, else a random board (any pins) */
    for (int i = 0; i < 8; i++) pb_board.rows[i] = (uint16_t)(rnd() >> 16);
    pb_board.gen = pb_board.gen + 1;
}

static uint32_t pitch_word(unsigned mode, uint32_t base, int i)
{
    switch (mode) {
    case 0: return base;                                              /* steady */
    case 1: return base + (base >> 10) * (uint32_t)(i & 127);         /* gliding up fast */
    case 2: return base - (base >> 9) * (uint32_t)i;                  /* gliding down */
    case 3: return rnd();                                             /* anything */
    case 4: return 0xFFFFFFFFu - (rnd() >> 8);                        /* the top */
    default: return rnd() >> (rnd() & 31);                            /* any octave, 0 too */
    }
}

static void scenarios(void)
{
    int16_t k[8] = { 8192, 20000, 8192, 0, 0, 0, 0, 0 };
    for (unsigned s = 0; s < 200 && !bad; s++) {
        const unsigned mode = s % 6;
        uint32_t base = (mode == 0 || s % 12 == 1) ? 0x00C00000u + (rnd() >> 8) : rnd() >> (2 + (rnd() % 10));
        for (int j = 0; j < 8; j++) if (j != 4) k[j] = knob();
        if (s % 5 == 2) k[2] = (int16_t)(26000 + (rnd() & 4095));     /* the squeal */
        t2_words();
        board();
        ACCEL[0] = (int16_t)rnd(); ACCEL[1] = (int16_t)(rnd() >> 16); ACCEL[2] = 16384;
        for (int v = 0; v < 6; v++) if (rnd() & 1) { ENGINE_pinboard.voice.note_on(voice(v), k); ref_ENGINE_pinboard.voice.note_on(voice(v), k); }
        for (unsigned r = 0; r < 24 && !bad; r++) {
            for (int i = 0; i < 128; i++) PITCH[i] = pitch_word(mode, base, i);
            if ((rnd() & 3) == 0) { const int j = (int)(rnd() & 7); if (j != 4) k[j] = knob(); }
            if ((rnd() & 15) == 0) t2_words();
            if ((rnd() & 15) == 0) board();
            if ((rnd() & 3) == 0) { ACCEL[0] = (int16_t)rnd(); ACCEL[1] = (int16_t)(rnd() >> 16); }
            if ((rnd() & 7) == 0) {
                const int v = (int)(rnd() % 6);
                ENGINE_pinboard.voice.note_on(voice(v), k);
                ref_ENGINE_pinboard.voice.note_on(voice(v), k);
            }
            if ((rnd() & 7) == 0) {
                const int v = (int)(rnd() % 6);
                ENGINE_pinboard.voice.note_off(voice(v));
                ref_ENGINE_pinboard.voice.note_off(voice(v));
            }
            if (s & 8) {                                              /* out of order, some voices skipped */
                for (int t = 0; t < 6 && !bad; t++) if (rnd() & 1) render_both((int)(rnd() % 6), k);
            } else
                for (int v = 0; v < 6 && !bad; v++) render_both(v, k);
        }
    }
}

int main(void)
{
    scenarios();
    if (!bad) { put("KERN ok blocks="); num(blocks); put(" loud="); num(loud); put("\n"); }
    t2_write(line, n);
    return 0;
}
