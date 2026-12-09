/* PINBOARD's pin board: 8 sources (rows) x 8 destinations (columns), one pin colour a crossing, and the 64 curated
 * patterns the orange PATCH knob steps through, with their names. Shared by the voice code, the editor and the screen.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef PINBOARD_PINS_H
#define PINBOARD_PINS_H
#include <stdint.h>

/* rows: sources */
enum { PB_S_OSC3, PB_S_TRAP, PB_S_TILTX, PB_S_TILTY, PB_S_NOISE, PB_S_OSC2, PB_S_KEY, PB_S_RAND, PB_NSRC };
/* columns: destinations */
enum { PB_D_PITCH1, PB_D_PITCH2, PB_D_CUT, PB_D_RES, PB_D_SHAPE, PB_D_RING, PB_D_NOISE, PB_D_LEVEL, PB_NDST };
/* pin colours (2 bits), in the editor's order: white = full, green = gentle (attenuating), red = full, inverted */
enum { PB_P_OFF, PB_P_WHITE, PB_P_GREEN, PB_P_RED };
#define PB_PATTERNS 64

/* one pattern: 8 rows of 16 bits, column c's pin in bits 2c..2c+1 (row r = source r: the board as the sound's data
 * stores it, 16 bytes, little-endian rows) */
#define PIN(c, p) ((uint16_t)((p) << (2 * (c))))
#define W PB_P_WHITE
#define G PB_P_GREEN
#define R PB_P_RED
/* The 64 patterns PATCH steps through, in groups. Osc 2 into osc 2's own pitch is a dead crossing (no route), and a
 * full or gentle pin from the trapezoid into the level does nothing (the level is at its top already): none uses them. */
static const uint16_t PB_PATTERN[PB_PATTERNS][PB_NSRC] = {
    /* ---- pitch: vibratos, bends and drops ---- */
    /* 0 direct: no pins: the plain voice */
    { 0 },
    /* 1 vibrato: osc 3 gently on both pitches; tilt X on the cutoff, tilt Y on the response */
    { [PB_S_OSC3] = PIN(PB_D_PITCH1, G) | PIN(PB_D_PITCH2, G), [PB_S_TILTX] = PIN(PB_D_CUT, G),
      [PB_S_TILTY] = PIN(PB_D_RES, G) },
    /* 2 chorus: osc 3 and a random value a note gently on osc 2 only: osc 2 beats against osc 1 */
    { [PB_S_OSC3] = PIN(PB_D_PITCH2, G), [PB_S_TILTX] = PIN(PB_D_CUT, G), [PB_S_RAND] = PIN(PB_D_PITCH2, G) },
    /* 3 siren: osc 3 on both pitches, full; tilt X bends osc 1 */
    { [PB_S_OSC3] = PIN(PB_D_PITCH1, W) | PIN(PB_D_PITCH2, W), [PB_S_TILTX] = PIN(PB_D_PITCH1, G),
      [PB_S_TILTY] = PIN(PB_D_CUT, G) },
    /* 4 dive: the trapezoid against both pitches: an octave down at the top, back up as it decays */
    { [PB_S_TRAP] = PIN(PB_D_PITCH1, R) | PIN(PB_D_PITCH2, R), [PB_S_TILTY] = PIN(PB_D_CUT, G) },
    /* ---- level and shape ---- */
    /* 5 tremolo: osc 3 on the level, tilt Y on osc 1's pitch */
    { [PB_S_OSC3] = PIN(PB_D_LEVEL, W), [PB_S_TILTX] = PIN(PB_D_CUT, G), [PB_S_TILTY] = PIN(PB_D_PITCH1, G) },
    /* 6 pwm: osc 3 on the shape (osc 2's pulse narrows and widens); tilt X the cutoff */
    { [PB_S_OSC3] = PIN(PB_D_SHAPE, W), [PB_S_TILTX] = PIN(PB_D_CUT, G) },
    /* 7 gate: osc 3 on the level and the cutoff together: a rhythmic gate */
    { [PB_S_OSC3] = PIN(PB_D_LEVEL, W) | PIN(PB_D_CUT, W) },
    /* 8 bloom: the trapezoid on the shape and gently on the cutoff: brighter at the top */
    { [PB_S_TRAP] = PIN(PB_D_SHAPE, W) | PIN(PB_D_CUT, G), [PB_S_TILTY] = PIN(PB_D_RES, G) },
    /* 9 throb: osc 3 on the level and the ring; the trapezoid gently on the cutoff */
    { [PB_S_OSC3] = PIN(PB_D_LEVEL, W) | PIN(PB_D_RING, W), [PB_S_TRAP] = PIN(PB_D_CUT, G) },
    /* ---- filter: sweeps from each source ---- */
    /* 10 sweep: the trapezoid opens the filter; tilt X the cutoff, tilt Y the response */
    { [PB_S_TRAP] = PIN(PB_D_CUT, W), [PB_S_TILTX] = PIN(PB_D_CUT, G), [PB_S_TILTY] = PIN(PB_D_RES, G) },
    /* 11 wah: osc 3 on the cutoff, the trapezoid gently too; tilt Y the response */
    { [PB_S_OSC3] = PIN(PB_D_CUT, W), [PB_S_TRAP] = PIN(PB_D_CUT, G), [PB_S_TILTY] = PIN(PB_D_RES, G) },
    /* 12 acid: the trapezoid on the cutoff and gently on the response, the key gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_CUT, W) | PIN(PB_D_RES, G), [PB_S_KEY] = PIN(PB_D_CUT, G) },
    /* 13 reverse: the trapezoid closes the filter (it opens as the note decays); the key gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_CUT, R), [PB_S_TILTY] = PIN(PB_D_RES, G), [PB_S_KEY] = PIN(PB_D_CUT, G) },
    /* 14 res sweep: osc 3 on the response, the trapezoid gently on the cutoff */
    { [PB_S_OSC3] = PIN(PB_D_RES, W), [PB_S_TRAP] = PIN(PB_D_CUT, G) },
    /* 15 breathe: osc 3 gently on the cutoff and the response; tilt X the cutoff */
    { [PB_S_OSC3] = PIN(PB_D_CUT, G) | PIN(PB_D_RES, G), [PB_S_TILTX] = PIN(PB_D_CUT, G) },
    /* 16 whistle: the keyboard on the cutoff (full tracking with the built-in half), the trapezoid gently on the response */
    { [PB_S_TRAP] = PIN(PB_D_RES, G), [PB_S_TILTX] = PIN(PB_D_PITCH1, G), [PB_S_KEY] = PIN(PB_D_CUT, W) },
    /* ---- tilt: play the OP-1 by tilting it ---- */
    /* 17 tilt bend: tilt X bends both pitches up to an octave; tilt Y the cutoff */
    { [PB_S_TILTX] = PIN(PB_D_PITCH1, W) | PIN(PB_D_PITCH2, W), [PB_S_TILTY] = PIN(PB_D_CUT, G) },
    /* 18 tilt filter: tilt X the cutoff, tilt Y the response, both full */
    { [PB_S_TILTX] = PIN(PB_D_CUT, W), [PB_S_TILTY] = PIN(PB_D_RES, W) },
    /* 19 tilt wah: osc 3 on the cutoff, tilt Y on the response, tilt X gently on osc 2 */
    { [PB_S_OSC3] = PIN(PB_D_CUT, W), [PB_S_TILTX] = PIN(PB_D_PITCH2, G), [PB_S_TILTY] = PIN(PB_D_RES, W) },
    /* 20 tilt morph: tilt X on the shape, tilt Y on the cutoff */
    { [PB_S_TILTX] = PIN(PB_D_SHAPE, W), [PB_S_TILTY] = PIN(PB_D_CUT, W) },
    /* 21 tilt ring: tilt X on the ring, tilt Y on the noise level */
    { [PB_S_TILTX] = PIN(PB_D_RING, W), [PB_S_TILTY] = PIN(PB_D_NOISE, W) },
    /* 22 joystick: tilt X gently on both pitches and the shape, tilt Y on the cutoff and gently on the response */
    { [PB_S_TILTX] = PIN(PB_D_PITCH1, G) | PIN(PB_D_PITCH2, G) | PIN(PB_D_SHAPE, G),
      [PB_S_TILTY] = PIN(PB_D_CUT, W) | PIN(PB_D_RES, G) },
    /* ---- ring and FM ---- */
    /* 23 ring sweep: osc 3 on the ring level and the shape, the trapezoid gently on the cutoff */
    { [PB_S_OSC3] = PIN(PB_D_RING, W) | PIN(PB_D_SHAPE, G), [PB_S_TRAP] = PIN(PB_D_CUT, G),
      [PB_S_TILTX] = PIN(PB_D_RING, G) },
    /* 24 ring pluck: the trapezoid on the ring and gently on the cutoff; a random value a note gently on osc 2 */
    { [PB_S_TRAP] = PIN(PB_D_RING, W) | PIN(PB_D_CUT, G), [PB_S_RAND] = PIN(PB_D_PITCH2, G) },
    /* 25 bell: osc 2 into osc 1 gently, the trapezoid on the ring and against the shape */
    { [PB_S_TRAP] = PIN(PB_D_RING, W) | PIN(PB_D_SHAPE, R), [PB_S_TILTY] = PIN(PB_D_CUT, G),
      [PB_S_OSC2] = PIN(PB_D_PITCH1, G) },
    /* 26 growl: osc 2 into osc 1's pitch (audio FM), the trapezoid on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_CUT, W), [PB_S_TILTX] = PIN(PB_D_CUT, G), [PB_S_OSC2] = PIN(PB_D_PITCH1, W) },
    /* 27 snarl: osc 2 into osc 1's pitch and the cutoff, the trapezoid gently on the response */
    { [PB_S_TRAP] = PIN(PB_D_RES, G), [PB_S_OSC2] = PIN(PB_D_PITCH1, W) | PIN(PB_D_CUT, W) },
    /* 28 fm wide: osc 3 on both pitches in opposite directions (FM at a high OSC 3 RATE), the trapezoid gently on the cutoff */
    { [PB_S_OSC3] = PIN(PB_D_PITCH1, W) | PIN(PB_D_PITCH2, R), [PB_S_TRAP] = PIN(PB_D_CUT, G) },
    /* 29 cross: osc 3 on osc 2's pitch, osc 2 gently into osc 1, noise gently on osc 1 */
    { [PB_S_OSC3] = PIN(PB_D_PITCH2, W), [PB_S_TRAP] = PIN(PB_D_CUT, G), [PB_S_NOISE] = PIN(PB_D_PITCH1, G),
      [PB_S_OSC2] = PIN(PB_D_PITCH1, G) },
    /* ---- noise textures ---- */
    /* 30 wind: noise and osc 3 on the cutoff, osc 3 gently on the noise level, tilt X the noise level */
    { [PB_S_OSC3] = PIN(PB_D_CUT, W) | PIN(PB_D_NOISE, G), [PB_S_TILTX] = PIN(PB_D_NOISE, W),
      [PB_S_TILTY] = PIN(PB_D_RES, G), [PB_S_NOISE] = PIN(PB_D_CUT, G) },
    /* 31 surf: osc 3 on the noise level and gently on the cutoff, the noise on the cutoff: waves */
    { [PB_S_OSC3] = PIN(PB_D_NOISE, W) | PIN(PB_D_CUT, G), [PB_S_NOISE] = PIN(PB_D_CUT, W) },
    /* 32 breath: the trapezoid on the noise level and gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_NOISE, W) | PIN(PB_D_CUT, G), [PB_S_TILTY] = PIN(PB_D_RES, G) },
    /* 33 steam: the trapezoid on the noise level, the noise on the cutoff, the key gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_NOISE, W), [PB_S_NOISE] = PIN(PB_D_CUT, W), [PB_S_KEY] = PIN(PB_D_CUT, G) },
    /* 34 rain: a random noise level a note, the noise gently on the response */
    { [PB_S_NOISE] = PIN(PB_D_RES, G), [PB_S_RAND] = PIN(PB_D_NOISE, W) | PIN(PB_D_CUT, G) },
    /* 35 rasp: the noise gently on both pitches (rough), the trapezoid gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_CUT, G), [PB_S_NOISE] = PIN(PB_D_PITCH1, G) | PIN(PB_D_PITCH2, G) },
    /* 36 crackle: the noise against the level (grainy) and gently on the cutoff */
    { [PB_S_NOISE] = PIN(PB_D_LEVEL, R) | PIN(PB_D_CUT, G) },
    /* ---- random a note (sample and hold) ---- */
    /* 37 random: a random value a note on the cutoff and gently on osc 1; the trapezoid on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_CUT, W), [PB_S_RAND] = PIN(PB_D_CUT, W) | PIN(PB_D_PITCH1, G) },
    /* 38 scatter: a random value a note on osc 2's pitch (up to an octave) and gently on the cutoff */
    { [PB_S_RAND] = PIN(PB_D_PITCH2, W) | PIN(PB_D_CUT, G) },
    /* 39 dice: a random value a note on the response and the shape */
    { [PB_S_RAND] = PIN(PB_D_RES, W) | PIN(PB_D_SHAPE, W) },
    /* 40 accent: a random value a note gently on the level and the cutoff: uneven accents */
    { [PB_S_RAND] = PIN(PB_D_LEVEL, G) | PIN(PB_D_CUT, G) },
    /* 41 detuned: a random value a note gently on osc 2: each note detuned its own way; the key gently on the cutoff */
    { [PB_S_KEY] = PIN(PB_D_CUT, G), [PB_S_RAND] = PIN(PB_D_PITCH2, G) },
    /* 42 rand ring: a random value a note on the ring and gently on osc 2 */
    { [PB_S_RAND] = PIN(PB_D_RING, W) | PIN(PB_D_PITCH2, G) },
    /* 43 lottery: a random value a note on nearly everything */
    { [PB_S_RAND] = PIN(PB_D_PITCH1, G) | PIN(PB_D_CUT, W) | PIN(PB_D_SHAPE, W) | PIN(PB_D_RING, G) | PIN(PB_D_NOISE, G) },
    /* ---- drums and hits (short trapezoids) ---- */
    /* 44 zap: the trapezoid on osc 1's pitch and the cutoff (percussive pitch drops) */
    { [PB_S_TRAP] = PIN(PB_D_PITCH1, W) | PIN(PB_D_CUT, W), [PB_S_TILTX] = PIN(PB_D_PITCH2, G) },
    /* 45 kick: the trapezoid on both pitches: an octave drop at the hit */
    { [PB_S_TRAP] = PIN(PB_D_PITCH1, W) | PIN(PB_D_PITCH2, W) },
    /* 46 tom: the trapezoid on osc 1's pitch and the response, the key gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_PITCH1, W) | PIN(PB_D_RES, W), [PB_S_KEY] = PIN(PB_D_CUT, G) },
    /* 47 snare: the trapezoid on the noise level and the cutoff, gently on osc 1 */
    { [PB_S_TRAP] = PIN(PB_D_NOISE, W) | PIN(PB_D_PITCH1, G) | PIN(PB_D_CUT, W) },
    /* 48 hat: the trapezoid on the noise level, the noise on the ring, the key on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_NOISE, W), [PB_S_NOISE] = PIN(PB_D_RING, W), [PB_S_KEY] = PIN(PB_D_CUT, W) },
    /* 49 clap: the noise against the level, the trapezoid on the noise level and gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_NOISE, W) | PIN(PB_D_CUT, G), [PB_S_NOISE] = PIN(PB_D_LEVEL, R) },
    /* 50 cowbell: the trapezoid on the ring and the cutoff, osc 2 gently into osc 1 */
    { [PB_S_TRAP] = PIN(PB_D_RING, W) | PIN(PB_D_CUT, W), [PB_S_OSC2] = PIN(PB_D_PITCH1, G) },
    /* 51 laser: the trapezoid up on osc 1 and down on osc 2, gently on the response */
    { [PB_S_TRAP] = PIN(PB_D_PITCH1, W) | PIN(PB_D_PITCH2, R) | PIN(PB_D_RES, G) },
    /* ---- subtle: gentle pins only ---- */
    /* 52 drift: random a note gently on both pitches, osc 3 gently on the cutoff and the shape */
    { [PB_S_OSC3] = PIN(PB_D_CUT, G) | PIN(PB_D_SHAPE, G), [PB_S_RAND] = PIN(PB_D_PITCH1, G) | PIN(PB_D_PITCH2, G) },
    /* 53 air: osc 3 gently on the cutoff, random gently on osc 2, tilt Y gently on the noise level */
    { [PB_S_OSC3] = PIN(PB_D_CUT, G), [PB_S_TILTY] = PIN(PB_D_NOISE, G), [PB_S_RAND] = PIN(PB_D_PITCH2, G) },
    /* 54 glow: the trapezoid gently on the cutoff and the shape, the key gently on the cutoff */
    { [PB_S_TRAP] = PIN(PB_D_CUT, G) | PIN(PB_D_SHAPE, G), [PB_S_KEY] = PIN(PB_D_CUT, G) },
    /* 55 shimmer: osc 3 gently on the ring and osc 2, tilt X gently on the shape */
    { [PB_S_OSC3] = PIN(PB_D_RING, G) | PIN(PB_D_PITCH2, G), [PB_S_TILTX] = PIN(PB_D_SHAPE, G) },
    /* 56 haze: the noise gently on the cutoff and osc 2, osc 3 gently on the noise level */
    { [PB_S_OSC3] = PIN(PB_D_NOISE, G), [PB_S_NOISE] = PIN(PB_D_CUT, G) | PIN(PB_D_PITCH2, G) },
    /* ---- chaos: cross-modulation ---- */
    /* 57 tangle: osc 3 on osc 2, osc 2 into osc 1, noise gently on the response, random on the shape */
    { [PB_S_OSC3] = PIN(PB_D_PITCH2, W), [PB_S_NOISE] = PIN(PB_D_RES, G), [PB_S_OSC2] = PIN(PB_D_PITCH1, W),
      [PB_S_RAND] = PIN(PB_D_SHAPE, W) },
    /* 58 storm: noise gently on osc 1 and on the cutoff, osc 3 on the response, tilt X on the noise level */
    { [PB_S_OSC3] = PIN(PB_D_RES, W), [PB_S_TILTX] = PIN(PB_D_NOISE, W),
      [PB_S_NOISE] = PIN(PB_D_PITCH1, G) | PIN(PB_D_CUT, W) },
    /* 59 machine: osc 3 on the shape and gently on the level, osc 2 on the ring, the trapezoid on the cutoff, the key gently on the response */
    { [PB_S_OSC3] = PIN(PB_D_SHAPE, W) | PIN(PB_D_LEVEL, G), [PB_S_TRAP] = PIN(PB_D_CUT, W),
      [PB_S_OSC2] = PIN(PB_D_RING, W), [PB_S_KEY] = PIN(PB_D_RES, G) },
    /* 60 swarm: noise on osc 2, osc 3 gently on osc 1, random on the cutoff, osc 2 gently on the shape */
    { [PB_S_OSC3] = PIN(PB_D_PITCH1, G), [PB_S_NOISE] = PIN(PB_D_PITCH2, W), [PB_S_OSC2] = PIN(PB_D_SHAPE, G),
      [PB_S_RAND] = PIN(PB_D_CUT, W) },
    /* 61 glitch: random on osc 1, osc 2 on the response, osc 3 on the noise level, tilt Y against the level */
    { [PB_S_OSC3] = PIN(PB_D_NOISE, W), [PB_S_TILTY] = PIN(PB_D_LEVEL, R), [PB_S_OSC2] = PIN(PB_D_RES, W),
      [PB_S_RAND] = PIN(PB_D_PITCH1, W) },
    /* 62 meltdown: everything, some of it inverted */
    { [PB_S_OSC3] = PIN(PB_D_CUT, R), [PB_S_TRAP] = PIN(PB_D_PITCH1, R), [PB_S_TILTX] = PIN(PB_D_RES, W),
      [PB_S_NOISE] = PIN(PB_D_SHAPE, W), [PB_S_OSC2] = PIN(PB_D_RING, W), [PB_S_KEY] = PIN(PB_D_NOISE, G),
      [PB_S_RAND] = PIN(PB_D_PITCH2, W) },
    /* 63 chaos: everything at once */
    { [PB_S_OSC3] = PIN(PB_D_PITCH1, W) | PIN(PB_D_LEVEL, G), [PB_S_TRAP] = PIN(PB_D_RES, W),
      [PB_S_TILTX] = PIN(PB_D_RING, W), [PB_S_TILTY] = PIN(PB_D_SHAPE, W), [PB_S_NOISE] = PIN(PB_D_CUT, W),
      [PB_S_OSC2] = PIN(PB_D_PITCH1, W), [PB_S_RAND] = PIN(PB_D_PITCH2, W) },
};
#undef W
#undef G
#undef R
#undef PIN

/* the patterns' names as the screen shows them (the stroke font: capitals, digits, space) */
static const char *const PB_PATTERN_NAME[PB_PATTERNS] = {
    "DIRECT", "VIBRATO", "CHORUS", "SIREN", "DIVE", "TREMOLO", "PWM", "GATE", "BLOOM", "THROB", "SWEEP", "WAH",
    "ACID", "REVERSE", "RES SWEEP", "BREATHE", "WHISTLE", "TILT BEND", "TILT FILTER", "TILT WAH", "TILT MORPH",
    "TILT RING", "JOYSTICK", "RING SWEEP", "RING PLUCK", "BELL", "GROWL", "SNARL", "FM WIDE", "CROSS", "WIND", "SURF",
    "BREATH", "STEAM", "RAIN", "RASP", "CRACKLE", "RANDOM", "SCATTER", "DICE", "ACCENT", "DETUNED", "RAND RING",
    "LOTTERY", "ZAP", "KICK", "TOM", "SNARE", "HAT", "CLAP", "COWBELL", "LASER", "DRIFT", "AIR", "GLOW", "SHIMMER",
    "HAZE", "TANGLE", "STORM", "MACHINE", "SWARM", "GLITCH", "MELTDOWN", "CHAOS",
};

static inline int pb_pin(const uint16_t *rows, int src, int dst) { return (rows[src] >> (2 * dst)) & 3; }
#endif
