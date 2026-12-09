/* QUANT model: a quantizing loop recorder. Notes are stored as played (raw start tick, length, pitch, velocity);
 * grid, strength, swing and the velocity mode are applied when the loop plays (qt_place), so every change is lossless.
 * Integers only; the divisions are in qt_place / qt_recompute (on a note or a setting change), never per tick.
 * Threads: qt_capture (key thread, MIDI) only writes the ring; everything else runs in the player tick or with the
 * tick not running at the same time (encoder handlers write settings and call qt_recompute: single words, read whole).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef QUANT_MODEL_H
#define QUANT_MODEL_H
#include <stdint.h>
#define QT_MAX 256                    /* notes a loop (per instrument) */
#define QT_PASSES 16                  /* undo depth: older pass boundaries merge */
#define QT_TPB 96                     /* player ticks a beat */
#define QT_BAR (4 * QT_TPB)           /* 4/4 */
#define QT_PRE (QT_TPB / 2)           /* a note up to half a beat before bar 1 still belongs to the pass */
#define QT_CLICK_END (QT_BAR - QT_TPB / 2)   /* count-in: the provider is cancelled here, after its 4th click */
#define QT_VEL_FIXED 100
#define QT_ACTIVE 24                  /* notes sounding at once */
#define QT_OPEN 16                    /* keys held while recording */
#define QT_RING 64                    /* captured note events waiting for the tick */
#define QT_WORDS (8 + QT_PASSES + 4 * QT_MAX)   /* saved numbers: 1048 */
enum { QT_GRID_8, QT_GRID_16, QT_GRID_32, QT_GRID_8T, QT_GRID_16T, QT_GRID_OFF, QT_GRIDS };
enum { QT_IDLE, QT_COUNT, QT_REC };   /* rec: nothing, the count-in bar, a pass being recorded */
typedef struct { uint16_t start, len; int16_t pitch; uint8_t vel, pad; } qt_note;   /* start: raw tick 0..; len 1..L */
typedef struct {
    uint8_t bars;                     /* 0..3: 1, 2, 4, 8 bars */
    uint8_t grid;                     /* QT_GRID_* */
    uint8_t strength;                 /* 0..100 % of the way to the grid */
    uint8_t swing;                    /* 0..75 % of a grid step, every second grid step later */
    uint8_t velfix;                   /* 0 as played, 1 fixed (QT_VEL_FIXED) */
    uint8_t passes;                   /* recorded passes on the undo stack */
    uint16_t n;                       /* notes */
    uint16_t pass_end[QT_PASSES];     /* note count at the end of each pass */
    qt_note note[QT_MAX];             /* in the order played, pass after pass */
    uint16_t eff[QT_MAX];             /* where each note plays now (qt_place), 0..L-1 */
} qt_loop;
typedef struct { uint8_t on, vel; int16_t pitch; uint32_t at; } qt_event;
typedef struct {
    qt_loop lp;
    uint8_t playing, rec, take, dub;  /* dub: overdub asked, waiting for the bar before the loop's end */
    uint8_t changed, full, clicks;    /* changed: save; full: a note was refused (256); clicks: count-in provider ours */
    uint16_t pos;                     /* the tick the loop plays next, 0..L-1 */
    uint16_t count;                   /* count-in ticks done */
    uint16_t base;                    /* first note of the pass being recorded (not played back until it ends) */
    uint32_t clock;                   /* ticks done since boot: capture stamps */
    uint32_t pass_at;                 /* clock at the pass's tick 0 */
    struct { int16_t pitch; uint16_t idx; uint32_t at; } open[QT_OPEN];
    uint8_t n_open;
    struct { int id; int16_t pitch; uint16_t left; } act[QT_ACTIVE];
    uint8_t n_act;
    qt_event ring[QT_RING];
    volatile uint32_t rw, rr;
} qt_state;
/* callbacks: the player (quant.c) or a test */
int qt_note_on(int mode, int pitch, int vel);     /* -> id, -1 not played */
void qt_note_off(int id);
int qt_click_start(void);                         /* the count-in provider: 1 started (clicks), 0 silent count */
void qt_click_cancel(void);

void qt_init(qt_state *s);
int qt_len(const qt_loop *lp);                    /* the loop in ticks: QT_BAR << bars */
int qt_grid_ticks(int grid);                      /* 48, 24, 12, 32, 16, 0 (off) */
int qt_place(int raw, int len, int grid, int strength, int swing);   /* where a note played at raw plays, 0..len-1 */
void qt_recompute(qt_loop *lp);
int qt_vel(const qt_loop *lp, int i);
void qt_capture(qt_state *s, int on, int pitch, int vel);   /* a played note (key thread): stamped, queued */
void qt_tick(qt_state *s, int mode);              /* 96 per beat */
void qt_play(qt_state *s, int on);                /* orange push: start at tick 0 / stop */
void qt_restart(qt_state *s);                     /* start at tick 0 (tape start, MIDI START) */
void qt_take(qt_state *s);                        /* Shift + orange push: count-in, then a new take */
void qt_overdub(qt_state *s);                     /* white push: count-in, then a pass on top */
int qt_undo(qt_state *s);                         /* -> 1 a pass (or the pass being recorded) removed */
void qt_clear(qt_state *s);
void qt_set_bars(qt_state *s, int bars);
void qt_release(qt_state *s);                     /* sounding notes off, play state kept */
void qt_cancel(qt_state *s);                      /* recording / count-in stopped (the pass so far dropped) */
int qt_pass_notes(const qt_state *s);             /* notes the loop plays (the open pass left out) */
int qt_serialize(const qt_loop *lp, int *v, int cap);
int qt_parse(qt_loop *lp, const int *v, int n);   /* 1 ok, 0 refused (loop left empty) */
#endif
