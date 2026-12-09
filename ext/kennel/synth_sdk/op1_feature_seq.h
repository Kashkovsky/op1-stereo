/*
 * kennel feature API, sequencer types (docs/feature-hooks.md "Sequencer types"): a feature that sets
 * op1_feature_t.seq adds a sequencer the OP-1 offers next to its stock ones (euclid, dots, oracle, peal).
 * The core (kennel/kn_seq.c) owns every R246 patch site and dispatches to the registered types:
 *   - name: the sequencer's name in the seq_types table of op1_factory.db and in saved sounds. The build writes the
 *     seq_types row (make_firmware.patch_db) whether the type is compiled in or shipped as a file. A name never
 *     changes meaning once released.
 *   - SeqIds::from_name (0x01A42A2E / 0x01A42BDC / 0x01A42CE0) maps the name to R246's type 3 (finger) and marks the
 *     type active for the current mode (synth / drum); SeqIds::name (0x01A422EC) gives the name back for type 3 while
 *     it is active, so the sound saves with it. A saved name with no registered type (its file missing or broken)
 *     runs as finger and keeps its name, so the sound does not halt the OP-1 and comes back when the file does.
 *   - PlayerManager::create_player case 3 (0x01A0D150) gets the active type's player(), finger's otherwise.
 *   - the screen replaces finger's in slot 0x2D while the type is the mode's sequencer; while it is shown, left /
 *     right (keyboard octave) are handled by the core and the encoders and other keys go to the type.
 *   - persistence is the type's own: its own SQLite table through R246's background saver (seq/seq_text.h
 *     sq_store_*), loaded on the first player() call. The table name, like the type name, never changes.
 * mode below: 0 synth, 1 drum. All callbacks except player() and midi_start may be 0.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifndef OP1_FEATURE_SEQ_H
#define OP1_FEATURE_SEQ_H
#include "op1_feature.h"

#define OP1_SEQ_NAME_MAX 15                      /* seq_types names, as R246's short strings */

/* A player object is a pointer to a vtable of {adj, fn} pairs (fn(self + adj, ...)), offsets as R246's ok_player
 * (vtable 0x01910E9C): +0x14 key_down(key 0..23) -> 1 = consumed, +0x1c key_up(key) (consumed keys only),
 * +0x24 reset, +0x2c tick (96 per beat, the current mode's player while the sequencer runs), +0x3c stop. */
typedef struct op1_seq_type {
    const char *name;                             /* seq_types / saved sound name, <= 15 chars, lowercase */
    const char *alias;                            /* an older name that also selects it, or 0 */
    void *(*player)(void);                        /* player object for create_player case 3 */
    const char *svg;                              /* screen file in content/display (shipped by the build) */
    const op1_screen_t *screen;                   /* drawn in slot 0x2D; 0 = finger's screen */
    /* on its screen: a key event other than left / right and the encoder pushes; 1 = consumed (press and release) */
    int (*key)(int mode, int code, int pressed, int shift);
    void (*press)(int mode, int knob, int shift);           /* encoder push, knob 0..3 blue..red */
    void (*turn)(int mode, int knob, int delta, int shift); /* encoder turn on its screen */
    int (*shift_wants)(int key);                  /* Shift + key 0..23 is a shortcut of this sequencer (Scale mode) */
    void (*midi_start)(void);                     /* MIDI START (FA): restart running parts at step 0 */
} op1_seq_type_t;

/* The pitch to store for a player's key_down key. R246 calls key_down from the keyboard (key = the key, the note then
 * gets the keyboard octave) and from its USB MIDI note-on (VoiceCtl 0x01A858D8..0x01A85C16: key = MIDI note - 0x35, and
 * an unconsumed key plays the MIDI note as it is, so no synth octave; drum pads get the drum octave either way). Pass
 * the mode's octave and OP1_SEQ_CALLER() taken in key_down itself (not in a function it calls). Header-only: no export.
 * Synth (2026-11-10): the octave is a live setting, as on the stock sequencers. A synth pitch is stored at octave 0
 * and op1_seq_note_on adds the current synth octave when it plays, so the arrows transpose what a sequencer plays and
 * its saved notes stay as written. A keyboard key stores key + 0x35; a MIDI note stores note - octave * 12, so it
 * sounds as played until the octave moves. Drums: the absolute pitch, as before (seq_note_on keeps the pad's pitch). */
#define OP1_SEQ_MIDI_CALLER(ret) ((uint32_t)(ret) >= 0x01A858D8u && (uint32_t)(ret) < 0x01A85C16u)
#ifdef OP1_HOST
#define OP1_SEQ_CALLER() 0u                       /* host tests: the keyboard */
#else
#define OP1_SEQ_CALLER() ((uint32_t)__builtin_return_address(0))
#endif
static inline int op1_seq_key_note(int mode, int key, int octave, uint32_t caller)
{
    if (mode) return key + 0x35 + octave * 12;
    return key + 0x35 - (OP1_SEQ_MIDI_CALLER(caller) ? octave * 12 : 0);
}

/* core services for sequencer types (exported to plugin files) */
/* VoiceCtl key_down as the stock sequencers; -> id. Synth: note is at octave 0, the current synth octave is added (a
 * stored pitch from op1_seq_key_note, or any pitch the type makes); the id releases the number that started. */
int op1_seq_note_on(int mode, int note, int key, int vel);
/* Already scale-quantized synth pitch: bypass only the Scale keyboard mapper.
 * Chord and subsequent stages still run. Pair the returned opaque ID with note_off. */
int op1_seq_note_on_quantized(int mode, int note, int key, int vel);
void op1_seq_note_off(int id);                                /* id from op1_seq_note_on */
void op1_seq_press_play(void);                   /* press PLAY once the current key event is done (start with REC) */
/* The type's pattern started (its step 0, the first beat of a bar) at the tick with this counter (the player tick's
 * argument, 0..47), or stopped (counter < 0). The Clock T2 page pulses on it (screens/soon.c); stock players are
 * followed without it. Player tick (sequencer thread). Cores from 2026-11-15. */
void op1_seq_playing(int mode, int counter);
/* This tick (the player tick's counter, 0..47) is pos ticks (96 a beat) after the type's bar 1 beat 1: a song or
 * pattern position, any length (the page keeps the bar: a wrap or a jump at a bar line is fine), or the type plays
 * nothing now (pos < 0). Call it on every tick for an exact beat and bar. A type that calls neither this nor
 * op1_seq_playing is followed from its first tick after SEQ comes on. Player tick (sequencer thread). Cores from
 * 2026-11-16. */
void op1_seq_position(int mode, int counter, int pos);

#endif
