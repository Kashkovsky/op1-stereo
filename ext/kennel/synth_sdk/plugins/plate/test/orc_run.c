/* orc_check.py's host driver: the new plate's DSP (newplate_dsp.c with newplate_kernc.c) on a stimulus and a list of
 * word changes, block by block, as the original's bench drove the original: 64 frames a block from the interleaved
 * stereo stimulus, the words before the block, mono (the left channel) or stereo; writes each block's left (and then
 * right) samples. With "garbage" the rings start full of noise instead of zeros (np_init clears no ring: the output
 * must not change).
 *     orc_run STIM EVENTS BLOCKS STEREO OUT [garbage]
 * EVENTS: int32 triples (block, word, value), in order.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../newplate_dsp.h"

static int16_t buf[NP_RING], ring[NP_RING2];
static np_fast fast;
static np_state st;

int main(int argc, char **argv)
{
    if (argc < 6) return 2;
    FILE *fs = fopen(argv[1], "rb"), *fe = fopen(argv[2], "rb"), *fo = fopen(argv[5], "wb");
    const int blocks = atoi(argv[3]), stereo = atoi(argv[4]);
    if (!fs || !fe || !fo) return 2;
    if (argc > 6) {
        uint32_t r = 99;
        for (unsigned i = 0; i < NP_RING; i++) { r = r * 1664525u + 1013904223u; buf[i] = (int16_t)(r >> 16); }
        for (unsigned i = 0; i < NP_RING2; i++) { r = r * 1664525u + 1013904223u; ring[i] = (int16_t)(r >> 16); }
        memset(&fast, 0x5a, sizeof fast);
        memset(&st, 0xa5, sizeof st);
    }
    st.buf = buf; st.ring = ring; st.f = &fast;
    np_init(&st);
    int16_t par[8] = { 19660, 16543, 19660, 11468, 3277, 9830, 0, 0 };   /* the original's defaults */
    int32_t ev[3];
    int have = fread(ev, 4, 3, fe) == 3;
    for (int b = 0; b < blocks; b++) {
        while (have && ev[0] == b) { par[ev[1] & 7] = (int16_t)ev[2]; have = fread(ev, 4, 3, fe) == 3; }
        int16_t io[256], l[64], r[64];
        if (fread(io, 2, 128, fs) != 128) return 3;
        for (int i = 0; i < 64; i++) { l[i] = io[2 * i]; r[i] = io[2 * i + 1]; }
        np_process(&st, l, stereo ? r : 0, par);
        fwrite(l, 2, 64, fo);
        if (stereo) fwrite(r, 2, 64, fo);
    }
    fclose(fo);
    return 0;
}
