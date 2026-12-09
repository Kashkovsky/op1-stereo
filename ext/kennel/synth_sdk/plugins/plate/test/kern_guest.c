/* The new plate's kernels on bcore (kern_check.py): every kernel of newplate_kern.S against its C (newplate_kernc.c
 * built as np_ref_*) on the same random inputs, extremes included, every output and return compared; then a whole run
 * of np_process (mono and stereo, every word moving, the plate falling asleep and waking) hashed (64-bit FNV-1a over
 * every output sample). The host build of this file (kern_check.py, C kernels) prints the same run's hash, so the
 * Blackfin build of the whole DSP equals the host one. Prints "KERN ok hash=..." or the first difference.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include "../newplate_dsp.h"
#ifdef __bfin__
void np_ref_allpass(const int16_t *, int16_t *, int32_t *, int, int);
void np_ref_tap_mix(const int16_t *const *, int16_t *, int, uint32_t);
void np_ref_mod_allpass(const int16_t *, const int16_t *, int16_t *, int32_t *, int, uint32_t, int);
void np_ref_lerp(const int16_t *, const int16_t *, int16_t *, int, uint32_t, int, int);
void np_ref_lerp_fast(const int16_t *, int16_t *, int, int, int);
int np_ref_lowpass_write(const int16_t *, int16_t *, int32_t *, int, int, int);
void np_ref_allpass_half(const int16_t *, int16_t *, int16_t *, const int32_t *, int);
uint32_t np_ref_input_lowpass(const int16_t *, const int16_t *, int16_t *, const int16_t *, int32_t *, int, int, int);
void np_ref_scale_add(const int32_t *, const int16_t *, int32_t *, int);
void t2_write(const char *, int);
uint32_t t2_r246_calls[2];
#else
#include <stdio.h>
#endif
static char line[128];
static int n;
static void put(const char *p) { while (*p) line[n++] = *p++; }
static void hex(uint32_t v) { for (int i = 7; i >= 0; i--) line[n++] = "0123456789abcdef"[(v >> (4 * i)) & 15]; }
__attribute__((unused)) static void num(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do b[--i] = (char)('0' + v % 10); while (v /= 10); put(b + i); }
static uint32_t rng = 2024;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }
static int16_t r16(void)
{
    const uint32_t r = rnd();
    switch (r & 7) { case 0: return 32767; case 1: return -32768; default: return (int16_t)(r >> 16); }
}

#ifdef __bfin__
#define M 160                                  /* margin around the 64 samples a kernel touches */
static int16_t A[3 * M], B[3 * M], C[3 * M], D[3 * M], E[3 * M], F[3 * M], G[3 * M];
static int32_t acc1[3 * M], acc2[3 * M];
static unsigned bad;
static int same16(const int16_t *a, const int16_t *b, int len) { for (int i = 0; i < len; i++) if (a[i] != b[i]) return 0; return 1; }
static int same32(const int32_t *a, const int32_t *b, int len) { for (int i = 0; i < len; i++) if (a[i] != b[i]) return 0; return 1; }
static void fill(void)
{
    for (int i = 0; i < 3 * M; i++) {
        A[i] = r16(); B[i] = r16(); C[i] = D[i] = r16(); E[i] = F[i] = r16(); G[i] = r16();
        acc1[i] = acc2[i] = (rnd() & 1) ? (int32_t)(rnd() >> 15) - 65536 : r16();
    }
}
static void fail(const char *what, unsigned t)
{
    if (bad++) return;
    put("KERN differ "); put(what); put(" trial="); num(t); put("\n");
}
static void kernels(void)
{
    for (unsigned t = 0; t < 400 && !bad; t++) {
        const int cnt = 1 + (int)(rnd() % 64);
        const int g = (int)(rnd() & 0x7fff), c = 3000 + (int)(rnd() % 27000);
        fill();
        np_allpass(A + 2 * M, C + 2 * M, acc1 + M, cnt, g & 0x6fff);
        np_ref_allpass(A + 2 * M, D + 2 * M, acc2 + M, cnt, g & 0x6fff);
        if (!same16(C, D, 3 * M) || !same32(acc1, acc2, 3 * M)) fail("allpass", t);
        fill();
        {
            const int16_t *ta[7], *tb[7];
            for (int j = 0; j < 7; j++) ta[j] = tb[j] = (j & 1 ? A : B) + M + 20 * j + 70;
            const uint32_t mix = (rnd() & 0x7fff7fff);
            np_tap_mix(ta, E + M, cnt, mix);
            np_ref_tap_mix(tb, F + M, cnt, mix);
            if (!same16(E, F, 3 * M)) fail("tap_mix", t);
        }
        fill();
        {
            const uint32_t fr = rnd();
            const int step = (int)(rnd() % 0x20000) - 0x10000;
            np_mod_allpass(A + 2 * M, B + 2 * M, C + 2 * M, acc1 + M, cnt, fr, step);
            np_ref_mod_allpass(A + 2 * M, B + 2 * M, D + 2 * M, acc2 + M, cnt, fr, step);
            if (!same16(C, D, 3 * M) || !same32(acc1, acc2, 3 * M)) fail("mod_allpass", t);
            const int dir = (int)(rnd() & 1);
            np_lerp(A + 2 * M, B + 2 * M, E + (dir ? M : 2 * M), cnt, fr, step, dir);
            np_ref_lerp(A + 2 * M, B + 2 * M, F + (dir ? M : 2 * M), cnt, fr, step, dir);
            if (!same16(E, F, 3 * M)) fail("lerp", t);
            const int pos = (int)(rnd() & 0x3fffffff), st2 = (int)(rnd() % 0x10000) - 0x8000;
            np_lerp_fast(A + 2 * M, E + (dir ? M : 2 * M), pos, st2, dir);
            np_ref_lerp_fast(A + 2 * M, F + (dir ? M : 2 * M), pos, st2, dir);
            if (!same16(E, F, 3 * M)) fail("lerp_fast", t);
        }
        fill();
        {
            const int lp = r16();
            const int ra = np_lowpass_write(A + 2 * M, C + 2 * M, acc1 + M, cnt, lp, c);
            const int rb = np_ref_lowpass_write(A + 2 * M, D + 2 * M, acc2 + M, cnt, lp, c);
            if (ra != rb || !same16(C, D, 3 * M) || !same32(acc1, acc2, 3 * M)) fail("lowpass_write", t);
            np_allpass_half(A + 2 * M, C + 2 * M, E + 2 * M, acc1 + M, cnt);
            np_ref_allpass_half(A + 2 * M, D + 2 * M, F + 2 * M, acc2 + M, cnt);
            if (!same16(C, D, 3 * M) || !same16(E, F, 3 * M)) fail("allpass_half", t);
            const int two = (int)(rnd() & 1);
            const uint32_t ua = np_input_lowpass(A + M, two ? B + M : 0, C + 2 * M, G + 2 * M, acc1 + M, cnt, lp, c);
            const uint32_t ub = np_ref_input_lowpass(A + M, two ? B + M : 0, D + 2 * M, G + 2 * M, acc2 + M, cnt, lp, c);
            if (ua != ub || !same16(C, D, 3 * M) || !same32(acc1, acc2, 3 * M)) fail("input_lowpass", t);
            np_scale_add(acc1 + M, A + M, acc1 + M, g);
            np_ref_scale_add(acc2 + M, A + M, acc2 + M, g);
            if (!same32(acc1, acc2, 3 * M)) fail("scale_add", t);
        }
    }
}
#endif

/* the whole run */
static int16_t buf[NP_RING], ring[NP_RING2];
static np_fast fast;
static np_state st;
static uint64_t hash = 0xCBF29CE484222325ull;
static void hput(const int16_t *x, int len) { for (int i = 0; i < len; i++) hash = (hash ^ (uint16_t)x[i]) * 0x100000001B3ull; }
static void whole(void)
{
    int16_t par[8] = { 19660, 16543, 19660, 11468, 3277, 9830, 0, 0 }, l[64], r[64];
    rng = 77;                                   /* the same input whatever ran before */
    st.buf = buf; st.ring = ring; st.f = &fast;
    np_init(&st);
    for (unsigned k = 0; k < 3000; k++) {
        if (k % 8 == 0 && k < 1600)
            for (unsigned j = 0; j < 6; j++) par[j] = (int16_t)((k * (j + 3) * 211u + j * 5000u) & 32767);
        if (k == 1600) { par[0] = 32767; par[1] = 0; par[3] = 16000; }   /* short tail: asleep, then woken at 2600 */
        for (unsigned i = 0; i < 64; i++) {
            const int on = k < 1200 || (k >= 2600 && k < 2610);
            l[i] = on ? r16() : 0; r[i] = on ? r16() : 0;
        }
        const int stereo = (k / 100) & 1;
        np_process(&st, l, stereo ? r : 0, par);
        hput(l, 64);
        if (stereo) hput(r, 64);
    }
}

int main(void)
{
#ifdef __bfin__
#ifndef NP_WHOLE_ONLY
    kernels();
    if (bad) { t2_write(line, n); return 1; }
#endif
    whole();
    put("KERN ok hash="); hex((uint32_t)(hash >> 32)); hex((uint32_t)hash); put("\n");
    t2_write(line, n);
#else
    whole();
    put("HOST hash="); hex((uint32_t)(hash >> 32)); hex((uint32_t)hash); put("\n");
    line[n] = 0;
    fputs(line, stdout);
#endif
    return 0;
}
