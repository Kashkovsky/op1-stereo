/* PINBOARD: what the voice code and the screen share.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef PINBOARD_H
#define PINBOARD_H
#include <stdint.h>
#include "pinboard_pins.h"

#define PB_NAME "pinboard"                 /* the engine's id and saved type name: plugin.json "name" */

/* The sound's words, as the knobs and Shift layers store them */
/* PATCH (word 3): 65 steps, the 64 patterns then CUSTOM (the sound's own board); step i's word (2i + 1) * 32767 / 130 */
#define PB_CUSTOM PB_PATTERNS
#define PB_STEPS (PB_PATTERNS + 1)
static inline int pb_pattern_of(const int16_t *q) { int p = ((q[3] < 0 ? 0 : q[3]) * PB_STEPS) >> 15; return p > PB_CUSTOM ? PB_CUSTOM : p; }
static inline int16_t pb_step_word(int i) { return (int16_t)((2 * i + 1) * 32767 / (2 * PB_STEPS)); }
static inline int pb_tune_of(const int16_t *q) { int s = ((q[5] < 0 ? 0 : q[5]) * 8) >> 15; return s > 7 ? 7 : s; }
static inline int pb_ring_of(const int16_t *q) { return q[7] & 127; }          /* 0..127 */
static inline int pb_rate_of(const int16_t *q) { return (q[7] >> 8) & 127; }   /* 0..127 */
static inline int pb_noise_of(const int16_t *q) { return q[6] < 0 ? 0 : q[6]; } /* 0..32767 */

/* osc 2's interval for Shift + blue's eight steps, in 1/4096 octave, and its name */
static const int16_t PB_TUNE_Q12[8] = { 14, 85, 2389, 4096, -4096, 1707, 6485, 8192 };
static const char *const PB_TUNE_NAME[8] = { "UNISON", "DETUNE", "FIFTH", "OCTAVE", "-OCTAVE", "FOURTH", "TWELFTH", "2 OCT" };

/* The SHAPE knob's one path (Q15 in): osc 1's phase-distortion knee d (Q15 of a cycle: 0.5 = the pure sine, small =
 * towards a saw), osc 2's level (Q15), and osc 2's shaper: its triangle times gain (Q10, 1024 = the triangle itself)
 * less thr (Q14 of the triangle's peak), clipped: triangle -> trapezoid -> a pulse narrowing to 25 %. Voice and screen
 * use the same. */
typedef struct { int32_t d, lv2, gain, thr; } pb_shape_t;
static inline void pb_shape(int32_t k, pb_shape_t *s)
{
    if (k < 0) k = 0;
    if (k > 32767) k = 32767;
    if (k < 16384) {                                       /* sine -> bent sine; osc 2's triangle comes in */
        s->d = 16384 - (k >> 1);                           /* 0.5 -> 0.25 */
        s->lv2 = (k * 3) >> 2;                             /* 0 -> 0.375 */
        s->gain = 1024;
        s->thr = 0;
    } else {                                               /* bent sine -> saw; osc 2 triangle -> narrowing pulse */
        const int32_t t = k - 16384;                       /* 0 .. 16383 */
        s->d = 8192 - ((t * 7536) >> 14);                  /* 0.25 -> 0.02 */
        s->lv2 = 12288 + (t >> 2);                         /* 0.375 -> 0.5 */
        s->gain = 1024 + ((t * 15360) >> 14);              /* 1 -> 16 */
        s->thr = (t * 8192) >> 14;                         /* 0 -> 0.5 of the peak: 25 % pulse */
    }
}

/* T2's four words (op1_t2_words) as the trapezoid's times. Words 0, 1, 3 run 64..16320, word 2 0..32767. */
#define PB_T2_LO 64
#define PB_T2_HI 16320
static inline int32_t pb_t2_norm(int16_t w, int word)                    /* -> 0..32767 */
{
    int32_t v = w;
    if (word == 2) return v < 0 ? 0 : v;
    v = ((v - PB_T2_LO) * 32767) / (PB_T2_HI - PB_T2_LO);
    return v < 0 ? 0 : v > 32767 ? 32767 : v;
}
#define PB_OFF_MANUAL 31130                                /* OFF from 95 %: manual (no repeat, hold while the key is down) */

/* For the screen: the last block's facts (SDRAM, written by render; the screen only reads them) */
typedef struct {
    volatile int32_t env;          /* the most recently rendered voice's trapezoid, Q15 */
    volatile int32_t stage;        /* its stage (pb_stage) */
    volatile int32_t voices;       /* voices rendered in the last block */
    volatile uint32_t blocks;      /* render blocks so far */
    volatile int32_t tiltx, tilty; /* smoothed tilt, Q15 (+-32767 = +-30 degrees) */
    volatile int32_t cut, res;     /* the last voice's cutoff position (Q12 octaves over 28 Hz) and K (Q11) */
    volatile int32_t peak;         /* output peak of the last block */
    volatile uint32_t pitch_inc;   /* the last voice's pitch increment (88.2 kHz) */
    volatile int32_t src[PB_NSRC]; /* the last voice's sources at its last sub-block, Q15 */
} pb_live_t;
extern pb_live_t pb_live;
enum { PB_ST_ATTACK, PB_ST_ON, PB_ST_HOLD, PB_ST_DECAY, PB_ST_OFF, PB_ST_DONE };

/* The custom board (pinboard_edit.c): the current synth slot's data (op1_engine_data: 16 bytes, row r in bytes 2r,
 * 2r + 1, little-endian; custom 1), or none (custom 0: an empty board). It plays while PATCH is on CUSTOM and stays
 * stored whatever PATCH does. pb_board_sync reads the data and
 * writes the rows first, then gen, only when something changed; it runs on a change (note_on, the editor's input, the
 * screen), never from render. Render compares gen once a block, so a custom board costs a block what a pattern does. */
#define PB_DATA_BYTES 16
typedef struct {
    volatile uint32_t gen;
    volatile int32_t custom;
    volatile uint16_t rows[PB_NSRC];
} pb_board_t;
extern pb_board_t pb_board;
void pb_board_sync(int slot);
/* the custom board (empty without data) */
static inline void pb_board_custom(uint16_t *rows)
{
    const int c = pb_board.custom;
    for (int r = 0; r < PB_NSRC; r++) rows[r] = c ? pb_board.rows[r] : 0;
}
/* the board a sound with words q plays: its PATCH pattern, or the custom board on CUSTOM */
static inline void pb_board_now(const int16_t *q, uint16_t *rows)
{
    const int p = pb_pattern_of(q);
    if (p == PB_CUSTOM) pb_board_custom(rows);
    else for (int r = 0; r < PB_NSRC; r++) rows[r] = PB_PATTERN[p][r];
}

/* The pin editor (pinboard_edit.c, the engine's input on its T1 page; the screen draws it): orange's push enters (on a
 * pattern it first copies the pattern into the custom board and turns PATCH to CUSTOM) and leaves, blue moves the cursor's row (source), green its column (destination), white steps the pin under it through
 * off, full, gentle, inverted and stores the board as the sound's data at once. */
typedef struct { volatile uint8_t edit, row, col, pad; } pb_ui_t;
extern pb_ui_t pb_ui;
int pb_input(int page, int ev, int a, int b);
#endif
