/* Strum's patterns: what the right hand does, on a 16th-note grid locked to the tempo.
 *
 * Each pattern is a list of hits (step, stroke, level) over `steps` 16ths (12: a bar of 3/4 or 6/8, 16: 4/4, 32: two
 * bars); it loops while a key is held. Strokes, on the strings the voicing plays (3 to 6 of them):
 *   DOWN    every string, low to high
 *   UP      the top four strings, high to low
 *   TOPD    the top four strings, low to high (a brush: the waltz's and boom-chick's "chick")
 *   BASS    the lowest string (the thumb on the root)
 *   ALT     the next string up from the bass (alternating bass)
 *   LOW2    the third string from the bass (a bass-string melody)
 *   PICK n  the n-th string from the top (0 = highest; the fingers i m a are PICK2 PICK1 PICK0)
 *   PINCH   the bass and the top string together
 *   TOP3    the top three strings together (fingers plucking a chord)
 *   RASG    a rasgueado: four quick down strokes inside one 16th (a quarter of it apart, at most 40 ms), louder
 *           to the last
 *   ROLL+k  the k-th note (k 0..15) of a roll up and down the voicing from the bass: with six strings 0 1 2 3 4 5 4 3
 *           2 1 0 ..., with four 0 1 2 3 2 1 0 ...; a run of ROLL+0, +1, +2 ... never repeats or skips a string
 * Level: 0..3, from a ghost stroke to an accent. Pattern 0 strums once per key and lets it ring; rake does the same,
 * three times slower across the strings. `mute` is the palm mute: the Q15 level a string keeps per call (0 rings
 * freely; 31000 is a tight chug); `spread` scales the time between strings (16 = Spread as set).
 * Order: strums, then bass and strum, then picking; every name fits the white panel's tab (10 letters, the stroke
 * font's: A-Z, 0-9, / and space).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifndef STRUM_PATTERNS_H
#define STRUM_PATTERNS_H
#include <stdint.h>

enum { ST_DOWN, ST_UP, ST_TOPD, ST_BASS, ST_ALT, ST_PICK0, ST_PICK1, ST_PICK2, ST_PICK3, ST_PINCH, ST_LOW2, ST_TOP3,
       ST_RASG, ST_ROLL, ST_STROKES = ST_ROLL + 16 };
typedef struct { uint8_t step, stroke, level; } strum_hit_t;
typedef struct { uint8_t steps, n, spread; uint16_t mute; const strum_hit_t *hits; } strum_pattern_t;

/* ---- strums ---- */
static const strum_hit_t strum_p_once[] = { { 0, ST_DOWN, 3 } };
static const strum_hit_t strum_p_quarters[] = { { 0, ST_DOWN, 3 }, { 4, ST_DOWN, 1 }, { 8, ST_DOWN, 2 }, { 12, ST_DOWN, 1 } };
static const strum_hit_t strum_p_eighths[] = {
    { 0, ST_DOWN, 3 }, { 2, ST_UP, 1 }, { 4, ST_DOWN, 2 }, { 6, ST_UP, 1 },
    { 8, ST_DOWN, 2 }, { 10, ST_UP, 1 }, { 12, ST_DOWN, 2 }, { 14, ST_UP, 1 } };
static const strum_hit_t strum_p_folk[] = {                   /* D . D U . U D U */
    { 0, ST_DOWN, 3 }, { 4, ST_DOWN, 2 }, { 6, ST_UP, 1 }, { 10, ST_UP, 1 }, { 12, ST_DOWN, 2 }, { 14, ST_UP, 1 } };
static const strum_hit_t strum_p_pop[] = {                    /* eighths, the backbeat accented, 16th pickups */
    { 0, ST_DOWN, 2 }, { 2, ST_UP, 1 }, { 4, ST_DOWN, 3 }, { 6, ST_UP, 1 }, { 7, ST_DOWN, 0 },
    { 8, ST_DOWN, 2 }, { 10, ST_UP, 1 }, { 12, ST_DOWN, 3 }, { 14, ST_UP, 1 }, { 15, ST_UP, 0 } };
static const strum_hit_t strum_p_ballad[] = {                 /* two bars, half time */
    { 0, ST_DOWN, 3 }, { 6, ST_UP, 0 }, { 8, ST_DOWN, 1 }, { 12, ST_UP, 1 },
    { 16, ST_DOWN, 2 }, { 22, ST_UP, 0 }, { 24, ST_DOWN, 1 }, { 28, ST_UP, 1 }, { 30, ST_UP, 0 } };
static const strum_hit_t strum_p_chug[] = {                   /* muted down eighths, the beats harder */
    { 0, ST_DOWN, 3 }, { 2, ST_DOWN, 1 }, { 4, ST_DOWN, 2 }, { 6, ST_DOWN, 1 },
    { 8, ST_DOWN, 2 }, { 10, ST_DOWN, 1 }, { 12, ST_DOWN, 2 }, { 14, ST_DOWN, 1 } };
static const strum_hit_t strum_p_skank[] = {                  /* short off-beat ups */
    { 2, ST_UP, 3 }, { 6, ST_UP, 2 }, { 10, ST_UP, 3 }, { 14, ST_UP, 2 } };
static const strum_hit_t strum_p_funk[] = {                   /* every 16th, down and up, ghosts between accents */
    { 0, ST_DOWN, 3 }, { 1, ST_UP, 0 }, { 2, ST_DOWN, 0 }, { 3, ST_UP, 2 }, { 4, ST_DOWN, 1 }, { 5, ST_UP, 0 },
    { 6, ST_DOWN, 2 }, { 7, ST_UP, 0 }, { 8, ST_DOWN, 3 }, { 9, ST_UP, 0 }, { 10, ST_DOWN, 0 }, { 11, ST_UP, 2 },
    { 12, ST_DOWN, 1 }, { 13, ST_UP, 1 }, { 14, ST_DOWN, 2 }, { 15, ST_UP, 0 } };
static const strum_hit_t strum_p_rasg[] = {                   /* flamenco rumba: a rasgueado on 1 and 3, D U between */
    { 0, ST_RASG, 3 }, { 4, ST_DOWN, 1 }, { 6, ST_UP, 1 }, { 8, ST_RASG, 2 }, { 10, ST_UP, 1 }, { 12, ST_DOWN, 2 },
    { 14, ST_UP, 1 } };

/* ---- bass and strum ---- */
static const strum_hit_t strum_p_waltz[] = {                  /* 3/4: bass, brush, brush */
    { 0, ST_BASS, 3 }, { 4, ST_TOPD, 1 }, { 8, ST_TOPD, 1 } };
static const strum_hit_t strum_p_boom[] = {                   /* country two-step: root, chick, alternate bass, chick */
    { 0, ST_BASS, 3 }, { 4, ST_TOPD, 1 }, { 8, ST_ALT, 2 }, { 12, ST_TOPD, 1 } };
static const strum_hit_t strum_p_bass_strum[] = {             /* folk: bass, down-up, alternate bass, down-up */
    { 0, ST_BASS, 3 }, { 4, ST_TOPD, 2 }, { 6, ST_UP, 1 }, { 8, ST_ALT, 3 }, { 12, ST_TOPD, 2 }, { 14, ST_UP, 1 } };
static const strum_hit_t strum_p_carter[] = {                 /* Carter scratch, two bars: the thumb plays a line on the
                                                                 bass strings on every beat, brush down and up between */
    { 0, ST_BASS, 3 }, { 2, ST_TOPD, 1 }, { 3, ST_UP, 0 }, { 4, ST_ALT, 2 }, { 6, ST_TOPD, 1 }, { 7, ST_UP, 0 },
    { 8, ST_LOW2, 2 }, { 10, ST_TOPD, 1 }, { 11, ST_UP, 0 }, { 12, ST_ALT, 2 }, { 14, ST_TOPD, 1 }, { 15, ST_UP, 0 },
    { 16, ST_BASS, 3 }, { 18, ST_TOPD, 1 }, { 19, ST_UP, 0 }, { 20, ST_LOW2, 2 }, { 22, ST_TOPD, 1 }, { 23, ST_UP, 0 },
    { 24, ST_ALT, 2 }, { 26, ST_TOPD, 1 }, { 27, ST_UP, 0 }, { 28, ST_LOW2, 2 }, { 30, ST_TOPD, 1 }, { 31, ST_UP, 0 } };
static const strum_hit_t strum_p_bossa[] = {                  /* the thumb on every beat, root and fifth (two bars of
                                                                 2/4), the fingers on the bossa clave x..x..x...x..x.. */
    { 0, ST_BASS, 2 }, { 0, ST_TOP3, 1 }, { 3, ST_TOP3, 2 }, { 4, ST_ALT, 1 }, { 6, ST_TOP3, 1 },
    { 8, ST_BASS, 2 }, { 10, ST_TOP3, 2 }, { 12, ST_ALT, 1 }, { 13, ST_TOP3, 1 } };

/* ---- picking ---- */
static const strum_hit_t strum_p_travis[] = {                 /* thumb on the beats, fingers between */
    { 0, ST_PINCH, 3 }, { 2, ST_PICK2, 1 }, { 4, ST_ALT, 2 }, { 6, ST_PICK1, 1 },
    { 8, ST_BASS, 2 }, { 10, ST_PICK2, 1 }, { 12, ST_ALT, 2 }, { 14, ST_PICK0, 2 } };
static const strum_hit_t strum_p_travis2[] = {                /* a steady thumb; two fingers pinch on the and of 2 */
    { 0, ST_BASS, 3 }, { 2, ST_PICK1, 1 }, { 4, ST_ALT, 2 }, { 6, ST_PICK2, 2 }, { 6, ST_PICK0, 2 },
    { 8, ST_BASS, 2 }, { 10, ST_PICK1, 1 }, { 12, ST_ALT, 2 }, { 14, ST_PICK0, 1 } };
static const strum_hit_t strum_p_pima[] = {                   /* p i m a in eighths, the thumb alternating */
    { 0, ST_BASS, 3 }, { 2, ST_PICK2, 1 }, { 4, ST_PICK1, 1 }, { 6, ST_PICK0, 2 },
    { 8, ST_ALT, 2 }, { 10, ST_PICK2, 1 }, { 12, ST_PICK1, 1 }, { 14, ST_PICK0, 2 } };
static const strum_hit_t strum_p_pimami[] = {                 /* 3/4: p i m a m i in eighths */
    { 0, ST_BASS, 3 }, { 2, ST_PICK2, 1 }, { 4, ST_PICK1, 1 }, { 6, ST_PICK0, 2 }, { 8, ST_PICK1, 1 }, { 10, ST_PICK2, 1 } };
static const strum_hit_t strum_p_roll68[] = {                 /* 6/8: p i m a m i in 16ths, the bass on 1 and 4 */
    { 0, ST_BASS, 3 }, { 1, ST_PICK2, 1 }, { 2, ST_PICK1, 1 }, { 3, ST_PICK0, 2 }, { 4, ST_PICK1, 1 }, { 5, ST_PICK2, 1 },
    { 6, ST_ALT, 2 }, { 7, ST_PICK2, 1 }, { 8, ST_PICK1, 1 }, { 9, ST_PICK0, 2 }, { 10, ST_PICK1, 1 }, { 11, ST_PICK2, 1 } };
static const strum_hit_t strum_p_arp[] = {                    /* bass, then up and back down the top strings */
    { 0, ST_BASS, 3 }, { 2, ST_PICK3, 1 }, { 4, ST_PICK2, 1 }, { 6, ST_PICK1, 1 },
    { 8, ST_PICK0, 2 }, { 10, ST_PICK1, 1 }, { 12, ST_PICK2, 1 }, { 14, ST_PICK3, 1 } };
static const strum_hit_t strum_p_sweep[] = {                  /* eighths up and down every string of the chord */
    { 0, ST_ROLL + 0, 3 }, { 2, ST_ROLL + 1, 1 }, { 4, ST_ROLL + 2, 1 }, { 6, ST_ROLL + 3, 1 },
    { 8, ST_ROLL + 4, 2 }, { 10, ST_ROLL + 5, 1 }, { 12, ST_ROLL + 6, 1 }, { 14, ST_ROLL + 7, 1 } };
static const strum_hit_t strum_p_slow[] = {                   /* two bars of a slow ballad, quarters and a few eighths */
    { 0, ST_BASS, 3 }, { 4, ST_PICK2, 1 }, { 8, ST_PICK1, 1 }, { 10, ST_PICK0, 2 }, { 12, ST_PICK1, 1 },
    { 16, ST_ALT, 2 }, { 20, ST_PICK2, 1 }, { 24, ST_PICK0, 2 }, { 26, ST_PICK1, 1 }, { 28, ST_PICK2, 1 } };
static const strum_hit_t strum_p_indie[] = {                  /* 16ths: thumb and fingers, the top string between */
    { 0, ST_BASS, 3 }, { 1, ST_PICK0, 1 }, { 2, ST_PICK1, 1 }, { 3, ST_PICK0, 1 },
    { 4, ST_PICK2, 2 }, { 5, ST_PICK0, 1 }, { 6, ST_PICK1, 1 }, { 7, ST_PICK0, 1 },
    { 8, ST_ALT, 3 }, { 9, ST_PICK0, 1 }, { 10, ST_PICK1, 1 }, { 11, ST_PICK0, 1 },
    { 12, ST_PICK2, 2 }, { 13, ST_PICK0, 1 }, { 14, ST_PICK1, 1 }, { 15, ST_PICK0, 0 } };
static const strum_hit_t strum_p_cross[] = {                  /* bluegrass crosspicking: three strings in 3 + 3 + 2 */
    { 0, ST_BASS, 2 }, { 1, ST_PICK1, 1 }, { 2, ST_PICK0, 1 }, { 3, ST_PICK2, 2 }, { 4, ST_PICK1, 1 }, { 5, ST_PICK0, 1 },
    { 6, ST_PICK2, 2 }, { 7, ST_PICK0, 1 },
    { 8, ST_ALT, 2 }, { 9, ST_PICK1, 1 }, { 10, ST_PICK0, 1 }, { 11, ST_PICK2, 2 }, { 12, ST_PICK1, 1 }, { 13, ST_PICK0, 1 },
    { 14, ST_PICK2, 2 }, { 15, ST_PICK0, 1 } };
static const strum_hit_t strum_p_harp[] = {                   /* 16ths rolling up and down every string, ringing */
    { 0, ST_ROLL + 0, 3 }, { 1, ST_ROLL + 1, 1 }, { 2, ST_ROLL + 2, 1 }, { 3, ST_ROLL + 3, 1 },
    { 4, ST_ROLL + 4, 2 }, { 5, ST_ROLL + 5, 1 }, { 6, ST_ROLL + 6, 1 }, { 7, ST_ROLL + 7, 1 },
    { 8, ST_ROLL + 8, 2 }, { 9, ST_ROLL + 9, 1 }, { 10, ST_ROLL + 10, 1 }, { 11, ST_ROLL + 11, 1 },
    { 12, ST_ROLL + 12, 2 }, { 13, ST_ROLL + 13, 1 }, { 14, ST_ROLL + 14, 1 }, { 15, ST_ROLL + 15, 1 } };

#define STRUM_N(a) (uint8_t)(sizeof a / sizeof a[0])
#define STRUM_PATTERNS 28
static const strum_pattern_t strum_patterns[STRUM_PATTERNS] = {
    { 0, STRUM_N(strum_p_once), 16, 0, strum_p_once },
    { 0, STRUM_N(strum_p_once), 48, 0, strum_p_once },            /* rake */
    { 16, STRUM_N(strum_p_quarters), 16, 0, strum_p_quarters },
    { 16, STRUM_N(strum_p_eighths), 16, 0, strum_p_eighths },
    { 16, STRUM_N(strum_p_folk), 16, 0, strum_p_folk },
    { 16, STRUM_N(strum_p_pop), 16, 0, strum_p_pop },
    { 32, STRUM_N(strum_p_ballad), 16, 0, strum_p_ballad },
    { 16, STRUM_N(strum_p_chug), 12, 31000, strum_p_chug },       /* muted 8ths */
    { 16, STRUM_N(strum_p_folk), 16, 31800, strum_p_folk },       /* muted folk */
    { 16, STRUM_N(strum_p_skank), 10, 30200, strum_p_skank },
    { 16, STRUM_N(strum_p_funk), 8, 32000, strum_p_funk },
    { 16, STRUM_N(strum_p_rasg), 12, 0, strum_p_rasg },
    { 12, STRUM_N(strum_p_waltz), 16, 0, strum_p_waltz },
    { 16, STRUM_N(strum_p_boom), 12, 31900, strum_p_boom },
    { 16, STRUM_N(strum_p_bass_strum), 16, 0, strum_p_bass_strum },
    { 32, STRUM_N(strum_p_carter), 12, 0, strum_p_carter },
    { 16, STRUM_N(strum_p_bossa), 16, 0, strum_p_bossa },
    { 16, STRUM_N(strum_p_travis), 16, 0, strum_p_travis },
    { 16, STRUM_N(strum_p_travis2), 16, 0, strum_p_travis2 },
    { 16, STRUM_N(strum_p_pima), 16, 0, strum_p_pima },
    { 12, STRUM_N(strum_p_pimami), 16, 0, strum_p_pimami },
    { 12, STRUM_N(strum_p_roll68), 16, 0, strum_p_roll68 },
    { 16, STRUM_N(strum_p_arp), 16, 0, strum_p_arp },
    { 16, STRUM_N(strum_p_sweep), 16, 0, strum_p_sweep },
    { 32, STRUM_N(strum_p_slow), 16, 0, strum_p_slow },
    { 16, STRUM_N(strum_p_indie), 16, 0, strum_p_indie },
    { 16, STRUM_N(strum_p_cross), 16, 0, strum_p_cross },
    { 16, STRUM_N(strum_p_harp), 16, 0, strum_p_harp },
};
#undef STRUM_N

/* the names on the screen, in the stroke font's letters */
static const char *const strum_pattern_names[STRUM_PATTERNS] = {
    "ONCE", "RAKE", "QUARTERS", "EIGHTHS", "FOLK", "POP", "BALLAD", "MUTED 8THS", "MUTED FOLK", "SKANK", "FUNK 16THS",
    "RASGUEADO", "WALTZ", "BOOM CHICK", "BASS STRUM", "CARTER", "BOSSA NOVA", "TRAVIS", "TRAVIS 2", "PIMA", "PIMAMI",
    "6/8 ROLL", "ARPEGGIO", "SWEEP 8THS", "SLOW PICK", "INDIE 16TH", "CROSSPICK", "HARP" };

#endif
