/* PLATE's words (plate.c, plate_screen.c). Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware
 * permission (see LICENSE and NOTICE).
 * Page 1 is the same four knobs in both modes: blue decay, green tone, white pre-delay, orange mix (words 0..3).
 * Word 7 bit 7 (the white push, op1_fx_push_bit) is the new plate: a fresh pick gets it from page2_defaults (128), and
 * a sound saved before the new plate existed has 0 there, so it loads in CLASSIC and sounds as it did.
 * The new plate's shift layer (op1_fx_shift, fine): Shift + blue the size (word 5), Shift + green the modulation
 * (word 6); 0, a word never set, reads as the default (a fresh pick has the defaults in page2_defaults). */
#ifndef PLATE_H
#define PLATE_H
#include <stdint.h>
#include "newplate_dsp.h"
#define PLATE_NEW_BIT 0x80
static inline int plate_is_classic(const int16_t *w) { return !(w[7] & PLATE_NEW_BIT); }
static inline int16_t plate_size_word(const int16_t *w) { return w[5] > 0 ? w[5] : NP_DEFAULT_SIZE; }
static inline int16_t plate_mod_word(const int16_t *w) { return w[6] > 0 ? w[6] : NP_DEFAULT_MOD; }
/* PLATE's words -> the new plate's (newplate_dsp.h): decay 0.3..20 s and tone over their whole range, the pre-delay
 * squared (0..200 ms, 22 ms at the default 33, as CLASSIC's square law), the mix's sine law. */
static inline void plate_np_words(const int16_t *w, int16_t par[NP_PARS])
{
    const int32_t pre = op1_fx_param_q15(w, 2);
    par[NP_SIZE] = plate_size_word(w);
    par[NP_DECAY] = (int16_t)op1_fx_param_q15(w, 0);
    par[NP_TONE] = (int16_t)op1_fx_param_q15(w, 1);
    par[NP_MIX] = (int16_t)op1_fx_param_q15(w, 3);
    par[NP_PRE] = (int16_t)((pre * pre) >> 15);
    par[NP_MOD] = plate_mod_word(w);
}
#endif
