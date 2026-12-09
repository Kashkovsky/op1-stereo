/* The new plate: a pre-delay, four input diffusers, a tank of two cross-coupled halves and seven output taps a
 * channel, ported from another creator's plate reverb with the author's permission (README.md, PROVENANCE.md). Its
 * arithmetic is the original's, sample for sample (orc_check.py); the block kernels are newplate_kern.S on the Blackfin
 * and newplate_kernc.c elsewhere. 44.1 kHz, 64 samples a call, as R246's FX callback. Integers only; the divisions run
 * once a block or once a run of a modulated read, never per sample.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "newplate_dsp.h"

/* x << n of a signed value, as the machine does it (C leaves a negative x undefined) */
#define SHL(x, n) ((int)((unsigned)(x) << (n)))

static const int16_t silence[64];
#define SILENCE (&silence[63])             /* the kernels read down: the last of 64 zeros */

/* Where each line starts in the ring (NP_TBL[j] is line j's offset; 0 is the pre-delay's). */
static const int NP_TBL[13] = { 0, 0x2276, 0x2394, 0x246c, 0x2764, 0x2990, 0x2f03, 0x51cf, 0x5fe1, 0x7cf3, 0x843e,
                             0xa532, 0xb9f4 };

/* The 12 lines' lengths as parts of the size (x size / 32768 x 2). */
static const int16_t LINE_COEF[13] = { 142, 107, 379, 277, 672, 4453, 1800, 3720, 908, 4217, 2656, 3163, 0 };

/* The output taps: the line a tap reads (an index into TBL, the line's place in the ring), its sign (the sum's own
 * signs are in np_tap_mix; unread here) and its length as a fraction of the size. */
struct taprec {
    unsigned char idx;
    signed char sign;
    int16_t coef;
};
static const struct {
    struct taprec r[14];
    int16_t end;
} TAPS = {
    {
        { 10, 1, 266 }, { 10, 1, 2974 }, { 11, -1, 1913 }, { 12, 1, 1996 }, { 6, -1, 1990 }, { 7, -1, 187 },
        { 8, -1, 1066 }, { 6, 1, 353 }, { 6, 1, 3627 }, { 7, -1, 1228 }, { 8, 1, 2673 }, { 10, -1, 2111 },
        { 11, -1, 335 }, { 12, -1, 121 },
    },
    0,
};

/* The decay knob's time in ms: 32 steps, 300 ms to 20 s. */
const uint16_t np_decay_ms[33] = {
    300, 342, 390, 445, 507, 578, 659, 752, 857, 977, 1115, 1271, 1449, 1652, 1884, 2148, 2449, 2793, 3185, 3631,
    4141, 4721, 5383, 6138, 6999, 7981, 9100, 10376, 11832, 13491, 15383, 17540, 20000,
};

/* The gain for a decay: a table of 2^(-x/64) (Q15) for the 64 steps of a 1024-step interval, and the end. */
static const uint16_t DECAY_GAIN[65] = {
    32768, 32415, 32066, 31720, 31379, 31041, 30706, 30376, 30048, 29725, 29405, 29088, 28774, 28464, 28158, 27855,
    27554, 27258, 26964, 26674, 26386, 26102, 25821, 25543, 25268, 24995, 24726, 24460, 24196, 23936, 23678, 23423,
    23170, 22921, 22674, 22430, 22188, 21949, 21713, 21479, 21247, 21019, 20792, 20568, 20347, 20127, 19911, 19696,
    19484, 19274, 19066, 18861, 18658, 18457, 18258, 18061, 17867, 17674, 17484, 17296, 17109, 16925, 16743, 16562,
    16384,
};

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }

/* How many of the block's first samples a line of length len has no data for yet (count samples written so far). */
static inline int nvalid(unsigned count, int len)
{
    return count < (unsigned)len ? imin(len - (int)count, 64) : 0;
}

/* The block's mono input (the channels' mean) with its DC taken off: out[64]. The state's estimate follows the
 * block's mean at 1/64. */
static void input_mix_dc(np_state *s, const int16_t *l, const int16_t *r, int16_t *out)
{
    int sum = 0;
    for (int i = 0; i < 64; i++) {
        int x = l[i];
        if (r)
            x = (x + r[i]) >> 1;
        out[i] = (int16_t)x;
        sum += x;
    }
    const int dc = s->dc + ((SHL(sum, 6) - s->dc) >> 6);
    s->dc = dc;
    const int cut = (dc + 0x800) >> 12;
    for (int i = 0; i < 64; i++)
        out[i] = (int16_t)imin(imax(out[i] - cut, -0x8000), 0x7fff);
}

/* The output taps k..k+6 summed into out[64], mixed with what is there (the dry): the taps read down the ring at
 * their positions. */
__attribute__((noinline))
static void tap_mix_block(np_state *s, int wp, unsigned count, int k, int16_t *out)
{
    np_fast *const f = s->f;
    const unsigned mix = ((unsigned)f->wet << 16) | (f->dry & 0xffff);
    const int16_t *taps[7];
    for (int i = 0; i < 64;) {
        int n = 64 - i;
        for (int j = 0; j < 7; j++) {
            const unsigned dl = f->tapdl[k + j];
            int nv = 0;
            if (count < dl)
                nv = imin(dl - count, 64);
            if (i < nv) {
                n = imin(n, nv - i);
                taps[j] = SILENCE;
            } else {
                const int idx = (f->tappos[k + j] + wp - i) & 0xffff;
                n = imin(n, idx + 1);
                taps[j] = s->buf + idx;
            }
        }
        np_tap_mix(taps, out + i, n, mix);
        i += n;
    }
}

/* 64 samples of a line read with a length that moves (pos, 16.16, the length now; step a sample), as
 * buf[(d - i + base) & mask] and the next one older, mixed by the fraction; before the line's data begins (limit
 * samples written) a sample reads as 0. dir 0: the block comes out reversed (out[63 - i]), the order the
 * kernels read down. */
static void mod_delay_block(const int16_t *buf, int mask, int base, int pos, int step, unsigned limit, int16_t *out, int dir)
{
    const int d0 = pos >> 16;
    const int d63 = (pos + 63 * step) >> 16;
    const int dmax = imax(d0, d63);
    if ((unsigned)(dmax + 1) <= limit) {
        const int idx0 = (d0 + base) & mask;
        if (imin(d0, d63) + idx0 - d0 > 0x3e) {
            if (dmax + idx0 - d0 < mask) {       /* no wrap, all there */
                np_lerp_fast(buf + idx0, dir ? out : out + 63, pos, step, dir);
                return;
            }
        }
    }
    int p = pos;
    for (int i = 0;;) {
        const int d = p >> 16;
        const int rem = 64 - i;
        const int idx = (d - i + base) & mask;
        int run = 1;                       /* samples from here on with the same whole delay */
        for (int q = p + step; run < rem && (q >> 16) == d; q += step)
            run++;
        int n = run;
        const int16_t *a, *b;
        if (!(limit < (unsigned)d) || imin(d - (int)limit, 64) <= i) {
            n = imin(idx + 1, run);
            a = buf + idx;
        } else {
            n = imin(imin(d - (int)limit, 64) - i, run);
            a = SILENCE;
        }
        const int d1 = d + 1;
        if (!(limit < (unsigned)d1) || imin(d1 - (int)limit, 64) <= i) {
            const int bidx = (idx + 1) & mask;
            n = imin(bidx + 1, n);
            b = buf + bidx;
        } else {
            n = imin(imin(d1 - (int)limit, 64) - i, n);
            b = SILENCE;
        }
        np_lerp(a, b, dir ? out + i : out + (63 - i), n, (unsigned)p, step, dir);
        i += n;
        p += n * step;
        if (i > 0x3f)
            return;
    }
}

/* The block's input into the pre-delay ring and the delayed signal, low-passed, into acc0: -> the input's peak. */
static unsigned pre_delay(np_state *s, np_fast *f, const int16_t *in, int wp, unsigned count)
{
    int16_t *const buf = s->buf;
    const int prev = f->prev[0], cur = f->dl[0];
    const int t2 = f->tone;
    int lp = s->lp_pre;
    unsigned peak = 0;
    if (prev != cur && (prev <= 63 || cur <= 63)) {
        /* a length under a block: the line is read while this block's input is written into it */
        const int step = SHL(cur - prev, 10);
        int pos = SHL(prev, 16) + step;
        const int limited = count <= 0xffff;
        for (int i = 0; i < 64; i++) {
            const int x = in[i] >> 1;
            buf[(wp - i) & 0xffff] = (int16_t)x;
            const unsigned ax = (unsigned)(x < 0 ? -x : x);
            if (peak < ax)
                peak = ax;
            const int d = pos >> 16;
            const int fr = (pos >> 1) & 0x7fff;
            const int ia = d + wp - i;
            int va = 0, vb;
            if (!limited || d - i <= (int)count)
                va = buf[ia & 0xffff] * (0x8000 - fr);
            if (limited && (int)count < d + 1 - i)
                vb = 0;
            else
                vb = buf[(ia + 1) & 0xffff] * fr;
            const int v = (va + vb) >> 15;
            lp = (v * t2 + lp * (0x8000 - t2)) >> 15;
            f->acc0[i] = lp;
            pos += step;
        }
    } else {
        const int nv = nvalid(count, cur);
        const int step = SHL(cur - prev, 10);
        if (prev != cur)
            mod_delay_block(buf, 0xffff, wp, SHL(prev, 16) + step, step, count, f->tmp3, 0);
        for (int i = 0; i < 64;) {
            const int widx = (wp - i) & 0xffff;
            int n = imin(64 - i, widx + 1);
            const int16_t *src;
            if (prev != cur)
                src = f->tmp3 + (63 - i);
            else if (i >= nv) {
                const int ridx = (f->pos[0] + wp - i) & 0xffff;
                n = imin(ridx + 1, n);
                src = buf + ridx;
            } else {
                n = imin(nv - i, n);
                src = SILENCE;
            }
            const unsigned r = np_input_lowpass(in + i, 0, buf + widx, src, f->acc0 + i, n, lp, t2);
            lp = (int16_t)r;
            if (peak < (r >> 16))
                peak = r >> 16;
            i += n;
        }
    }
    s->lp_pre = lp;
    return peak;
}

/* The four input diffusers, in place on acc0: allpasses of lengths dl[1..4] in the 2K ring (g 0.75, 0.625). */
static void diffusers(np_state *s, np_fast *f, int wp, unsigned count)
{
    int16_t *const ring = s->ring;
    for (int idx = 1; idx <= 4; idx++) {
        const int g = idx <= 2 ? 0x6000 : 0x5000;
        const int prev = f->prev[idx], cur = f->dl[idx];
        const int base = wp - 0x2276 + NP_TBL[idx];        /* the line's write position */
        if (prev == cur) {
            const int rbase = base + cur;
            const int nv = nvalid(count, cur);
            for (int i = 0; i < 64;) {
                const int widx = (base - i) & 0x7ff;
                int n = imin(64 - i, widx + 1);
                const int16_t *src;
                if (i >= nv) {
                    const int ridx = (rbase - i) & 0x7ff;
                    n = imin(ridx + 1, n);
                    src = ring + ridx;
                } else {
                    n = imin(nv - i, n);
                    src = SILENCE;
                }
                np_allpass(src, ring + widx, f->acc0 + i, n, g);
                i += n;
            }
        } else {
            const int step = SHL(cur - prev, 10);
            int pos = SHL(prev, 16) + step;
            if (prev <= 63 || cur <= 63) {
                const int limited = count <= 0xffff;
                for (int i = 0; i < 64; i++) {
                    const int d = pos >> 16;
                    const int fr = (pos >> 1) & 0x7fff;
                    const int ia = d + base - i;
                    int va = 0, vb;
                    if (!limited || d - i <= (int)count)
                        va = ring[ia & 0x7ff] * (0x8000 - fr);
                    if (limited && (int)count < d + 1 - i)
                        vb = 0;
                    else
                        vb = ring[(ia + 1) & 0x7ff] * fr;
                    const int v = (va + vb) >> 15;
                    const int y = imin(imax(((v * g) >> 15) + f->acc0[i], -0x8000), 0x7fff);
                    ring[(base - i) & 0x7ff] = (int16_t)y;
                    f->acc0[i] = v - ((y * g) >> 15);
                    pos += step;
                }
            } else {
                mod_delay_block(ring, 0x7ff, base, pos, step, count, f->tmp3, 0);
                for (int i = 0; i < 64;) {
                    const int widx = (base - i) & 0x7ff;
                    const int n = imin(64 - i, widx + 1);
                    np_allpass(f->tmp3 + (63 - i), ring + widx, f->acc0 + i, n, g);
                    i += n;
                }
            }
        }
    }
}

/* Line 8 and 12 (the cross returns) read into d8 and d12, in the order the scale kernel reads them. */
static void returns(np_state *s, np_fast *f, int wp, unsigned count)
{
    for (int k = 0; k < 2; k++) {
        const int line = k == 0 ? 8 : 12;
        int16_t *const out = k == 0 ? f->d8 : f->d12;
        const int prev = f->prev[line], cur = f->dl[line];
        if (prev == cur) {
            const int rbase = wp + f->pos[line];
            const int nv = nvalid(count, cur);
            for (int i = 0; i < 64;) {
                int n = 64 - i;
                const int16_t *src;
                if (nv <= i) {
                    const int ridx = (rbase - i) & 0xffff;
                    n = imin(n, ridx + 1);
                    src = s->buf + ridx;
                } else {
                    n = nv - i;
                    src = SILENCE;
                }
                for (int j = 0; j < n; j++)
                    out[i + j] = src[-j];
                i += n;
            }
        } else {
            const int step = SHL(cur - prev, 10);
            mod_delay_block(s->buf, 0xffff, wp + NP_TBL[line], SHL(prev, 16) + step, step, count, out, 1);
        }
    }
}

/* The modulated allpass of a tank half: the line is read at a length that moves (the delay's own change and the
 * modulator), and the allpass of np_mod_allpass works on it, in place on acc. The run of a chunk is cut where
 * the whole delay changes, where the ring wraps and where the line's data begins. */
static void mod_ap(int16_t *buf, int base, int pos, int step, unsigned count, int *acc)
{
    for (int i = 0; i < 64;) {
        const int d = pos >> 16;
        const int idx0 = (base - i) & 0xffff;
        int n = imin(64 - i, idx0 + 1);
        if (step > 0) {
            const int to_next = SHL(d + 1, 16) - pos;
            if (to_next < step * n)
                n = (step + to_next - 1) / step;
        } else if (step < 0) {
            const int frac = pos & 0xffff;
            if (frac < (n - 1) * -step)
                n = frac / -step + 1;
        }
        const int dd = idx0 + d;
        const int16_t *a, *b;
        if (!(count < (unsigned)d) || imin(d - (int)count, 64) <= i) {
            const int ridx = dd & 0xffff;
            n = imin(ridx + 1, n);
            a = buf + ridx;
        } else {
            n = imin(imin(d - (int)count, 64) - i, n);
            a = SILENCE;
        }
        const int d1 = d + 1;
        if (!(count < (unsigned)d1) || imin(d1 - (int)count, 64) <= i) {
            const int bidx = (dd + 1) & 0xffff;
            n = imin(bidx + 1, n);
            b = buf + bidx;
        } else {
            n = imin(imin(d1 - (int)count, 64) - i, n);
            b = SILENCE;
        }
        np_mod_allpass(a, b, buf + idx0, acc + i, n, (unsigned)pos, step);
        i += n;
        pos += n * step;
    }
}

/* The two halves of the tank. */
static void tank(np_state *s, np_fast *f, int wp, unsigned count)
{
    int16_t *const buf = s->buf;
    returns(s, f, wp, count);
    for (int h = 0; h < 2; h++) {
        np_scale_add(f->acc0, h == 0 ? f->d12 : f->d8, f->acc1, f->fb);
        {
            /* the modulated allpass: line 5 / 9 */
            const int ia = h ? 9 : 5;
            const int dstep = SHL(f->dl[ia] - f->prev[ia], 10);
            mod_ap(buf, wp + NP_TBL[ia], SHL(f->prev[ia], 16) + dstep + f->lfo[h], dstep + f->lfostep[h], count,
                   f->acc1);
        }
        {
            /* the damped delay: line 6 / 10, its signal back into acc1 through the low-pass */
            const int k6 = h ? 10 : 6;
            const int prev = f->prev[k6], cur = f->dl[k6];
            const int base = wp + NP_TBL[k6];
            const int nv = nvalid(count, cur);
            int lp = h ? s->lp_b : s->lp_a;
            if (prev != cur) {
                const int step = SHL(cur - prev, 10);
                mod_delay_block(buf, 0xffff, base, SHL(prev, 16) + step, step, count, f->tmp3, 0);
            }
            for (int i = 0; i < 64;) {
                const int widx = (base - i) & 0xffff;
                int n = imin(64 - i, widx + 1);
                const int16_t *src;
                if (prev != cur)
                    src = f->tmp3 + (63 - i);
                else if (i >= nv) {
                    const int ridx = (f->pos[k6] + wp - i) & 0xffff;
                    n = imin(ridx + 1, n);
                    src = buf + ridx;
                } else {
                    n = imin(nv - i, n);
                    src = SILENCE;
                }
                lp = np_lowpass_write(src, buf + widx, f->acc1 + i, n, lp, f->damp);
                i += n;
            }
            if (h)
                s->lp_b = lp;
            else
                s->lp_a = lp;
        }
        {
            /* the half allpass: line 7 / 11, its output into line 8 / 12 */
            const int k7 = h ? 11 : 7, k8 = h ? 12 : 8;
            const int prev = f->prev[k7], cur = f->dl[k7];
            const int b7 = wp + NP_TBL[k7], b8 = wp + NP_TBL[k8];
            const int nv = nvalid(count, cur);
            if (prev != cur) {
                const int step = SHL(cur - prev, 10);
                mod_delay_block(buf, 0xffff, b7, SHL(prev, 16) + step, step, count, f->tmp3, 0);
            }
            for (int i = 0; i < 64;) {
                const int r7 = (b7 - i) & 0xffff, r8 = (b8 - i) & 0xffff;
                int n = imin(imin(r7 + 1, r8 + 1), 64 - i);
                const int16_t *src;
                if (prev != cur)
                    src = f->tmp3 + (63 - i);
                else if (i >= nv) {
                    const int ridx = (f->pos[k7] + wp - i) & 0xffff;
                    n = imin(ridx + 1, n);
                    src = buf + ridx;
                } else {
                    n = imin(nv - i, n);
                    src = SILENCE;
                }
                np_allpass_half(src, buf + r7, buf + r8, f->acc1 + i, n);
                i += n;
            }
        }
    }
}

/* The output: each channel's seven taps summed into its buffer (a tap whose length is moving is read first into a
 * block of the scratch, reversed), mixed with the dry that is there. */
static void output(np_state *s, np_fast *f, int wp, unsigned count, int16_t *l, int16_t *r)
{
    for (int ch = 0; ch < (r ? 2 : 1); ch++) {
        int16_t *const out = ch == 0 ? l : r;
        const int k0 = 7 * ch;
        int same = 1;
        for (int j = 0; j < 7; j++)
            same &= f->prevtap[k0 + j] == f->tapdl[k0 + j];
        if (same) {
            tap_mix_block(s, wp, count, k0, out);
            continue;
        }
        const unsigned mix = ((unsigned)f->wet << 16) | (f->dry & 0xffff);
        int16_t *const rows = (int16_t *)f->acc0;
        const int16_t *moved[7];
        for (int j = 0; j < 7; j++) {
            const int prev = f->prevtap[k0 + j], cur = f->tapdl[k0 + j];
            if (prev != cur) {
                const int step = SHL(cur - prev, 10);
                moved[j] = rows + 64 * j;
                mod_delay_block(s->buf, 0xffff, wp + NP_TBL[TAPS.r[k0 + j].idx], SHL(prev, 16) + step, step, count,
                                rows + 64 * j, 0);
            } else
                moved[j] = 0;
        }
        const int16_t *taps[7];
        for (int i = 0; i < 64;) {
            int n = 64 - i;
            for (int j = 0; j < 7; j++) {
                if (moved[j])
                    taps[j] = moved[j] + (63 - i);
                else {
                    const int nv = nvalid(count, f->tapdl[k0 + j]);
                    if (nv <= i) {
                        const int idx = (f->tappos[k0 + j] + wp - i) & 0xffff;
                        n = imin(n, idx + 1);
                        taps[j] = s->buf + idx;
                    } else {
                        n = imin(n, nv - i);
                        taps[j] = SILENCE;
                    }
                }
            }
            np_tap_mix(taps, out + i, n, mix);
            i += n;
        }
    }
}

/* One modulator's value from a phase (16.16 of a turn), the shape (0x8000 - |s|) * s, x 0.25 clipped. */
static inline int tri(unsigned ph)
{
    const int s = (int16_t)(ph >> 16);
    const int a = s == -32768 ? 32767 : (s < 0 ? -s : s);
    return imin(imax(((0x8000 - a) * s) >> 13, -0x7fff), 0x7fff);
}

/* Every ring run this block writes, read once per 32-byte line first (no output changes): the OP-1's data cache
 * fetches no line on a write miss, so each 16-bit store into a line not in the cache goes to SDRAM on its own
 * (about 1,200 a block); after these reads they land in cached lines. Each run is the 64 samples below a write
 * head: the pre-delay's, lines 5-12's in buf, lines 1-4's in the 2K ring. */
static void touch_runs(const np_state *s, int wp)
{
    const volatile int16_t *const b = s->buf, *const g = s->ring;
    int16_t sink = 0;
    static const signed char at[5] = { 0, 16, 32, 48, 63 };   /* 128 bytes: five lines at most */
    for (int j = 0; j < 5; j++) {
        sink ^= b[(wp - at[j]) & 0xffff];
        for (int k = 5; k <= 12; k++)
            sink ^= b[(wp + NP_TBL[k] - at[j]) & 0xffff];
        for (int k = 1; k <= 4; k++)
            sink ^= g[(wp - 0x2276 + NP_TBL[k] - at[j]) & 0x7ff];
    }
    __asm__ volatile("" : : "r"(sink));
}

/* The settings into the block's coefficients (they change a little at a time: the size and the pre-delay slew),
 * then the whole block. */
void np_process(np_state *s, int16_t *l, int16_t *r, const int16_t *par)
{
    int16_t in[64];
    int ts;                                /* the pre-delay, slewed */
    int ss;                                /* the size, slewed */
    if (s->asleep) {
        input_mix_dc(s, l, r, in);
        for (int i = 0; i < 64; i++)
            if ((unsigned)((in[i] >> 1) + 8) > 16)
                goto wake;
        {
            np_fast *f = s->f;
            if (f->mix_par != par[3]) {
                f->mix_par = par[3];
                np_mix_gains(par[3], &f->dry, &f->wet);
                f = s->f;
            }
            const int g = f->dry;
            for (int i = 0; i < 64; i++)
                l[i] = (int16_t)imin(imax((l[i] * g) >> 15, -0x8000), 0x7fff);
            if (r)
                for (int i = 0; i < 64; i++)
                    r[i] = (int16_t)imin(imax((r[i] * g) >> 15, -0x8000), 0x7fff);
            return;
        }
    wake:
        s->asleep = 0;
        s->quiet = 0;
        s->count = 0;
        s->lp_b = 0;
        s->lp_a = 0;
        s->lp_pre = 0;
        s->pd_s = -1;
        ts = -1;
        ss = 0;
    } else {
        ts = s->pd_s;
        ss = s->size_s;
    }
    np_fast *const f = s->f;
    const int first = f->size == 0 || s->count == 0;
    for (int j = 0; j < 13; j++)
        f->prev[j] = f->dl[j];
    for (int j = 0; j < 14; j++)
        f->prevtap[j] = f->tapdl[j];
    const int p0 = imax(par[0], 0), p1 = imax(par[1], 0), p2 = imax(par[2], 0), p4 = imax(par[4], 0),
              p5 = imax(par[5], 0);

    /* the size: the lengths of every line */
    int size = ((p0 * 0xcccd) >> 15) + 0x3333;
    if (ss != 0 && (ss - size > 0x80 || size - ss > 0x80))
        size = ss + (size <= ss ? -0x80 : 0x80);
    s->size_s = size;
    if (f->size != size) {
        f->size = size;
        for (int j = 0; j < 12; j++) {
            const int dl = imax((LINE_COEF[j] * size * 2) >> 16, 1);
            f->dl[1 + j] = dl;
            f->pos[1 + j] = dl + NP_TBL[1 + j];
        }
        for (int j = 0; j < 14; j++) {
            const int dl = imax((TAPS.r[j].coef * size * 2) >> 16, 1);
            f->tapdl[j] = dl;
            f->tappos[j] = dl + NP_TBL[TAPS.r[j].idx];
        }
    }

    /* the pre-delay */
    int pd = (p4 * 0x2274) >> 15;
    if (ts >= 0 && (ts - pd > 0x10 || pd - ts > 0x10))
        pd = ts + (pd <= ts ? -0x10 : 0x10);
    s->pd_s = pd;
    if (f->predelay != pd) {
        f->predelay = pd;
        pd = imax(pd, 1);
        f->dl[0] = pd;
        f->pos[0] = pd;
    }

    /* the two modulators, a quarter turn apart: this block's value and the step a sample to the next block's */
    const int depth = (3 * p5) >> 3;
    for (int h = 0; h < 2; h++) {
        const unsigned ph = ((unsigned)h << 30) + s->phase;
        const int cur = (tri(ph) * depth) >> 7;
        const int nxt = (tri(ph + 0x429380) * depth) >> 7;
        int dl = nxt - cur;
        if (dl < 0)
            dl += 0x3f;
        f->lfo[h] = cur;
        f->lfostep[h] = dl >> 6;
    }

    /* the decay: the tank's feedback and the time the tail needs before the plate sleeps */
    if (f->decay_size != size || f->decay_par != p1) {
        f->decay_size = size;
        f->decay_par = p1;
        const int ix = p1 >> 10;
        const int dm = np_decay_ms[ix] + (((np_decay_ms[ix + 1] - np_decay_ms[ix]) * (p1 & 0x3ff)) >> 10);
        /* below 2^32: size <= 65534, so (size * 0x5455) >> 16 <= 21588, and that x 0x39da <= 319,718,280 */
        const unsigned q = (unsigned)((size * 0x5455) >> 16) * 0x39da / (unsigned)dm;
        int g = 0;
        if (q <= 0xfffff) {
            const int i = (q >> 10) & 0x3f;
            const int fr = q & 0x3ff;
            g = DECAY_GAIN[i] + (((DECAY_GAIN[i + 1] - DECAY_GAIN[i]) * fr) >> 10);
            g = imin(g, 0x7fff);
            g >>= q >> 16;
        }
        f->fb = g;
        f->hold = (unsigned)(dm * 441) / 5 + 0x8000;
    }

    /* the tone */
    if (f->tone_par != p2) {
        f->damp = (((p2 * p2) >> 15) * 0x7447 >> 15) + 0xbb8;
        f->tone_par = p2;
        f->tone = ((0x5cd7 * p2) >> 15) + 0x2328;
    }

    if (first)
        for (int j = 0; j < 13; j++)
            f->prev[j] = f->dl[j];
    if (first)
        for (int j = 0; j < 14; j++)
            f->prevtap[j] = f->tapdl[j];
    {
        int changed = 0;
        for (int j = 0; j < 13; j++)
            changed |= f->dl[j] != f->prev[j];
        for (int j = 0; j < 14; j++)
            changed |= f->tapdl[j] != f->prevtap[j];
        f->changed = changed;
    }

    if (f->mix_par != par[3]) {
        f->mix_par = par[3];
        np_mix_gains(par[3], &f->dry, &f->wet);
    }

    input_mix_dc(s, l, r, in);

    const int wp = s->wp;
    const unsigned count = s->count;
    touch_runs(s, wp);
    const unsigned peak = pre_delay(s, f, in, wp, count);
    diffusers(s, f, wp, count);
    tank(s, f, wp, count);
    output(s, f, wp, count, l, r);

    s->wp = wp - 0x40;
    s->count = count + 0x40 <= 0x10000 ? count + 0x40 : 0x10000;
    s->phase += 0x8527 << 7;
    if (peak <= 8) {
        s->quiet += 0x40;
    } else
        s->quiet = 0;
    s->asleep = (unsigned)(f->hold + s->pd_s) <= s->quiet;
}


/* sin of an angle in Q14 (0 to pi/2) by its Taylor series, Q14. 32-bit only: a <= 0x6488 keeps s2 <= 40427,
 * s3 <= 63504 and s3 x s2 < 2^32; s2 x p5 is split at p5's bit 14 (exact). */
static inline int sin_q14(int a)
{
    const int s2 = (a * a) >> 14;
    const int s3 = (a * s2) >> 14;
    const uint32_t p5 = ((uint32_t)s3 * (uint32_t)s2) >> 14;
    const uint32_t p7 = (uint32_t)s2 * (p5 >> 14) + (((uint32_t)s2 * (p5 & 0x3fff)) >> 14);
    return a + s3 / -6 + (int)p5 / 120 + (int)p7 / -5040;
}

/* The mix law: x (0..32767) x pi/2, *cos_out the dry's gain, *sin_out the wet's, Q15 (0x7fff at the ends). */
void np_mix_gains(int x, int32_t *cos_out, int32_t *sin_out)
{
    int sat = 0x7fff;
    int top = x < sat ? x : sat;
    top = top > 0 ? top : 0;
    const int a = (top * 0x6488) >> 15;          /* the angle, Q14 */
    if (x <= 0)
        *sin_out = 0;
    else {
        const int v = sin_q14(a);
        if (v <= 0x3fff)
            sat = v << 1;
        *sin_out = sat;
        if (x > 0x7ffe) {
            *cos_out = 0;
            return;
        }
    }
    {
        const int v = sin_q14(0x6488 - a);
        sat = 0x7fff;
        if (v <= 0x3fff)
            sat = v << 1;
        *cos_out = sat;
    }
}

/* A new instance: every line empty (count 0: no ring is read before it is written, so none is cleared), the
 * settings unknown. buf, ring and f are the caller's. */
void np_init(np_state *s)
{
    s->wp = 0;
    s->phase = 0;
    s->count = 0;
    s->lp_b = 0;
    s->lp_a = 0;
    s->lp_pre = 0;
    s->size_s = 0;
    s->quiet = 0;
    s->asleep = 0;
    s->dc = 0;
    s->pd_s = -1;
    np_fast *f = s->f;
    for (unsigned i = 0; i < sizeof *f / 4; i++)
        ((int32_t *)(void *)f)[i] = 0;
    f->decay_size = 0;
    f->size = 0;
    f->tone_par = -2;
    f->decay_par = -2;
    f->predelay = -2;
    f->mix_par = 0x10000;
}
