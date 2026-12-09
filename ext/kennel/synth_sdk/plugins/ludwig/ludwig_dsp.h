/* ludwig_dsp.h (from the DRIFT piano prototype's pv_dsp.h, OP1-Emulator run/drift-piano-2026-11-14/proto). Packed complex int16 (re in the low half, im in the high half) and the Blackfin vector operations the voice uses.
 * On the Blackfin: GCC's fract2x16 builtins (one instruction each). On the host: the same arithmetic in C, so host
 * renders equal Blackfin output: fractional multiplies round to nearest with ties to even (RND_MOD = 0, the reset
 * state), mult_fr2x16 truncates (its (T) form), adds and subtracts saturate per half, shifts are arithmetic.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission. */
#ifndef LUDWIG_DSP_H
#define LUDWIG_DSP_H
#include <stdint.h>

#if defined(__bfin__)
typedef short c16 __attribute__((vector_size(4)));
#define c_cmul(a, b) __builtin_bfin_cmplx_mul((a), (b))              /* (ar br - ai bi, ar bi + ai br), Q15, rounded */
#define c_add(a, b) __builtin_bfin_add_fr2x16((a), (b))
#define c_sub(a, b) __builtin_bfin_sub_fr2x16((a), (b))
#define c_mul(a, b) __builtin_bfin_mult_fr2x16((a), (b))              /* per half, Q15, truncated */
#define c_shr(a, n) __builtin_bfin_shl_fr2x16((a), (short)-(n))       /* per half, arithmetic, n >= 0 */
#define c_pack(re, im) __builtin_bfin_compose_2x16((short)(im), (short)(re))
#define c_re(a) ((int32_t)__builtin_bfin_extract_lo(a))
#define c_im(a) ((int32_t)__builtin_bfin_extract_hi(a))
#define c_zero() c_pack(0, 0)
#else
typedef uint32_t c16;
static inline int32_t c_lo(c16 a) { return (int16_t)(a & 0xffff); }
static inline int32_t c_hi(c16 a) { return (int16_t)(a >> 16); }
static inline int32_t c_s(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
static inline c16 c_pack(int32_t re, int32_t im) { return ((uint32_t)(uint16_t)im << 16) | (uint16_t)re; }
static inline int32_t c_rnd(int64_t acc)                 /* fractional accumulator (products << 1) -> 16 bits */
{
    if (acc > 0x7fffffffLL) acc = 0x7fffffffLL; else if (acc < -0x80000000LL) acc = -0x80000000LL;
    int64_t hi = acc >> 16; int32_t lo = (int32_t)(acc & 0xffff);
    if (lo > 0x8000 || (lo == 0x8000 && (hi & 1))) hi++;
    return c_s((int32_t)hi);
}
static inline c16 c_cmul(c16 a, c16 b)
{
    int64_t ar = c_lo(a), ai = c_hi(a), br = c_lo(b), bi = c_hi(b);
    return c_pack(c_rnd(2 * (ar * br - ai * bi)), c_rnd(2 * (ar * bi + ai * br)));
}
static inline c16 c_add(c16 a, c16 b) { return c_pack(c_s(c_lo(a) + c_lo(b)), c_s(c_hi(a) + c_hi(b))); }
static inline c16 c_sub(c16 a, c16 b) { return c_pack(c_s(c_lo(a) - c_lo(b)), c_s(c_hi(a) - c_hi(b))); }
static inline c16 c_mul(c16 a, c16 b)
{
    int32_t r = (c_lo(a) * c_lo(b)) >> 15, i = (c_hi(a) * c_hi(b)) >> 15;   /* (T): 2ab >> 16 */
    return c_pack(c_s(r), c_s(i));
}
static inline c16 c_shr(c16 a, int n) { return c_pack(c_lo(a) >> n, c_hi(a) >> n); }
#define c_re(a) c_lo(a)
#define c_im(a) c_hi(a)
#define c_zero() ((c16)0)
#endif
#endif
