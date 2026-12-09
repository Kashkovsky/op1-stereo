/* The new plate (PLATE's default mode; CLASSIC is plate_dsp.c): a pre-delay, four input diffusers and a tank of two
 * halves (a modulated allpass, a damped delay, a half allpass and a delay each, crossed into each other), seven output
 * taps a channel. Ported from another creator's plate reverb with the author's permission (README.md, PROVENANCE.md).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef NEWPLATE_DSP_H
#define NEWPLATE_DSP_H
#include <stdint.h>

/* The block's working set (0x508 bytes; in the L1 pool when the core gives it, newplate.c): the line lengths, the
 * block's coefficients and the scratch rows. Lines: 0 pre-delay, 1-4 the input diffusers, 5 and 9 the modulated
 * allpasses, 6 and 10 the damped delays, 7 and 11 the half allpasses, 8 and 12 the cross returns.
 * pos[j] = dl[j] + NP_TBL[j]: where line j is read from. */
typedef struct {
    int32_t dl[13];                        /* 0x000 the lines' lengths now */
    int32_t prev[13];                      /* 0x034 and at the start of this block */
    int32_t prevtap[14];                   /* 0x068 the output taps' lengths at the start of this block */
    int32_t changed;                       /* 0x0a0 any length differs (written, not read) */
    int32_t pos[13];                       /* 0x0a4 */
    int32_t tapdl[14];                     /* 0x0d8 the output taps' lengths */
    int32_t tappos[14];                    /* 0x110 */
    int32_t lfo[2];                        /* 0x148 the two modulators (a quarter turn apart) at the block's start */
    int32_t lfostep[2];                    /* 0x150 and their step a sample */
    int32_t fb;                            /* 0x158 the tank's feedback */
    int32_t damp;                          /* 0x15c the damping low-pass's coefficient */
    int32_t tone;                          /* 0x160 the input low-pass's coefficient */
    int32_t dry, wet;                      /* 0x164 0x168 the mix gains (cos, sin) */
    int32_t size;                          /* 0x16c the size the lengths were made for */
    int32_t predelay;                      /* 0x170 */
    int32_t decay_size, decay_par;         /* 0x174 0x178 what the feedback was made for */
    int32_t tone_par;                      /* 0x17c */
    int32_t mix_par;                       /* 0x180 */
    int32_t hold;                          /* 0x184 the samples of quiet input the tail needs before the plate sleeps */
    int32_t acc0[64];                      /* 0x188 the signal through the pre-delay and the diffusers */
    int32_t acc1[64];                      /* 0x288 the signal through one tank half */
    int16_t d8[64];                        /* 0x388 the cross returns, read before the halves write */
    int16_t d12[64];                       /* 0x408 */
    int16_t tmp3[64];                      /* 0x488 a tap read with a moving length */
} np_fast;
_Static_assert(sizeof(np_fast) == 0x508, "np_fast layout");

/* One instance (0x38 bytes). */
typedef struct {
    int16_t *buf;                          /* 0x00 the 64K-sample ring */
    int32_t wp;                            /* 0x04 write position, down 64 a block */
    uint32_t count;                        /* 0x08 samples written, up to 0x10000 */
    uint32_t phase;                        /* 0x0c the modulators' phase */
    int32_t lp_pre;                        /* 0x10 the pre-delay low-pass */
    int32_t lp_a, lp_b;                    /* 0x14 0x18 the two halves' damping states */
    int32_t size_s;                        /* 0x1c the size, slewed */
    int32_t pd_s;                          /* 0x20 the pre-delay, slewed (-1 none yet) */
    int16_t *ring;                         /* 0x24 the 2K ring of the diffusers */
    np_fast *f;                            /* 0x28 the working set (set before every block) */
    uint32_t quiet;                        /* 0x2c samples of near-silence */
    int32_t asleep;                        /* 0x30 */
    int32_t dc;                            /* 0x34 the input's DC estimate */
} np_state;

#define NP_RING 65536u                     /* samples in buf */
#define NP_RING2 2048u                     /* samples in ring */

/* The parameter words np_process reads, 0..32767 each (newplate.c maps PLATE's knobs onto them). */
enum { NP_SIZE, NP_DECAY, NP_TONE, NP_MIX, NP_PRE, NP_MOD, NP_PARS };
#define NP_DEFAULT_SIZE 19660
#define NP_DEFAULT_MOD 9830

/* s->buf, s->ring and s->f set; no ring needs clearing (a line reads 0 until count says it has been written) */
void np_init(np_state *s);
void np_process(np_state *s, int16_t *l, int16_t *r, const int16_t *par);   /* r = 0: mono; 64 samples in place */
void np_mix_gains(int x, int32_t *cos_out, int32_t *sin_out);               /* the mix law, Q15 */
extern const uint16_t np_decay_ms[33];                                      /* the decay word's time: 32 steps */

/* Block kernels: newplate_kern.S on the Blackfin, newplate_kernc.c elsewhere (the same arithmetic). Reads and writes
 * walk down (W[P--]) unless said. */
void np_allpass(const int16_t *in, int16_t *out, int32_t *acc, int n, int g);
void np_tap_mix(const int16_t *const *taps, int16_t *io, int n, uint32_t mix);
void np_mod_allpass(const int16_t *a, const int16_t *b, int16_t *out, int32_t *acc, int n, uint32_t frac, int step);
void np_lerp(const int16_t *a, const int16_t *b, int16_t *out, int n, uint32_t frac, int step, int dir);
void np_lerp_fast(const int16_t *src, int16_t *out, int pos, int step, int dir);
int np_lowpass_write(const int16_t *src, int16_t *dst, int32_t *acc, int n, int lp, int c);
void np_allpass_half(const int16_t *src, int16_t *w1, int16_t *w2, const int32_t *acc, int n);
uint32_t np_input_lowpass(const int16_t *in, const int16_t *in2, int16_t *dst, const int16_t *src, int32_t *acc, int n,
                          int lp, int c);
void np_scale_add(const int32_t *a, const int16_t *s, int32_t *dst, int g);

#endif
