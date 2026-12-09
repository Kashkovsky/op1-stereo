/* ludwig_kern.S: LUDWIG's Blackfin kernels, from the DRIFT piano prototype (OP1-Emulator run/drift-piano-2026-11-14/proto
 * pv_kern.S: DRIFT's n2k_osc flags-0 loop and n2k_dcl loop, synth_sdk/plugins/drift/nosc2_kern.S, here in one loop; one
 * radix-2 FFT stage) and LUDWIG's own: the first two stages, the real-table pre-pass, magnitudes, phases, splice.
 * Each one's C spec is in ludwig_voice.h (ld_*_c); the host and Blackfin builds give the same samples (test/exact_check.py).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#if defined(__bfin__)
.text
/* ld_od_s (spec ld_od_c): tn 0, to 4, out 8, ph 12, inc 16, z 20, r 24, d 28, osh 32, sh 36 (24 or 25).
 * I0 ph (M0 inc), I3 xw : 32767 - xw (M3 its step as one 32-bit add, 256 << 16 - 256: the low half stays >= 256 until
 * the last sample, so no borrow crosses), I1 r (M1 d), R6 z, R7 -osh, R2 32767, P0 to, P1 tn, P2 out.
 * The oscillator's body is the prototype's pv_osc_s (DRIFT's n2k_osc), the output stage its pv_dcl_s (n2k_dcl). */
.macro LD_OD_BODY sh, fs
    R0 = I0;
    R1 = R0 >> \sh;                            /* q */
    R0 <<= \fs;
    R4 = R0 >> 17;                             /* f */
    R5 = R2 - R4;
    R5 = PACK(R4.L, R5.L);                     /* f : g */
    P4 = R1;
    P4 = P4 << 1;
    P3 = P1 + P4;
    P4 = P0 + P4;
    R4 = W[P4] (X);
    A0 = R4.L * R5.L (IS) || R4 = W[P4 + 2] (X);
    A0 += R4.L * R5.H (IS) || R4 = W[P3] (X);
    A1 = R4.L * R5.L (IS) || R4 = W[P3 + 2] (X);
    A1 += R4.L * R5.H (IS);
    A0 = A0 >>> 15;
    A1 = A1 >>> 15;
    R4.H = A1, R4.L = A0 (IS);                 /* sn : so */
    R3 = I3;
    A0 = R4.L * R3.L, A1 = R4.H * R3.H (IS);
    A0 += A1;
    A0 = A0 >>> 17;
    R0.L = A0 (IS);
    R0 = R0.L (X);                             /* y */
    R1 = R6 >>> 9;
    R6 = R6 + R0;
    R6 = R6 - R1;                              /* z */
    R3 = R6 >>> 9;
    R0 = R0 - R3;
    R0 = R0 << 16 (S);
    R0 >>>= 16;                                /* y2 */
    I1 += M1;
    R3 = I1;
    R3 >>>= 7;
    A0 = R0.L * R3.L (IS);
    A0 = ASHIFT A0 BY R7.L;
    R0.L = A0 (IS);
    W[P2++] = R0;
    I0 += M0;
.endm
.global _ld_od_s
.align 4
_ld_od_s:
    [--SP] = (R7:4, P5:3);
    P5 = R0;
    P1 = [P5 + 0];
    P0 = [P5 + 4];
    P2 = [P5 + 8];
    R0 = [P5 + 12]; I0 = R0;
    R0 = [P5 + 16]; M0 = R0;
    R6 = [P5 + 20];
    R0 = [P5 + 24]; I1 = R0;
    R0 = [P5 + 28]; M1 = R0;
    R7 = [P5 + 32];
    R7 = -R7;
    R0.L = 32767 - 255; R0.H = 255; I3 = R0;
    R0.L = 0xFF00; R0.H = 0x00FF; M3 = R0;      /* 256 << 16 - 256 */
    R2 = 32767 (X);
    R0 = [P5 + 36];
    P3 = 128;
    R1 = 24;
    CC = R0 == R1;
    IF !CC JUMP od_7;
    LSETUP(od8_s, od8_e) LC0 = P3;
od8_s: LD_OD_BODY 24, 8
od8_e: I3 += M3;
    JUMP od_out;
od_7:
    LSETUP(od7_s, od7_e) LC0 = P3;
od7_s: LD_OD_BODY 25, 7
od7_e: I3 += M3;
od_out:
    R0 = I0; [P5 + 12] = R0;
    [P5 + 20] = R6;
    R0 = I1; [P5 + 24] = R0;
    (R7:4, P5:3) = [SP++];
    RTS;

/* ld_s12_s (spec ld_s12_c): z (R0), M (R1): the first two FFT stages, four complex at a time */
.global _ld_s12_s
.align 4
_ld_s12_s:
    [--SP] = (R7:4, P5:3);
    P0 = R0;
    R1 >>= 2;
    P1 = R1;
    LSETUP(s12_s, s12_e) LC0 = P1;
s12_s: R0 = [P0];
    R1 = [P0 + 4];
    R2 = [P0 + 8];
    R3 = [P0 + 12];
    R4 = R0 +|+ R1, R5 = R0 -|- R1 (S);        /* s0, s1 */
    R6 = R2 +|+ R3, R7 = R2 -|- R3 (S);        /* s2, s3 */
    R0 = R4 +|+ R6, R2 = R4 -|- R6 (S);
    R7 = PACK(R7.L, R7.H);
    R1 = R5 +|- R7, R3 = R5 -|+ R7 (S);        /* s1 + i s3, s1 - i s3 */
    [P0++] = R0;
    [P0++] = R1;
    [P0++] = R2;
s12_e: [P0++] = R3;
    (R7:4, P5:3) = [SP++];
    RTS;

/* pv_stage_s: one radix-2 DIT stage. z 0, groups 4, half 8, tw 12, twstep 16 (bytes), mode 20 (0: a + t, a - t
 * saturating; 1: (a + t) >> 1, (a - t) >> 1). t = cmul(b, w): (br wr - bi wi, br wi + bi wr), fractional, rounded.
 * P0 a, P1 b, I0 twiddles (M0 step), LC1 groups, LC0 butterflies of a group */
.global _ld_stage_s
.align 4
_ld_stage_s:
    [--SP] = (R7:4, P5:3);
    P5 = R0;
    P0 = [P5 + 0];
    P4 = [P5 + 4];
    P2 = [P5 + 8];
    R0 = [P5 + 12]; I1 = R0;
    R0 = [P5 + 16]; M0 = R0;
    R6 = [P5 + 20];
    P3 = P2 << 2;
    CC = R6 == 0;
    IF !CC JUMP st_fwd;
    LSETUP(si_os, si_oe) LC1 = P4;
si_os: P1 = P0 + P3;
    I0 = I1;
    LSETUP(si_s, si_e) LC0 = P2;
si_s: R1 = [I0 ++ M0];
    R0 = [P1];
    R2 = [P0];
    A1 = R0.L * R1.H, A0 = R0.L * R1.L (W32);
    R3.H = (A1 += R0.H * R1.L), R3.L = (A0 -= R0.H * R1.H);
    R4 = R2 +|+ R3, R5 = R2 -|- R3 (S);
    [P0++] = R4;
si_e: [P1++] = R5;
si_oe: P0 = P1;
    (R7:4, P5:3) = [SP++];
    RTS;
st_fwd:
    LSETUP(sf_os, sf_oe) LC1 = P4;
sf_os: P1 = P0 + P3;
    I0 = I1;
    LSETUP(sf_s, sf_e) LC0 = P2;
sf_s: R1 = [I0 ++ M0];
    R0 = [P1];
    R2 = [P0];
    A1 = R0.L * R1.H, A0 = R0.L * R1.L (W32);
    R3.H = (A1 += R0.H * R1.L), R3.L = (A0 -= R0.H * R1.H);
    R4 = R2 +|+ R3, R5 = R2 -|- R3 (ASR);
    [P0++] = R4;
sf_e: [P1++] = R5;
sf_oe: P0 = P1;
    (R7:4, P5:3) = [SP++];
    RTS;

/* ld_mag_s (spec ld_mag_c): a0 0, a1 4, b0 8, b1 12, lgn 16, amp 20, e2 24, K 28, wt 32, wl 36, tilt 40, tp 44.
 * P0..P3 the four code rows, I0 lgn, I1 amp, P4 e2, R4 tp, R5 tilt, R6 wt, R7 wl */
.global _ld_mag_s
.align 4
_ld_mag_s:
    [--SP] = (R7:4, P5:3);
    P5 = R0;
    P0 = [P5 + 0];
    P1 = [P5 + 4];
    P2 = [P5 + 8];
    P3 = [P5 + 12];
    R0 = [P5 + 16]; I0 = R0;
    R0 = [P5 + 20]; I1 = R0;
    P4 = [P5 + 24];
    R6 = [P5 + 32];
    R7 = [P5 + 36];
    R5 = [P5 + 40];
    R4 = [P5 + 44];
    R0 = [P5 + 28];
    CC = R0 <= 0;
    IF CC JUMP mg_done;
    P5 = R0;
    LSETUP(mg_s, mg_e) LC0 = P5;
mg_s: R0 = B[P0++] (Z);
    R1 = B[P1++] (Z);
    R1 = R1 - R0;
    R1 = R1.L * R6.L (IS);
    R0 <<= 8;
    R0 = R0 + R1;                              /* ca */
    R2 = B[P2++] (Z);
    R3 = B[P3++] (Z);
    R3 = R3 - R2;
    R3 = R3.L * R6.L (IS);
    R2 <<= 8;
    R2 = R2 + R3;                              /* cb */
    R2 = R2 - R0;
    R2 *= R7;
    R2 >>>= 8;
    R0 = R0 + R2;                              /* the layers blended */
    R1.L = W[I0++];
    R1 = R1.L * R5.L (IS);
    R1 = R1 - R4;
    R1 >>>= 8;
    R0 = R0 - R1;                              /* TONE */
    R1 = 0;
    R0 = MAX(R0, R1);
    R1 = R0 << 20;
    R1 >>= 24;                                 /* (c >> 4) & 255 */
    R0 >>= 12;
    P5 = R1;
    P5 = P4 + (P5 << 1);
    R1 = W[P5] (Z);
    R1 >>= R0;
mg_e: W[I1++] = R1.L;
mg_done:
    (R7:4, P5:3) = [SP++];
    RTS;

/* ld_phs_s (spec ld_phs_c): sl 0, dth 4, amp 8, X 12, cs 16, K 20, n1 24, p0 28.
 * P0 slots, I0 dth, I1 amp, I2 p0, P3 X, P4 cs, R5 0x7fff, R7 n1 */
.global _ld_phs_s
.align 4
_ld_phs_s:
    [--SP] = (R7:4, P5:3);
    P5 = R0;
    P0 = [P5 + 0];
    R0 = [P5 + 4]; I0 = R0;
    R0 = [P5 + 8]; I1 = R0;
    P3 = [P5 + 12];
    P4 = [P5 + 16];
    R7 = [P5 + 24];
    R0 = [P5 + 28]; I2 = R0;
    R5.L = 0x7fff; R5.H = 0;
    R0 = [P5 + 20];
    CC = R0 <= 0;
    IF CC JUMP ph_done;
    P5 = R0;
    LSETUP(ph_s, ph_e) LC0 = P5;
ph_s: R0 = B[P0++] (Z);                        /* slot */
    R1 = [I0++];
    R1 *= R7;                                  /* dth x n1 */
    R2.L = W[I2++];
    R2 = R2 << 16;                             /* p0 << 16 */
    R1 = R1 + R2;                              /* t */
    R2 = R1 >> 24;
    P1 = R2;
    P1 = P4 + (P1 << 2);
    R3 = R1 >> 9;
    R3 = R3 & R5;
    R3 = PACK(R3.L, R3.L);                     /* f : f */
    R1 = [P1];
    R2 = [P1 + 4];
    R2 = R2 -|- R1 (S);
    R2.H = R2.H * R3.H, R2.L = R2.L * R3.L (T);
    R1 = R1 +|+ R2 (S);                        /* the phasor */
    R3.L = W[I1++];
    R3 = PACK(R3.L, R3.L);
    R1.H = R1.H * R3.H, R1.L = R1.L * R3.L (T);
    P2 = R0;
    P2 = P3 + (P2 << 2);
    R2 = [P2];
    R2 = R2 +|+ R1 (S);
ph_e: [P2] = R2;
ph_done:
    (R7:4, P5:3) = [SP++];
    RTS;

/* ld_pack_s (spec ld_pack_c): X 0, z 4, tw 8, br7 12, M 16, twb 20, rs 24.
 * P0 X[k] up, P4 X[M - k] down, I0 twiddles (M0 step), P2 br7, P1 z, R7 rs */
.global _ld_pack_s
.align 4
_ld_pack_s:
    [--SP] = (R7:4, P5:3);
    P5 = R0;
    P0 = [P5 + 0];
    P1 = [P5 + 4];
    R0 = [P5 + 8]; I0 = R0;
    R0 = [P5 + 20]; M0 = R0;
    P2 = [P5 + 12];
    R7 = [P5 + 24];
    R0 = [P5 + 16];
    R1 = 0;
    [P1] = R1;
    P3 = R0;
    P4 = P0 + (P3 << 2);
    P0 += 4;
    P4 += -4;
    I0 += M0;
    P2 += 1;
    R0 += -1;
    P3 = R0;
    LSETUP(pk_s, pk_e) LC0 = P3;
pk_s: R2 = [P0++];
    R3 = [P4--];
    R5 = R2 +|- R3, R4 = R2 -|+ R3 (S);        /* d = x - conj y, e = x + conj y */
    R1 = [I0 ++ M0];
    A1 = R5.L * R1.H, A0 = R5.L * R1.L (W32);
    R6.H = (A1 += R5.H * R1.L), R6.L = (A0 -= R5.H * R1.H);   /* o = d tw */
    R6 = PACK(R6.L, R6.H);
    R4 = R4 +|- R6 (S);                        /* e + i o */
    R4 = R4 >>> 1 (V);
    R0 = B[P2++] (Z);
    R0 >>= R7;
    P5 = R0;
    P5 = P1 + (P5 << 2);
pk_e: [P5] = R4;
    (R7:4, P5:3) = [SP++];
    RTS;

/* ld_spl_s (spec ld_spl_c): sb 0, out 4, n 8, sp 12, step 16, gm 20, gs 24, ws 28, dws 32, wy 36, dwy 40, cw 44.
 * P0 sb, P1 out, P4 cw, R7 sp, R6 step, R5 gm, R4 gs, I1 ws (M1 dws), I2 wy (M2 dwy) */
.global _ld_spl_s
.align 4
_ld_spl_s:
    [--SP] = (R7:4, P5:3);
    P5 = R0;
    R0 = [P5 + 8];
    CC = R0 <= 0;
    IF CC JUMP sl_done;
    P3 = R0;
    P0 = [P5 + 0];
    P1 = [P5 + 4];
    R7 = [P5 + 12];
    R6 = [P5 + 16];
    R5 = [P5 + 20];
    R4 = [P5 + 24];
    R0 = [P5 + 28]; I1 = R0;
    R0 = [P5 + 32]; M1 = R0;
    R0 = [P5 + 36]; I2 = R0;
    R0 = [P5 + 40]; M2 = R0;
    P4 = [P5 + 44];
    LSETUP(sl_s, sl_e) LC0 = P3;
sl_s: R0 = R7 >> 16;
    P2 = R0;
    P2 = P0 + (P2 << 1);
    R1 = R7 << 16;
    R1 >>= 25;                                 /* (sp >> 9) & 127 */
    R1 <<= 3;
    P5 = R1;
    P5 = P4 + P5;
    R2 = [P5];                                 /* w1 : w0 */
    R3 = [P5 + 4];                             /* w3 : w2 */
    R0 = W[P2] (X);
    A0 = R0.L * R2.L (IS);
    R0 = W[P2 + 2] (X);
    A0 += R0.L * R2.H (IS);
    R0 = W[P2 + 4] (X);
    A0 += R0.L * R3.L (IS);
    R0 = W[P2 + 6] (X);
    A0 += R0.L * R3.H (IS);
    A0 = A0 >>> 14;
    R0 = A0;
    R0 = R0.L * R5.L (IS);
    R0 >>>= R4;
    R0 = R0 << 16 (S);
    R0 >>>= 16;                                /* s, gained */
    R1 = I1;
    R1 >>= 9;
    R0 = R0.L * R1.L (IS);
    R0 >>>= 14;
    R2 = W[P1] (X);
    R1 = I2;
    R1 >>= 9;
    R2 = R2.L * R1.L (IS);
    R2 >>>= 14;
    R0 = R0 + R2;
    R0 = R0 << 16 (S);
    R0 >>>= 16;
    W[P1++] = R0;
    I1 += M1;
    I2 += M2;
sl_e: R7 = R7 + R6;
sl_done:
    (R7:4, P5:3) = [SP++];
    RTS;
#endif
