/* Oxbow's sample passes hand-scheduled for the Blackfin: the same arithmetic as oxbow.c's C passes (osc_pass, drive_pass,
 * filter_pass, lp2_pass, amp_up; kept there for host builds, -DOXBOW_LEGACY_MAP and kern_check.py's reference), bit
 * for bit. oxbow.c calls them for the common voicings: saw or pulse oscillators, LP 12 / LP 24 / SEM / BP filters.
 *
 * void ox_osc(osc_t *o, const otick_t *tk, int32_t *mix, const int32_t *prm)   prm = { lvl, step, pulse, ticks }
 *   One free-running oscillator through `ticks` control ticks of 16 samples: out = the previous sample, the phase
 *   steps on, cur = the naive saw (or pulse), mix[i] = read + out * lvl (step 0: read is a zero word, the first pass
 *   stores; 4: read = mix). The phase is kept XOR 2^31 (p'), so the saw is p' >>> 16 and the wrap test ph < inc is
 *   the signed overflow of p' + inc (inc < 2^31: the steps are capped at 2^31 - 1). A wrap of ph (or of ph + pw,
 *   kept as q' = p' + pw) goes out of line to the polyBLEP correction (osc_event with h = -65536 or +65536 and
 *   t = rcp_at(sh, r, x) as the C, 32-bit products), unless the tick's step is below 2^15 (the C's ev = 0).
 * void ox_drive(int32_t *mix, int32_t drv, const int16_t *tanh)   mix >> 7 clamped to +-65535 (drv 0), else
 *   softclip(((mix >> 10) * drv) >> 9) from the TANH_P pairs at tanh.
 * void ox_svf(int32_t *mix, svf_state_t *f, const svf_coef_t *c, const int16_t *tanh, int32_t mode)   one filter stage
 *   over the block, 8 steps of 8 samples, the step's coefficients c[t]. mode 0: the state-variable stage with LP output
 *   (v2), 1: the same with BP output (v1), 2: LP 24's plain second stage. Both of the stage's products
 *   floor((a x + b y) / 2^13) are exact for every x, y (the C's fast loop and svf_dot's wide path give the same):
 *   with X = x << 3, Y = y << 3 (|x|, |y| < 2^28), a x + b y = 2^13 (a X.H + b Y.H) + (a X.L + b Y.L) / 8, so the
 *   result is (a X.L + b Y.L) >> 16 (FU MACs, a and b < 2^15) plus a X.H + b Y.H (IS MACs); one dual MAC pair per
 *   product pair. Stage 1's ic1 outside -24576..24575 goes out of line to softclip(n1 >> 1) * 2.
 * void ox_amp(const int32_t *mix, int16_t *out, int32_t *win, const int32_t *tamp)   amp_up: clamp to +-65000, the
 *   ramped amp ((8 amp0 + acc) >> 3 = amp0 + (acc >> 3)), the output gain, then the two 88.2 kHz samples from the
 *   window win = { up3, up2, up1 } (a, b, c) and the new sample s.
 * All save and restore L0..L3 (zero inside) and leave M1 alone (R246's PmSynth keeps its frame there).
 * Host builds assemble it empty.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifdef __bfin__
	.text

/* ---- ox_osc ---- */
/* R7 p', R6 inc, R5 q' (pulse), R4 out (the previous sample), R3 lvl, R2 the mix word, R0 cur, R1 temp;
 * P0 o, P1 the tick's otick_t, P2 inc >> 15 (the tick's ev), I0 read (M0 = step), I1 write */
	.p2align 5
	.global _ox_osc
	.type _ox_osc, STT_FUNC
_ox_osc:
	P2 = [SP + 12];                          /* prm */
	[--SP] = RETS;
	[--SP] = (R7:4, P5:3);
	R3 = L0;
	[--SP] = R3;
	R3 = L1;
	[--SP] = R3;
	R3 = 0;
	L0 = R3;
	L1 = R3;
	[--SP] = R3;                             /* the zero word a storing pass reads */
	P0 = R0;
	P1 = R1;
	I1 = R2;
	R1 = SP;
	R3 = [P2 + 4];                           /* step */
	M0 = R3;
	CC = R3 == 0;
	IF CC R2 = R1;
	I0 = R2;
	R3 = [P2];                               /* lvl */
	R0 = [P2 + 8];                           /* pulse */
	P5 = [P2 + 12];                          /* ticks */
	R7 = [P0];
	BITTGL (R7, 31);
	R4 = [P0 + 4];
	CC = R0 == 0;
	IF !CC JUMP .Lp_go;

	LSETUP (.Ls_t, .Ls_te) LC1 = P5;
.Ls_t:
	R6 = [P1];
	R0 = R6 >> 15;
	P2 = R0;
	P3 = 16;
	LSETUP (.Ls_b, .Ls_e) LC0 = P3;
.Ls_b:
	R7 = R7 + R6 (NS) || R2 = [I0 ++ M0] || NOP;
	CC = V;
	IF CC JUMP .Ls_ev;
	R0 = R7 >>> 16;
.Ls_r:
	R4 *= R3;
	R2 = R2 + R4 (NS);
	R4 = R0;
.Ls_e:
	[I1++] = R2;
.Ls_te:
	P1 += 16;
.Lo_end:
	BITTGL (R7, 31);
	[P0] = R7;
	[P0 + 4] = R4;
	SP += 4;
	R3 = [SP++];
	L1 = R3;
	R3 = [SP++];
	L0 = R3;
	(R7:4, P5:3) = [SP++];
	RETS = [SP++];
	RTS;

.Lp_go:
	LSETUP (.Lp_t, .Lp_te) LC1 = P5;
.Lp_t:
	R6 = [P1];
	R5 = [P1 + 4];
	R5 = R5 + R7 (NS);                       /* q' = p' + pw */
	R0 = R6 >> 15;
	P2 = R0;
	P3 = 16;
	LSETUP (.Lp_b, .Lp_e) LC0 = P3;
.Lp_b:
	R7 = R7 + R6 (NS) || R2 = [I0 ++ M0] || NOP;
	CC = V;
	R5 = R5 + R6 (NS);
	IF CC JUMP .Lp_evA;
	CC = V;
	IF CC JUMP .Lp_evB;
	R0 = R7 >>> 16;
	R1 = R5 >>> 16;
	R0 = R0 - R1 (NS);
.Lp_r:
	R4 *= R3;
	R2 = R2 + R4 (NS);
	R4 = R0;
.Lp_e:
	[I1++] = R2;
.Lp_te:
	P1 += 16;
	JUMP .Lo_end;

/* the saw's wrap */
.Ls_ev:
	R0 = R7 >>> 16;
	CC = P2 == 0;
	IF CC JUMP .Ls_r;
	[--SP] = R2;
	R1 = R7;
	BITTGL (R1, 31);
	CALL .Lt;
	R4 = R4 - R1 (NS);                       /* out += (-4096 * tt) >> 12 */
	R0 = R0 + R2 (NS);                       /* cur -= (-4096 * uu) >> 12 */
	R2 = [SP++];
	JUMP .Ls_r;

/* the pulse: ph wrapped (V: whether ph + pw did too) */
.Lp_evA:
	CC = V;
	R1 = CC;
	P4 = R1;
	R0 = R7 >>> 16;
	R1 = R5 >>> 16;
	R0 = R0 - R1 (NS);
	CC = P2 == 0;
	IF CC JUMP .Lp_r;
	[--SP] = R2;
	R1 = R7;
	BITTGL (R1, 31);
	CALL .Lt;
	R4 = R4 - R1 (NS);
	R0 = R0 + R2 (NS);
	CC = P4 == 0;
	IF CC JUMP .Lp_ar;
	R1 = R5;
	BITTGL (R1, 31);
	CALL .Lt;
	R4 = R4 + R1 (NS);                       /* h = +65536: out += tt, cur -= uu */
	R0 = R0 - R2 (NS);
.Lp_ar:
	R2 = [SP++];
	JUMP .Lp_r;
/* the pulse: only ph + pw wrapped */
.Lp_evB:
	R0 = R7 >>> 16;
	R1 = R5 >>> 16;
	R0 = R0 - R1 (NS);
	CC = P2 == 0;
	IF CC JUMP .Lp_r;
	[--SP] = R2;
	R1 = R5;
	BITTGL (R1, 31);
	CALL .Lt;
	R4 = R4 + R1 (NS);
	R0 = R0 - R2 (NS);
	R2 = [SP++];
	JUMP .Lp_r;

/* R1 = x (a raw phase below the step) -> R1 = (t t) >> 15, R2 = (u u) >> 15, t = min(((x >> sh) r) >> 15, 32767),
 * u = 32767 - t (rcp_at and osc_event; the C's products are 32-bit too) */
.Lt:
	R2 = [P1 + 8];
	R1 >>= R2;
	R2 = [P1 + 12];
	R1 *= R2;
	R1 >>= 15;
	R2 = 0x7fff (Z);
	R1 = MIN (R1, R2);
	R2 = R2 - R1 (NS);
	R1 = R1.L * R1.L (IS);
	R2 = R2.L * R2.L (IS);
	R1 >>>= 15;
	R2 >>>= 15;
	RTS;
	.size _ox_osc, .-_ox_osc

/* ---- ox_drive ---- */
	.p2align 5
	.global _ox_drive
	.type _ox_drive, STT_FUNC
_ox_drive:
	[--SP] = (R7:4, P5:3);
	P0 = R0;
	P1 = R0;
	P3 = R2;                                 /* tanh */
	P2 = 64;
	CC = R1 == 0;
	IF !CC JUMP .Ld_soft;
	R3 = 0xffff (Z);                         /* 65535 */
	R2 = -R3;
	LSETUP (.Ld_b, .Ld_e) LC0 = P2;
.Ld_b:
	R0 = [P0++];
	R0 >>>= 7;
	R0 = MIN (R0, R3);
	R0 = MAX (R0, R2);
.Ld_e:
	[P1++] = R0;
	(R7:4, P5:3) = [SP++];
	RTS;
.Ld_soft:
	R7 = R1;                                 /* drv */
	R6 = 256;
	LSETUP (.Ld_sb, .Ld_se) LC0 = P2;
.Ld_sb:
	R0 = [P0++];
	R0 >>>= 10;
	R0 *= R7;
	R0 >>>= 9;
	R1 = ABS R0;
	R2 = R1 >> 8;
	R2 = MIN (R2, R6);
	P4 = R2;
	R1 = R1.B (Z);
	P4 = P3 + (P4 << 2);
	R2 = W[P4] (X);
	R3 = W[P4 + 2] (X);
	R3 = R3.L * R1.L (IS);
	R3 >>>= 8;
	R2 = R2 + R3 (NS);
	R3 = -R2;
	CC = R0 < 0;
	IF CC R2 = R3;
.Ld_se:
	[P1++] = R2;
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _ox_drive, .-_ox_drive

/* ---- ox_svf ---- */
/* R7 ic1 (jc1), R6 ic2 (jc2), R5 a1 | a2 << 16, R4 a2 | a3 << 16, R3 131071, R2 X1 / temp, R1:R0 the products;
 * I0 read, I1 write, I2 the step's coefficients, I3 -> -131071, P1 f, P3 tanh */
	.p2align 5
	.global _ox_svf
	.type _ox_svf, STT_FUNC
_ox_svf:
	P2 = [SP + 12];                          /* tanh */
	R3 = [SP + 16];                          /* mode */
	[--SP] = RETS;
	[--SP] = (R7:4, P5:3);
	P3 = P2;
	P2 = R3;
	P1 = R1;                                 /* f */
	R3 = L0;
	[--SP] = R3;
	R3 = L1;
	[--SP] = R3;
	R3 = L2;
	[--SP] = R3;
	R3 = L3;
	[--SP] = R3;
	R3 = 0;
	L0 = R3;
	L1 = R3;
	L2 = R3;
	L3 = R3;
	R3 = 0xffff (Z);
	BITSET (R3, 16);                         /* 131071 */
	R7 = -R3;
	[--SP] = R7;                             /* -131071 */
	I3 = SP;
	I0 = R0;
	I1 = R0;
	I2 = R2;
	R7 = [P1];
	R6 = [P1 + 4];
	P5 = 8;
	CC = P2 == 1;
	IF CC JUMP .Lf_bp;
	CC = P2 == 2;
	IF CC JUMP .Lf_2;

/* the coefficient words of one step: R5 = a1 | a2 << 16, R4 = a2 | a3 << 16 */
.macro COEF
	R0 = [I2++];
	R1 = [I2++];
	R2 = [I2++];
	R5 = PACK (R1.L, R0.L);
	R4 = PACK (R2.L, R1.L);
	R0 = [I2++];                             /* (k: not used here) */
.endm
/* x in R0, state 1 in R7, state 2 in R6 -> R0 = floor((a1 s1 + a2 v3) / 2^13), R1 = floor((a2 s1 + a3 v3) / 2^13),
 * v3 = x - s2 */
.macro PRODUCTS
	R0 = R0 - R6 (NS);
	R0 <<= 3;
	R2 = R7 << 3;
	A1 = R5.H * R2.L, A0 = R5.L * R2.L (FU);
	A1 += R4.H * R0.L, A0 += R4.L * R0.L (FU);
	A0 = A0 >> 16;
	A1 = A1 >> 16;
	A1 += R5.H * R2.H, A0 += R5.L * R2.H (IS);
	R1 = (A1 += R4.H * R0.H), R0 = (A0 += R4.L * R0.H) (IS);
.endm

	LSETUP (.Lf_t, .Lf_te) LC1 = P5;
.Lf_t:
	COEF
	P4 = 8;
	LSETUP (.Lf_b, .Lf_e) LC0 = P4;
.Lf_b:
	R0 = [I0++];
	PRODUCTS
	R1 = R1 + R6 (NS);                       /* v2 */
	R0 = R0 + R0 (NS);
	R0 = R0 - R7 (NS);                       /* n1 */
	R2 = R0 >>> 13;
	R2 += 3;
	CC = R2 <= 5 (IU);
	IF !CC JUMP .Lf_soft;
	R7 = R0;
.Lf_r:
	[I1++] = R1;
	R2 = R1 + R1 (NS) || R0 = [I3] || NOP;
	R6 = R2 - R6 (NS);
	R6 = MIN (R6, R3);
.Lf_e:
	R6 = MAX (R6, R0);                       /* ic2 = clamp(2 v2 - ic2, +-131071) */
.Lf_te:
	NOP;
.Lf_end:
	[P1] = R7;
	[P1 + 4] = R6;
	SP += 4;
	R3 = [SP++];
	L3 = R3;
	R3 = [SP++];
	L2 = R3;
	R3 = [SP++];
	L1 = R3;
	R3 = [SP++];
	L0 = R3;
	(R7:4, P5:3) = [SP++];
	RETS = [SP++];
	RTS;


.Lf_bp:
	LSETUP (.Lb_t, .Lb_te) LC1 = P5;
.Lb_t:
	COEF
	P4 = 8;
	LSETUP (.Lb_b, .Lb_e) LC0 = P4;
.Lb_b:
	R0 = [I0++];
	PRODUCTS
	[I1++] = R0;                             /* y = v1 */
	R1 = R1 + R6 (NS);
	R0 = R0 + R0 (NS);
	R0 = R0 - R7 (NS);
	R2 = R0 >>> 13;
	R2 += 3;
	CC = R2 <= 5 (IU);
	IF !CC JUMP .Lb_soft;
	R7 = R0;
.Lb_r:
	R2 = R1 + R1 (NS) || R0 = [I3] || NOP;
	R6 = R2 - R6 (NS);
	R6 = MIN (R6, R3);
.Lb_e:
	R6 = MAX (R6, R0);
.Lb_te:
	NOP;
	JUMP .Lf_end;

.Lf_2:
	LSETUP (.L2_t, .L2_te) LC1 = P5;
.L2_t:
	COEF
	P4 = 8;
	LSETUP (.L2_b, .L2_e) LC0 = P4;
.L2_b:
	R0 = [I0++];
	PRODUCTS
	R1 = R1 + R6 (NS);                       /* y */
	R0 = R0 + R0 (NS) || R2 = [I3] || NOP;
	R0 = R0 - R7 (NS);
	R0 = MIN (R0, R3);
	R7 = MAX (R0, R2);                       /* jc1 = clamp(2 n1 - jc1, +-131071) */
	[I1++] = R1;
	R0 = R1 + R1 (NS);
	R6 = R0 - R6 (NS);
	R6 = MIN (R6, R3);
.L2_e:
	R6 = MAX (R6, R2);                       /* jc2 = clamp(2 y - jc2, +-131071) (R2 = -131071) */
.L2_te:
	NOP;
	JUMP .Lf_end;

/* stage 1's ic1 = softclip(n1 >> 1) * 2 (R0 = n1; R1 = v2 is kept) */
.Lf_soft:
	CALL .Lsoft;
	JUMP .Lf_r;
.Lb_soft:
	CALL .Lsoft;
	JUMP .Lb_r;
.Lsoft:
	[--SP] = R1;
	[--SP] = R3;
	R0 >>>= 1;
	R2 = ABS R0;
	R1 = R2 >> 8;
	R3 = 256;
	R1 = MIN (R1, R3);
	P4 = R1;
	R2 = R2.B (Z);
	P4 = P3 + (P4 << 2);
	R1 = W[P4] (X);
	R3 = W[P4 + 2] (X);
	R3 = R3.L * R2.L (IS);
	R3 >>>= 8;
	R1 = R1 + R3 (NS);
	R3 = -R1;
	CC = R0 < 0;
	IF CC R1 = R3;
	R7 = R1 + R1 (NS);
	R3 = [SP++];
	R1 = [SP++];
	RTS;
	.size _ox_svf, .-_ox_svf

/* ---- ox_amp ---- */
/* R7 a, R6 b, R5 c (the window), R4 8 amp0 + acc, R3 da, R2 OUT_GAIN (26400) | 9 << 16, R1:R0 temps; I0 mix, I1 out (16-bit),
 * I2 -> { 65000, -65000 }, P2 tamp */
	.p2align 5
	.global _ox_amp
	.type _ox_amp, STT_FUNC
_ox_amp:
	P2 = [SP + 12];                          /* tamp */
	[--SP] = (R7:4, P5:3);
	P1 = R2;                                 /* win */
	R3 = L0;
	[--SP] = R3;
	R3 = L1;
	[--SP] = R3;
	R3 = L2;
	[--SP] = R3;
	R3 = 0;
	L0 = R3;
	L1 = R3;
	L2 = R3;
	R3.L = 0xfde8;                           /* 65000 */
	R3.H = 0;
	R2 = -R3;
	[--SP] = R2;
	[--SP] = R3;
	I2 = SP;
	I0 = R0;
	I1 = R1;
	R7 = [P1];
	R6 = [P1 + 4];
	R5 = [P1 + 8];
	R2.L = 26400;                            /* oxbow.c's OUT_GAIN (asserted there) */
	R2.H = 9;
	P5 = 8;
	LSETUP (.La_t, .La_te) LC1 = P5;
.La_t:
	R4 = [P2++];
	R3 = [P2];
	R3 = R3 - R4 (NS);                       /* da */
	R4 <<= 3;
	P4 = 8;
	LSETUP (.La_b, .La_e) LC0 = P4;
.La_b:
	MNOP || R0 = [I0++] || R1 = [I2++];
	R0 = MIN (R0, R1) || R1 = [I2--] || NOP;
	R0 = MAX (R0, R1);                       /* y = clamp(mix, +-65000) */
	R1 = R4 >>> 3;
	R0 *= R1;
	R0 >>>= 16;
	R4 = R4 + R3 (NS);
	R1 = R0.L * R2.L (IS);
	R1 >>>= 15;                              /* s */
	A0 = R6.L * R2.H (IS);
	R0 = (A0 += R5.L * R2.H) (IS);           /* 9 (b + c) */
	R0 = R0 - R7 (NS);
	R0 = R0 - R1 (NS);
	R0 >>>= 4;
	W[I1++] = R6.L;
	W[I1++] = R0.L;
	R7 = R6;
	R6 = R5;
.La_e:
	R5 = R1;
.La_te:
	NOP;
	[P1] = R7;
	[P1 + 4] = R6;
	[P1 + 8] = R5;
	SP += 8;
	R3 = [SP++];
	L2 = R3;
	R3 = [SP++];
	L1 = R3;
	R3 = [SP++];
	L0 = R3;
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _ox_amp, .-_ox_amp
#endif
