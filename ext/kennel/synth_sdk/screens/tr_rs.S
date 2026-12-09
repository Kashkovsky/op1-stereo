/* Track outs: two tracks' resampling in one pass (screens/usbtrack.c tr_rs_pair, the C kept for host builds and
 * -DTR_RS_C_REF), bit for bit. R246's resampler arithmetic per channel (tape_resample_read 0xFFA06194): 16 fractional
 * MACs with 32-bit saturation (W32), the gain times the accumulator's high half rounded, the gain stepped after each
 * output. The source holds the pair as words (track a low half, track b high half), so one dual MAC does a tap of
 * both: A0 += c * s.L (a), A1 += c * s.H (b), with the next coefficient (P2, stride 64 halfwords) and source word (I0)
 * loaded in the same instruction: 16 cycles + about 12 per output pair.
 *   void tr_rs_pair(const tr_rs_job *j)   j: 0 src, 4 coef, 8 out_a, 12 out_b, 16 pos, 20 inc, 24 g (int16), 26 gi
 * Saves R4..R7, P3..P5; L0 / L1 / L2 stay 0 (I0..I2 linear). Reads one coefficient row and one source word past the
 * last tap (the loop's look-ahead; the caller pads the source). Host builds assemble it empty. */
#ifdef __bfin__
	.text
	.align 4
	.global _tr_rs_pair
	.type _tr_rs_pair, STT_FUNC
_tr_rs_pair:
	[--SP] = (R7:4, P5:3);
	P0 = R0;
	P4 = [P0];                          /* src */
	P3 = [P0 + 4];                      /* coef */
	R0 = [P0 + 8];
	I2 = R0;                            /* out a */
	R0 = [P0 + 12];
	I1 = R0;                            /* out b */
	R6 = [P0 + 16];                     /* pos */
	R1 = [P0 + 20];                     /* inc */
	R7 = W[P0 + 24] (X);                /* g */
	R5 = W[P0 + 26] (X);                /* gi */
	P1 = 128 (X);                       /* coefficient row stride (64 halfwords) */
	P5 = 16 (X);
	P0 = 64 (X);
	LSETUP (.Lo_b, .Lo_e) LC1 = P0;
.Lo_b:
	R6 = R6 + R1;                       /* pos += inc */
	R0 = R6 >>> 6;                      /* idx */
	R4 = ~R6;
	R4 <<= 26;
	R4 >>= 26;                          /* 63 - (pos & 63) */
	P0 = R0;
	P2 = R4;
	P0 = P4 + (P0 << 2);
	P2 = P3 + (P2 << 1);
	I0 = P0;
	R2.H = W[P2++P1];
	A1 = A0 = 0 || R3 = [I0++] || NOP;
	LSETUP (.Li, .Li) LC0 = P5;
.Li:	A1 += R2.H * R3.H, A0 += R2.H * R3.L (W32) || R2.H = W[P2++P1] || R3 = [I0++];
	R3 = A0.W;
	R4.H = R7.L * R3.H;                 /* g x high half, rounded */
	R3 = A1.W;
	R0.H = R7.L * R3.H || W[I2++] = R4.H || NOP;
	W[I1++] = R0.H;
.Lo_e:	R7.L = R7.L + R5.L (S);             /* the gain ramp */
	(R7:4, P5:3) = [SP++];
	RTS;
	.size _tr_rs_pair, .-_tr_rs_pair
#endif

/* The tape mix takeover's loops (screens/usbtrack.c, its C is the reference: host builds and -DTR_RS_C_REF;
 * harness/tp_mix_check.py compares them on bcore). Save what they use of R4..R7; L0..L3 stay 0. R246's own loops are
 * 5 instructions a sample (mix) and about 50 an output pair (resampler, 0xFFA06194). */
#ifdef __bfin__
	.text
/*   void tp_pack_s(uint32_t *dst, const int16_t *lo, const int16_t *hi, int32_t n)
 * dst[i] = lo[i] | hi[i] << 16 for i < n (the exact path's interleaved copy for tr_rs_pair). */
	.align 4
	.global _tp_pack_s
	.type _tp_pack_s, STT_FUNC
_tp_pack_s:
	R3 = [SP + 12];
	CC = R3 <= 0;
	if CC jump .Lpk_ret;
	P0 = R0;
	I0 = R1;
	I1 = R2;
	P1 = R3;
	LSETUP (.Lpk_b, .Lpk_e) LC0 = P1;
.Lpk_b:	MNOP || R0.L = W[I0++] || R1.L = W[I1++];
	R0 = PACK (R1.L, R0.L);
.Lpk_e:	[P0++] = R0;
.Lpk_ret:
	RTS;
	.size _tp_pack_s, .-_tp_pack_s

/*   void tp_mix_s(int16_t *l, int16_t *r, const int16_t *g, const int16_t *tr)
 * The fast path (usbtrack.c tp_mix): l[n] / r[n] = the tracks' tr[t * 64 + n] x g[t] / g[4 + t] (R.H = g * x, rounded),
 * summed with 16-bit saturation in track order, 64 outputs; one vector multiply and one vector add per track. */
	.align 4
	.global _tp_mix_s
	.type _tp_mix_s, STT_FUNC
_tp_mix_s:
	[--SP] = (R7:4);
	P0 = R0;
	P1 = R1;
	P2 = R2;
	R0 = W[P2] (X);
	R1 = W[P2 + 8] (X);
	R4 = PACK (R1.L, R0.L);             /* track 1: H right gain, L left gain */
	R0 = W[P2 + 2] (X);
	R1 = W[P2 + 10] (X);
	R5 = PACK (R1.L, R0.L);
	R0 = W[P2 + 4] (X);
	R1 = W[P2 + 12] (X);
	R6 = PACK (R1.L, R0.L);
	R0 = W[P2 + 6] (X);
	R1 = W[P2 + 14] (X);
	R7 = PACK (R1.L, R0.L);
	R3 = [SP + 28];                     /* tr: 12 + 16 */
	I0 = R3;
	R2 = 128;
	R3 = R3 + R2;
	I1 = R3;
	R3 = R3 + R2;
	I2 = R3;
	R3 = R3 + R2;
	I3 = R3;
	P2 = 64;
	LSETUP (.Lmx_b, .Lmx_e) LC0 = P2;
.Lmx_b:	MNOP || R0.L = W[I0++] || R1.L = W[I1++];
	R2.H = R4.H * R0.L, R2.L = R4.L * R0.L || R0.L = W[I2++] || NOP;
	R3.H = R5.H * R1.L, R3.L = R5.L * R1.L || R1.L = W[I3++] || NOP;
	R2 = R2 +|+ R3 (S);
	R3.H = R6.H * R0.L, R3.L = R6.L * R0.L;
	R2 = R2 +|+ R3 (S);
	R3.H = R7.H * R1.L, R3.L = R7.L * R1.L;
	R2 = R2 +|+ R3 (S);
	W[P0++] = R2;
	R2 >>= 16;
.Lmx_e:	W[P1++] = R2;
	(R7:4) = [SP++];
	RTS;
	.size _tp_mix_s, .-_tp_mix_s

/*   void tp_gx_s(const int16_t *src, int16_t *trk, int32_t nt, int16_t *a, int16_t *b, int32_t n, uint32_t g)
 * The exact path's gather (usbtrack.c tp_gather), one record: the track out's samples (trk, stride 2 halfwords: the
 * pair layout) gather src[i] for i < nt (trk[2 i] = sat16(trk[2 i] + s)), and R246's buffers get the replayed loop,
 * a[i] = sat16(a[i] + g.L s), b[i] = sat16(b[i] + g.H s) for i < n (nt <= n). 5 instructions a sample while both,
 * 4 after. Reads one sample past src[n - 1]. */
	.align 4
	.global _tp_gx_s
	.type _tp_gx_s, STT_FUNC
_tp_gx_s:
	[--SP] = (R7:4);
	I3 = R0;                            /* src */
	R3 = R1;
	R3 += -2;
	I2 = R3;                            /* trk - 2: += 2 before the load, ++ at the store */
	P0 = R2;
	R3 = [SP + 28];                     /* a: 12 + 16 */
	I0 = R3;
	R3 = [SP + 32];                     /* b */
	I1 = R3;
	R6 = [SP + 36];                     /* n */
	R5 = [SP + 40];                     /* gains: L for a, H for b */
	R6 = R6 - R2;
	P1 = R6;
	R0.L = W[I3++];
	CC = R2 <= 0;
	if CC jump .Lgx_r;
	LSETUP (.Lgx_b, .Lgx_e) LC0 = P0;
.Lgx_b:	R2.H = R5.H * R0.L, R2.L = R5.L * R0.L || R1.L = W[I0] || I2 += 2;
	R1.L = R1.L + R2.L (S) || R3.L = W[I2] || R4.L = W[I1];
	R4.L = R4.L + R2.H (S) || W[I0++] = R1.L || NOP;
	R3.L = R3.L + R0.L (S) || W[I1++] = R4.L || R0.L = W[I3++];
.Lgx_e:	MNOP || W[I2++] = R3.L || NOP;
.Lgx_r:
	CC = R6 <= 0;
	if CC jump .Lgx_ret;
	LSETUP (.Lgr_b, .Lgr_e) LC0 = P1;
.Lgr_b:	R2.H = R5.H * R0.L, R2.L = R5.L * R0.L || R1.L = W[I0] || R4.L = W[I1];
	R1.L = R1.L + R2.L (S) || R0.L = W[I3++] || NOP;
	R4.L = R4.L + R2.H (S) || W[I0++] = R1.L || NOP;
.Lgr_e:	W[I1++] = R4.L;
.Lgx_ret:
	(R7:4) = [SP++];
	RTS;
	.size _tp_gx_s, .-_tp_gx_s

/*   void tp_gt_s(const int16_t *src, int16_t *trk, int32_t n)
 * The fast path's gather, one record: trk[2 i] = sat16(trk[2 i] + src[i]) for i < n. 4 instructions a sample. */
	.align 4
	.global _tp_gt_s
	.type _tp_gt_s, STT_FUNC
_tp_gt_s:
	CC = R2 <= 0;
	if CC jump .Lgt_ret;
	I3 = R0;
	I2 = R1;
	I1 = R1;
	P0 = R2;
	LSETUP (.Lgt_b, .Lgt_e) LC0 = P0;
.Lgt_b:	MNOP || R3.L = W[I2++] || R0.L = W[I3++];
	R3.L = R3.L + R0.L (S) || I2 += 2 || NOP;
	MNOP || W[I1++] = R3.L || NOP;
.Lgt_e:	I1 += 2;
.Lgt_ret:
	RTS;
	.size _tp_gt_s, .-_tp_gt_s
#endif
