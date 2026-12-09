/* OUTATIME's voice block, hand-scheduled for the Blackfin: the same arithmetic as ota_dsp.c's C loops (ota_render's
 * arms and filter, outatime.c's velocity; OTA_C_LOOP builds those, kept for the host and as kern_check.py's
 * reference), bit for bit, in two passes over the block that each keep their values in registers. ota_voice_block
 * (ota_dsp.c) works out the per-block values into a parameter block (struct ota_kp, read here by offset), calls
 *
 * void ota_kern(struct ota_kp *k):
 * 1. the arms (three passes of one loop): p += st; j = p >> 24; x = (a[j] (32768 - w) + b[j] w) >> 16, which is
 *    C's (a + ((b - a) w >> 15)) >> 1 in one rounding (a floor of a floor); sum[i] = sum[i] + x (the first arm reads a
 *    zero word instead). The sum stays within +-24,552 (three half-scale waves), so C's short is never wrapped and the
 *    sum is kept in words. The store runs one sample behind, into the pad word sum[-1] first.
 * 2. the filter and the velocity, in place over the sum: low += f band >> 14, high = x - low - (damp band >> 14),
 *    band += f (high >> 2) >> 12 (both clamped to +-65536), y = sat16(low out_gain >> 12), then y vg >> 15 (vg 32768:
 *    none, C's vg = 32767 case). Every a b >> n with a 32-bit a (|a| < 2^20 after the shift below) and
 *    0 <= b < 2^15 is (a.L b >> 16) + a.H b: MAC unsigned x unsigned, shifted, then signed x signed; a is shifted
 *    left 2 for >> 14 and 4 for >> 12. The products are all below 2^31 (BAND_MAX's comment), so this is C's product.
 * and stores the sum into out. The drive (ota_block, upstream's C) runs on the voices' sum since 2026-11-11 (the core's
 * voice-sum block); until then passes 3 and 4 here ran it per voice.
 *
 * Mixed-mode (IS,M) products are MAC1 only: first operand signed, second unsigned (pass 1's 32768 - w reaches 32768).
 * A parallel packet reads its operands before its loads write. L0 and L1 are saved and zeroed (I0, I1 address
 * linearly); M1 is not touched (R246's PmSynth keeps its frame there). Host builds assemble it empty.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifdef __bfin__
	.text
	.align 4
	.global _ota_kern
	.type _ota_kern, STT_FUNC
_ota_kern:
	[--SP] = (R7:4, P5:3);
	P3 = R0;
	R0 = L0;
	[--SP] = R0;
	R0 = L1;
	[--SP] = R0;
	R0 = 0;
	L0 = R0;
	L1 = R0;
	M0 = R0;

/* ---- 1: the arms. R2 the phase (a sample ahead), R3 the step, R6 the crossfade, P5 wave a, P1 the sample's entry,
 * R4 the sum so far, R5 the new sum (stored a sample late); P4 the phases, P2 the arm's words in k ---- */
	P4 = [P3 + 28];
	P2 = P3;
	R0 = P3;
	R0 += 16;
	I0 = R0;                                         /* the first arm adds to the zero word */
	P0 = 3;
	LSETUP (.La_b, .La_e) LC1 = P0;
.La_b:
	R0 = [P3 + 20];
	R0 += -4;
	I1 = R0;
	R2 = [P4];
	R3 = [P2 + 48];
	P5 = [P2 + 36];
	R6 = [P2 + 60];
	R2 = R2 + R3;
	R1 = R2 >> 24;
	P0 = R1;
	P1 = P5 + (P0 << 1);
	P0 = 128;
	LSETUP (.Lb_b, .Lb_e) LC0 = P0;
.Lb_b:
	R2 = R2 + R3 (NS) || R0.L = W[P1] || R4 = [I0 ++ M0];
	R1 = R2 >> 24 || [I1++] = R5;
	R7 = W[P1 + 512] (X);
	A1 = R0.L * R6.L (IS,M);
	P0 = R1;
	R5 = (A1 += R7.L * R6.H) (IS,M);
	P1 = P5 + (P0 << 1);
	R5 = R5 >>> 16;
.Lb_e:
	R5 = R5 + R4 (NS);
	[I1++] = R5;
	R2 = R2 - R3;                                    /* the phase after the block */
	[P4++] = R2;
	P2 += 4;
	R0 = [P3 + 20];
	I0 = R0;
	R0 = 4;
.La_e:
	M0 = R0;

/* ---- 2: the filter and the velocity. R4 low, R5 band, R6 f | damp << 16, R7 out_gain | vg << 16, R3 x then high,
 * R1 / R2 the clamps, R1 the result (stored a sample late) ---- */
	P4 = [P3 + 28];
	R4 = [P4 + 24];
	R5 = [P4 + 28];
	R6 = [P3 + 72];
	R7 = [P3 + 76];
	R0 = [P3 + 20];
	I0 = R0;
	R0 += -4;
	I1 = R0;
	P0 = 128;
	LSETUP (.Lf_b, .Lf_e) LC0 = P0;
.Lf_b:
	R0 = R5 << 2 || R3 = [I0++] || [I1++] = R1;
	A1 = R0.L * R6.L, A0 = R0.L * R6.H (FU);
	A1 = A1 >> 16;
	A0 = A0 >> 16;
	R1 = (A1 += R0.H * R6.L), R0 = (A0 += R0.H * R6.H) (IS);   /* f band >> 14, damp band >> 14 */
	R4 = R4 + R1 (NS) || R1 = [P3];
	R4 = MIN (R4, R1) || R2 = [P3 + 4];
	R4 = MAX (R4, R2);
	R3 = R3 - R4 (NS);
	R3 = R3 - R0 (NS);
	R3 = R3 >>> 2;
	R3 = R3 << 4;
	A1 = R3.L * R6.L (FU);
	A1 = A1 >> 16;
	R3 = (A1 += R3.H * R6.L) (IS);                   /* f (high >> 2) >> 12 */
	R5 = R5 + R3 (NS);
	R5 = MIN (R5, R1);
	R5 = MAX (R5, R2);
	R0 = R4 << 4;
	A0 = R0.L * R7.L (FU);
	A0 = A0 >> 16;
	R0.L = (A0 += R0.H * R7.L) (IS);                 /* sat16(low out_gain >> 12) */
	R1 = (A1 = R0.L * R7.H) (IS,M);
.Lf_e:
	R1 = R1 >>> 15;                                  /* the velocity */
	[I1++] = R1;
	[P4 + 24] = R4;
	[P4 + 28] = R5;

	R0 = [SP++];
	L1 = R0;
	R0 = [SP++];
	L0 = R0;
	(R7:4, P5:3) = [SP++];
	RTS;

	.size _ota_kern, .-_ota_kern
#endif
