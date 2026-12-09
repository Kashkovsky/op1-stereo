/* strum's three hot loops on the Blackfin, bit for bit the C in strum_player.h (which host builds and -DSTRUM_C_REF use).
 *
 * All three take one strum_run_t / strum_mix_t pointer in R0 (layouts and _Static_asserts in strum_player.h):
 *   strum_run_t: 0 src, 4 pred, 8 idx, 12 r0, 16 r1, 20 r2, 24 r3, 28 dtab, 32 ntab, 36 out, 40 n
 *   strum_mix_t: 0 buf, 4 rel, 8 step, 12 g, 16 dg, 20 acc, 24 n
 *
 * void strum_attack_run(strum_run_t *a)   n >= 1 whole ADPCM bytes from src (low nibble first) -> 2n samples at out.
 *   Per nibble c: q = idx * 16 + c; pred = clamp16(pred + dtab[q]); idx = ntab[q]; *out++ = pred. clamp16 is a
 *   saturating << 16 then >>> 16 (pred + dtab[q] stays within +-2^17, so the saturation is exactly the C's clamp).
 * void strum_body_run(strum_run_t *a)     n >= 1 whole bytes -> 4n timeline samples: per byte, v1 and v2 decoded as
 *   above, then out: r1, mid(r0, r1, r2, r3), r2, mid(r1, r2, r3, v1); the ring moves on by two (r2, r3, v1, v2).
 *   mid(a, b, c, d) = clamp16((9 (b + c) - a - d) >>> 4).
 * void strum_mix(strum_mix_t *m)          n >= 1 output samples: x = buf + (rel >> 16); f = (rel >> 2) & 0x3FFF;
 *   d = (x[1] >>> 1) - (x[0] >>> 1); y = x[0] + ((d * f) >>> 13); *acc++ += (y * g16) >>> 15; g += dg; rel += step.
 *   The products are 16 x 16 integer MACs (IS): d, f, y and g16 are 16-bit by construction (strum_player.h).
 * Callee-saved R4..R7, P3..P5 are saved; one hardware loop (LC0) each; no circular addressing (L registers stay 0).
 * Host builds assemble it empty.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifdef __bfin__
	.text

/* one nibble (in \c, destroyed): R0 pred, R1 idx, P3 dtab, P4 ntab; \t temp */
.macro DECODE c, t
	\t = R1 << 4;
	\t = \t + \c;                       /* q */
	P2 = \t;
	P2 = P3 + (P2 << 2);
	\c = [P2];                          /* dtab[q] */
	P2 = \t;
	P2 = P4 + P2;
	R1 = B[P2] (Z);                     /* idx = ntab[q] */
	R0 = R0 + \c;
	R0 = R0 << 16 (S);
	R0 >>>= 16;                         /* pred = clamp16(pred + dtab[q]) */
.endm

/* \d = mid(\a, \b, \c, \e) = clamp16((9 (b + c) - a - e) >>> 4), \t temp */
.macro MID d, a, b, c, e, t
	\d = \b + \c;
	\t = \d << 3;
	\d = \d + \t;
	\d = \d - \a;
	\d = \d - \e;
	\d >>>= 4;
	\d = \d << 16 (S);
	\d >>>= 16;
.endm

	.align 4
	.global _strum_attack_run
	.type _strum_attack_run, STT_FUNC
_strum_attack_run:
	[--SP] = (R7:4, P5:3);
	P5 = R0;                            /* the run */
	P0 = [P5 + 0];                      /* src */
	R0 = [P5 + 4];                      /* pred */
	R1 = [P5 + 8];                      /* idx */
	P3 = [P5 + 28];                     /* dtab */
	P4 = [P5 + 32];                     /* ntab */
	P1 = [P5 + 36];                     /* out */
	P2 = [P5 + 40];                     /* n bytes */
	LSETUP (.La_top, .La_end) LC0 = P2;
.La_top:
	R4 = B[P0++] (Z);
	R5 = R4 << 28;
	R5 >>= 28;                          /* low nibble */
	DECODE R5, R6
	W[P1++] = R0;
	R4 >>= 4;                           /* high nibble */
	DECODE R4, R6
.La_end:
	W[P1++] = R0;
	[P5 + 0] = P0;
	[P5 + 4] = R0;
	[P5 + 8] = R1;
	[P5 + 36] = P1;
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _strum_attack_run, .-_strum_attack_run

	.align 4
	.global _strum_body_run
	.type _strum_body_run, STT_FUNC
_strum_body_run:
	[--SP] = (R7:4, P5:3);
	P5 = R0;
	P0 = [P5 + 0];
	R0 = [P5 + 4];
	R1 = [P5 + 8];
	R2 = [P5 + 12];                     /* r0 */
	R3 = [P5 + 16];                     /* r1 */
	R4 = [P5 + 20];                     /* r2 */
	R5 = [P5 + 24];                     /* r3 */
	P3 = [P5 + 28];
	P4 = [P5 + 32];
	P1 = [P5 + 36];
	P2 = [P5 + 40];
	[--SP] = P5;                        /* the run, back at the end (P5 holds the byte in the loop) */
	LSETUP (.Lb_top, .Lb_end) LC0 = P2;
.Lb_top:
	R6 = B[P0++] (Z);
	P5 = R6;                            /* the byte */
	R6 <<= 28;
	R6 >>= 28;                          /* low nibble */
	DECODE R6, R7                       /* R0 = v1 */
	W[P1++] = R3;                       /* r1 */
	MID R6, R2, R3, R4, R5, R7
	W[P1++] = R6;                       /* mid(r0, r1, r2, r3) */
	W[P1++] = R4;                       /* r2 */
	MID R6, R3, R4, R5, R0, R7
	W[P1++] = R6;                       /* mid(r1, r2, r3, v1) */
	R2 = R4;                            /* r0 = r2 */
	R3 = R5;                            /* r1 = r3 */
	R4 = R0;                            /* r2 = v1 */
	R6 = P5;
	R6 >>= 4;                           /* high nibble */
	DECODE R6, R7                       /* R0 = v2 */
.Lb_end:
	R5 = R0;                            /* r3 = v2 */
	P5 = [SP++];
	[P5 + 0] = P0;
	[P5 + 4] = R0;
	[P5 + 8] = R1;
	[P5 + 12] = R2;
	[P5 + 16] = R3;
	[P5 + 20] = R4;
	[P5 + 24] = R5;
	[P5 + 36] = P1;
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _strum_body_run, .-_strum_body_run

	.align 4
	.global _strum_mix
	.type _strum_mix, STT_FUNC
_strum_mix:
	[--SP] = (R7:4, P5:3);
	P5 = R0;
	P0 = [P5 + 0];                      /* buf */
	R0 = [P5 + 4];                      /* rel */
	R1 = [P5 + 8];                      /* step */
	R2 = [P5 + 12];                     /* g */
	R3 = [P5 + 16];                     /* dg */
	P1 = [P5 + 20];                     /* acc */
	P3 = [P5 + 24];                     /* n */
	LSETUP (.Lm_top, .Lm_end) LC0 = P3;
.Lm_top:
	R4 = R0 >> 16;
	P2 = R4;
	P2 = P0 + (P2 << 1);
	R5 = W[P2] (X);                     /* a = x[0] */
	R6 = W[P2 + 2] (X);                 /* b = x[1] */
	R6 >>>= 1;
	R7 = R5 >>> 1;
	R6 = R6 - R7;                       /* d */
	R7 = R0 << 16;
	R7 >>= 18;                          /* f = (rel >> 2) & 0x3FFF */
	R6 = R6.L * R7.L (IS);
	R6 >>>= 13;
	R6 = R6 + R5;                       /* y */
	R6 = R6.L * R2.L (IS);
	R6 >>>= 15;                         /* y g >> 15 */
	R4 = [P1];
	R4 = R4 + R6;
	[P1++] = R4;
	R2 = R2 + R3;                       /* g += dg */
.Lm_end:
	R0 = R0 + R1;                       /* rel += step */
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _strum_mix, .-_strum_mix
#endif
