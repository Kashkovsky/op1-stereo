/* The channel strip's filter chain in one pass: cs_dsp.h's cs_chain_c bit for bit (harness/strip_check.py compares
 * them on bcore).
 *
 * void cs_chain_asm(int16_t *x, int n, cs_stage *st, int mask), n > 0, in place on the int16 bus (L1). st[0] HP,
 * st[1] LP, st[2] EQ (cs_stage: a1 +0, a2 +4, gq +8, m +12, dm +16, ic1 +20, ic2 +24, w +28, dw +32, and the glide
 * steps da1 +36, da2 +40, dgq +44; 48 bytes). n is a multiple of 4: four quarters, and before each the running
 * stages' a1, a2 and gq step by da1, da2, dgq (a glide; 0 when still).
 * mask: 1 HP, 2 LP, 4 EQ (the stages that run, in that order), 8 the fade (HP and LP mixed with their input by w).
 * Per sample: v = x << 8; for each stage: v3 = v - ic2; v1 = cs_dot2(a1, ic1, a2, v3); v2 = ic2 + cs_mul(8 v1, gq)
 * (HP, LP: g Q28), EQ ic2 + 2 cs_mul(v1, gq); ic1 = 2 v1 - ic1; ic2 = 2 v2 - ic2; HP y = v - (cs_mul(8 v1, m) + v2) (m = k
 * Q28); LP y = v2;
 * EQ m += dm, y = v + 16 cs_mul(v1, m); fade (HP, LP): w += dw, y = v + cs_mul(y - v, w); v = y. x = cs_out16(v)
 * (the (S) shift and the (RND) extraction). The states, m and w live in st and are written back every sample.
 * cs_mul is GCC's __builtin_bfin_mult_fr1x32x32 sequence; cs_dot2 the same with both products in one accumulator pair.
 * One loop per mask (the macros below), so a block fetches only the code of the stages it runs.
 * Registers: R0 v, R1 ic1, R2 ic2, R3 v3 / v2, R4 a1, R5 a2 / y, R6 gq / m / dw, R7 v1; P0 / P1 / P2 the stages, P4 x,
 * P5 the count, P3 the mask's loop (a table), LC0 the samples. M1 is never touched (R246 keeps a frame there). Host builds assemble it empty.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifdef __bfin__
	.text

/* \out = cs_mul(\a, \b) */
.macro CS_MUL a, b, out
	A1 = \a\().L * \b\().L (FU);
	A1 = A1 >> 16;
	A0 = \a\().H * \b\().H, A1 += \a\().H * \b\().L (M);
	A1 += \b\().H * \a\().L (M);
	A1 = A1 >>> 15;
	\out = (A0 += A1);
.endm

/* one stage on R0; \p its cs_stage, \kind 0 HP, 1 LP, 2 EQ, \fade 1: mixed with its input by w. Loads and stores ride
 * along with the multiplies (one P-register access per packet). \pre 1: the stage before this one has loaded its ic2
 * (R2), ic1 (R1), a1 (R4), a2 (R7) and gq (R6) already; \nxt (a stage without fade, after this one without fade):
 * load them for it in this stage's tail. a2 lives in R7 until v1 replaces it. */
.macro CS_STAGE p, kind, fade, pre=0, nxt=0
	.if \pre
	R3 = R0 - R2 (NS);                                   /* v3 */
	A1 = R4.L * R1.L (FU);                               /* v1 = cs_dot2(a1, ic1, a2, v3) */
	.else
	R2 = [\p + 24];
	R1 = [\p + 20];
	R3 = R0 - R2 (NS) || R4 = [\p + 0] || NOP;           /* v3 */
	R7 = [\p + 4];
	A1 = R4.L * R1.L (FU) || R6 = [\p + 8] || NOP;       /* v1 = cs_dot2(a1, ic1, a2, v3) */
	.endif
	A1 += R7.L * R3.L (FU);
	A1 = A1 >> 16;
	A0 = R4.H * R1.H, A1 += R4.H * R1.L (M);
	A0 += R7.H * R3.H, A1 += R7.H * R3.L (M);
	A1 += R1.H * R4.L (M);
	A1 += R3.H * R7.L (M);
	A1 = A1 >>> 15;
	R7 = (A0 += A1);
	.if \kind < 2
	R5 = R7 << 3;                                        /* HP, LP: 8 v1 against g Q28 (Q31's step) */
	A1 = R5.L * R6.L (FU);                               /* g v1 */
	.if \kind == 1
	.ifnc \nxt, 0
	A1 = A1 >> 16 || R4 = [\nxt + 0] || NOP;             /* the next stage's a1 */
	.else
	A1 = A1 >> 16;
	.endif
	.else
	A1 = A1 >> 16 || R4 = [\p + 12] || NOP;              /* m */
	.endif
	A0 = R5.H * R6.H, A1 += R5.H * R6.L (M);
	A1 += R6.H * R5.L (M);
	.else
	A1 = R7.L * R6.L (FU);                               /* g v1 */
	A1 = A1 >> 16 || R4 = [\p + 12] || NOP;              /* m */
	A0 = R7.H * R6.H, A1 += R7.H * R6.L (M);
	A1 += R6.H * R7.L (M) || R5 = [\p + 16] || NOP;      /* dm */
	.endif
	.if \kind == 1
	.ifnc \nxt, 0
	A1 = A1 >>> 15 || R6 = [\nxt + 8] || NOP;            /* the next stage's gq */
	.else
	A1 = A1 >>> 15;
	.endif
	.else
	A1 = A1 >>> 15;
	.endif
	R3 = (A0 += A1);
	.if \kind == 2
	R3 = R3 + R3 (NS);
	.endif
	R3 = R3 + R2 (NS);                                   /* v2 */
	R1 = R7 - R1 (NS);
	R1 = R1 + R7 (NS);                                   /* ic1 = 2 v1 - ic1 */
	R2 = R3 - R2 (NS) || [\p + 20] = R1 || NOP;
	.if \kind == 1
	.ifnc \nxt, 0
	R2 = R2 + R3 (NS) || R7 = [\nxt + 4] || NOP;         /* ic2 = 2 v2 - ic2; the next stage's a2 */
	.else
	R2 = R2 + R3 (NS);                                   /* ic2 = 2 v2 - ic2 */
	.endif
	.else
	R2 = R2 + R3 (NS);                                   /* ic2 = 2 v2 - ic2 */
	.endif
	.if \kind == 0
	A1 = R5.L * R4.L (FU) || [\p + 24] = R2 || NOP;      /* k v1: 8 v1 against k Q28 */
	.ifnc \nxt, 0
	A1 = A1 >> 16 || R2 = [\nxt + 24] || NOP;            /* the next stage's ic2, ic1, a2, a1, gq */
	A0 = R5.H * R4.H, A1 += R5.H * R4.L (M) || R1 = [\nxt + 20] || NOP;
	A1 += R4.H * R5.L (M) || R7 = [\nxt + 4] || NOP;
	A1 = A1 >>> 15 || R4 = [\nxt + 0] || NOP;
	R5 = (A0 += A1) || R6 = [\nxt + 8] || NOP;
	.else
	A1 = A1 >> 16;
	A0 = R5.H * R4.H, A1 += R5.H * R4.L (M);
	A1 += R4.H * R5.L (M);
	A1 = A1 >>> 15;
	R5 = (A0 += A1);
	.endif
	.if \fade
	R5 = R5 + R3 (NS) || R4 = [\p + 28] || NOP;          /* w */
	R5 = R0 - R5 (NS) || R6 = [\p + 32] || NOP;          /* dw; y = v - (k v1 + v2) */
	.else
	R5 = R5 + R3 (NS);
	R0 = R0 - R5 (NS);                                   /* y = v - (k v1 + v2) */
	.endif
	.endif
	.if \kind == 1
	.if \fade
	R5 = ROT R3 BY 0 || [\p + 24] = R2 || NOP;
	R4 = [\p + 28];
	R6 = [\p + 32];
	.else
	R0 = ROT R3 BY 0 || [\p + 24] = R2 || NOP;           /* y = v2 */
	.ifnc \nxt, 0
	R2 = [\nxt + 24];                                    /* the next stage's ic2, ic1 */
	R1 = [\nxt + 20];
	.endif
	.endif
	.endif
	.if \kind == 2
	R4 = R4 + R5 (NS) || [\p + 24] = R2 || NOP;          /* m += dm */
	A1 = R7.L * R4.L (FU) || [\p + 12] = R4 || NOP;
	A1 = A1 >> 16;
	A0 = R7.H * R4.H, A1 += R7.H * R4.L (M);
	A1 += R4.H * R7.L (M);
	A1 = A1 >>> 15;
	R5 = (A0 += A1);
	R5 <<= 4;
	.if \fade
	R5 = R5 + R0 (NS);                                   /* y = v + 16 m v1 */
	.else
	R0 = R5 + R0 (NS);                                   /* y = v + 16 m v1 */
	.endif
	.endif
	.if \fade
	R4 = R4 + R6 (NS);                                   /* w += dw */
	R5 = R5 - R0 (NS) || [\p + 28] = R4 || NOP;
	CS_MUL R5, R4, R5
	R0 = R0 + R5 (NS);                                   /* v + w (y - v) */
	.endif
.endm

/* a1 += da1, a2 += da2, gq += dgq of the stage at \p (a glide's step; 0 when still) */
.macro CS_STEP p
	R1 = [\p + 36];
	R2 = [\p + 0];
	R1 = R1 + R2 (NS) || R2 = [\p + 40] || NOP;
	R3 = [\p + 4];
	R2 = R2 + R3 (NS) || [\p + 0] = R1 || NOP;
	R1 = [\p + 44];
	R3 = [\p + 8];
	R1 = R1 + R3 (NS) || [\p + 4] = R2 || NOP;
	[\p + 8] = R1;
.endm

/* the loop of one mask: four quarters (LC1), each a glide step and n / 4 samples (LC0) */
.macro CS_LOOP name, hp, lp, eq, fade
.L\name:
	P3 = 4;
	LSETUP(.L\name\()_q, .L\name\()_qe) LC1 = P3;
.L\name\()_q:
	.if \hp
	CS_STEP P0
	.endif
	.if \lp
	CS_STEP P1
	.endif
	.if \eq
	CS_STEP P2
	.endif
	LSETUP(.L\name\()_s, .L\name\()_e) LC0 = P5;
.L\name\()_s:
	R0 = W[P4] (X);
	R0 <<= 8;
	.if \hp
	.if \lp && !\fade
	CS_STAGE P0, 0, 0, 0, P1
	.elseif \eq && !\fade
	CS_STAGE P0, 0, 0, 0, P2
	.else
	CS_STAGE P0, 0, \fade
	.endif
	.endif
	.if \lp
	.if \eq && !\fade
	CS_STAGE P1, 1, 0, \hp, P2
	.else
	CS_STAGE P1, 1, \fade, \hp && !\fade
	.endif
	.endif
	.if \eq
	CS_STAGE P2, 2, 0, (\hp || \lp) && !\fade
	.endif
	R0 = R0 << 8 (S);
	R0.L = R0 (RND);
.L\name\()_e:
	W[P4++] = R0;
.L\name\()_qe:
	NOP;
	JUMP.L .Lcs_out;
.endm

	.align 4
	.global _cs_chain_asm;
	.type _cs_chain_asm, STT_FUNC;
_cs_chain_asm:
	[--SP] = (R7:4, P5:3);
	R3 = [SP + 40];                        /* mask: the fourth argument (caller's SP + 12, + 28 for the push) */
	P4 = R0;
	R1 >>= 2;
	P5 = R1;                               /* samples a quarter */
	R0 = 15;
	R3 = R3 & R0;
	R1 = 3;
	R1 = R3 & R1;
	CC = R1 == 0;                          /* the fade only with HP or LP */
	IF !CC JUMP .Lcs_disp;
	R0 = 7;
	R3 = R3 & R0;
.Lcs_disp:
	P3 = R3;
	P0.L = .Lcs_tab;
	P0.H = .Lcs_tab;
	P0 = P0 + (P3 << 2);
	P3 = [P0];
	P0 = R2;
	P1 = R2;
	P1 += 48;
	P2 = P1;
	P2 += 48;
	JUMP (P3);
	CS_LOOP m1, 1, 0, 0, 0
	CS_LOOP m2, 0, 1, 0, 0
	CS_LOOP m3, 1, 1, 0, 0
	CS_LOOP m4, 0, 0, 1, 0
	CS_LOOP m5, 1, 0, 1, 0
	CS_LOOP m6, 0, 1, 1, 0
	CS_LOOP m7, 1, 1, 1, 0
	CS_LOOP m9, 1, 0, 0, 1
	CS_LOOP m10, 0, 1, 0, 1
	CS_LOOP m11, 1, 1, 0, 1
	CS_LOOP m13, 1, 0, 1, 1
	CS_LOOP m14, 0, 1, 1, 1
	CS_LOOP m15, 1, 1, 1, 1
.Lcs_out:
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _cs_chain_asm, .-_cs_chain_asm

/* void cs_post_asm(int16_t *x, int n, int32_t *r, int mode): cs_dsp.h's cs_post_c bit for bit. R4 g, R5 dg, R6 c,
 * R7 dc (r[0..3]); R0 x / work, R1 z, R2 |z| / the knee, R3 constants; P0 x, LC0 the samples. */
	.align 4
	.global _cs_post_asm;
	.type _cs_post_asm, STT_FUNC;
_cs_post_asm:
	[--SP] = (R7:4);
	P0 = R0;
	P1 = R1;
	P2 = R2;
	R3 = [SP + 28];                        /* mode (caller's SP + 12, + 16 for the push) */
	R4 = [P2 + 0];
	R5 = [P2 + 4];
	R6 = [P2 + 8];
	R7 = [P2 + 12];
	CC = R3 == 1;
	IF !CC JUMP .Lcs_lvl;
	LSETUP(.Lcs_d_s, .Lcs_d_e) LC0 = P1;
.Lcs_d_s:
	R0 = W[P0] (X);
	R4 = R4 + R5 (NS);                     /* g += dg */
	R6 = R6 + R7 (NS);                     /* c += dc */
	R1 = R0.L * R4.L (IS);
	R1 >>>= 9;                             /* z (g Q9) */
	R2 = ABS R1;
	R3 = 16384 (X);
	CC = R2 <= R3;
	IF CC JUMP .Lcs_d_g;                   /* below the knee: the identity */
	R3 = 40960 (Z);
	CC = R3 <= R2;
	IF CC JUMP .Lcs_d_top;
	R3 = 16384 (X);
	R2 = R2 - R3;                          /* h */
	R0 = R2.L * R2.L (FU);
	R0 >>= 15;                             /* h^2 */
	R0 = R0.L * R2.L (FU);
	R0 >>= 15;                             /* h^3 */
	R3 = 38836 (Z);
	R0 = R0.L * R3.L (FU);
	R0 >>= 15;
	R2 = R2 + R2;
	R2 = R2 - R0;
	R2 >>= 1;
	R3 = 16384 (X);
	R2 = R2 + R3;                          /* 16384 + (2 h - 8 h^3 / 6.75) / 2 */
	JUMP .Lcs_d_g;
.Lcs_d_top:
	R2 = 32767 (X);
.Lcs_d_g:
	R2 = R2.L * R6.L (FU);
	R2 >>= 14;                             /* knee x c */
	R0 = -R2;
	CC = R1 < 0;
	IF CC R2 = R0;
	R2 = R2 << 16 (S);
	R2 >>>= 16;                            /* sat16 */
.Lcs_d_e:
	W[P0++] = R2;
	JUMP .Lcs_p_out;
.Lcs_lvl:
	LSETUP(.Lcs_l_s, .Lcs_l_e) LC0 = P1;
.Lcs_l_s:
	R0 = W[P0] (X);
	R6 = R6 + R7 (NS);                     /* c += dc */
	R1 = R0.L * R6.L (IS);
	R1 = R1 << 3 (S);
	R1 >>>= 16;                            /* sat16(x c >> 13) */
.Lcs_l_e:
	W[P0++] = R1;
.Lcs_p_out:
	[P2 + 0] = R4;
	[P2 + 8] = R6;
	(R7:4) = [SP++];
	RTS;
	.size _cs_post_asm, .-_cs_post_asm

/* void cs_eq1_asm(int32_t *out, const int32_t *w, const int32_t *const *tab, int half): cs_eq1_c bit for bit
 * (.Lcs_lerp per table); half 0 out[3] = kq, out[4] = g; half 1 the rest from them. w = { FREQ,
 * GAIN, Q }, tab = { kq, g, (1 / A, A - 1 / A) interleaved }. out = { 2^24 + 2 cs_mul(g, g + k), 8 g, 16 cs_mul(kq,
 * A - 1 / A) }, k = 16 cs_mul(kq, 1 / A). A table value at word p: t[i] + cs_mul(t[i + s] - t[i], (p & 127) << 24),
 * i = (p >> 7) s (the fraction 0 adds 0, as the C's shortcut). */
/* R0 = the table value at word R1 of the table at P0 with stride R2 bytes x 4 (a leaf: R1..R3, P2, A0, A1) */
	.align 4
.Lcs_lerp:
	R1 >>= 7;
	R1 *= R2;
	P2 = R1;
	R1 = R3 << 25;
	R1 >>= 1;                                  /* (p & 127) << 24 */
	P2 = P0 + (P2 << 2);
	R0 = [P2];
	P2 = P2 + (P1 << 2);
	R3 = [P2];
	R3 = R3 - R0;
	CS_MUL R3, R1, R3
	R0 = R0 + R3;
	RTS;
	.align 4
	.global _cs_eq1_asm;
	.type _cs_eq1_asm, STT_FUNC;
_cs_eq1_asm:
	[--SP] = (R7:4, P5:3);
	[--SP] = RETS;
	P3 = R0;                                   /* out: d, 8 g, m, kq, g */
	P4 = R1;                                   /* w */
	P5 = R2;                                   /* tab */
	R0 = [SP + 44];                            /* half (caller's SP + 12, + 32 for the pushes) */
	CC = R0 == 0;
	IF !CC JUMP .Lcs_eq1b;
	R2 = 1;                                    /* first half: kq and g */
	P1 = 1;
	R1 = [P4 + 8];                             /* Q */
	R3 = R1;
	P0 = [P5 + 0];
	CALL .Lcs_lerp;
	[P3 + 12] = R0;                            /* kq */
	R1 = [P4 + 0];                             /* FREQ */
	R3 = R1;
	P0 = [P5 + 4];
	R2 = 1;
	CALL .Lcs_lerp;
	[P3 + 16] = R0;                            /* g */
	JUMP .Lcs_eq1_out;
.Lcs_eq1b:                                     /* second half: 1 / A, A - 1 / A and the products */
	R5 = [P3 + 12];
	R6 = [P3 + 16];
	R4 = [P4 + 4];                             /* GAIN */
	R1 = R4;
	R3 = R4;
	P0 = [P5 + 8];
	R2 = 2;
	P1 = 2;
	CALL .Lcs_lerp;
	R7 = R0;                                   /* 1 / A */
	CS_MUL R5, R7, R7
	R7 <<= 4;                                  /* k */
	R7 = R6 + R7;
	CS_MUL R6, R7, R7
	R7 <<= 1;
	R0 = 1;
	R0 <<= 24;
	R7 = R7 + R0;
	[P3 + 0] = R7;                             /* d */
	R7 = R6 << 3;
	[P3 + 4] = R7;                             /* 8 g */
	P0 += 4;
	R1 = R4;
	R3 = R4;
	R2 = 2;
	CALL .Lcs_lerp;                            /* A - 1 / A */
	CS_MUL R5, R0, R7
	R7 <<= 4;
	[P3 + 8] = R7;                             /* m */
.Lcs_eq1_out:
	RETS = [SP++];
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _cs_eq1_asm, .-_cs_eq1_asm

/* void cs_eq2_asm(int32_t *out, int32_t d, int32_t gq, const int32_t *rcp): cs_eq2_c bit for bit: d normalised into
 * [2^30, 2^31) (SIGNBITS: the C's shift count), the seed, two Newton steps, a1 = r >> (6 - s), a2 = 2 cs_mul(a1, gq) */
	.align 4
	.global _cs_eq2_asm;
	.type _cs_eq2_asm, STT_FUNC;
_cs_eq2_asm:
	[--SP] = (R7:4);
	P0 = R0;
	R7 = R2;                                   /* gq */
	R4.L = SIGNBITS R1;
	R4 = R4.L (Z);                             /* s */
	R5 = LSHIFT R1 BY R4.L;                    /* d << s */
	R0 = [SP + 28];                            /* rcp (caller's SP + 12, + 16 for the push) */
	P1 = R0;
	R0 = 1;
	R0 <<= 30;
	R1 = R5 - R0;
	R1 >>= 24;
	R1 <<= 2;
	P2 = R1;
	P2 = P2 + P1;
	R6 = [P2];                                 /* r */
	P1 = 2;
	LSETUP(.Lcs_n_s, .Lcs_n_e) LC0 = P1;
.Lcs_n_s:
	CS_MUL R5, R6, R1                          /* e */
	R0 = 1;
	R0 <<= 31;
	R1 = R0 - R1;
	CS_MUL R6, R1, R6
	R6 <<= 1;
	R0 = 1;
	R0 <<= 31;
	R0 += -1;
	CC = R6 < 0;
	IF CC R6 = R0;
.Lcs_n_e:
	NOP;
	R0 = -6;
	R0 = R0 + R4;                              /* s - 6: a right shift by 6 - s */
	R6 = ASHIFT R6 BY R0.L;
	[P0 + 0] = R6;                             /* a1 */
	CS_MUL R6, R7, R6
	R6 <<= 1;                                  /* a2 = 2 cs_mul(a1, gq): gq stays Q30 (2 gq wraps for g > 1, f > 11,025 Hz) */
	[P0 + 4] = R6;                             /* a2 */
	(R7:4) = [SP++];
	RTS;
	.size _cs_eq2_asm, .-_cs_eq2_asm

	.section .rodata
	.align 4
.Lcs_tab:                                  /* by mask; 8 and 12 never come (the fade bit is cleared without HP or LP) */
	.long .Lcs_out, .Lm1, .Lm2, .Lm3, .Lm4, .Lm5, .Lm6, .Lm7
	.long .Lcs_out, .Lm9, .Lm10, .Lm11, .Lm4, .Lm13, .Lm14, .Lm15
#endif
