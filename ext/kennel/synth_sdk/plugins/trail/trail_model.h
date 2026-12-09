/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with OP-1 firmware permission. */
#ifndef TRAIL_MODEL_H
#define TRAIL_MODEL_H
#include <stdint.h>
#define TRAIL_STEPS 32
#define TRAIL_WORDS_V1 84 /* version 1 rows: no answer, no swing */
#define TRAIL_WORDS 86    /* version 2: + answer, swing */
#define TRAIL_SCALES 8
#define TRAIL_CALL 16     /* ANSWER: notes kept from one call */
/* Phrase entries are stable scale degrees and rhythmic thresholds (a step plays if chance < density). The generator
 * gives strong steps low thresholds, so the metric weighting needs no extra saved field. */
typedef struct { uint8_t degree[32], chance[32]; uint32_t seed; } trail_phrase;
typedef struct {
 /* character: saved in Motion's old slot (a v1 row's motion loads as character). frozen: LOCK (Shift + blue push). */
 uint8_t length,rate,density,character,evolution,root,scale,range,gate,follow,frozen,answer,swing;
 trail_phrase phrase;
} trail_config;
/* Development moves (DEVELOP), each on one cell of the phrase. */
enum { TRAIL_SEQUENCE, TRAIL_INVERT, TRAIL_RETRO, TRAIL_DISPLACE, TRAIL_AUGMENT, TRAIL_DIMINISH, TRAIL_NUDGE, TRAIL_MOVES };
typedef struct {
 trail_config cfg,undo;
 uint8_t undo_valid,running,latched,key,step,changed,started;
 uint8_t undo_ctl; /* not saved: the knob whose turns the undo snapshot covers (0 none), so a turn burst is one step */
 int16_t sounding,transpose;
 uint16_t elapsed,gate_left,swing_left;
 uint32_t held,rng;
 int16_t notes[24];
 /* ANSWER (not saved): phase 0 idle, 1 listening to a call, 2 playing the answer. call_held: keyboard keys down
  * (the input hook's; unconsumed keys get no player key_up). */
 uint8_t phase,call_n,ans_i,clock_step,last_kind;
 uint16_t clock_sub,quiet;
 uint32_t call_held;
 uint8_t call_step[TRAIL_CALL],call_key[TRAIL_CALL];
 int16_t call_note[TRAIL_CALL],ans_note[TRAIL_CALL];
} trail_state;
extern const uint16_t trail_masks[TRAIL_SCALES];
extern const uint8_t trail_rates[8];
int trail_degree_count(uint16_t mask);
void trail_init(trail_state *s);
void trail_new(trail_state *s);
void trail_new_notes(trail_state *s);  /* new pitches, the same rhythm */
void trail_new_rhythm(trail_state *s); /* a new rhythm, the same pitches */
void trail_checkpoint(trail_state *s);
void trail_remake(trail_state *s); /* Character / scale / range reshape the same seed. */
void trail_undo(trail_state *s);
int trail_undo_live(const trail_state *s); /* undo would change something (LOCK and ANSWER aside) */
/* One development move on the cell start..start+len-1 (dir +-1 for sequence, displacement, nudge). No checkpoint. */
void trail_develop(trail_state *s,int move,int start,int len,int dir);
int trail_pick_move(trail_state *s); /* a move drawn from s->rng, weighted by Character */
void trail_evolve(trail_state *s);   /* checkpoint, then one move on a random cell (Shift + white push, loop ends) */
void trail_stop(trail_state *s);
/* Note off for the owned note, play state (running / latched / held keys) kept: a stock voice reset, or leaving
 * the part's mode (R246 ticks only the current mode's player). */
void trail_release(trail_state *s);
void trail_restart(trail_state *s);
void trail_key(trail_state *s,int key,int note,int down,int shift);
void trail_call(trail_state *s,int key,int note); /* ANSWER: a key the player plays (not consumed) */
void trail_set_answer(trail_state *s,int on);
void trail_tick(trail_state *s,int mode,int root,uint16_t mask);
int trail_pitch(const trail_state *s,int step,int root,uint16_t mask);
int trail_serialize(const trail_state *s,int *v,int cap);
int trail_parse(trail_state *s,const int *v,int n);
int trail_note_on(int mode,int note,int key,int velocity);
void trail_note_off(int id);
#endif
