/* Scale mode (scale.c): the interface its controls and tests use.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef SCALE_H
#define SCALE_H

/* 0 OFF, then major, minor, dorian, phrygian, lydian, mixolydian, locrian, harmonic minor, melodic minor (the first
 * SCALE_HEPTA - 1 types have seven notes), then pentatonic major, pentatonic minor, blues. New types go at the end:
 * the saved scale.type keeps its meaning. */
#define SCALE_TYPES 13
#define SCALE_HEPTA 10
/* note modes (scale.mode, saved; 0 = what scale mode did before modes) */
enum { SCALE_LETTER, SCALE_SNAP, SCALE_WHITE, SCALE_MUTE, SCALE_MODES };

int scale_map(int note, int root, int type);    /* the note a key plays: itself, a scale note, or -1 (silent) */
int scale_map_mode(int note, int root, int type, int mode);   /* scale_map in a mode */
void scale_set_mode(int mode);                  /* 0..SCALE_MODES-1, else LETTER */
int scale_mode(void);
void scale_next_mode(void);                     /* orange push: the next mode, saved and shown */
void scale_set(int root, int type);             /* root 0..11 (C = 0), type 0..SCALE_TYPES-1 */
int scale_root(void);
int scale_type(void);
int scale_turn(int knob, int delta);            /* white (2) / orange (3) encoder turn: 1 = changed */
void scale_draw(void *raster);                  /* the key overlay (synth T2 with Shift held) */

#endif
