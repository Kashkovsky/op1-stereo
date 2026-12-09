/* VOX's Blackfin bank kernel against the C on bcore (vox_kern_cmp.py): vx_band (vox_kernel.S) and vx_bank_c
 * (vox_dsp.h) on the same random blocks, every output word, sum, out[] word and state word compared. Cases: the
 * generated coefficients of every band count and response set and any coefficient words; states from silence to
 * the 32-bit ends; inputs from silence and quiet noise to full-scale square waves (beyond what the engine feeds:
 * every saturation in the kernel is reached); gains and steps anywhere. Four blocks per case so the states carry.
 * Prints "KERN ok blocks=N" or the first difference.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include "vox_dsp.h"
void t2_write(const char *, int);
uint32_t t2_r246_calls[2];
static char line[160];
static int n;
static unsigned blocks, bad;
static void put(const char *p) { while (*p) line[n++] = *p++; }
static void num(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do b[--i] = (char)('0' + v % 10); while (v /= 10); put(b + i); }
static uint32_t rng = 0x9E3779B9u;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng ^ (rng >> 15); }
static void fail(const char *what, unsigned a, unsigned b)
{
    if (bad) return;
    bad = 1; put("KERN differ "); put(what); put(" "); num(a); put(" "); num(b); put("\n");
}
static vx_band ba, bb;
static uint32_t x[64], ta[66], tb[66];
static int32_t oa[64], ob[64];
static int32_t big(int wild) { uint32_t r = rnd(); return wild ? (int32_t)r : (int32_t)(r >> (8 + (rnd() & 7))) - (int32_t)(r >> (9 + (rnd() & 7))); }
static void one(unsigned k)
{
    int wild = k % 5 == 0;
    ba.coef = wild ? rnd() : vx_coef[rnd() % VX_SETS][rnd() % VX_TOTAL];
    for (int s = 0; s < 2; s++) for (int l = 0; l < 2; l++) { ba.lp[s][l] = big(wild || k % 7 == 0); ba.bp[s][l] = big(wild || k % 11 == 0); }
    if (k % 3 == 1) for (int s = 0; s < 2; s++) for (int l = 0; l < 2; l++) ba.lp[s][l] = ba.bp[s][l] = 0;
    ba.g = (int32_t)(rnd() & 0x7FFFFFFF); ba.dg = (int32_t)(rnd() % 0x2000000u) - 0x1000000;
    if (wild) { ba.g = (int32_t)rnd(); ba.dg = (int32_t)rnd(); }
    bb = ba;
    for (int i = 0; i < 64; i++) oa[i] = ob[i] = (int32_t)(rnd() >> 12) - 0x80000;
    for (unsigned blk = 0; blk < 4 && !bad; blk++) {
        int mode = (int)(rnd() % 6), sh = (int)(rnd() & 15);
        uint32_t per = 2 + rnd() % 300;
        for (int i = 0; i < 64; i++) {
            int32_t m, c;
            if (mode == 0) m = c = 0;
            else if (mode == 1) { m = (int16_t)rnd() >> sh; c = (int16_t)rnd() >> (sh ^ 3); }
            else if (mode == 2) { m = (int16_t)rnd() >> 2; c = (int16_t)rnd() >> 2; m = m > VX_LIM ? VX_LIM : m < -VX_LIM ? -VX_LIM : m; c = c > VX_LIM ? VX_LIM : c < -VX_LIM ? -VX_LIM : c; }
            else if (mode == 3) { m = ((blk * 64 + i) % per) < per / 2 ? 32767 : -32768; c = -m - 1; }
            else if (mode == 4) { m = (int16_t)rnd(); c = (int16_t)rnd(); }
            else { m = ((blk * 64 + i) % per) < per / 2 ? VX_LIM : -VX_LIM; c = (int16_t)rnd() >> 3; }
            x[i] = (uint32_t)(uint16_t)c << 16 | (uint16_t)m;
        }
        int32_t sa[2], sb[2];
        vx_bank(&ba, x, ta + 1, oa, sa);
        vx_bank_c(&bb, x, tb + 1, ob, sb);
        blocks++;
        for (int i = 0; i < 64; i++) if (ta[i + 1] != tb[i + 1]) { fail("t", k, (unsigned)i); return; }
        for (int i = 0; i < 64; i++) if (oa[i] != ob[i]) { fail("out", k, (unsigned)i); return; }
        if (sa[0] != sb[0] || sa[1] != sb[1]) { fail("sums", k, blk); return; }
        const int32_t *pa = (const int32_t *)&ba, *pb = (const int32_t *)&bb;
        for (unsigned j = 0; j < sizeof ba / 4; j++) if (pa[j] != pb[j]) { fail("state word", k, j); return; }
    }
}
static int32_t aa[64], ab[64];
static void saw(unsigned k)
{
    uint32_t p = rnd(), d = k % 4 == 0 ? rnd() : rnd() >> (rnd() % 24), e = d >> 14, ri = e ? 0xFFFFFFFFu / e : 0;
    int32_t g0 = (int32_t)(rnd() % 65535) - 32767, g1 = k % 3 ? (int32_t)(rnd() % 65535) - 32767 : g0;   /* ramps, a third flat */
    int32_t g = (int32_t)((uint32_t)g0 << 16 | (rnd() & 0xFFFF) * (k % 5 == 0)), dg = (g1 - g0) * 1024;
    if (k % 7 == 0) p = 0u - d * (uint32_t)(rnd() % 3);               /* a wrap on the first sample */
    for (int i = 0; i < 64; i++) aa[i] = ab[i] = (int32_t)(rnd() >> 8) - 0x800000;
    uint32_t pa = vx_saw_add(aa, p, d, ri, g, dg), pb = vx_saw_add_c(ab, p, d, ri, g, dg);
    blocks++;
    if (pa != pb) { fail("saw phase", k, 0); return; }
    for (int i = 0; i < 64; i++) if (aa[i] != ab[i]) { fail("saw", k, (unsigned)i); return; }
}
int main(void)
{
    for (unsigned k = 0; k < 4000 && !bad; k++) one(k);
    for (unsigned k = 0; k < 20000 && !bad; k++) saw(k);
    if (!bad) { put("KERN ok blocks="); num(blocks); put("\n"); }
    t2_write(line, n);
    return 0;
}
