/* PLATE's entry (plate.c) with its words, host: which mode a sound's words pick, the white push, Shift + turn, a saved
 * sound reloaded. Run by ../check.py with plugin.json's defaults and page2_defaults on the command line:
 *     wrapper_test D0 D1 D2 D3 P5 P6 P7
 *  1. a fresh pick (defaults + page2_defaults) plays the new plate: plate.c's output equals np_process with the mapped
 *     words (plate.h), synth (mono) and master (stereo);
 *  2. a sound saved before the new plate (words 5..7 = 0) plays CLASSIC: equals plate_process with the same knobs;
 *  3. the white push (kn_fx_push, word 7 bit 7, as dispatcher.c) switches: to CLASSIC the input passes dry for 41 calls
 *     while its ring is cleared, then CLASSIC from a select; back to the new plate at once, from empty rings;
 *  4. the switched words saved and loaded again (a select with them) pick the same mode;
 *  5. Shift + turn of an unset size word starts from the default the DSP plays (the screen seeds it, plate_screen.c),
 *     and words 0..4 are never written;
 *  6. word 7 written by modulation (kn_fx_keep_push_bits, as kn_mx.c's MIDI CC map) never changes the mode.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_plugin.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../kennel/kn_fxshift.h"
#include "../plate_dsp.h"
#include "../plate.h"
extern const op1_fx_stereo_t FX_plate;
int16_t host_fx_knobs[3][8];
void *host_fx_scratch[3];
static uint32_t scratch[3][(OP1_FX_SCRATCH_BYTES + 3) / 4];
static plate_state ref_c;
static int16_t rbuf[NP_RING], rring[NP_RING2];
static np_fast rfast;
static np_state ref_n;
static uint32_t rng = 5;
static void noise(int16_t *l, int16_t *r) { for (int i = 0; i < 64; i++) { rng = rng * 1664525u + 1013904223u; l[i] = (int16_t)(rng >> 17); r[i] = (int16_t)(rng >> 3); } }
static int same(const int16_t *a, const int16_t *b) { return !memcmp(a, b, 128); }

/* n calls of the entry against the reference of the expected mode (fresh at the start); stereo at pos 2 */
static void run(int pos, const int16_t *w, int classic, int n, int fresh_ref)
{
    int16_t l[64], r[64], a[64], b[64], par[NP_PARS];
    int32_t q[4];
    if (fresh_ref) {
        plate_init(&ref_c);
        ref_n.buf = rbuf; ref_n.ring = rring; ref_n.f = &rfast; np_init(&ref_n);
    }
    for (int k = 0; k < n; k++) {
        noise(l, r); memcpy(a, l, 128); memcpy(b, r, 128);
        if (pos == 2) FX_plate.render_stereo(pos, l, r, w); else FX_plate.mono.render(pos, l, w);
        if (classic) { for (int i = 0; i < 4; i++) q[i] = op1_fx_param_q15(w, i); plate_process(&ref_c, a, pos == 2 ? b : 0, q); }
        else { plate_np_words(w, par); np_process(&ref_n, a, pos == 2 ? b : 0, par); }
        assert(same(l, a) && (pos != 2 || same(r, b)));
    }
}

int main(int argc, char **argv)
{
    assert(argc == 8);
    for (int p = 0; p < 3; p++) host_fx_scratch[p] = scratch[p];
    op1_fx_shift(&FX_plate.mono, 0, 1); op1_fx_shift(&FX_plate.mono, 1, 1);   /* as plate_screen.c's init */
    op1_fx_push_bit(&FX_plate.mono, 2, 7);
    int16_t fresh[8], old[8];
    for (int i = 0; i < 4; i++) fresh[i] = old[i] = (int16_t)atoi(argv[1 + i]);
    fresh[4] = old[4] = 0x5300 + 40;
    for (int i = 0; i < 3; i++) { fresh[5 + i] = (int16_t)atoi(argv[5 + i]); old[5 + i] = 0; }
    /* 1, 2 */
    assert(!plate_is_classic(fresh) && plate_is_classic(old));
    for (int pos = 0; pos < 3; pos += 2) {
        FX_plate.mono.init(pos); run(pos, fresh, 0, 300, 1);
        FX_plate.mono.init(pos); run(pos, old, 1, 300, 1);
    }
    /* 3: the white push on the playing new plate */
    int16_t w[8];
    memcpy(w, fresh, sizeof w);
    FX_plate.mono.init(0); run(0, w, 0, 100, 1);
    assert(kn_fx_push(&FX_plate.mono, w, 2, 1) && plate_is_classic(w));
    assert(kn_fx_push(&FX_plate.mono, w, 2, 0) && plate_is_classic(w));      /* the release changes nothing */
    for (int k = 0; k < 41; k++) {                                            /* CLASSIC's ring cleared, dry */
        int16_t l[64], r[64], a[64];
        noise(l, r); memcpy(a, l, 128);
        FX_plate.mono.render(0, l, w);
        assert(same(l, a));
    }
    run(0, w, 1, 200, 1);                                                     /* then CLASSIC from a select */
    assert(kn_fx_push(&FX_plate.mono, w, 2, 1) && !plate_is_classic(w));
    run(0, w, 0, 200, 1);                                                     /* back: the new plate, from empty */
    /* 4: saved and loaded (a select with the words) */
    int16_t saved[8];
    memcpy(saved, w, sizeof saved);
    FX_plate.mono.init(0); run(0, saved, plate_is_classic(saved), 50, 1);
    assert(kn_fx_push(&FX_plate.mono, saved, 2, 1));
    FX_plate.mono.init(0); run(0, saved, 1, 50, 1);
    /* 5: an old sound switched to the new plate: unset shift words read as the defaults; the screen seeds them, so a
       Shift + turn starts there */
    memcpy(w, old, sizeof w);
    assert(kn_fx_push(&FX_plate.mono, w, 2, 1) && !plate_is_classic(w));
    assert(plate_size_word(w) == NP_DEFAULT_SIZE && plate_mod_word(w) == NP_DEFAULT_MOD);
    if (w[5] <= 0) w[5] = NP_DEFAULT_SIZE;                                   /* plate_screen.c's seed */
    if (w[6] <= 0) w[6] = NP_DEFAULT_MOD;
    int32_t acc[4] = { 0 };
    int16_t before[5];
    memcpy(before, w, sizeof before);
    assert(kn_fx_shift_turn(&acc[0], w, 0, 64, kn_fx_shift_n(&FX_plate.mono, 0)));
    assert(w[5] == NP_DEFAULT_SIZE + 16 && !memcmp(before, w, sizeof before));
    assert(kn_fx_shift_turn(&acc[1], w, 1, -64, kn_fx_shift_n(&FX_plate.mono, 1)));
    assert(w[6] == NP_DEFAULT_MOD - 16 && !memcmp(before, w, sizeof before));
    /* 6: word 7 written by modulation (a MIDI CC map: kn_mx.c, kn_fx_keep_push_bits) never switches the mode; the push
       does. The new plate keeps playing as one fresh run while a CC sweeps word 7 over 0..127 every call */
    memcpy(w, fresh, sizeof w);
    FX_plate.mono.init(0); run(0, w, 0, 1, 1);
    for (int cc = 0; cc < 128; cc++) {
        w[7] = kn_fx_keep_push_bits(&FX_plate.mono, w[7], (int16_t)(cc * 32767 / 127));
        assert(!plate_is_classic(w));
        run(0, w, 0, 1, 0);
    }
    assert(kn_fx_push(&FX_plate.mono, w, 2, 1) && plate_is_classic(w));
    for (int cc = 127; cc >= 0; cc--) {
        w[7] = kn_fx_keep_push_bits(&FX_plate.mono, w[7], (int16_t)(cc * 32767 / 127));
        assert(plate_is_classic(w));
    }
    puts("plate wrapper: modulation of word 7 keeps the mode, the push switches it PASS");
    puts("plate wrapper: fresh pick = the new plate, old sound = CLASSIC, push both ways, save/load, shift PASS");
    return 0;
}
