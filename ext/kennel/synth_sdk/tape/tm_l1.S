/* STEFAN's L1 block (after op1r-src tape/tm_l1.S and tape/tm_loop.S by xoza; GPL-3.0-or-later with the OP-1 firmware
 * permission, PROVENANCE.md). Linked in SDRAM between tm_l1_start / tm_l1_end and copied by tape/tm_on.c through DTEST
 * into R246's game-mode range of core_block_process, 0xFFA01D60..0xFFA020A8 (840 bytes, the Lander's; never reached
 * since the Lander went: reached only with R4 == 2), only while STEFAN is on; R246's bytes go back when it turns off.
 * Everything here is position independent: pc-relative only inside the block, data and SDRAM code by absolute address.
 *   +0  guard: a jump over the range (to 0xFFA020A8, where R246's game-mode branch ends), as op1r
 *   tm_l1_tpskip: CALLed from tape_play_mix 0xFFA06E04 (in place of R0 = [SP + 0x68], the gather loop's head). With
 *       tm_live, R246's 4-track gather (clip lookups, loop crossfade, mix) is skipped: the per-track gains (stack L[4]
 *       at FP - 0x48, R[4] at FP - 0x40) go to tm_g, the loop-crossfade flag 0x018C17F4 is cleared, and it returns to
 *       the loop's exit 0xFFA071DC (which does R0 = [SP + 0x68] itself). R246's transport, resampler and start / stop
 *       ramp still run; tm_block replaces the output.
 *   tm_l1_rec: CALLed from 0xFFA0217A / 0xFFA02DCA in place of CALL tape_record_block 0xFFA06334 (R0 = the bus):
 *       a tail jump to tm_rec_entry (SDRAM), which returns to R246's caller. P1 is a scratch register there (C ABI),
 *       and no stack is touched, so tm_rec_entry sees the caller's argument area exactly as R246's routine would.
 *   tm_hloop: the fast path's inner loop (op1r tm_loop.S), called through tm_hloop_l1 (tape/tm.c):
 *       64 samples, 4-point Hermite (Catmull-Rom) from one chunk, mixed into the accumulators, bit-exact with tm_hloop_c:
 *       n = r >> 16, f = (r & 0xFFFF) >> 4
 *       c1 = (s1 - sm) >> 1, c2 = sm - (5 s0 >> 1) + 2 s1 - (s2 >> 1), c3 = ((s2 - sm) >> 1) + (3 (s0 - s1) >> 1)
 *       v = sat16((((c3 f >> 12) + c2) f >> 12 + c1) f >> 12 + s0); accL += v gl >> shift, accR += v gr >> shift; r += st
 *       void tm_hloop(const int16_t *d, int32_t r, int32_t st, uint32_t gains (gl low, gr high), int32_t shift,
 *                     int32_t *accL, int32_t *accR, int16_t *out (v per sample, pre-fader))
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
	.section .kn_stefan,"ax"
	.align 8
	.global _tm_l1_start
_tm_l1_start:
	jump.l _tm_l1_start + 0x348;                /* 0xFFA01D60 -> 0xFFA020A8 once copied (pc-relative) */

	.align 4
	.global _tm_l1_tpskip
_tm_l1_tpskip:
	[--SP] = ASTAT; [--SP] = P0; [--SP] = R1;
	P0.L = _tm_live; P0.H = _tm_live;
	R1 = B[P0] (Z);
	CC = R1 == 0;
	if CC jump 1f;
	P0.L = _tm_g; P0.H = _tm_g;
	R1 = [FP + -0x48]; [P0] = R1;
	R1 = [FP + -0x44]; [P0 + 4] = R1;
	R1 = [FP + -0x40]; [P0 + 8] = R1;
	R1 = [FP + -0x3C]; [P0 + 12] = R1;
	P0.L = 0x17F4; P0.H = 0x018C;
	R1 = 0; B[P0] = R1;
	R1.L = 0x71DC; R1.H = 0xFFA0;
	RETS = R1;
	R1 = [SP++]; P0 = [SP++]; ASTAT = [SP++];
	rts;
1:	R1 = [SP++]; P0 = [SP++]; ASTAT = [SP++];
	R0 = [SP + 0x68];
	rts;

	.align 4
	.global _tm_l1_rec
_tm_l1_rec:
	P1.L = _tm_rec_entry; P1.H = _tm_rec_entry;
	jump (P1);

	.align 4
	.global _tm_hloop
	.type _tm_hloop, STT_FUNC
_tm_hloop:
	[--SP] = (R7:4, P5:3);                      /* 7 words: the stack args move up by 28 */
	P0 = R0;                                    /* d */
	R7 = R1;                                    /* r (Q16) */
	M0 = R2;                                    /* st */
	R0 = [SP + 40]; I2 = R0;                    /* gains */
	R0 = [SP + 44]; I3 = R0;                    /* shift */
	P1 = [SP + 48];                             /* accL */
	P2 = [SP + 52];                             /* accR */
	R0 = [SP + 56]; I0 = R0;                    /* out */
	P4 = 64;
	LSETUP (1f, 2f) LC0 = P4;
1:	R0 = R7 >>> 16;
	P3 = R0;
	R6 = R7.L (Z);
	P3 = P0 + (P3 << 1);
	R6 >>= 4;                                   /* f, Q12 */
	R1 = W[P3 + -2] (X);                        /* sm */
	R2 = W[P3] (X);                             /* s0 */
	R3 = W[P3 + 2] (X);                         /* s1 */
	R4 = W[P3 + 4] (X);                         /* s2 */
	R0 = R2 - R3;                               /* c3 = ((s2 - sm) >> 1) + (3 (s0 - s1) >> 1) */
	R5 = R0 + R0;
	R0 = R0 + R5;
	R0 >>>= 1;
	R5 = R4 - R1;
	R5 >>>= 1;
	R5 = R5 + R0;
	R0 = R2 << 2;                               /* c2 = sm - (5 s0 >> 1) + 2 s1 - (s2 >> 1) */
	R0 = R0 + R2;
	R0 >>>= 1;
	R0 = R1 - R0;
	R0 = R0 + R3;
	R0 = R0 + R3;
	R4 >>>= 1;
	R0 = R0 - R4;
	R4 = R3 - R1;                               /* c1 = (s1 - sm) >> 1 */
	R4 >>>= 1;
	R5 *= R6;                                   /* Horner */
	R5 >>>= 12;
	R5 = R5 + R0;
	R5 *= R6;
	R5 >>>= 12;
	R5 = R5 + R4;
	R5 *= R6;
	R5 >>>= 12;
	R5 = R5 + R2;
	R5 = R5 << 16 (S);                          /* sat16, v in the high half */
	W[I0++] = R5.H;
	R1 = I2;
	R3 = R5.H * R1.L (IS);                      /* v gl */
	R5 = R5.H * R1.H (IS);                      /* v gr */
	R1 = I3;
	R3 >>>= R1;
	R5 >>>= R1;
	R0 = [P1];
	R0 = R0 + R3;
	[P1++] = R0;
	R0 = [P2];
	R0 = R0 + R5;
	[P2++] = R0;
	R0 = M0;
2:	R7 = R7 + R0;
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _tm_hloop, .-_tm_hloop
	.align 8
	.global _tm_l1_end
_tm_l1_end:
