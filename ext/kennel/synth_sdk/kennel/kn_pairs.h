/* Linked track pairs (op1-stereo, docs/stereo/stereo-pairs.md): tracks 1 + 2 and 3 + 4 can each be linked into one
 * stereo track, the odd track the left channel and the even track the right channel. Nothing in the tape format
 * changes: the pair is two mono track files, so stock R246 and older cores play it as two mono tracks.
 * kn_pair_link is the only state: bit p links tracks 2p (left) and 2p + 1 (right). 0 = stock behaviour.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef KN_PAIRS_H
#define KN_PAIRS_H
#include <stdint.h>

extern volatile uint8_t kn_pair_link;

/* the tracks of the linked pairs in link (bits 0..3) */
static inline uint8_t kn_pair_tracks(uint8_t link) { return (uint8_t)((link & 1 ? 3 : 0) | (link & 2 ? 12 : 0)); }
/* track t's partner while its pair is linked, else -1 */
static inline int kn_pair_partner(uint8_t link, int t) { return t >= 0 && t < 4 && (link >> (t >> 1) & 1) ? t ^ 1 : -1; }

/* The mix's per-track gains for linked pairs. g: R246's gains, L 0..3 and R 4..7 (volume x level x mute fade x pan).
 * A linked pair plays as one stereo track with the odd track's level, pan (as a balance) and mute: its left track goes
 * to L with the odd track's L gain, its right track to R with the odd track's R gain, and neither goes to the other
 * side. A zero gain adds exactly nothing in R246's saturating sum, so the sum over the four tracks is the pair's. */
static inline void kn_pair_gains(int16_t *o, const volatile int16_t *g, uint8_t link)
{
    for (int i = 0; i < 8; i++) o[i] = g[i];
    for (int p = 0; p < 2; p++)
        if (link >> p & 1) {
            const int a = 2 * p, b = a + 1;
            o[4 + b] = o[4 + a];
            o[4 + a] = 0;
            o[b] = 0;
        }
}

void kn_pair_load(void);                                     /* main loop: the current tape's link (boot, tape switch) */
int kn_pair_key(int code, int pressed, int tape_screen);     /* KeyHandler: after the tape features' key hooks */
void kn_pair_draw(void);                                     /* stock tape screen, after the features' draw hooks */
#endif
