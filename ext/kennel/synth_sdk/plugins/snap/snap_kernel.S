/* SNAP's Blackfin kernels, each snap_dsp.h's C reference bit for bit (snap_kernel_cmp.py checks all five on bcore).
 *
 * 1. void sn_dupdate_asm(uint32_t *d, const int16_t *cur, int n, int tmax): the incremental YIN update
 *   for t = 1..tmax: e = cur[0] - cur[-t], f = cur[-n] - cur[-n-t], d[t] += e*e - f*f
 * Why it is exact: the samples are AGC'd and clipped to +-2047, so e and f fit 16 bits (a vector subtract with no
 * saturation gives them in the two halves) and e*e - f*f (< 2^24 in magnitude) is the integer dual-MAC result
 * A0 = e*e, A0 -= f*f (IS); the C's (e - f)(e + f) is the same number, and both add it to d[t] modulo 2^32.
 * Registers: R7 = cur[-n] (high) | cur[0] (low); R0 the pair (cur[-n-t] | cur[-t]) loaded one lag ahead through I1 / I0;
 * P0 &d[t]; R1..R3, A0 scratch; LC0 the lag loop. Five packets a lag.
 *
 * 2. void sn_seg_asm(sn_seg_t *g): one run of an output stream without formant shift (sn_seg_c). Grain a in the low
 * halves, grain b in the high: R0 holds the pair of samples (rb[k+i] | ra[k+i]) loaded through I1 / I0, R4..R7 the
 * packed weights, so one dual MAC per tap gives both grains (A0 a, A1 b); A >>> 14 and a saturating (IS) extraction
 * are sn_clip16(sum >> 14); R2.L = yb - ya (S) is sn_clip16(yb - ya); the 16 x 16 (IS) products and arithmetic shifts are
 * the C's. y << 16 (S) leaves sat16(y) in the high half for the gain (gq's high half). P1 xf, P2 ph, P3 dph, P4 gq,
 * P5 dg, I2 acc, M0 = -6 (the taps' pointers back three samples). M1 is never touched (R246 keeps a frame there).
 *
 * 3. void sn_segf_asm(sn_segf_t *g): the same with FORMANT (sn_segf_c): each grain's read moves by rho a sample, so
 * per sample and grain: the sample index (fa >> 16) and the weight row (fa >> 10 & 63, 8 bytes) are worked out, the four
 * taps loaded (R0, R3 the samples, R1, R2 the weights) and two dual MACs plus A0 += A1 give the sum; A0 >>> 14 and the
 * (IS) extraction are sn_clip16(sum >> 14), ya to R7.L, yb (through A1: only A1 goes to a high half) to R7.H; then the crossfade and gain as in 2. M0 the ring,
 * P1 xf, P2 sn_crt, R4 fa, R5 fb, R6 rho, I1 ph (+= M3 dph), I3 gq (+= M2 dg), I2 acc. M1 is never touched.
 * 4. void sn_seg2_asm(sn_seg_t *g): sn_seg_asm's grains with a window per grain (sn_seg2_c, downshift intervals): grain
 * a's weight xf[pha >> 15] (I3, += M3 dpha, which may be negative or 0), grain b's xf[ph >> 15] (P2 += P3); the two
 * loaded into R3 (b high, a low), one dual MAC, A0 += A1, >>> 15 and the (IS) extraction are sat16((ya wa + yb wb) >> 15);
 * then the gain as in 2 (no unity path). Offsets 56, 60 hold pha, dpha.
 * 5. void sn_segf2_asm(sn_segf_t *g): sn_segf_asm's grains with the two windows of 4 (pha in P4, dpha in P5, offsets
 * 48, 52; P4, P5 saved).
 * Host builds assemble it empty.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifdef __bfin__
	.text
	.align 4
	.global _sn_dupdate_asm;
	.type _sn_dupdate_asm, STT_FUNC;
_sn_dupdate_asm:
	[--SP] = (R7:7);
	R3 = [SP + 16];            /* tmax (fourth argument: caller's SP + 12, + 4 for the push) */
	CC = R3 <= 0;
	IF CC JUMP .Lsn_out;
	P0 = R0;
	P0 += 4;                   /* &d[1] */
	P1 = R1;
	R2 <<= 1;                  /* n in bytes */
	R0 = R1 - R2;              /* &cur[-n] */
	P2 = R0;
	R7.L = W[P1];
	R7.H = W[P2];
	R1 += -2;
	I0 = R1;                   /* &cur[-1] */
	R0 += -2;
	I1 = R0;                   /* &cur[-n-1] */
	R0.L = W[I0--];
	R0.H = W[I1--];
	P1 = R3;
	LSETUP(.Lsn_s, .Lsn_e) LC0 = P1;
.Lsn_s:
	R1 = R7 -|- R0 || R3 = [P0] || R0.L = W[I0--];
	A0 = R1.L * R1.L (IS) || R0.H = W[I1--];
	R2 = (A0 -= R1.H * R1.H) (IS);
	R3 = R3 + R2;
.Lsn_e:
	[P0++] = R3;
.Lsn_out:
	(R7:7) = [SP++];
	RTS;
	.size _sn_dupdate_asm, .-_sn_dupdate_asm

	.align 4
	.global _sn_seg_asm;
	.type _sn_seg_asm, STT_FUNC;
_sn_seg_asm:
	[--SP] = (R7:4, P5:3);
	[--SP] = R0;               /* the struct, for gq at the end */
	P0 = R0;
	R1 = [P0 + 48];            /* n */
	CC = R1 <= 0;
	IF CC JUMP .Lsg_out;
	R2 = [P0 + 0];
	I0 = R2;
	R2 = [P0 + 4];
	I1 = R2;
	R4 = [P0 + 8];
	R5 = [P0 + 12];
	R6 = [P0 + 16];
	R7 = [P0 + 20];
	P2 = [P0 + 24];
	P3 = [P0 + 28];
	P4 = [P0 + 32];
	P5 = [P0 + 36];
	P1 = [P0 + 40];
	R2 = [P0 + 44];
	I2 = R2;
	R3 = [P0 + 52];            /* unity */
	M0 = -6 (X);
	R0.L = W[I0++];
	R0.H = W[I1++];
	P0 = R1;
	CC = R3 == 0;
	IF CC JUMP .Lsg_gain;
	LSETUP(.Lsu_s, .Lsu_e) LC0 = P0;
.Lsu_s:
	A1 = R0.H * R4.H, A0 = R0.L * R4.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R5.H, A0 += R0.L * R5.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R6.H, A0 += R0.L * R6.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R7.H, A0 += R0.L * R7.L (IS) || I0 += M0 || NOP;
	A0 = A0 >>> 14 || I1 += M0 || NOP;
	A1 = A1 >>> 14 || R0.L = W[I0++] || R0.H = W[I1++];
	R1.H = A1, R1.L = A0 (IS);
	R3 = P2;
	R3 >>= 15;
	P0 = R3;
	P0 = P1 + (P0 << 1);
	R2.L = R1.H - R1.L (S) || R3 = W[P0] (Z) || NOP;
	R2 = R2.L * R3.L (IS);
	R2 >>>= 15;
	R1 = R1.L (X);
	R1 = R1 + R2 (NS) || R2 = [I2] || NOP;
	R2 = R2 + R1;
	[I2++] = R2;
.Lsu_e:
	P2 = P2 + P3;
	JUMP .Lsg_out;
.Lsg_gain:
	LSETUP(.Lsg_s, .Lsg_e) LC0 = P0;
.Lsg_s:
	A1 = R0.H * R4.H, A0 = R0.L * R4.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R5.H, A0 += R0.L * R5.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R6.H, A0 += R0.L * R6.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R7.H, A0 += R0.L * R7.L (IS) || I0 += M0 || NOP;
	A0 = A0 >>> 14 || I1 += M0 || NOP;
	A1 = A1 >>> 14 || R0.L = W[I0++] || R0.H = W[I1++];
	R1.H = A1, R1.L = A0 (IS);
	R3 = P2;
	R3 >>= 15;
	P0 = R3;
	P0 = P1 + (P0 << 1);
	R2.L = R1.H - R1.L (S) || R3 = W[P0] (Z) || NOP;
	R2 = R2.L * R3.L (IS);
	R2 >>>= 15;
	R1 = R1.L (X);
	R1 = R1 + R2;
	R1 = R1 << 16 (S);
	R3 = P4;
	R1 = R1.H * R3.H (IS) || R2 = [I2] || NOP;
	R1 >>>= 15;
	R2 = R2 + R1;
	[I2++] = R2;
	P2 = P2 + P3;
.Lsg_e:
	P4 = P4 + P5;
	P0 = [SP];
	[P0 + 32] = P4;
.Lsg_out:
	R0 = [SP++];
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _sn_seg_asm, .-_sn_seg_asm

	.align 4
	.global _sn_segf_asm;
	.type _sn_segf_asm, STT_FUNC;
_sn_segf_asm:
	[--SP] = (R7:4);
	[--SP] = R0;
	P0 = R0;
	R1 = [P0 + 44];            /* n */
	CC = R1 <= 0;
	IF CC JUMP .Lsf_out;
	R2 = [P0 + 0];
	M0 = R2;                   /* the ring */
	R4 = [P0 + 4];
	R5 = [P0 + 8];
	R6 = [P0 + 12];
	R2 = [P0 + 16];
	I1 = R2;                   /* ph */
	R2 = [P0 + 20];
	M3 = R2;                   /* dph */
	R2 = [P0 + 24];
	I3 = R2;                   /* gq */
	R2 = [P0 + 28];
	M2 = R2;                   /* dg */
	P1 = [P0 + 32];            /* xf */
	P2 = [P0 + 36];            /* sn_crt */
	R2 = [P0 + 40];
	I2 = R2;                   /* acc */
	P0 = R1;
	LSETUP(.Lsf_s, .Lsf_e) LC0 = P0;
.Lsf_s:
	R2 = R4 >> 16;
	R2 = R2 << 1;
	I0 = R2;
	I0 += M0;
	R3 = R4 << 16;
	R3 >>= 26;
	R3 <<= 3;
	P0 = R3;
	P0 = P0 + P2;
	MNOP || R1 = [P0++] || R0.L = W[I0++];
	MNOP || R2 = [P0] || R0.H = W[I0++];
	A1 = R0.H * R1.H, A0 = R0.L * R1.L (IS) || R3.L = W[I0++] || NOP;
	MNOP || R3.H = W[I0] || NOP;
	A1 += R3.H * R2.H, A0 += R3.L * R2.L (IS);
	A0 += A1;
	A0 = A0 >>> 14;
	R7.L = A0 (IS);
	R2 = R5 >> 16;
	R2 = R2 << 1;
	I0 = R2;
	I0 += M0;
	R3 = R5 << 16;
	R3 >>= 26;
	R3 <<= 3;
	P0 = R3;
	P0 = P0 + P2;
	MNOP || R1 = [P0++] || R0.L = W[I0++];
	MNOP || R2 = [P0] || R0.H = W[I0++];
	A1 = R0.H * R1.H, A0 = R0.L * R1.L (IS) || R3.L = W[I0++] || NOP;
	MNOP || R3.H = W[I0] || NOP;
	A1 += R3.H * R2.H, A0 += R3.L * R2.L (IS);
	A0 += A1;
	A0 = A0 >>> 14;
	A1 = A0;
	R7.H = A1 (IS);
	R2 = I1;
	R2 >>= 15;
	P0 = R2;
	P0 = P1 + (P0 << 1);
	R2.L = R7.H - R7.L (S) || R3 = W[P0] (Z) || NOP;
	R2 = R2.L * R3.L (IS);
	R2 >>>= 15;
	R1 = R7.L (X);
	R1 = R1 + R2;
	R1 = R1 << 16 (S);
	R3 = I3;
	R1 = R1.H * R3.H (IS) || R2 = [I2] || NOP;
	R1 >>>= 15;
	R2 = R2 + R1;
	[I2++] = R2;
	R4 = R4 + R6;
	R5 = R5 + R6;
	I1 += M3;
.Lsf_e:
	I3 += M2;
	P0 = [SP];
	R2 = I3;
	[P0 + 24] = R2;
.Lsf_out:
	R0 = [SP++];
	(R7:4) = [SP++];
	RTS;
	.size _sn_segf_asm, .-_sn_segf_asm

	.align 4
	.global _sn_seg2_asm;
	.type _sn_seg2_asm, STT_FUNC;
_sn_seg2_asm:
	[--SP] = (R7:4, P5:3);
	[--SP] = R0;
	P0 = R0;
	R1 = [P0 + 48];            /* n */
	CC = R1 <= 0;
	IF CC JUMP .Ls2_out;
	R2 = [P0 + 0];
	I0 = R2;
	R2 = [P0 + 4];
	I1 = R2;
	R4 = [P0 + 8];
	R5 = [P0 + 12];
	R6 = [P0 + 16];
	R7 = [P0 + 20];
	P2 = [P0 + 24];            /* ph: grain b's window */
	P3 = [P0 + 28];
	P4 = [P0 + 32];
	P5 = [P0 + 36];
	P1 = [P0 + 40];
	R2 = [P0 + 44];
	I2 = R2;
	R2 = [P0 + 56];
	I3 = R2;                   /* pha: grain a's window */
	R2 = [P0 + 60];
	M3 = R2;
	M0 = -6 (X);
	R0.L = W[I0++];
	R0.H = W[I1++];
	P0 = R1;
	LSETUP(.Ls2_s, .Ls2_e) LC0 = P0;
.Ls2_s:
	A1 = R0.H * R4.H, A0 = R0.L * R4.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R5.H, A0 += R0.L * R5.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R6.H, A0 += R0.L * R6.L (IS) || R0.L = W[I0++] || R0.H = W[I1++];
	A1 += R0.H * R7.H, A0 += R0.L * R7.L (IS) || I0 += M0 || NOP;
	A0 = A0 >>> 14 || I1 += M0 || NOP;
	A1 = A1 >>> 14 || R0.L = W[I0++] || R0.H = W[I1++];
	R1.H = A1, R1.L = A0 (IS);
	R3 = P2;
	R3 >>= 15;
	P0 = R3;
	P0 = P1 + (P0 << 1);
	R2 = I3;
	R2 >>= 15;
	R3.H = W[P0];
	P0 = R2;
	P0 = P1 + (P0 << 1);
	R3.L = W[P0];
	A1 = R1.H * R3.H, A0 = R1.L * R3.L (IS);
	A0 += A1;
	A0 = A0 >>> 15;
	R1.L = A0 (IS);
	R3 = P4;
	R1 = R1.L * R3.H (IS) || R2 = [I2] || NOP;
	R1 >>>= 15;
	R2 = R2 + R1;
	[I2++] = R2;
	P2 = P2 + P3;
	I3 += M3;
.Ls2_e:
	P4 = P4 + P5;
	P0 = [SP];
	[P0 + 32] = P4;
.Ls2_out:
	R0 = [SP++];
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _sn_seg2_asm, .-_sn_seg2_asm

	.align 4
	.global _sn_segf2_asm;
	.type _sn_segf2_asm, STT_FUNC;
_sn_segf2_asm:
	[--SP] = (R7:4, P5:4);
	[--SP] = R0;
	P0 = R0;
	R1 = [P0 + 44];            /* n */
	CC = R1 <= 0;
	IF CC JUMP .Lf2_out;
	R2 = [P0 + 0];
	M0 = R2;                   /* the ring */
	R4 = [P0 + 4];
	R5 = [P0 + 8];
	R6 = [P0 + 12];
	R2 = [P0 + 16];
	I1 = R2;                   /* ph: grain b's window */
	R2 = [P0 + 20];
	M3 = R2;
	R2 = [P0 + 24];
	I3 = R2;                   /* gq */
	R2 = [P0 + 28];
	M2 = R2;                   /* dg */
	P1 = [P0 + 32];            /* xf */
	P2 = [P0 + 36];            /* sn_crt */
	R2 = [P0 + 40];
	I2 = R2;                   /* acc */
	P4 = [P0 + 48];            /* pha: grain a's window */
	P5 = [P0 + 52];
	P0 = R1;
	LSETUP(.Lf2_s, .Lf2_e) LC0 = P0;
.Lf2_s:
	R2 = R4 >> 16;
	R2 = R2 << 1;
	I0 = R2;
	I0 += M0;
	R3 = R4 << 16;
	R3 >>= 26;
	R3 <<= 3;
	P0 = R3;
	P0 = P0 + P2;
	MNOP || R1 = [P0++] || R0.L = W[I0++];
	MNOP || R2 = [P0] || R0.H = W[I0++];
	A1 = R0.H * R1.H, A0 = R0.L * R1.L (IS) || R3.L = W[I0++] || NOP;
	MNOP || R3.H = W[I0] || NOP;
	A1 += R3.H * R2.H, A0 += R3.L * R2.L (IS);
	A0 += A1;
	A0 = A0 >>> 14;
	R7.L = A0 (IS);
	R2 = R5 >> 16;
	R2 = R2 << 1;
	I0 = R2;
	I0 += M0;
	R3 = R5 << 16;
	R3 >>= 26;
	R3 <<= 3;
	P0 = R3;
	P0 = P0 + P2;
	MNOP || R1 = [P0++] || R0.L = W[I0++];
	MNOP || R2 = [P0] || R0.H = W[I0++];
	A1 = R0.H * R1.H, A0 = R0.L * R1.L (IS) || R3.L = W[I0++] || NOP;
	MNOP || R3.H = W[I0] || NOP;
	A1 += R3.H * R2.H, A0 += R3.L * R2.L (IS);
	A0 += A1;
	A0 = A0 >>> 14;
	A1 = A0;
	R7.H = A1 (IS);
	R2 = I1;
	R2 >>= 15;
	P0 = R2;
	P0 = P1 + (P0 << 1);
	R2 = P4;
	R2 >>= 15;
	R3.H = W[P0];
	P0 = R2;
	P0 = P1 + (P0 << 1);
	R3.L = W[P0];
	A1 = R7.H * R3.H, A0 = R7.L * R3.L (IS);
	A0 += A1;
	A0 = A0 >>> 15;
	R1.L = A0 (IS);
	R3 = I3;
	R1 = R1.L * R3.H (IS) || R2 = [I2] || NOP;
	R1 >>>= 15;
	R2 = R2 + R1;
	[I2++] = R2;
	R4 = R4 + R6;
	R5 = R5 + R6;
	I1 += M3;
	P4 = P4 + P5;
.Lf2_e:
	I3 += M2;
	P0 = [SP];
	R2 = I3;
	[P0 + 24] = R2;
.Lf2_out:
	R0 = [SP++];
	(R7:4, P5:4) = [SP++];
	RTS;
	.size _sn_segf2_asm, .-_sn_segf2_asm
#endif
