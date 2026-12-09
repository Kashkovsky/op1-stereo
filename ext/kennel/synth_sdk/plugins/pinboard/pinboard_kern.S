/* PINBOARD's passes, hand-scheduled for the Blackfin: the same arithmetic as pinboard.c's C passes (kept there for
 * host builds and as kern_check.py's reference), bit for bit. Every product is a 16 x 16 multiply or MAC; the C
 * names the matching forms (M16 = (IS), MF = a fractional MAC, mt = a fractional (T) multiply, sat16 = a
 * saturating << 16 or (S) / (T) / (IS) extraction). The passes take (pb_voice *v, pb_rows_t *s, const pb_pass_t *k)
 * (k: inc at byte 0, then int16 pairs) and run 128 samples; the row pointers are s + 0 (t3), 256 (nz), 512 (o2) and
 * 768 (x). Each loop body ends with the next sample's first packet, which stores the sample before, so a pass reads
 * one sample past its rows (the struct's next row, or x's spare samples).
 *
 * pb_pass_src (19 packets a sample): osc 3's triangle and the coloured noise. The phase runs XOR 2^31, so its high
 *   half is (p >> 16) - 32768; the triangle is 2 |that| - 32768 (ABS saturates; BITTGL bit 31 subtracts 32768).
 * pb_pass_osc2 (17): the FM term, the triangle |p.H| (phase XOR 2^31 again) and the pulse shaper.
 * pb_pass_osc1 (39): the FM term, the knee (a dual multiply: p k1 and max(p - d, 0) k2), -cos, the ring and the
 *   mix into x.
 * pb_pass_lad(int32_t *st, const int16_t *x, int16_t *out, const pb_lsb_t *sb, int16_t *set, int32_t *pg,
 *   int32_t gstep) (37 a sample): the ladder over the block in four sub-blocks of 32 samples. Before each, LAD_SET
 *   interpolates the sub-block's PB_LAD row pair into set (eleven words: I1 runs circularly over the first ten, the
 *   dual MACs' operand pairs; [P2 + 40] is {F, cq}). The states' high halves (h) sit packed in R0 = {h1, h0},
 *   R1 = {h3, h2}. The output store runs one sample behind: at a sub-block's end the next sample's first four
 *   packets run again with the new set (x and out stepped back); after the last, with sb[4] (a valid row, only read)
 *   and x's sample 128. The VCA gain runs as g << 7, so its high half is C's g >> 9.
 *
 * M1 is not touched (R246's PmSynth keeps its frame there). The L registers the passes use are saved, zeroed and
 * restored. Host builds assemble it empty.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifdef __bfin__
	.text

.macro SAVE_L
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
.endm
.macro RESTORE_L
	R3 = [SP++];
	L3 = R3;
	R3 = [SP++];
	L2 = R3;
	R3 = [SP++];
	L1 = R3;
	R3 = [SP++];
	L0 = R3;
.endm

/* ---- pb_pass_src: R0 phase ^ 2^31, R3 rng, R4 nl (.L), R5 {ncol, nlo}, R6 {nhi, -}, R7 inc ---- */
	.balign 32
	.global _pb_pass_src
	.type _pb_pass_src, STT_FUNC
_pb_pass_src:
	[--SP] = (R7:4);
	SAVE_L
	P0 = R0;
	P1 = R2;
	I0 = R1;
	R2 = 256;
	R1 = R1 + R2;
	I1 = R1;
	R0 = [P0 + 24];
	BITTGL (R0, 31);
	R7 = [P1];
	R5 = [P1 + 4];
	R6 = [P1 + 8];
	R3 = [P0 + 32];
	R4 = [P0 + 28];
	R0 = R0 + R7 (NS);
	P2 = 128;
	LSETUP (.Ls_b, .Ls_e) LC0 = P2;
.Ls_b:
	R1 = ABS R0 (V);
	R1.H = R1.H + R1.H (NS);
	BITTGL (R1, 31);                                 /* t3 in R1.H */
	R2 = R3 << 13 || W[I0++] = R1.H;
	R3 = R3 ^ R2;
	R2 = R3 >> 17;
	R3 = R3 ^ R2;
	R2 = R3 << 5;
	R3 = R3 ^ R2;
	R2 = R3 >>> 17;                                  /* w */
	R1.L = R2.L - R4.L (NS);
	R1.L = R1.L * R5.L (T);
	R4.L = R4.L + R1.L (NS);                         /* nl */
	R2.L = R2.L - R4.L (NS);
	A0 = R4.L * R5.H (IS);
	A0 += R2.L * R6.L (IS);
	A0 = A0 >>> 14;
	R1.L = A0 (IS);                                  /* the noise */
.Ls_e:
	R0 = R0 + R7 (NS) || W[I1++] = R1.L;
	R0 = R0 - R7 (NS);
	BITTGL (R0, 31);
	[P0 + 24] = R0;
	[P0 + 32] = R3;
	R4 = R4.L (X);
	[P0 + 28] = R4;
	RESTORE_L
	(R7:4) = [SP++];
	RTS;
	.size _pb_pass_src, .-_pb_pass_src

/* ---- pb_pass_osc2: R0 phase ^ 2^31, R1 {t3, nz} then temps, R3 {gain, ih}, R4 {-6144, 5678}, R5 {6144, 3936},
 * R6 {a3, an}, R7 inc, I3 at dc ---- */
	.balign 32
	.global _pb_pass_osc2
	.type _pb_pass_osc2, STT_FUNC
_pb_pass_osc2:
	[--SP] = (R7:4);
	SAVE_L
	P0 = R0;
	P1 = R2;
	I0 = R1;
	R2 = 256;
	R1 = R1 + R2;
	I1 = R1;
	R1 = R1 + R2;
	I2 = R1;
	R1 = P1;
	R1 += 24;
	I3 = R1;                                         /* dc */
	R0 = [P0 + 20];
	BITTGL (R0, 31);
	R7 = [P1];
	R6 = [P1 + 4];
	R3 = [P1 + 8];
	R5 = [P1 + 16];
	R4 = [P1 + 20];
	R1.L = W[I0++];
	R1.H = W[I1++];
	A0 = R1.L * R6.L;
	P2 = 128;
	LSETUP (.L2_b, .L2_e) LC0 = P2;
.L2_b:
	R1.L = (A0 += R1.H * R6.H) (T);                  /* m */
	R1 = MIN(R1, R5) (V);
	R1 = MAX(R1, R4) (V);
	R1.L = R1.L << 2;                                /* x4 */
	R2.L = R1.L * R5.H (T);
	R2.L = R2.L + R4.H (NS);
	R2.L = R1.L * R2.L (T);                          /* e */
	R2 = R2.L * R3.H (IS);
	R2 = R2 << 4;
	R2 = R2 + R7 (NS);
	R0 = R0 + R2 (NS);
	R2 = ABS R0 (V) || R1 = [P1 + 12];               /* R1 = {16384 + thr, 512} */
	R2.H = R2.H - R1.L (NS) || R1.L = W[I3];         /* R1.L = dc */
	A0 = R2.H * R3.L (IS);
	R2 = (A0 += R1.L * R1.H) (IS);
	R2 = R2 << 7 (S) || R1.L = W[I0++] || R1.H = W[I1++];   /* o2 = sat16((a - c1) gain + dc 512 >> 9) */
.L2_e:
	A0 = R1.L * R6.L || W[I2++] = R2.H;
	BITTGL (R0, 31);
	[P0 + 20] = R0;
	RESTORE_L
	(R7:4) = [SP++];
	RTS;
	.size _pb_pass_osc2, .-_pb_pass_osc2

/* ---- pb_pass_osc1: R0 phase, R1 {t3, o2}, R3.L nz (FM), R6 {a3, a2}; the rest temps, constants loaded as they are
 * needed (k's pairs at P1 + 4 ..) ---- */
	.balign 32
	.global _pb_pass_osc1
	.type _pb_pass_osc1, STT_FUNC
_pb_pass_osc1:
	[--SP] = (R7:4);
	SAVE_L
	P0 = R0;
	P1 = R2;
	I0 = R1;
	R2 = 256;
	R1 = R1 + R2;
	I2 = R1;
	R1 = R1 + R2;
	I1 = R1;
	R1 = R1 + R2;
	I3 = R1;
	R0 = [P0 + 16];
	R6 = [P1 + 4];
	R1.L = W[I0++];
	R1.H = W[I1++];
	R3.L = W[I2];
	A0 = R1.L * R6.L || R4 = [P1 + 8];               /* R4 = {an, ih} */
	P2 = 128;
	LSETUP (.L1_b, .L1_e) LC0 = P2;
.L1_b:
	A0 += R1.H * R6.H || R5 = [P1 + 12];             /* R5 = {6144, 3936} */
	R2.L = (A0 += R3.L * R4.L) (T) || R7 = [P1 + 16];   /* m; R7 = {-6144, 5678} */
	R2 = MIN(R2, R5) (V);
	R2 = MAX(R2, R7) (V);
	R2.L = R2.L << 2;                                /* x4 */
	R5.L = R2.L * R5.H (T);
	R5.L = R5.L + R7.H (NS);
	R2.L = R2.L * R5.L (T);                          /* e */
	R2 = R2.L * R4.H (IS) || R7 = [P1];
	R2 = R2 << 4;
	R2 = R2 + R7 (NS);
	R0 = R0 + R2 (NS) || R5 = [P1 + 28];             /* R5 = {d, 16384} */
	R2.L = R0.H >> 1 || R4 = [P1 + 24];              /* p; R4 = {-32768, 0} */
	R2.H = R2.L - R5.L (NS);
	R2 = MAX(R2, R4) (V) || R4 = [P1 + 20];          /* {p, q}; R4 = {k1, k2} */
	R3 = R2.H * R4.H, R2 = R2.L * R4.L (IS);
	R2 = R2 << 6 (S);
	R3 = R3 << 6 (S);
	R2 = MIN(R2, R5) (V);
	R2.H = R2.H + R3.H (NS);                         /* pp */
	R2.H = R2.H + R2.H (NS);
	R2.H = R2.H - R5.H (NS);                         /* x */
	R3 = ABS R2 (V) || R5 = [P1 + 32];               /* R5 = {32767, 7373} */
	R3.H = R5.L - R3.H (NS);
	R3 = R2.H * R3.H (IS);
	R3 = R3 << 3 (S);                                /* y */
	R2 = ABS R3 (V) || R4 = [P1 + 36];               /* R4 = {655, 492} */
	R2.H = R3.H * R2.H (T);
	R2.H = R2.H - R3.H (NS);
	R2.H = R2.H * R5.H (T);
	R2.H = R3.H + R2.H (NS) || R5 = [P1 + 40];       /* o1; R5 = {g1, g2} */
	R3.L = R1.H + R4.L (S);
	A0 = R2.H * R3.L;
	R3.L = (A0 += R1.H * R4.H) (T) || R4 = [P1 + 44];   /* ring; R4 = {gn, gr} */
	A0 = R2.H * R5.L || R7.L = W[I2++];
	A0 += R1.H * R5.H;
	A0 += R7.L * R4.L || R1.L = W[I0++] || R1.H = W[I1++];
	R2.L = (A0 += R3.L * R4.H) (T) || R3.L = W[I2];  /* x */
.L1_e:
	A0 = R1.L * R6.L || W[I3++] = R2.L || R4 = [P1 + 8];
	[P0 + 16] = R0;
	RESTORE_L
	(R7:4) = [SP++];
	RTS;
	.size _pb_pass_osc1, .-_pb_pass_osc1

/* ---- pb_pass_lad ---- */
/* the first four packets of a sample: rows 3 and 0 over h; R4 = s3, R5 = {F, cq}, R7 = x, R3 = 2 H[3]s - 2 s3,
 * R2 = {m0, m3}; \st: the previous sample's output store */
.macro LAD_HEAD st
	A1 = R0.L * R2.H, A0 = R0.L * R2.L || R2 = [I1++] || R4 = [P0 + 12];
	A1 += R0.H * R2.H, A0 += R0.H * R2.L || R2 = [I1++] || R5 = [P2 + 40];
	A1 += R1.L * R2.H, A0 += R1.L * R2.L || R2 = [I1++] || R7 = W[P3++] (X);
.if \st
	R3 = (A1 += R1.H * R2.H), A0 += R1.H * R2.L || R2 = [I1++] || W[I2++] = R6.H;
.else
	R3 = (A1 += R1.H * R2.H), A0 += R1.H * R2.L || R2 = [I1++];
.endif
.endm
/* the set from P4's pb_lsb_t: row + fraction (row + 20 - row), I1 from the set's start (and back to it), then {F, cq};
 * clobbers R2..R5, R7, P5, I3 */
.macro LAD_SET
	P5 = [P4];
	R5 = [P4 + 4];                                   /* {fr7, f} */
	R4 = [P4 + 8];                                   /* {cq, -} */
	I1 = P2;
	I3 = P5;
	I3 += M3;
	MNOP || R2 = [P5++] || R3 = [I3++];
	R3 = R3 -|- R2;
	R3.H = R3.H * R5.L, R3.L = R3.L * R5.L (T);
	R7 = R3 +|+ R2;
.rept 9
	MNOP || R2 = [P5++] || R3 = [I3++];
	R3 = R3 -|- R2 || [I1++] = R7;
	R3.H = R3.H * R5.L, R3.L = R3.L * R5.L (T);
	R7 = R3 +|+ R2;
.endr
	R3 = PACK(R4.L, R5.H) || [I1++] = R7;
	[P2 + 40] = R3;
.endm

/* frame: [SP] = {10923, 6144}, [SP + 4] = g << 7, [SP + 8] = gstep << 7 */
#define LAD_ARGS 68                                      /* sb, after the pushes and the frame */
	.balign 32
	.global _pb_pass_lad
	.type _pb_pass_lad, STT_FUNC
_pb_pass_lad:
	[--SP] = (R7:4, P5:3);
	SAVE_L
	SP += -12;
	P0 = R0;
	P3 = R1;
	I2 = R2;
	P4 = [SP + LAD_ARGS];
	P2 = [SP + LAD_ARGS + 4];
	P5 = [SP + LAD_ARGS + 8];
	R3 = [P5];
	R3 <<= 7;
	[SP + 4] = R3;
	R3 = [SP + LAD_ARGS + 12];
	R3 <<= 7;
	[SP + 8] = R3;
	R3.L = 10923;
	R3.H = 6144;
	[SP] = R3;
	P1 = SP;
	R3 = 40;
	L1 = R3;
	M3 = R3;
	B1 = P2;
	LAD_SET
	R4 = [P0];
	R5 = [P0 + 4];
	R6 = [P0 + 8];
	R7 = [P0 + 12];
	R0 = PACK(R5.H, R4.H);
	R1 = PACK(R7.H, R6.H);
	R2 = [I1++];
	LAD_HEAD 0
	P5 = 4;
	LSETUP (.Ll_ob, .Ll_oe) LC1 = P5;
.Ll_ob:
	P5 = 32;
	LSETUP (.Ll_b, .Ll_e) LC0 = P5;
.Ll_b:
	R3 = R3 + R4 (NS) || R6 = [P1];                  /* S = s3 + 2 r3; R6 = {10923, 6144} */
	R3 = R3.H * R5.H (IS);                           /* cq S.H */
	R3 = R3 >>> 11;
	R3 = R7 - R3 (NS);
	R3 = R3 << 16 (S);                               /* e */
	R3 = R3.H * R5.L (IS);
	R3 = R3 << 5 (S);                                /* w = sat16(e F >> 11) */
	R7.L = R3.H * R3.H (T);
	R7.L = R7.L * R3.H (T);
	R7.L = R7.L * R6.L (T);
	R3.L = R3.H - R7.L (NS);
	R3.L = R3.L * R6.H (T);                          /* u */
	R7 = (A1 += R3.L * R2.H), R6 = (A0 += R3.L * R2.L) || R2 = [I1++] || R5 = [P0];
	R4 = R4 + R7 (NS);                               /* y3 */
	R7 = R4 + R7 (NS);                               /* s3' */
	R6 = R6 + R6 (NS) || [P0 + 12] = R7;
	R5 = R5 + R6 (NS);                               /* s0' */
	A1 = R0.L * R2.H, A0 = R0.L * R2.L || R2 = [I1++] || [P0] = R5;
	A1 += R0.H * R2.H, A0 += R0.H * R2.L || R2 = [I1++];
	A1 += R1.L * R2.H, A0 += R1.L * R2.L || R2 = [I1++] || R6 = [P0 + 4];
	A1 += R1.H * R2.H, A0 += R1.H * R2.L || R2 = [I1++] || R0 = [P0 + 8];
	R3 = (A1 += R3.L * R2.H), R2 = (A0 += R3.L * R2.L);
	R2 = R2 + R2 (NS);
	R6 = R6 + R2 (NS);                               /* s1' */
	R3 = R3 + R3 (NS) || [P0 + 4] = R6 || R2 = [I1++];
	R0 = R0 + R3 (NS);                               /* s2' */
	R1 = PACK(R7.H, R0.H) || [P0 + 8] = R0;
	R0 = PACK(R6.H, R5.H) || R3 = [P2 + 40];
	R4 = R4.H * R3.H (IS) || R7 = [P1 + 4];
	R4 = R4 << 5 (S) || R6 = [P1 + 8];               /* o */
	R7 = R7 + R6 (NS);
	R6 = R4.H * R7.H (IS) || [P1 + 4] = R7;
	R6 = R6 << 3 (S);                                /* the output in R6.H */
	A1 = R0.L * R2.H, A0 = R0.L * R2.L || R2 = [I1++] || R4 = [P0 + 12];
	A1 += R0.H * R2.H, A0 += R0.H * R2.L || R2 = [I1++] || R5 = [P2 + 40];
	A1 += R1.L * R2.H, A0 += R1.L * R2.L || R2 = [I1++] || R7 = W[P3++] (X);
.Ll_e:
	R3 = (A1 += R1.H * R2.H), A0 += R1.H * R2.L || R2 = [I1++] || W[I2++] = R6.H;
	P4 += 12;                                        /* the next sub-block; the next sample's head again with it */
	LAD_SET
	P3 += -2;
	I2 -= 2;
	R2 = [I1++];
	A1 = R0.L * R2.H, A0 = R0.L * R2.L || R2 = [I1++] || R4 = [P0 + 12];
	A1 += R0.H * R2.H, A0 += R0.H * R2.L || R2 = [I1++] || R5 = [P2 + 40];
	A1 += R1.L * R2.H, A0 += R1.L * R2.L || R2 = [I1++] || R7 = W[P3++] (X);
.Ll_oe:
	R3 = (A1 += R1.H * R2.H), A0 += R1.H * R2.L || R2 = [I1++] || W[I2++] = R6.H;
	R3 = [SP + 4];
	R3 >>>= 7;
	P5 = [SP + LAD_ARGS + 8];
	[P5] = R3;
	SP += 12;
	RESTORE_L
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _pb_pass_lad, .-_pb_pass_lad
#endif
