/* ludwig_view.h: what LUDWIG's engine publishes for its screen, and the functions the engine provides for it. This
 * header is the whole interface between the two (step B builds the screen on it; README.md says the same in prose).
 *
 * Threads (DRIFT's drift_view contract). The audio thread writes ludwig_view at a note's start, at note_off and once
 * a block (the knobs and the pedal): a few stores. The GUI thread calls ludwig_view_sync() once a frame before it
 * reads: that copies each voice's level, age and liveness from the engine's voices (read only), so the audio path pays
 * nothing per voice and block. No locks: a torn read shows as one odd frame at worst.
 *
 *   note start (audio):  ludwig_view.serial += 1; the voice: serial, midi, vel (1..127), released = 0, active = 1.
 *                        strike: the newest note's serial / midi / vel (a screen animates a strike when serial moves).
 *   note_off (VoiceCtl): released = 1.
 *   once a block:        knobs[0..3] (page 1, after the LFO), page2[0..2] (words 5..7: RELEASE, ATTACK, TUNING | PEDAL << 8), pedal (word 7 bit 8).
 *   ludwig_view_sync() (GUI): per voice: active (0 once the engine freed it), level (log2 of the voice's level, Q11,
 *                        0 = full scale; -32768 silent), age (blocks since the start), loudest (the voice with the
 *                        highest level, -1 none).
 *   ludwig_view_table(vi, out, n) (GUI): the wave table voice vi is playing now (its partials at its read age, layers,
 *                        TONE, STRETCH and phases), rebuilt on the GUI thread from the const data into the view's own
 *                        scratch (never the L1 lease or the audio thread's scratch); n points of one period (n = 32,
 *                        64, 128 or 256: every TL/n-th sample), int16 at the engine's table scale (a unit-norm
 *                        spectrum, scale 4096, peaks near +-8000). Returns 1, or 0 when the voice is idle.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef LUDWIG_VIEW_H
#define LUDWIG_VIEW_H
#include <stdint.h>

#define LUDWIG_VIEW_VOICES 6
typedef struct {
    uint32_t serial;            /* ludwig_view.serial at this voice's last start; 0 = never played */
    uint32_t age;               /* blocks since the start (sync) */
    int16_t level;              /* log2 level, Q11 (sync) */
    uint8_t midi, vel;          /* the key played (MIDI) and its velocity */
    uint8_t active, released, pad[2];
} ludwig_view_voice_t;

typedef struct {
    uint32_t serial;            /* counts note starts: the newest note has the highest serial */
    uint32_t strike_serial;     /* = serial of the newest strike */
    uint8_t strike_midi, strike_vel, pedal, pad;
    int16_t knobs[4];           /* page 1 as rendered (Q15, LFO included) */
    int16_t page2[3];           /* words 5, 6, 7 */
    int8_t loudest;             /* sync: the loudest active voice, -1 none */
    int8_t pad2;
    ludwig_view_voice_t v[LUDWIG_VIEW_VOICES];
} ludwig_view_t;

extern volatile ludwig_view_t ludwig_view;
void ludwig_view_sync(void);
int ludwig_view_table(int vi, int16_t *out, int n);
#endif
