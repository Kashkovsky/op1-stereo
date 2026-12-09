/* VOX's filter bank for one band over a block, on Blackfin's two MACs: vox_dsp.h's vx_bank_c, bit for bit
 * (vox_kern_cmp.py runs both on bcore and compares every output word, sum and state).
 *
 * void vx_bank(vx_band *b, const uint32_t *x, uint32_t *t, int32_t *out, int32_t *sums)
 *   R0 b, R1 x, R2 t, [SP + 12] out, [SP + 16] sums at entry. vx_band offsets: 0 lp1m, 4 lp1c, 8 lp2m, 12 lp2c,
 *   16 bp1m, 20 bp1c, 24 bp2m, 28 bp2c, 32 coef (q.H | f.L), 36 g, 40 dg.
 *   t[-1] and t[64] must be writable / readable scratch (the store runs one sample behind, the last loop's load one
 *   ahead): vox.c gives t a word of guard on each side.
 *
 * Every word holds the carrier in its high half and the modulator in its low half, so one dual-MAC instruction runs
 * both lanes of a Chamberlin stage with the same coefficients. Stage loop, per sample (8 packets):
 *   R3 = L = hi(A += P f) (T: the integrators lp are the accumulators); R2 = X - P (S); R2 = R2 q (T);
 *   R2 = R2 - L (S); R1:R0 = R2 f (32-bit products); bp += R1 / R0 (S);
 *   P = PACK(bp_c.H, bp_m.H) (the stage's output and the next sample's P).
 * Registers in the stage loop: R7 bp carrier, R6 bp modulator, R5 coef, R4 P, R3 L, R2 x / h, R1:R0 products,
 * A1 / A0 the carrier / modulator lp, I0 in, I1 out (one behind). Sum loop (6 packets a sample): R7 g, R6 dg,
 * R5 0x00010001, R4 |y|, R2 y, R1 the carrier x gain, R0 out[i]; A1 / A0 the |carrier| / |modulator| sums, I0 t,
 * I2 / I3 out read / write. M1 is never written (PmSynth keeps a frame pointer in it across the input hook: amp.c).
 * Host builds assemble it empty: vox_dsp.h runs vx_bank_c there.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifdef __bfin__
	.text
	.align 4
	.global _vx_bank;
	.type _vx_bank, STT_FUNC;
_vx_bank:
	[--SP] = (R7:4, P5:3);
	P5 = R0;                                                /* b */
	P4 = R2;                                                /* t */
	P3 = R1;                                                /* x */
	R5 = [P5 + 32];                                         /* q | f */
	P0 = 64;
	/* ---- stage 1: x -> t ---- */
	R0 = [P5 + 0];
	A0 = R0;
	R1 = [P5 + 4];
	A1 = R1;
	R6 = [P5 + 16];
	R7 = [P5 + 20];
	R4 = PACK(R7.H, R6.H);
	I0 = P3;
	R0 = P4;
	R0 += -4;
	I1 = R0;
	LSETUP(.Lvx_s1, .Lvx_e1) LC0 = P0;
.Lvx_s1:
	R3.H = (A1 += R4.H * R5.L), R3.L = (A0 += R4.L * R5.L) (T) || [I1++] = R4 || R2 = [I0++];
	R2 = R2 -|- R4 (S);
	R2.H = R2.H * R5.H, R2.L = R2.L * R5.H (T);
	R2 = R2 -|- R3 (S);
	R1 = R2.H * R5.L, R0 = R2.L * R5.L;
	R7 = R7 + R1 (S);
	R6 = R6 + R0 (S);
.Lvx_e1:
	R4 = PACK(R7.H, R6.H);
	[I1++] = R4;
	R0 = A0;
	[P5 + 0] = R0;
	R1 = A1;
	[P5 + 4] = R1;
	[P5 + 16] = R6;
	[P5 + 20] = R7;
	/* ---- stage 2: t -> t (the store runs one sample behind the load) ---- */
	R0 = [P5 + 8];
	A0 = R0;
	R1 = [P5 + 12];
	A1 = R1;
	R6 = [P5 + 24];
	R7 = [P5 + 28];
	R4 = PACK(R7.H, R6.H);
	I0 = P4;
	R0 = P4;
	R0 += -4;
	I1 = R0;
	LSETUP(.Lvx_s2, .Lvx_e2) LC0 = P0;
.Lvx_s2:
	R3.H = (A1 += R4.H * R5.L), R3.L = (A0 += R4.L * R5.L) (T) || [I1++] = R4 || R2 = [I0++];
	R2 = R2 -|- R4 (S);
	R2.H = R2.H * R5.H, R2.L = R2.L * R5.H (T);
	R2 = R2 -|- R3 (S);
	R1 = R2.H * R5.L, R0 = R2.L * R5.L;
	R7 = R7 + R1 (S);
	R6 = R6 + R0 (S);
.Lvx_e2:
	R4 = PACK(R7.H, R6.H);
	[I1++] = R4;
	R0 = A0;
	[P5 + 8] = R0;
	R1 = A1;
	[P5 + 12] = R1;
	[P5 + 24] = R6;
	[P5 + 28] = R7;
	/* ---- sums and the carrier lane x gain into out ---- */
	R0 = [SP + 40];                                         /* out: 12 + 7 x 4 (R7:4, P5:3 pushed) */
	I2 = R0;
	I3 = R0;
	R7 = [P5 + 36];
	R6 = [P5 + 40];
	R5.L = 1;
	R5.H = 1;
	A1 = A0 = 0;
	I0 = P4;
	R2 = [I0++];
	LSETUP(.Lvx_s3, .Lvx_e3) LC0 = P0;
.Lvx_s3:
	R4 = ABS R2 (V) || R0 = [I2++];
	A1 += R4.H * R5.H, A0 += R4.L * R5.L (IS);
	R1 = R2.H * R7.H || R2 = [I0++];
	R1 >>>= 14;
	R0 = R0 + R1 (NS);
.Lvx_e3:
	R7 = R7 + R6 (NS) || [I3++] = R0;
	[P5 + 36] = R7;
	P0 = [SP + 44];                                         /* sums */
	R0 = A0;
	[P0 + 0] = R0;
	R1 = A1;
	[P0 + 4] = R1;
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _vx_bank, .-_vx_bank

/* uint32_t vx_saw_add(int32_t *acc, uint32_t p, uint32_t d, uint32_t ri, int32_t g, int32_t dg): vox_dsp.h's
 * vx_saw_add_c, bit for bit (vox_kern_cmp.py): 64 samples of a saw (phase p, increment d) times the gain in g's high
 * half (Q15, -32767..32767; g += dg after each sample) added into acc, with the polyBLEP correction at each wrap;
 * returns the phase. R0 acc[i], R1 p, R2 d, R3 the product, R4 dg, R5 g, R6 scratch, R7 0x80000000 (the saw is the
 * high half of p ^ R7), P0 acc, P1 acc's start, P3 ri; the wrap branch is taken twice a period at most. 8 packets a
 * sample: the gain's step rides with the store. */
	.align 4
	.global _vx_saw_add;
	.type _vx_saw_add, STT_FUNC;
_vx_saw_add:
	[--SP] = (R7:4, P5:3);
	P3 = [SP + 40];                                         /* ri */
	R5 = [SP + 44];                                         /* g */
	R4 = [SP + 48];                                         /* dg */
	P0 = R0;
	P1 = R0;
	R7 = 1;
	R7 <<= 31;
	P2 = 64;
	LSETUP(.Lvs_s, .Lvs_e) LC0 = P2;
.Lvs_s:
	R1 = R1 + R2 (NS);
	R3 = R1 ^ R7;
	R3 = R3.H * R5.H || R0 = [P0];
	R3 >>>= 16;
	R0 = R0 + R3 (NS);
	CC = R1 < R2 (IU);
	IF !CC JUMP .Lvs_st (BP);
	CC = P3 == 0;
	IF CC JUMP .Lvs_st;
	R3 = R1 >> 14;                                          /* x = ((p >> 14) ri) >> 17 */
	R6 = P3;
	R3 *= R6;
	R3 >>= 17;
	R6 = R3;
	R6 *= R3;
	R6 >>>= 15;                                             /* x2 = x x >> 15 */
	R3 = R3 + R3;
	R3 = R3 - R6;                                           /* 2x - x2: 0..32768 */
	R3.L = R3.L - R7.H (NS);                                /* - 32768: -32768..0, a 16-bit word */
	R3 = R3.L * R5.H (IS);
	R3 >>>= 15;                                             /* ((2x - x2 - 32768) g) >> 15 */
	R0 = R0 - R3;
	CC = P0 == P1;
	IF CC JUMP .Lvs_st;
	R6 = R6.L * R5.H (IS);
	R6 >>>= 15;
	R3 = [P0 + -4];
	R3 = R3 - R6;
	[P0 + -4] = R3;
.Lvs_st:
.Lvs_e:
	R5 = R5 + R4 (NS) || [P0++] = R0;
	R0 = R1;
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _vx_saw_add, .-_vx_saw_add
#endif
