/* ludwig_types.h: the layout of LUDWIG's const data (ludwig_data.h, written by gen/gen_data.py).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef LUDWIG_TYPES_H
#define LUDWIG_TYPES_H
#include <stdint.h>

#define LD_NSK 30                 /* sampled keys, A0 .. C8 every 3 semitones */
#define LD_NL 6                   /* kept velocity layers (Salamander's 1, 4, 7, 10, 13, 16) */
#define LD_NKF 44                 /* keyframes over the note's first 3.05 s */
#define LD_KMAX 128               /* partials per key at most */

typedef struct {                  /* one sampled key x kept layer */
    const uint8_t *code;          /* [LD_NKF][N] magnitude codes: 32767 x 2^(-code/16), unit norm x S_T; 255 silent */
    const int16_t *lev;           /* [LD_NKF] log2 of the level (Q11), the zone gain in */
    int16_t slope;                /* log2 Q11 per 64 blocks of keyframe time after the last keyframe (< 0) */
    int16_t sgain;                /* log2 of the splice's gain (the zone gain), Q11 */
    uint16_t sn;                  /* splice samples at 44.1 kHz */
    uint16_t pad;
    uint32_t soff;                /* the splice's byte offset in ld_splice (BFPD8: 18 bytes per 16 samples) */
    const uint8_t *ph;            /* [N] each partial's phase in the excerpt at the crossfade's centre (k / 256 of a turn,
                                   * the DC blocker's phase taken off; gen/model.py fit_phases) */
} ld_set_t;
/* per played MIDI key x kept layer (ludwig_data.h ld_pk_*): the phase-matched splice's correlation with the synth
 * (Q15) and the synth's pull to the splice's level (log2, Q11), from the float model (gen/model.py splice_phased) */

typedef struct {                  /* one sampled key */
    uint8_t N;                    /* partials */
    uint8_t lgTL;                 /* its own table length, log2 (the played key's decides the voice's) */
    int16_t piv;                  /* TONE's pivot: log2 of the energy-centroid partial number, Q8 */
    int32_t lgf;                  /* log2 of its pitch as an 88.2 kHz phase increment (2^32 a cycle), Q16 */
    int32_t tq;                   /* TONE's level compensation factor (ludwig.c ld_tone_comp) */
    int32_t xc;                   /* its crossfade's centre (88.2 kHz samples of its own note): where ph holds */
    const int32_t *h;             /* [N] partial ratios f_k / f0, Q16 */
    ld_set_t set[LD_NL];
} ld_skey_t;
#endif
