/* The new plate's block kernels in Blackfin assembly (zero-overhead loops on LC0, packed 16-bit halves, saturating
 * extracts), taken over with the plate's DSP from the original plate reverb (README.md, PROVENANCE.md); prototypes and
 * what each computes: newplate_dsp.h and newplate_kernc.c, the C they are held to on bcore (kern_check.py). They use
 * I0..I2 without circular buffers: L0..L2 must be 0 (newplate.c zeroes them around the block). np_lerp_fast is the
 * no-wrap read of mod_delay_block (newplate_dsp.c), 64 samples.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifdef __bfin__                                /* host builds use newplate_kernc.c */
	.text

	.p2align 2
	.global _np_allpass
	.type _np_allpass, STT_FUNC
_np_allpass:
	[--SP] = (R7:7);
	P0 = R0;
	I0 = R1;
	P1 = R2;
	P2 = [SP + 0x10];
	R7 = [SP + 0x14];
	LSETUP(.Lnp0, .Lnp1) LC0 = P2;
.Lnp0:
	R0 = W[P0--] (X);
	R1 = R0.L * R7.L (IS) || R2 = [P1] || NOP;
	R1 = R1 >>> 0xf;
	R1 = R1 + R2;
	R1 = R1 << 0x10 (S);
	R3 = R1.H * R7.L (IS) || W[I0--] = R1.H || NOP;
	R3 = R3 >>> 0xf;
	R0 = R0 - R3;
.Lnp1:
	[P1++] = R0;
	(R7:7) = [SP++];
	RTS;

	.p2align 2
	.global _np_tap_mix
	.type _np_tap_mix, STT_FUNC
_np_tap_mix:
	[--SP] = (R7:4, P5:3);
	P5 = R0;
	P3 = R1;
	P2 = R2;
	R6 = [SP + 0x28];
	P0 = [P5];
	P1 = [P5 + 0x4];
	R0 = [P5 + 0x8];
	I0 = R0;
	P4 = [P5 + 0xc];
	R0 = [P5 + 0x10];
	I1 = R0;
	R0 = [P5 + 0x14];
	I2 = R0;
	P5 = [P5 + 0x18];
	R7 = 0x4cd (X);
	LSETUP(.Lnp2, .Lnp3) LC0 = P2;
.Lnp2:
	R0 = W[P0--] (X);
	R1 = W[P1--] (X);
	A0 = R0.L * R7.L (IS) || R2.L = W[I0--] || NOP;
	A0 += R1.L * R7.L (IS) || R3 = W[P4--] (X) || NOP;
	A0 -= R2.L * R7.L (IS) || R4.L = W[I1--] || NOP;
	A0 += R3.L * R7.L (IS) || R5.L = W[I2--] || NOP;
	A0 -= R4.L * R7.L (IS) || R0 = W[P5--] (X) || NOP;
	A0 -= R5.L * R7.L (IS) || R1 = W[P3] (X) || NOP;
	A0 -= R0.L * R7.L (IS);
	A0 = A0 >>> 0xa;
	R2.L = A0 (IS);
	A0 = R1.L * R6.L (IS);
	A0 += R2.L * R6.H (IS);
	A0 = A0 >>> 0xf;
	R1.L = A0 (IS);
.Lnp3:
	W[P3++] = R1;
	(R7:4, P5:3) = [SP++];
	RTS;

	.p2align 2
	.global _np_mod_allpass
	.type _np_mod_allpass, STT_FUNC
_np_mod_allpass:
	[--SP] = (R7:4, P5:3);
	P0 = R0;
	P2 = R1;
	I0 = R2;
	P1 = [SP + 0x28];
	P3 = [SP + 0x2c];
	R4 = [SP + 0x30];
	R6 = [SP + 0x34];
	R7.L = 0x8000;
	R7.H = 0xa666;
	LSETUP(.Lnp4, .Lnp5) LC0 = P3;
.Lnp4:
	R0 = W[P0--] (X);
	R1 = W[P2--] (X);
	R5.L = R4.L >> 0x1;
	R5.H = R7.L - R5.L (NS);
	A1 = R0.L * R5.H (M, IS);
	A1 += R1.L * R5.L (M, IS);
	A1 = A1 >>> 0xf;
	R2.H = A1 (IS);
	R3 = R2.H * R7.H (IS) || R0 = [P1] || NOP;
	R3 = R3 >>> 0xf;
	R3 = R3 + R0;
	R3 = R3 << 0x10 (S);
	R1 = R3.H * R7.H (IS) || W[I0--] = R3.H || NOP;
	R1 = R1 >>> 0xf;
	R2 = R2 >>> 0x10;
	R2 = R2 - R1;
.Lnp5:
	R4 = R4 + R6 (NS) || [P1++] = R2 || NOP;
	(R7:4, P5:3) = [SP++];
	RTS;

	.p2align 2
	.global _np_lerp
	.type _np_lerp, STT_FUNC
_np_lerp:
	[--SP] = (R7:4);
	P0 = R0;
	P1 = R1;
	I0 = R2;
	P2 = [SP + 0x1c];
	R4 = [SP + 0x20];
	R6 = [SP + 0x24];
	R0 = [SP + 0x28];
	R7.L = 0x8000;
	CC = R0 == 0x0;
	IF !CC JUMP .Lnp6;
	LSETUP(.Lnp7, .Lnp8) LC0 = P2;
.Lnp7:
	R0 = W[P0--] (X);
	R1 = W[P1--] (X);
	R5.L = R4.L >> 0x1;
	R5.H = R7.L - R5.L (NS);
	A1 = R0.L * R5.H (M, IS);
	A1 += R1.L * R5.L (M, IS);
	A1 = A1 >>> 0xf;
	R2.H = A1 (IS);
	W[I0--] = R2.H;
.Lnp8:
	R4 = R4 + R6 (NS);
	(R7:4) = [SP++];
	RTS;
.Lnp6:
	LSETUP(.Lnp9, .Lnp10) LC0 = P2;
.Lnp9:
	R0 = W[P0--] (X);
	R1 = W[P1--] (X);
	R5.L = R4.L >> 0x1;
	R5.H = R7.L - R5.L (NS);
	A1 = R0.L * R5.H (M, IS);
	A1 += R1.L * R5.L (M, IS);
	A1 = A1 >>> 0xf;
	R2.H = A1 (IS);
	W[I0++] = R2.H;
.Lnp10:
	R4 = R4 + R6 (NS);
	(R7:4) = [SP++];
	RTS;
	.p2align 2
	.global _np_lerp_fast
	.type _np_lerp_fast, STT_FUNC
_np_lerp_fast:
	[--SP] = (R7:4);
	P0 = R0;
	I0 = R1;
	R4 = R2;
	R6 = [SP + 0x1c];
	R1 = [SP + 0x20];
	R3 = R2 >>> 0x10;
	R3 <<= 0x1;
	R3 = R0 - R3;
	R7.L = 0x8000;
	R0 = 0x40 (X);
	LC0 = R0;
	CC = R1 == 0x0;
	IF !CC JUMP .Lnp11;
	LSETUP(.Lnp12, .Lnp13) LC0;
.Lnp12:
	R0 = W[P0] (X);
	R1 = W[P0 + 0x2] (X);
	R5.L = R4.L >> 0x1;
	R4 = R4 + R6 (NS);
	R3 += -0x2;
	R2 = R4 >>> 0x10;
	R2 <<= 0x1;
	R2 = R2 + R3;
	P0 = R2;
	R5.H = R7.L - R5.L (NS);
	A1 = R0.L * R5.H (M, IS);
	A1 += R1.L * R5.L (M, IS);
	A1 = A1 >>> 0xf;
	R2.H = A1 (IS);
.Lnp13:
	W[I0--] = R2.H;
	(R7:4) = [SP++];
	RTS;
.Lnp11:
	LSETUP(.Lnp14, .Lnp15) LC0;
.Lnp14:
	R0 = W[P0] (X);
	R1 = W[P0 + 0x2] (X);
	R5.L = R4.L >> 0x1;
	R4 = R4 + R6 (NS);
	R3 += -0x2;
	R2 = R4 >>> 0x10;
	R2 <<= 0x1;
	R2 = R2 + R3;
	P0 = R2;
	R5.H = R7.L - R5.L (NS);
	A1 = R0.L * R5.H (M, IS);
	A1 += R1.L * R5.L (M, IS);
	A1 = A1 >>> 0xf;
	R2.H = A1 (IS);
.Lnp15:
	W[I0++] = R2.H;
	(R7:4) = [SP++];
	RTS;

	.p2align 2
	.global _np_lowpass_write
	.type _np_lowpass_write, STT_FUNC
_np_lowpass_write:
	[--SP] = (R7:6);
	P0 = R0;
	I0 = R1;
	P1 = R2;
	P2 = [SP + 0x14];
	R2 = [SP + 0x18];
	R7 = [SP + 0x1c];
	R6 = 0x8000 (Z);
	R6 = R6 - R7;
	R7 = PACK (R7.L, R6.L);
	LSETUP(.Lnp16, .Lnp17) LC0 = P2;
.Lnp16:
	R0 = [P1];
	R0 = R0 << 0x10 (S) || R1 = W[P0--] (X) || NOP;
	A0 = R2.L * R7.L (IS) || W[I0--] = R0.H || NOP;
	A0 += R1.L * R7.H (IS);
	A0 = A0 >>> 0xf;
	R2.L = A0 (IS);
	R2 = R2.L (X);
.Lnp17:
	[P1++] = R2;
	R0 = R2;
	(R7:6) = [SP++];
	RTS;

	.p2align 2
	.global _np_allpass_half
	.type _np_allpass_half, STT_FUNC
_np_allpass_half:
	P0 = R0;
	I0 = R1;
	I1 = R2;
	P1 = [SP + 0xc];
	P2 = [SP + 0x10];
	LSETUP(.Lnp18, .Lnp19) LC0 = P2;
.Lnp18:
	R0 = W[P0--] (X);
	R1 = R0 >>> 0x1 || R2 = [P1++] || NOP;
	R1 = R1 + R2;
	R1 = R1 << 0x10 (S);
	R3 = R1 >>> 0x11 || W[I0--] = R1.H || NOP;
	R3 = R0 - R3;
	R3 = R3 << 0x10 (S);
.Lnp19:
	W[I1--] = R3.H;
	RTS;

	.p2align 2
	.global _np_input_lowpass
	.type _np_input_lowpass, STT_FUNC
_np_input_lowpass:
	[--SP] = (R7:6, P5:3);
	P2 = R0;
	P3 = R1;
	P0 = R2;
	P1 = [SP + 0x20];
	P4 = [SP + 0x24];
	P5 = [SP + 0x28];
	R2 = [SP + 0x2c];
	R7 = [SP + 0x30];
	R6 = 0x8000 (Z);
	R6 = R6 - R7;
	R7 = PACK (R7.L, R6.L);
	R3 = 0x0 (X);
	CC = R1 == 0x0;
	IF CC JUMP .Lnp20;
	LSETUP(.Lnp21, .Lnp22) LC0 = P5;
.Lnp21:
	R0 = W[P2++] (X);
	R1 = W[P3++] (X);
	R0 = R0 + R1;
	R0 >>>= 0x1;
	R0 >>>= 0x1;
	W[P0--] = R0;
	R0 = ABS R0;
	R3 = MAX (R3, R0);
	R1 = W[P1--] (X);
	A0 = R2.L * R7.L (IS);
	A0 += R1.L * R7.H (IS);
	A0 = A0 >>> 0xf;
	R2.L = A0 (IS);
	R2 = R2.L (X);
.Lnp22:
	[P4++] = R2;
	JUMP.S .Lnp23;
.Lnp20:
	LSETUP(.Lnp24, .Lnp25) LC0 = P5;
.Lnp24:
	R0 = W[P2++] (X);
	R0 >>>= 0x1;
	W[P0--] = R0;
	R0 = ABS R0;
	R3 = MAX (R3, R0);
	R1 = W[P1--] (X);
	A0 = R2.L * R7.L (IS);
	A0 += R1.L * R7.H (IS);
	A0 = A0 >>> 0xf;
	R2.L = A0 (IS);
	R2 = R2.L (X);
.Lnp25:
	[P4++] = R2;
.Lnp23:
	R0 = PACK (R3.L, R2.L);
	(R7:6, P5:3) = [SP++];
	RTS;

	.p2align 2
	.global _np_scale_add
	.type _np_scale_add, STT_FUNC
_np_scale_add:
	P0 = R0;
	P1 = R1;
	P2 = R2;
	R3 = [SP + 0xc];
	R0 = 0x40 (X);
	LC0 = R0;
	LSETUP(.Lnp26, .Lnp27) LC0;
.Lnp26:
	R0 = W[P1++] (X);
	R1 = R0.L * R3.L (IS) || R2 = [P0++] || NOP;
	R1 = R1 >>> 0xf;
	R1 = R1 + R2;
.Lnp27:
	[P2++] = R1;
	RTS;
#endif
