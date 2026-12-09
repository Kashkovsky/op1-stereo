/* Strum's chords: which chord a key plays in a key and harmony, and how a guitarist would finger it.
 *
 * Harmony (green) says what the keys play. The scale harmonies (major, major 7, minor, minor 7, dorian, mixolydian,
 * harmonic minor, sus) take a key's pitch class, counted from the Key, as a degree of their scale and play that
 * degree's chord: its triad (root, third, fifth from the scale), its seventh chord (major 7, minor 7) or a sus chord
 * (sus: sus2 when the scale's second is a whole tone up, else sus4). A note outside the scale plays a major triad on
 * that note, the usual borrowed chord (bIII, bVI, bVII in major; bII anywhere). Power and blues ignore the scale:
 * every key plays its own root with a fifth (power) or a dominant 7th (blues).
 *
 * Voicings are standard guitar shapes in standard tuning (E2 A2 D3 G3 B3 E4). Neck (orange) picks where:
 *   auto   by the key's register, as before the redesign: open chords low (the open shape when the chord has one,
 *          else the lowest E- or A-shape barre), the E- or A-shape barre nearest the 7th fret around middle C, and
 *          a four-string D shape on the top strings above that
 *   open   the low rule whatever the octave
 *   III .. XII  the E- or A-shape (barre, or the open shape at fret 0) whose root fret is nearest the 3rd, 5th, 7th, 9th or 12th fret
 * A shape is six fret numbers relative to its root fret (STRUM_X = string not played).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifndef STRUM_CHORDS_H
#define STRUM_CHORDS_H
#include <stdint.h>

#define STRUM_X     (-99)
enum { STRUM_MAJ, STRUM_MIN, STRUM_DIM, STRUM_MAJ7, STRUM_MIN7, STRUM_DOM7, STRUM_M7B5, STRUM_SUS2, STRUM_SUS4,
       STRUM_POWER, STRUM_QUALITIES };
enum { STRUM_LOW, STRUM_MID, STRUM_HIGH };
enum { STRUM_H_MAJOR, STRUM_H_MAJOR7, STRUM_H_MINOR, STRUM_H_MINOR7, STRUM_H_DORIAN, STRUM_H_MIXO, STRUM_H_HARM,
       STRUM_H_SUS, STRUM_H_POWER, STRUM_H_BLUES, STRUM_HARMONIES };
#define STRUM_NECKS 7                                         /* auto, open, III, V, VII, IX, XII */

static const int8_t strum_tuning[6] = { 40, 45, 50, 55, 59, 64 };
static const int8_t strum_neck_fret[STRUM_NECKS] = { 0, 0, 3, 5, 7, 9, 12 };

/* each harmony's scale (steps from the Key) */
static const int8_t strum_scales[5][7] = {
    { 0, 2, 4, 5, 7, 9, 11 },                                 /* major */
    { 0, 2, 3, 5, 7, 8, 10 },                                 /* natural minor */
    { 0, 2, 3, 5, 7, 9, 10 },                                 /* dorian */
    { 0, 2, 4, 5, 7, 9, 10 },                                 /* mixolydian */
    { 0, 2, 3, 5, 7, 8, 11 },                                 /* harmonic minor */
};
static const int8_t strum_harmony_scale[STRUM_HARMONIES] = { 0, 0, 1, 1, 2, 3, 4, 0, -1, -1 };
static const uint8_t strum_harmony_sevenths[STRUM_HARMONIES] = { 0, 1, 0, 1, 0, 0, 0, 0, 0, 0 };

typedef struct { int8_t root; uint8_t quality; int8_t degree; } strum_chord_t;   /* root, degree: pitch classes
                                                                                      (degree from the Key) */

/* the chord a key plays: midi note, Key (pitch class), harmony */
static inline strum_chord_t strum_chord_of(int midi, int key, int harmony)
{
    int pc = ((midi - key) % 12 + 12) % 12;
    strum_chord_t c = { (int8_t)((key + pc) % 12), STRUM_MAJ, (int8_t)pc };
    if (harmony == STRUM_H_POWER) { c.quality = STRUM_POWER; return c; }
    if (harmony == STRUM_H_BLUES) { c.quality = STRUM_DOM7; return c; }
    const int8_t *sc = strum_scales[strum_harmony_scale[harmony]];
    for (int d = 0; d < 7; d++)
        if (sc[d] == pc) {
            int up = (sc[(d + 1) % 7] - pc + 12) % 12, third = (sc[(d + 2) % 7] - pc + 12) % 12;
            int fifth = (sc[(d + 4) % 7] - pc + 12) % 12, seventh = (sc[(d + 6) % 7] - pc + 12) % 12;
            if (harmony == STRUM_H_SUS) { c.quality = up == 2 ? STRUM_SUS2 : STRUM_SUS4; return c; }
            if (strum_harmony_sevenths[harmony])
                c.quality = third == 4 ? (seventh == 11 ? STRUM_MAJ7 : STRUM_DOM7)
                                       : (fifth == 6 ? STRUM_M7B5 : STRUM_MIN7);
            else
                c.quality = third == 3 ? (fifth == 6 ? STRUM_DIM : STRUM_MIN) : STRUM_MAJ;   /* the augmented III of
                                                                                                harmonic minor: major */
            return c;
        }
    return c;                                                     /* outside the scale: borrowed major */
}

typedef struct { int8_t fret[6]; } strum_shape_t;
#define X STRUM_X
/* movable shapes per quality: root on the low E string (E shape), on the A string (A shape), and four-string
 * shapes with the root on the D string (D shape) */
static const strum_shape_t strum_shape_e[STRUM_QUALITIES] = {
    { { 0, 2, 2, 1, 0, 0 } }, { { 0, 2, 2, 0, 0, 0 } }, { { 0, 1, 2, 0, X, X } }, { { 0, X, 1, 1, 0, X } },
    { { 0, 2, 0, 0, 0, 0 } }, { { 0, 2, 0, 1, 0, 0 } }, { { 0, 1, 0, 0, X, X } }, { { 0, 2, 4, 4, X, X } },
    { { 0, 2, 2, 2, 0, 0 } }, { { 0, 2, 2, X, X, X } } };
static const strum_shape_t strum_shape_a[STRUM_QUALITIES] = {
    { { X, 0, 2, 2, 2, 0 } }, { { X, 0, 2, 2, 1, 0 } }, { { X, 0, 1, 2, 1, X } }, { { X, 0, 2, 1, 2, 0 } },
    { { X, 0, 2, 0, 1, 0 } }, { { X, 0, 2, 0, 2, 0 } }, { { X, 0, 1, 0, 1, X } }, { { X, 0, 2, 2, 0, 0 } },
    { { X, 0, 2, 2, 3, 0 } }, { { X, 0, 2, 2, X, X } } };
static const strum_shape_t strum_shape_d[STRUM_QUALITIES] = {
    { { X, X, 0, 2, 3, 2 } }, { { X, X, 0, 2, 3, 1 } }, { { X, X, 0, 1, 3, 1 } }, { { X, X, 0, 2, 2, 2 } },
    { { X, X, 0, 2, 1, 1 } }, { { X, X, 0, 2, 1, 2 } }, { { X, X, 0, 1, 1, 1 } }, { { X, X, 0, 2, 3, 0 } },
    { { X, X, 0, 2, 3, 3 } }, { { X, X, 0, 2, 3, X } } };
/* open chords (absolute frets) by root pitch class and quality */
typedef struct { int8_t root, quality; strum_shape_t s; } strum_open_t;
static const strum_open_t strum_open[] = {
    { 0, STRUM_MAJ, { { X, 3, 2, 0, 1, 0 } } },  { 2, STRUM_MAJ, { { X, X, 0, 2, 3, 2 } } },   /* C, D */
    { 4, STRUM_MAJ, { { 0, 2, 2, 1, 0, 0 } } },  { 7, STRUM_MAJ, { { 3, 2, 0, 0, 0, 3 } } },   /* E, G */
    { 9, STRUM_MAJ, { { X, 0, 2, 2, 2, 0 } } },                                               /* A */
    { 2, STRUM_MIN, { { X, X, 0, 2, 3, 1 } } },  { 4, STRUM_MIN, { { 0, 2, 2, 0, 0, 0 } } },   /* Dm, Em */
    { 9, STRUM_MIN, { { X, 0, 2, 2, 1, 0 } } },                                               /* Am */
    { 0, STRUM_MAJ7, { { X, 3, 2, 0, 0, 0 } } }, { 2, STRUM_MAJ7, { { X, X, 0, 2, 2, 2 } } },  /* Cmaj7, Dmaj7 */
    { 7, STRUM_MAJ7, { { 3, 2, 0, 0, 0, 2 } } }, { 9, STRUM_MAJ7, { { X, 0, 2, 1, 2, 0 } } },  /* Gmaj7, Amaj7 */
    { 2, STRUM_MIN7, { { X, X, 0, 2, 1, 1 } } }, { 4, STRUM_MIN7, { { 0, 2, 0, 0, 0, 0 } } },  /* Dm7, Em7 */
    { 9, STRUM_MIN7, { { X, 0, 2, 0, 1, 0 } } },                                              /* Am7 */
    { 0, STRUM_DOM7, { { X, 3, 2, 3, 1, 0 } } }, { 2, STRUM_DOM7, { { X, X, 0, 2, 1, 2 } } },  /* C7, D7 */
    { 4, STRUM_DOM7, { { 0, 2, 0, 1, 0, 0 } } }, { 7, STRUM_DOM7, { { 3, 2, 0, 0, 0, 1 } } },  /* E7, G7 */
    { 9, STRUM_DOM7, { { X, 0, 2, 0, 2, 0 } } }, { 11, STRUM_DOM7, { { X, 2, 1, 2, 0, 2 } } }, /* A7, B7 */
    { 2, STRUM_SUS2, { { X, X, 0, 2, 3, 0 } } }, { 9, STRUM_SUS2, { { X, 0, 2, 2, 0, 0 } } },  /* Dsus2, Asus2 */
    { 2, STRUM_SUS4, { { X, X, 0, 2, 3, 3 } } }, { 4, STRUM_SUS4, { { 0, 2, 2, 2, 0, 0 } } },  /* Dsus4, Esus4 */
    { 9, STRUM_SUS4, { { X, 0, 2, 2, 3, 0 } } },                                              /* Asus4 */
    { 4, STRUM_POWER, { { 0, 2, 2, X, X, X } } }, { 9, STRUM_POWER, { { X, 0, 2, 2, X, X } } }, /* E5, A5 */
    { 2, STRUM_POWER, { { X, X, 0, 2, 3, X } } },                                             /* D5 */
};
#undef X

/* the shape moved to `fret` -> MIDI notes per string (-1: not played) */
static inline void strum_place(const strum_shape_t *s, int fret, int8_t *notes)
{
    for (int i = 0; i < 6; i++) notes[i] = (int8_t)(s->fret[i] == STRUM_X ? -1 : strum_tuning[i] + fret + s->fret[i]);
}

/* the fret that puts a shape's root (on string `rs`) on pitch class pc, at or above `from` */
static inline int strum_fret_for(int pc, int rs, int from)
{
    int f = ((pc - strum_tuning[rs]) % 12 + 12) % 12;
    while (f < from) f += 12;
    return f;
}

static inline int strum_dist(int a, int b) { return a > b ? a - b : b - a; }

/* MIDI notes per string (-1 = muted) for chord c: register reg (from the key's octave), neck step */
static inline void strum_voice_chord(strum_chord_t c, int reg, int neck, int8_t *notes)
{
    int q = c.quality;
    if (neck == 1) reg = STRUM_LOW;
    if (neck >= 2) {                                              /* the barre nearest a fret */
        int t = strum_neck_fret[neck], best = 99, bf = 0, ba = 0;
        for (int rs = 0; rs < 2; rs++)
            for (int f = strum_fret_for(c.root, rs, 0); f <= 16; f += 12)
                if (strum_dist(f, t) < best) { best = strum_dist(f, t); bf = f; ba = rs; }
        strum_place(ba ? &strum_shape_a[q] : &strum_shape_e[q], bf, notes);
        return;
    }
    if (reg == STRUM_LOW) {
        for (unsigned i = 0; i < sizeof strum_open / sizeof strum_open[0]; i++)
            if (strum_open[i].root == c.root && strum_open[i].quality == q) {
                strum_place(&strum_open[i].s, 0, notes);
                return;
            }
        int fe = strum_fret_for(c.root, 0, 1), fa = strum_fret_for(c.root, 1, 1);
        if (fe <= fa) strum_place(&strum_shape_e[q], fe, notes);
        else strum_place(&strum_shape_a[q], fa, notes);
    } else if (reg == STRUM_MID) {
        int fe = strum_fret_for(c.root, 0, 4), fa = strum_fret_for(c.root, 1, 4);   /* 4..15: nearest the 7th wins */
        if (strum_dist(fe, 7) <= strum_dist(fa, 7)) strum_place(&strum_shape_e[q], fe, notes);
        else strum_place(&strum_shape_a[q], fa, notes);
    } else {
        strum_place(&strum_shape_d[q], strum_fret_for(c.root, 2, 5), notes);   /* root fret 5..16 */
    }
}

#endif
