/* One fixed run through PLATE's FX entry (plate.c) with CLASSIC on, hashed (64-bit FNV-1a over every output sample):
 * classic_check.py builds it once with this tree and once with kennel efbc3591's plate (3.3 beta 4, before the new
 * plate; PLATE_OLD defined: its one mode) and the two hashes must be equal. The run: the synth position (mono) and the
 * master (stereo), 5,000 calls of full-scale noise with every knob changing and words 5..7 changing too (bit 7 of
 * word 7 kept clear: CLASSIC; the other bits and words 5, 6 are the new plate's and must not touch CLASSIC); then
 * 40 calls in the new plate and back (the switch back clears CLASSIC over 41 calls, dry: the old plate is selected
 * there and runs from the 42nd), 2,000 calls of silence, then bursts; 1,500 calls of a decaying buzz at the defaults.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef CLASSIC_RUN_H
#define CLASSIC_RUN_H
#include <stdint.h>
#include "op1_plugin.h"
extern const op1_fx_stereo_t FX_plate;
int16_t host_fx_knobs[3][8];
void *host_fx_scratch[3];
static uint32_t cr_scratch[3][(OP1_FX_SCRATCH_BYTES + 3) / 4];
static uint64_t cr_hash;
static void cr_put(const int16_t *x, unsigned n) { for (unsigned i = 0; i < n; i++) cr_hash = (cr_hash ^ (uint16_t)x[i]) * 0x100000001B3ull; }
static unsigned cr_rng = 4242;
static int16_t cr_rnd(void) { cr_rng = cr_rng * 1664525u + 1013904223u; return (int16_t)(cr_rng >> 16); }
static void cr_block(int pos, int16_t *w, int on)
{
    int16_t l[64], r[64];
    for (int i = 0; i < 64; i++) { l[i] = on ? cr_rnd() : 0; r[i] = on ? cr_rnd() : 0; }
    if (pos == 2) { FX_plate.render_stereo(pos, l, r, w); cr_put(l, 64); cr_put(r, 64); }
    else { FX_plate.mono.render(pos, l, w); cr_put(l, 64); }
}
static uint64_t classic_run(void)
{
    cr_hash = 0xCBF29CE484222325ull;
    for (int p = 0; p < 3; p++) host_fx_scratch[p] = cr_scratch[p];
    for (int pos = 0; pos < 3; pos += 2) {
        int16_t w[8] = { 16384, 19661, 10747, 6620, 0x5300 + 40, 0, 0, 0 };
        FX_plate.mono.init(pos);
        for (unsigned k = 0; k < 5000; k++) {
            for (unsigned j = 0; j < 4; j++) w[j] = (int16_t)((k * (j + 13) * 177u + j * 7000u) & 32767);
            if (k % 50 == 0) { w[5] = (int16_t)(cr_rnd() & 32767); w[6] = (int16_t)(cr_rnd() & 32767); w[7] = (int16_t)(cr_rnd() & 0x7f7f); }
            cr_block(pos, w, 1);
        }
        w[0] = 20000; w[1] = 9000; w[2] = 12000; w[3] = 26000;
#ifdef PLATE_OLD
        FX_plate.mono.init(pos);
#else
        w[7] |= 0x80;
        for (unsigned k = 0; k < 40; k++) { int16_t l[64], r[64]; for (int i = 0; i < 64; i++) l[i] = r[i] = (int16_t)(k * 997u + i * 31u);
            if (pos == 2) FX_plate.render_stereo(pos, l, r, w); else FX_plate.mono.render(pos, l, w); }
        w[7] &= (int16_t)~0x80;
#endif
        for (unsigned k = 0; k < 2000; k++) {
#ifdef PLATE_OLD
            /* the switch back clears CLASSIC's ring over 41 calls with the input dry (silence here): the old plate
               starts from its select at the 42nd */
            if (k < 41) { int16_t z[128] = { 0 }; cr_put(z, pos == 2 ? 128 : 64); continue; }
#endif
            cr_block(pos, w, k >= 60 && k % 60 < 6);
        }
        FX_plate.mono.init(pos);
        int16_t d[8] = { 16384, 19661, 10747, 6620, 0x5300 + 40, 0, 0, 0 };
        for (unsigned k = 0; k < 1500; k++) {
            int16_t l[64], r[64];
            for (unsigned i = 0; i < 64; i++) {
                const unsigned n = k * 64 + i, t = n % 44100;
                const int32_t env = t < 22050 ? 12000 - (int32_t)(t * 12000u / 22050u) : 0;
                l[i] = (int16_t)((((int32_t)((n * 389u) & 1023) - 512) * env) >> 9);
                r[i] = (int16_t)((((int32_t)((n * 491u) & 1023) - 512) * env) >> 9);
            }
            if (pos == 2) { FX_plate.render_stereo(pos, l, r, d); cr_put(l, 64); cr_put(r, 64); }
            else { FX_plate.mono.render(pos, l, d); cr_put(l, 64); }
        }
    }
    return cr_hash;
}
#endif
