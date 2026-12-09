/* LUDWIG: a spectral piano from the Salamander Grand Piano V3 (Alexander Holm, CC-BY 3.0), for the OP-1 (kennel synth
 * engine, own envelope). Each key plays its nearest sampled key's measured partials (every third key of the grand was
 * recorded; a key between is that key's spectrum resampled to its own pitch, as a sampler resamples), rebuilt every
 * block by one inverse FFT with the inharmonic partials at their own frequencies (ludwig_voice.h), after the
 * recording's first 30-50 ms. README.md has the design and the sources of every number.
 *
 * Knobs (page 1)                                Shift + turn (words 5 .. 7; a push resets the knob, ludwig_screen.c)
 *   blue   HAMMER  the velocity layer played:   RELEASE  the dampers: natural (0) .. long (about 3 s)
 *                  softer .. harder (centre: as the key's velocity)
 *   green  STRETCH the inharmonicity: pure      ATTACK   the recorded attack (lower half) or the synth's own onset
 *                  harmonic .. real (centre) .. bell
 *   white  SUSTAIN the decay: faster .. real ..  TUNING  8 temperaments (word 7 bits 0..6)
 *                  slower (x4 .. x1/4)
 *   orange TONE    darker .. flat .. brighter   PEDAL  the dampers stay up (word 7 bit 8; Shift + push toggles it)
 *                  (+-6 dB / octave)
 * HAMMER and STRETCH apply to the next notes; SUSTAIN, TONE, RELEASE and PEDAL to sounding ones too.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_plugin.h"
#include "ludwig_voice.h"
#include "ludwig_data.h"
#include "ludwig_view.h"
#include "ludwig_engine.h"

#define LD_LOUD 3584                    /* +10.5 dB (1.75 octaves, log2 Q11) on the old 8192 scale: R246 plays a voice about
                                         * 17 dB down (key gain, master), so 8192 left LUDWIG ~13 dB under DRIFT natively.
                                         * The top keys' recorded attacks at velocity 127 then peak at -0.5 dBFS */
#define LD_OS_LG2 ((13 << 11) + LD_LOUD) /* log2 of the output scale (Q11): the recording's full scale -> 8192 x 2^1.75 */
#define LD_RAIL 28672                   /* the synth's block limiter: table peak x gain at most 7/8 of full scale */
#define LD_LGOS ((int32_t)LD_OS_LG2 - LD_LG_ST)   /* log2(OS / S_T) */
#define LD_REL_STEP 686                 /* the natural damper: e^(-t / 200 ms), log2 Q16 a block (1.4512 ms / 200 ms / ln 2) */
#define LD_PULL_DECAY 32295             /* e^(-1.451 ms / 100 ms), Q15 */
#define LD_XF_INV 2435009               /* 2^15 x 2^16 / 882: the 10 ms crossfade's u (Q15) a sample, Q16 */
#define LD_LG20K 1956854                /* log2(20 kHz as an 88.2 kHz increment, 973915330), Q16 */
#define LD_FLOOR (-31744)               /* -93 dB (log2 Q11): the voice is done */

ld_slot_t ld_v[OP1_VOICES] __attribute__((aligned(32)));
static ld_l1_t ld_home __attribute__((aligned(32)));             /* the lease's SDRAM copy (state home, no-pool path) */
static uint8_t ld_home_ok, ld_seen[OP1_VOICES];
static volatile uint8_t ld_req[OP1_VOICES];                      /* note_on counts (any thread); render starts the note */
static volatile uint8_t ld_gate[OP1_VOICES];                     /* note_off clears (VoiceCtl's thread) */
static int8_t ld_last = 127;
static int32_t ld_tilt_now, ld_dlg2;                             /* TONE (codes / octave Q8); SUSTAIN's log2 rate (Q16) */
static int32_t ld_relstep = LD_REL_STEP;                       /* RELEASE: the damper's log2 step a block, Q16 */
static int16_t ld_k[8];                                          /* this block's knob words */
static int32_t ld_lg440;
#ifdef LD_PROF
uint32_t ld_pt[8], ld_plast;
#endif
#ifdef LD_HOST_STATS
int ld_tabpk;                                                    /* host builds: the largest table sample */
#endif

static inline int32_t ld_w(const int16_t *p, int i) { return p[i] < 0 ? 0 : p[i]; }

static void ld_tables_in(ld_l1_t *L)
{
    for (int i = 0; i < 257; i++) L->cs[i] = ld_cs_u[i];
    for (int i = 0; i < 128; i++) L->tw[i] = ld_tw_u[i];
    for (int i = 0; i < 257; i++) L->e2[i] = ld_e2[i];
    for (int i = 0; i < 128; i++) L->br7[i] = ld_br7[i];
    for (int i = 0; i < 129; i++) L->lgn[i] = ld_lgn[i];
    for (int i = 0; i < 256; i++) L->cw[i] = ld_cw_u[i];
}
static ld_l1_t *ld_lease(void)
{
    if (!ld_home_ok) { ld_tables_in(&ld_home); ld_home_ok = 1; }
    int fresh = 0;
    ld_l1_t *L = (ld_l1_t *)op1_l1_claim_state(OP1_L1_SYNTH, &ld_home, LD_L1_STATE, sizeof(ld_l1_t), &fresh);
    if (!L) return &ld_home;
    if (fresh) ld_tables_in(L);
    return L;
}
/* R246's target pitch per voice (88.2 kHz steps): the key, never the glide (strum.c has the story) */
#ifdef OP1_HOST
int32_t ld_host_target[6];                                       /* host builds: 0 = OP1_PITCH_INC's */
#define LD_VOICE_TARGET(v) ld_host_target[v]
#else
#define LD_VOICE_TARGET(v) (((const volatile int32_t *)0xFF8012D4)[v])
#endif
typedef char ld_l1_fits[sizeof(ld_l1_t) <= 8192 && !(LD_L1_STATE & 3) ? 1 : -1];

/* ---------------- note start ---------------- */
/* TONE's level compensation (log2 Q11): a tilt of T dB / octave about the energy centroid changes the level by about
 * (ln 10 / 20) T^2 s^2 dB (s: the spectrum's energy-weighted spread in octaves of partial number); the key's tq folds
 * the constants: -(tilt^2 x tq) >> 24 (gen_data.py) */
static inline int32_t ld_tone_comp(const ld_voice_t *v) { return -(int32_t)((((uint32_t)(v->tilt * v->tilt) >> 8) * v->sk->tq) >> 16); }

/* a chunk of the partials (slots, phase steps, start phases; STRETCH scales h - n), LD_PCHUNK a block from the note's
 * second block. Behind a recorded attack each partial starts where it reaches the excerpt's own phase (ss->ph, at the
 * donor's crossfade centre) at the played sample nx: p0 = ph - (slot x inc + y) nx - y, its rate per sample being
 * slot x inc + y (y = dth / 128, the slot offset, seen one sample late through the table crossfade). Without an
 * excerpt the fixed pattern, +-i by slot parity */
#define LD_PCHUNK 48
static void ld_partials(ld_voice_t *v)
{
    const ld_skey_t *sk = v->sk; const int M = 1 << (v->lgTL - 1), s8 = v->s8;
    const int32_t ih = (int32_t)(v->inc >> 15), il = (int32_t)(v->inc & 0x7fff), hmax = v->hmax;
    int q = v->kset, end = q + LD_PCHUNK < sk->N ? q + LD_PCHUNK : sk->N;
    for (; q < end; q++) {
        const int32_t n16 = (q + 1) << 16;
        const int32_t h = n16 + ((((sk->h[q] - n16) >> 4) * s8) >> 8) * 16;
        const int32_t sl = (h + 0x8000) >> 16;
        if (sl >= M || h >= hmax) { v->kdone = 1; break; }
        const int32_t e = (h - (sl << 16)) >> 1;                            /* Q15 */
        const uint32_t s = (uint32_t)(sl < 1 ? 0 : sl), y = (uint32_t)(ih * e + ((il * e) >> 15));
        v->slot[q] = (uint8_t)s;
        v->dth[q] = y << 7;
        v->p0[q] = v->splice ? (uint16_t)((((uint32_t)v->ss->ph[q] << 24) - s * v->phI - y * (uint32_t)(v->nx + 1) + 0x8000u) >> 16)
                             : (uint16_t)((s & 1) << 15 | 0x4000);
    }
    v->kset = (uint16_t)q;
    if (q >= sk->N) v->kdone = 1;
}

static void ld_start(int vi, ld_l1_t *L)
{
    ld_slot_t *S = &ld_v[vi]; ld_voice_t *v = &S->v;
    ld_seen[vi] = ld_req[vi];
    uint32_t inc0 = (uint32_t)LD_VOICE_TARGET(vi);                       /* the key's pitch, not a glide's */
    if (!inc0) inc0 = (uint32_t)OP1_PITCH_INC[OP1_BLOCK - 1];
    const int32_t lg = ld_log2(inc0 ? inc0 : 1);
    int32_t m = 69 + (((lg - ld_lg440) * 12 + 32768) >> 16);
    if (m < 0) m = 0; else if (m > 127) m = 127;
    int tsel = ld_w(ld_k, 7) & 0x7F; if (tsel > 7) tsel = 7;                  /* TUNING: word 7 bits 0..6 */
    const int32_t off = ld_tune[m] + ld_temper[tsel][m % 12];
    const int32_t lgp = lg + off;
    v->inc = ld_exp2(lgp);
    v->F = (int32_t)ld_exp2((30 << 16) + off);
    v->midi = (uint8_t)m;
    const ld_skey_t *sk = ld_skeys[ld_donor[m]];
    v->sk = sk;
    const uint32_t r = ld_exp2((16 << 16) + lgp - sk->lgf);                /* Q16 */
    /* velocity -> layers, HAMMER's shift */
    int32_t vel = OP1_VOICE_VEL[vi] >> 8; if (vel < 1 || vel > 127) vel = 127;
    int32_t p = ld_velp[vel] + (((ld_w(ld_k, 0) - 16384) * 5) >> 6);
    if (p < 0) p = 0; else if (p > 5 * 256) p = 5 * 256;
    int i0 = p >> 8; if (i0 > 4) i0 = 4;
    v->wl = p - (i0 << 8);
    v->sa = &sk->set[i0]; v->sb = &sk->set[i0 + 1];
    if (v->wl == 256) { v->sa = v->sb; v->wl = 0; }
    v->ss = v->wl < 128 ? v->sa : v->sb;
    /* partials: set up over the next blocks (ld_partials; from block 0 for the synth onset) */
    const int32_t k1 = ld_w(ld_k, 1);
    if (k1 <= 16384) v->s8 = (int16_t)(k1 >> 6); else { const int32_t d = (k1 - 16384) >> 6; v->s8 = (int16_t)(256 + ((7 * d * d) >> 8)); }
    v->lgTL = (uint8_t)(m < 60 ? 8 : 7);
    {   const int32_t l = LD_LG20K + (16 << 16) - ld_log2(v->inc);         /* 20 kHz / f0, Q16 */
        v->hmax = l >= (31 << 16) ? 0x7fffffff : (int32_t)ld_exp2(l); }
    v->K = 0; v->kset = 0; v->kdone = 0;
    /* read age, SUSTAIN */
    v->A = 0; v->ia = 0; v->dA = r >> 8; v->lgr = ld_log2(r) - (16 << 16);
    v->dA2 = ld_exp2((8 << 16) + v->lgr + ld_dlg2); v->dlg = ld_dlg2;
    /* TONE (its level once the partials are set up) */
    v->piv = sk->piv; v->tilt = ld_tilt_now; v->tcomp = ld_tone_comp(v);
    /* splice */
    const int Ls = m < 48 ? 2205 : m < 84 ? 1764 : 1323, Lx = m < 48 ? 1764 : m < 84 ? 1323 : 882;
    const ld_set_t *ss = v->ss;
    v->splice = (uint8_t)(m <= 109 && r < 72090 && ld_w(ld_k, 6) < 16384);   /* r < 1.1; ATTACK's lower half */
    if (v->splice) {
        v->a1 = 2 * Ls; v->a0 = 2 * Lx; v->bs = (v->a0 >> 7) - 1; if (v->bs < 0) v->bs = 0;
        v->sp = 0; v->sstep = r >> 1;
        const int li = (int)(ss - sk->set);
        v->rho = ld_pk_rho[m * LD_NL + li];
        v->pull_e = (int32_t)ld_exp2((15 << 16) + ld_pk_pull[m * LD_NL + li] * 32) - 32768;
        const uint32_t As = (uint32_t)(((uint64_t)(uint32_t)v->a1 * r) >> 15);    /* Q8 keyframe blocks at Ls */
        const uint32_t is = ld_seg(As, 0);
        v->lgs = ss->sgain + (ld_level(v, As, is) - ld_set_level(ss, As, is)) + LD_OS_LG2 - (14 << 11);   /* 2 x OS / 32768 x (x >> 1) */
        /* the join: the donor's crossfade centre falls at played sample nx = xc / r; the oscillator's increment (as
         * ld_block will compute it) x nx for the partials' start phases (ld_partials) */
        const uint32_t rinv = ld_exp2((16 << 16) + sk->lgf - lgp);                 /* 1 / r, Q16 */
        v->nx = (int32_t)(((uint32_t)sk->xc * rinv + 32768u) >> 16);
        v->phI = (uint32_t)(((uint64_t)(uint32_t)OP1_PITCH_INC[OP1_BLOCK - 1] * (uint32_t)v->F) >> 30) * (uint32_t)v->nx;
    } else {
        v->a0 = v->a1 = 0; v->bs = 0; v->pull_e = 0; v->lgs = 0; v->rho = 0;
        v->nx = 0; v->phI = 0;                    /* the synth from block 0, its phase at a zero of the first table (ld_block) */
    }
    v->ph = 0;
    v->age = 0; v->dcz = 0; v->rel = 0; v->gm_prev = 0; v->gs_prev = 0; v->lev = -32768;
    v->damper = (uint8_t)(m < 89);                                         /* a grand's top keys have none */
    S->live = 1; S->done = 0; S->gate = 1;                                 /* ld_gate: note_on's (a quick note_off stays) */
    ld_view_start(vi, m, vel);
}

/* ---------------- the splice: decode this block's source span, read it 4-tap, mix ---------------- */
/* source samples [i0, i1] of a splice (BFPD8, gen_data.py bfp8: 16-sample groups of 18 bytes, a shift, the first
 * sample, fifteen int8 steps) into sb, halved (x >> 1); outside [0, n) zero */
static void ld_decode(const uint8_t *g, int32_t n, int32_t i0, int32_t i1, int16_t *sb)
{
    int32_t i = i0;
    for (; i < 0 && i <= i1; i++) sb[i - i0] = 0;
    while (i <= i1 && i < n) {
        const uint8_t *b = g + (i >> 4) * 18; const int sh = b[0];
        int32_t x = (int16_t)(b[1] | b[2] << 8);
        const int32_t gs = i & ~15;
        for (int k = 0; k < 16 && gs + k <= i1; k++) {
            if (k) x += (int32_t)(int8_t)b[2 + k] * (1 << sh);
            if (gs + k >= i) sb[gs + k - i0] = (int16_t)(gs + k < n ? x >> 1 : 0);
        }
        i = gs + 16;
    }
    for (; i <= i1; i++) sb[i - i0] = 0;
}
/* the crossfade's weights at 88.2 kHz sample n of the note: u linear over 10 ms from a0, wn = 1 / sqrt(1 - 2 (1 - rho)
 * u (1 - u)) (power-normalised for the splice's correlation rho with the synth; ld_isq: 1 / sqrt over 0.5 .. 1);
 * ws = (1 - u) wn, wy = u wn, Q23 */
static void ld_xw(const ld_voice_t *v, int32_t n, int32_t *ws, int32_t *wy)
{
    const int32_t t = n - v->a0;
    const int32_t u = t <= 0 ? 0 : t >= 882 ? 32768 : (t * (LD_XF_INV >> 4)) >> 12;
    const int32_t x = 32768 - ((((32768 - v->rho) * 2) * ((u * (32768 - u)) >> 15)) >> 15);   /* Q15, 0.5 .. 1 */
    const int32_t i = (x - 16384) >> 8, f = (x - 16384) & 255;
    const int32_t y = ld_isq[i] + (((ld_isq[i + 1] - ld_isq[i]) * f) >> 8);   /* 1 / sqrt(x), Q14 */
    *ws = ((32768 - u) * y) >> 6; *wy = (u * y) >> 6;
}
static void ld_splice_mix(ld_voice_t *v, ld_l1_t *L, int16_t *out)
{
    const ld_set_t *ss = v->ss; const uint8_t *g = ld_splice + ss->soff; const int32_t n = ss->sn;
    const int32_t i0 = (int32_t)(v->sp >> 16) - 1;
    const int32_t i1 = (int32_t)((v->sp + 127 * v->sstep) >> 16) + 2;
    int16_t *sb = L->sbuf;
    ld_decode(g, n, i0, i1, sb);
    int32_t lg = v->lgs + (v->rel >> 5); if (lg > (1 << 11) + LD_LOUD) lg = (1 << 11) + LD_LOUD;
    struct ld_spl k = { sb, out, 0, v->sp - ((uint32_t)(i0 + 1) << 16), v->sstep, 0, 0, 1 << 23, 0, 0, 0, L->cw };
    ld_gain(lg, &k.gm, &k.gs);
    const int32_t nb = (int32_t)v->age << 7, e0 = v->a0 - nb, e1 = v->a1 - nb;   /* segment ends in this block */
    if (e0 > 0) {                                                           /* the splice alone */
        k.n = e0 > LD_BLK ? LD_BLK : e0;
        LD_SPL(&k);
    }
    if (e0 < LD_BLK && e1 > 0) {                                            /* the crossfade */
        const int32_t s0 = e0 > 0 ? e0 : 0, s1 = e1 < LD_BLK ? e1 : LD_BLK;
        int32_t ws1, wy1;
        ld_xw(v, nb + s0, &k.ws, &k.wy); ld_xw(v, nb + s1, &ws1, &wy1);
        k.dws = (ws1 - k.ws) >> 7; k.dwy = (wy1 - k.wy) >> 7;               /* a sample; the segment is <= 128 */
        if (s1 - s0 < LD_BLK) { k.dws = (int32_t)(((int64_t)(ws1 - k.ws) * ld_rcp128[s1 - s0]) >> 16); k.dwy = (int32_t)(((int64_t)(wy1 - k.wy) * ld_rcp128[s1 - s0]) >> 16); }
        k.out = out + s0; k.n = s1 - s0; k.sp += (uint32_t)s0 * k.step;
        LD_SPL(&k);
    }
    v->sp += 128 * v->sstep;
}

/* ---------------- one block of one voice ---------------- */
static void ld_block(int vi, ld_l1_t *L, int16_t *out)
{
    ld_slot_t *S = &ld_v[vi]; ld_voice_t *v = &S->v;
    const uint32_t inc = (uint32_t)(((uint64_t)(uint32_t)OP1_PITCH_INC[OP1_BLOCK - 1] * (uint32_t)v->F) >> 30);
    const int32_t b = (int32_t)v->age;
    if (!v->kdone && (b > 0 || !v->splice)) {                          /* the note's set-up, LD_PCHUNK partials a block: */
        ld_partials(v);                                                /* behind an excerpt from block 1, all at once at */
        if (v->kdone || !v->splice) v->K = v->kset;                    /* the end; for the synth onset from block 0, each */
    }                                                                  /* chunk joining as set up (lowest first; the
                                                                        * closed-form phase keeps it continuous and the
                                                                        * table crossfade fades it in over the block) */
    /* TONE follows the knob (one voice a block re-levels; a new note before its synth starts) */
    if (v->tilt != ld_tilt_now) { v->tilt = ld_tilt_now; v->tcomp = ld_tone_comp(v); }
    if (v->dlg != ld_dlg2) { v->dA2 = ld_exp2((8 << 16) + v->lgr + ld_dlg2); v->dlg = ld_dlg2; }
    /* the level, log2 Q11 */
    int32_t pull = 0;
    if (v->pull_e) pull = (ld_log2((uint32_t)(32768 + v->pull_e)) - (15 << 16)) >> 5;
    const int32_t lev = ld_level(v, v->A, v->ia) + v->tcomp + (v->rel >> 5);
    v->lev = lev;
    const int synth = b >= v->bs;
    LD_T(5);
    if (synth) {
        const ld_tabs_t T = { (const c16 *)(const void *)L->cs, (const c16 *)(const void *)L->tw, L->e2, L->lgn, L->br7 };
        c16 *X = (c16 *)(void *)L->X;
        ld_spectrum(v, &T, X, L->amp);
        ld_rifft(X, v->lgTL, (c16 *)(void *)L->tn, T.tw, T.br7);
        const int TL = 1 << v->lgTL;
        L->tn[TL] = L->tn[0];
        if (!b && !v->splice) {                                        /* synth onset: start where the table is nearest */
            int32_t bz = 0x7fffffff, bi = 0;                           /* zero, at full gain (a ramp measured worse) */
            for (int i = 0; i < TL; i++) { const int32_t a = L->tn[i] < 0 ? -L->tn[i] : L->tn[i]; if (a < bz) { bz = a; bi = i; } }
            v->ph = (uint32_t)bi << (v->lgTL == 8 ? 24 : 25);
        }
#ifdef LD_HOST_STATS
        for (int i = 0; i < TL; i++) { int a = L->tn[i] < 0 ? -L->tn[i] : L->tn[i]; if (a > ld_tabpk) ld_tabpk = a; }
#endif
        int16_t *tab = L->tab[vi];
        if (b == v->bs) for (int i = 0; i < (TL + 2) / 2; i++) ((int32_t *)(void *)tab)[i] = ((int32_t *)(void *)L->tn)[i];
        LD_T(2);
        int32_t lg = lev + pull + LD_LGOS, m, s; ld_gain(lg, &m, &s);
        s -= 2;
        if (((32767 * m) >> (s + 2)) > LD_RAIL) {                      /* could reach the rail (the oscillator reads the */
            const int32_t est = (ld_tpk(L->tn, TL) * m) >> (s + 2);    /* table / 4): the new table's peak at this gain */
            if (est > LD_RAIL) {                                       /* bright TONE / synth onset: down by the excess */
                lg -= ((ld_log2((uint32_t)est) - ld_log2(LD_RAIL)) >> 5) + 1;
                ld_gain(lg, &m, &s); s -= 2;
            }
        }
        const int32_t mp = b > v->bs ? v->gm_prev : m, sp = b > v->bs ? v->gs_prev : s;
        v->gm_prev = m; v->gs_prev = s;
        int32_t sh = sp < s ? sp : s;
        if (sh < 0) sh = 0;
        const int32_t m0 = sp - sh > 15 ? 0 : mp >> (sp - sh), m1 = s - sh > 15 ? 0 : m >> (s - sh);
        if (sh > 31) sh = 31;
        struct ld_od o = { L->tn, tab, out, v->ph, inc, v->dcz, m0 << 7, m1 - m0, sh, v->lgTL == 8 ? 24 : 25 };
        LD_OD(&o); v->ph = o.ph; v->dcz = o.z;
        for (int i = 0; i < (TL + 2) / 2; i++) ((int32_t *)(void *)tab)[i] = ((int32_t *)(void *)L->tn)[i];
        LD_T(4);
    } else {
        v->ph += inc << 7;
    }
    if (v->splice && b * 128 < v->a1) ld_splice_mix(v, L, out);
    else if (!synth) for (int i = 0; i < LD_BLK; i++) out[i] = 0;
    LD_T(4);
    /* advance */
    v->age++;
    if (v->splice && v->age * 128 >= (uint32_t)v->a1) v->pull_e = (v->pull_e * LD_PULL_DECAY) >> 15;
    v->A += v->A < (64u << 8) ? v->dA : v->dA2;
    v->ia = (uint16_t)ld_seg(v->A, v->ia);
    /* the dampers: down after the key, unless the pedal (word 7 bit 8) or a key without one */
    S->gate = ld_gate[vi];
    if (!S->gate && v->damper && !(ld_k[7] & 0x100)) {
        v->rel -= ld_relstep;
    }
    if (lev < LD_FLOOR) S->done = 1;
}

/* ---------------- engine callbacks ---------------- */
static void ld_note_on(void *self, const int16_t *params)
{
    (void)params;
    const int vi = op1_voice_index(self);
    if (vi >= 0 && vi < OP1_VOICES) { ld_req[vi]++; ld_gate[vi] = 1; }
}
static void ld_note_off(void *self)
{
    const int vi = op1_voice_index(self);
    if (vi >= 0 && vi < OP1_VOICES) { ld_gate[vi] = 0; ld_view_off(vi); }
}
static int ld_finished(void *self)
{
    const int vi = op1_voice_index(self);
    if (vi < 0 || vi >= OP1_VOICES) return 1;
    if (ld_v[vi].done && ld_req[vi] == ld_seen[vi]) { ld_v[vi].done = 0; ld_v[vi].live = 0; return 1; }
    return 0;
}

static void ld_render(void *self, int16_t *out, const int16_t *params)
{
    const int vi = op1_voice_index(self);
    if (vi < 0 || vi >= OP1_VOICES) { for (int i = 0; i < OP1_BLOCK; i++) out[i] = 0; return; }
#if defined(__bfin__)
    uint32_t astat;                                                        /* products round to nearest even */
    __asm__ volatile ("%0 = ASTAT;" : "=d"(astat));
    __asm__ volatile ("R0 = ASTAT; BITCLR(R0, 8); ASTAT = R0;" ::: "R0");
#endif
    if (vi <= ld_last) {                                                   /* R246 renders the voices in order: a new block */
        for (int j = 0; j < 8; j++) ld_k[j] = params[j];
        ld_tilt_now = ((ld_w(params, 3) - 16384) * 43) >> 8;               /* TONE: +-4 dB / octave (Q8 codes) */
        ld_dlg2 = (16384 - ld_w(params, 2)) * 8;                           /* SUSTAIN: x4 .. x1/4 */
        ld_relstep = (int32_t)ld_exp2(ld_log2(LD_REL_STEP) - ((ld_w(params, 5) * 237) >> 5));   /* RELEASE: 200 ms .. 2.6 s (x13 = 3.70 octaves at 32767) */
        if (!ld_lg440) ld_lg440 = ld_log2(21426141u);
        ld_view_knobs(params);
    }
    ld_last = (int8_t)vi;
    LD_T0();
    ld_l1_t *L = ld_lease();
    LD_T(6);
    if (ld_req[vi] != ld_seen[vi] || !ld_v[vi].live) ld_start(vi, L);
    LD_T(7);
    ld_block(vi, L, out);
#if defined(__bfin__)
    __asm__ volatile ("ASTAT = %0;" :: "d"(astat));
#if defined(LD_PROF)
    for (int i = 0; i < 8; i++) ((volatile uint32_t *)0xFFB00800)[i] = ld_pt[i];   /* cost_guest.c prints them */
#endif
#endif
}

extern const op1_screen_t SCREEN_ludwig_t2;                     /* ludwig_screen.c: the T2 guide page */
const op1_engine_ext_t ENGINE_ludwig = {
    { ld_note_on, ld_render, ld_note_off, { OP1_PRESS_PAGE, OP1_PRESS_PAGE, OP1_PRESS_PAGE, OP1_PRESS_PAGE } },   /* the screen clears the flag: a press resets */
    ld_finished,
    0,                                                           /* no sum block */
    &SCREEN_ludwig_t2
};

