/* Sample editor for the synth sampler (docs/27). Synth key + scissors opens it for the current slot.
 * Markers = the stock sampler's knob words (0 start, 3 end; fractions of the whole 6 s buffer, 32768 = 1.0), so keys
 * play the edited range at once. Optional snap to zero crossings. Trim rotates the kept region to the front of the
 * buffer (in place, no copy): undo (Shift + left) rotates back until the editor closes or the audio is edited again;
 * closing (or that edit) zeroes the rest. */
#include "../op1_synth.h"
#include "../seq/seq_text.h"                  /* sq_line / sq_vbar: whole pixels on the running panel's grid */

#define SE_N_SYNTH  (264600 - 8)             /* audio samples after the 8 guard samples (capacity 264600) */
#define SE_N_DRUM   (529200 - 8)             /* drum: 12 s */
#define SE_N        se_n
static int32_t se_n = SE_N_SYNTH;           /* the open buffer's audio length (one editor at a time) */
#define SE_ZC_RANGE 2048                     /* zero-crossing search: +- samples around the marker */
#define SE_X0       10                       /* waveform area (px) */
#define SE_X1       310
#define SE_COLS     (SE_X1 - SE_X0)
#define SE_YMID     64
#define SE_YAMP     38
#define SE_KEY_Y    128                      /* T1..T4 labels: one 80 px zone per key */

typedef struct {
    int16_t *d;                              /* sample data (after the guard samples) */
    int16_t *w;                              /* synth: knob words [8] (live) */
    uint8_t drum;                            /* 0 synth sampler (markers = knob words 0 / 3), 1 drum (pad table) */
    uint8_t pad;                             /* drum: pad 0..23 being edited */
    int16_t *pt;                             /* drum: live pad table of the slot, 24 x 8 int16 (docs/27) */
    int32_t umax;                            /* largest marker unit: 32767 (words) or se_n (samples) */
    int32_t view0, view_len;                 /* visible sample range */
    uint8_t snap, last;                      /* snap: 0 off, 1 zero crossings, 2 transients; last moved: 0 start, 1 end */
    uint8_t on_dirty;                        /* transient list needs recomputing (audio changed) */
    int16_t n_on;
    int32_t on[256];                         /* transient positions (samples), ascending */
    uint8_t trimmed;                         /* undo available */
    int32_t tr_a, tr_b;                      /* trim: kept range [a, b) before the rotation */
    int16_t tr_w[8];                         /* knob words before the trim */
    int16_t tr_edge[2][132];                 /* samples under the de-click fades (restored by undo) */
    int32_t tr_fade, tr_pe;                  /* fade length; the end (samples) the fades were made at */
    int32_t acc[4];
    int16_t col_min[SE_COLS], col_max[SE_COLS];
    int32_t shown_cs;                        /* length text currently set (centiseconds, -1: none) */
    int32_t att;                             /* attenuation in 0.5 dB steps (-SE_BOOST_MAX .. SE_ATT_MAX; < 0 = louder), applied on close */
    int32_t att_amp;                         /* audio factor, Q16 */
    int16_t w7;                              /* sampler gain word before the preview */
    int32_t shown_att;
    int16_t shown_pad;
    uint8_t loopsel;                         /* synth: 1 = blue / green move the loop points (blue press toggles) */
    uint8_t mode;                            /* 0 edit, 1 fade, 2 auto-cut (drum), 3 tune (drum) */
    uint8_t ac_method, ac_undo;              /* auto-cut: SE_AC_HITS / _EQUAL / _TAP / _TIME; undo available */
    int8_t ac_sens;                          /* transient rise ratio 2..8, lower = more hits (auto-cut blue, tr: shift + red) */
    int8_t shown_sens;
    int16_t ac_n;                            /* proposed cuts */
    int8_t ac_parts;                         /* equal: number of parts 1..24 (blue) */
    int32_t ac_cut[24][2];                   /* proposed pad regions (samples) */
    int32_t ac_old[24][2];                   /* pad regions before the last auto-cut (undo) */
    uint8_t fd_shape, fd_curve;              /* fade: 0 in, 1 out, 2 both; 0 linear, 1 equal power, 2 exp */
    int16_t fd_pct;                          /* fade length, % of the selection (both: of each half) */
    int32_t cache_v0, cache_len;             /* view the columns were computed for (-1: none) */
    /* tap (lazy chop): the carrier pad plays the whole sound; its words are saved while it does */
    uint8_t tp_state;                        /* 0 waiting for a key, 1 playing, 2 stopped */
    uint8_t tp_temp;                         /* 1: the carrier's words in the table are the temporary region */
    uint8_t tp_nosnap;                       /* 0: taps snap to a transient nearby (T3) */
    uint8_t tp_pad;                          /* carrier pad (the edited pad when the pass started) */
    int16_t tp_n, tp_nraw;                   /* cuts, taps seen */
    int16_t tp_saved[8];                     /* the carrier's own words */
    int32_t tp_end;                          /* end of the sound (last sample above SE_SIL + 1) */
    int32_t tp_close;                        /* where the last slice closes (-1: still playing) */
    int32_t tp_pos;                          /* play position (samples, the voice's; the line is drawn SE_TAP_LAG earlier) */
    int32_t tp_cut[24];                      /* slice starts (samples, ascending) */
    int32_t tp_raw[25];                      /* play positions at the taps, before compensation (tests, latency runs) */
    int32_t tp_blk;                          /* audio block counter at the last tap (latency runs) */
    /* time (auto-cut by musical time): a grid from the start of the sound */
    uint8_t tm_init;                         /* defaults set */
    uint8_t tm_note;                         /* note value: index into se_tm_div (1/1 .. 1/32, triplets) */
    uint8_t tm_bars;                         /* 0: the OP-1's tempo; 1..8: the sound is that many 4/4 bars */
    uint8_t tm_snap;                         /* 0 on the grid, 1 nearest zero crossing, 2 nearest hit (within 30 ms) */
    int16_t tm_from;                         /* the grid slice pad 1 gets (white; matters past 24 slices) */
    int16_t tm_total;                        /* grid slices in the sound */
    int32_t tm_bpm10;                        /* the OP-1's tempo x 10 (the glue refreshes it) */
    int32_t tm_start, tm_end;                /* the sound: first audible sample (on its zero crossing), last + 1 */
    /* tune (pad pitch words, word 0 of each pad: 512 per semitone) */
    int16_t tn_old[24];                      /* the words when the tune mode opened (T4 cancel) */
    int16_t tn_prev[24];                     /* the words before the last ok (undo) */
    uint8_t tn_undo;                         /* undo of the last tune available */
    int8_t tn_all;                           /* green's total this time (shown) */
} sampedit;
#define SE_AC_HITS  0
#define SE_AC_EQUAL 1
#define SE_AC_TAP   2
#define SE_AC_TIME  3

/* ---- core (host-tested) ---- */
int32_t se_w2s(int32_t w) { return (int32_t)(((int64_t)w * SE_N) >> 15); }
int32_t se_s2w(int32_t s, int round_down)
{
    int64_t v = ((int64_t)s << 15) + (round_down ? 0 : SE_N / 2);
    int32_t w = (int32_t)(v / SE_N);
    return w < 0 ? 0 : w > 32767 ? 32767 : w;
}

/* markers in units: synth = knob words (0 start, 3 end, 1 / 2 loop), drum = samples of the current pad.
 * Drum pad entry (int16): +1 start >> 16, +2 end >> 16, +5 / +6 low 16 bits >> 1; value = fraction x 2^31 of 12 s */
#define SE_CAP_DRUM 529200
static int32_t se_pad_get_at(const sampedit *e, int pad, int k)      /* any pad, e->pad untouched (other threads) */
{
    const int16_t *p = e->pt + pad * 8;
    int32_t v = ((int32_t)p[k ? 2 : 1] << 16) + ((uint16_t)p[k ? 6 : 5] << 1);
    int32_t s = (int32_t)(((int64_t)v * SE_CAP_DRUM + (1LL << 30)) >> 31);
    return s > SE_N ? SE_N : s < 0 ? 0 : s;
}
static int32_t se_pad_get(const sampedit *e, int k)
{
    const int16_t *p = e->pt + e->pad * 8;
    int32_t v = ((int32_t)p[k ? 2 : 1] << 16) + ((uint16_t)p[k ? 6 : 5] << 1);
    int32_t s = (int32_t)(((int64_t)v * SE_CAP_DRUM + (1LL << 30)) >> 31);
    return s > SE_N ? SE_N : s < 0 ? 0 : s;
}
static void se_pad_set(sampedit *e, int k, int32_t s)
{
    int16_t *p = e->pt + e->pad * 8;
    int64_t v = (((int64_t)s << 31) + SE_CAP_DRUM / 2) / SE_CAP_DRUM;
    if (v > 0x7FFFFFFF) v = 0x7FFFFFFF;
    p[k ? 2 : 1] = (int16_t)(v >> 16); p[k ? 6 : 5] = (int16_t)((v & 0xFFFF) >> 1);
}
/* drum: room for a drop at a: up to the next other pad that starts after a (the pad's own end, if later)
 * (op1r-src 4c67b3d, tencur) */
static int32_t se_pad_room(const sampedit *e, int32_t a)
{
    int32_t lim = SE_N, own = se_pad_get(e, 1);
    for (int i = 0; i < 24; i++) {
        if (i == e->pad) continue;
        int32_t s = se_pad_get_at(e, i, 0), t = se_pad_get_at(e, i, 1);
        if (t > s && s > a && s < lim) lim = s;
    }
    return (own > lim ? own : lim) - a;
}
static int32_t SE_GET(const sampedit *e, int k) { return e->drum ? se_pad_get(e, k == 3) : e->w[k]; }
static void SE_SET(sampedit *e, int k, int32_t v) { if (e->drum) se_pad_set(e, k == 3, v); else e->w[k] = (int16_t)v; }
static int32_t U2S(const sampedit *e, int32_t u) { return e->drum ? u : se_w2s(u); }
static int32_t S2U(const sampedit *e, int32_t s, int rd) { return e->drum ? (s < 0 ? 0 : s > SE_N ? SE_N : s) : se_s2w(s, rd); }

/* nearest zero crossing (sign change between i-1 and i, or a 0 sample) within +- SE_ZC_RANGE; -1 if none */
int32_t se_zero_cross(const int16_t *d, int32_t s)
{
    for (int32_t r = 0; r <= SE_ZC_RANGE; r++) {
        for (int k = 0; k < 2; k++) {
            int32_t i = k ? s - r : s + r;
            if (i < 1 || i >= SE_N || (k && !r)) continue;
            if (d[i] == 0 || (d[i - 1] < 0) != (d[i] < 0)) return i;
        }
    }
    return -1;
}

/* first zero crossing at or after s in direction dir (+1 / -1), within SE_ZC_RANGE; -1 if none */
int32_t se_zero_cross_dir(const int16_t *d, int32_t s, int dir)
{
    for (int32_t r = 0, i = s; r <= SE_ZC_RANGE; r++, i += dir) {
        if (i < 1 || i >= SE_N) return -1;
        if (d[i] == 0 || (d[i - 1] < 0) != (d[i] < 0)) return i;
    }
    return -1;
}

static void se_reverse(int16_t *d, int32_t a, int32_t b)          /* [a, b) */
{
    for (b--; a < b; a++, b--) { int16_t t = d[a]; d[a] = d[b]; d[b] = t; }
}
/* rotate d[0, n) left by k: [k, n) to the front */
void se_rotate(int16_t *d, int32_t n, int32_t k)
{
    if (k <= 0 || k >= n) return;
    se_reverse(d, 0, k); se_reverse(d, k, n); se_reverse(d, 0, n);
}

/* trim to [start, end) of the knob words; returns 0 if nothing to do */
int se_trim(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3));
    if (e->trimmed || b - a < 64 || (a == 0 && b >= SE_N - 8)) return 0;
    for (int i = 0; i < 8; i++) e->tr_w[i] = e->w[i];
    e->tr_a = a; e->tr_b = b;
    se_rotate(e->d, b, a);                                        /* [a, b) now at [0, b - a) */
    int32_t len = b - a;
    int16_t endw = (int16_t)S2U(e, len, 1);                       /* down: never play into the moved head */
    for (int i = 1; i <= 2; i++) {                                /* loop points move with the audio, clamped */
        int32_t p = U2S(e, e->w[i]) - a;
        e->w[i] = (int16_t)(p <= 0 ? 0 : S2U(e, p, 1) > endw ? endw : S2U(e, p, 1));
    }
    SE_SET(e, 0, 0); SE_SET(e, 3, endw);
    /* de-click: 3 ms linear fade in / out at the new edges (the end at the played end word) */
    int32_t pe = U2S(e, endw), f = 132;
    if (f > pe / 4) f = pe / 4;
    e->tr_fade = f; e->tr_pe = pe;
    for (int32_t i = 0; i < f; i++) {
        e->tr_edge[0][i] = e->d[i]; e->tr_edge[1][i] = e->d[pe - 1 - i];
        e->d[i] = (int16_t)(e->d[i] * i / f);
        e->d[pe - 1 - i] = (int16_t)(e->d[pe - 1 - i] * i / f);
    }
    e->trimmed = 1; e->cache_len = -1; e->on_dirty = 1;
    e->view0 = 0; e->view_len = SE_N;
    return 1;
}
int se_undo(sampedit *e)
{
    if (!e->trimmed) return 0;
    int32_t pe = e->tr_pe;                                        /* where the fades were made (the end marker may have moved) */
    for (int32_t i = 0; i < e->tr_fade; i++) { e->d[i] = e->tr_edge[0][i]; e->d[pe - 1 - i] = e->tr_edge[1][i]; }
    se_rotate(e->d, e->tr_b, e->tr_b - e->tr_a);                  /* right by a = left by b - a */
    for (int i = 0; i < 8; i++) e->w[i] = e->tr_w[i];
    e->trimmed = 0; e->cache_len = -1; e->on_dirty = 1;
    return 1;
}
/* closing the editor: a trim becomes final, the area after the new end is silence */
void se_finalize(sampedit *e)
{
    if (!e->trimmed) return;
    for (int32_t i = e->tr_b - e->tr_a; i < SE_N; i++) e->d[i] = 0;
    e->trimmed = 0; e->cache_len = -1;
}
/* an audio edit after a trim: the trim becomes final first (undo would rotate audio the edit moved or changed, and
 * closing would zero from the old end, over dropped audio) (op1r-src 4c67b3d) */
static void se_edit(sampedit *e) { se_finalize(e); }

/* red: gain of the whole sample, -60 .. +24 dB in 0.5 dB steps. Preview: the stock sampler gain (word 7; playback
 * gain ~ word^2, SamplerScreen shows 20 log10(16 p^2) dB) set to w7 * sqrt(A) (capped at the word's maximum);
 * applied to the audio when the editor closes (louder: saturating, peaks above full scale clip). */
#define SE_ATT_MAX   120                     /* 60 dB down */
#define SE_BOOST_MAX 48                      /* 24 dB up */
#define SE_AMP_STEP  61870                   /* 10^(-0.5/20), Q16 */
#define SE_WORD_STEP 63677                   /* 10^(-0.5/40), Q16 */
#define SE_AMP_UP    69419                   /* 10^(0.5/20), Q16 */
#define SE_WORD_UP   67450                   /* 10^(0.5/40), Q16 */
void se_attenuate(sampedit *e, int32_t steps)
{
    int32_t a = e->att + steps;
    a = a < -SE_BOOST_MAX ? -SE_BOOST_MAX : a > SE_ATT_MAX ? SE_ATT_MAX : a;
    if (a == e->att) return;
    e->att = a;
    int32_t amp = 65536, wf = 65536, n = a < 0 ? -a : a;
    for (int32_t i = 0; i < n; i++) {
        amp = (int32_t)(((int64_t)amp * (a < 0 ? SE_AMP_UP : SE_AMP_STEP) + 0x8000) >> 16);
        wf = (int32_t)(((int64_t)wf * (a < 0 ? SE_WORD_UP : SE_WORD_STEP) + 0x8000) >> 16);
    }
    e->att_amp = amp;
    if (!e->drum) {                                               /* drum: preview on screen only */
        int32_t w = (int32_t)(((int64_t)e->w7 * wf + 0x8000) >> 16);
        e->w[7] = (int16_t)(w > 32767 ? 32767 : w);
    }
}
/* closing: bake the gain into the audio (saturating), the gain word back as it was */
int se_apply_att(sampedit *e)
{
    if (!e->att) return 0;
    for (int32_t i = 0; i < SE_N; i++) {
        int32_t v = (int32_t)(((int64_t)e->d[i] * e->att_amp + 0x8000) >> 16);
        e->d[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    if (!e->drum) e->w[7] = e->w7;
    e->att = 0; e->att_amp = 65536; e->cache_len = -1;           /* (scaling keeps the transient positions) */
    return 1;
}

/* transients: envelope = max |x| per 128 samples; an onset is a block above -30 dB and >= 4x (12 dB) the two
 * before it, >= 16 blocks (~46 ms) after the previous one; position = first sample above 1/4 of that block's peak,
 * moved back to the preceding zero crossing (the marker sits just before the hit). Once per audio change. */
#define SE_TR_BLK   128
#define SE_TR_MIN   1036                     /* -30 dBFS */
void se_transients(sampedit *e)
{
    e->n_on = 0; e->on_dirty = 0;
    /* stricter (hardware: hits inside one sound): a hit must rise above the loudest of the previous 8 blocks
     * (~23 ms, so peaks in a decaying tail do not count) by the rise ratio, reach a floor relative to the sample's
     * loudest point (and -30 dBFS), and come a gap after the previous one. The sensitivity (rise ratio 8 .. 2, shown as
     * 1 .. 7) sets all three: floor -16 .. -32 dB, gap 64 .. 16 blocks (186 .. 46 ms); the default (4) is -26 dB and
     * 32 blocks. A kit with silence between hits clears any ratio, so the floor and gap are what tell the steps apart. */
    static const uint8_t floor_div[7] = { 40, 28, 20, 15, 11, 8, 6 }, gap_blk[7] = { 16, 24, 32, 36, 40, 48, 64 };
    int sens = e->ac_sens ? e->ac_sens : 4;
    int32_t gpk = 0;
    for (int32_t i = 0; i < SE_N; i++) { int32_t v = e->d[i] < 0 ? -e->d[i] : e->d[i]; if (v > gpk) gpk = v; }
    int32_t fl = gpk / floor_div[sens - 2], floor_ = fl > SE_TR_MIN ? fl : SE_TR_MIN, gap = gap_blk[sens - 2];
    int32_t hist[8] = { 0 }, last = -1000;
    for (int32_t k = 0; (k + 1) * SE_TR_BLK <= SE_N; k++) {
        int32_t pk = 0;
        for (int32_t i = k * SE_TR_BLK; i < (k + 1) * SE_TR_BLK; i++) { int32_t v = e->d[i] < 0 ? -e->d[i] : e->d[i]; if (v > pk) pk = v; }
        int32_t before = 0;
        for (int h = 0; h < 8; h++) if (hist[h] > before) before = hist[h];
        if (pk >= floor_ && pk >= sens * before && k - last >= gap && e->n_on < 256) {
            int32_t i = k * SE_TR_BLK, thr = pk / 4;
            while (i < (k + 1) * SE_TR_BLK - 1 && (e->d[i] < 0 ? -e->d[i] : e->d[i]) < thr) i++;
            int32_t z = se_zero_cross_dir(e->d, i, -1);
            if (z >= 0 && i - z <= 2 * SE_TR_BLK) i = z;
            if (!e->n_on || i > e->on[e->n_on - 1]) e->on[e->n_on++] = i;
            last = k;
        }
        hist[k & 7] = pk;
    }
}
/* next snap target from s in direction dir: zero crossing or transient; -1 if none */
static int32_t se_snap_next(sampedit *e, int32_t s, int dir)
{
    if (e->snap == 1) return se_zero_cross_dir(e->d, s, dir);
    if (e->on_dirty) se_transients(e);
    if (dir > 0) { for (int i = 0; i < e->n_on; i++) if (e->on[i] >= s) return e->on[i]; }
    else for (int i = e->n_on - 1; i >= 0; i--) if (e->on[i] <= s) return e->on[i];
    return -1;
}

/* Shift + T1: remove the DC offset of the selection (its mean) */
int se_dc(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3));
    if (b <= a) return 0;
    int64_t sum = 0;
    for (int32_t i = a; i < b; i++) sum += e->d[i];
    int32_t m = (int32_t)(sum / (b - a));
    if (!m) return 0;
    se_edit(e);
    for (int32_t i = a; i < b; i++) { int32_t v = e->d[i] - m; e->d[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
    e->cache_len = -1; e->on_dirty = 1;
    return 1;
}

/* ---- fade (Shift + T2 enters the fade mode; T1 ok applies) ---- */
static const int16_t se_qsin[65] = {     /* 32767 sin(pi/2 i/64): equal-power curve */
    0,804,1608,2410,3212,4011,4808,5602,6393,7179,7962,8739,9512,10278,11039,11793,12539,13279,14010,14732,15446,
    16151,16846,17530,18204,18868,19519,20159,20787,21403,22005,22594,23170,23731,24279,24811,25329,25832,26319,
    26790,27245,27683,28105,28510,28898,29268,29621,29956,30273,30571,30852,31113,31356,31580,31785,31971,32137,
    32285,32412,32521,32609,32678,32728,32757,32767 };
static const int16_t se_qexp[65] = {     /* 32767 (10^(3 i/64) - 1) / 999: exponential, 60 dB range */
    0,4,8,13,18,23,30,37,45,54,64,75,87,101,116,133,152,173,196,222,251,284,320,360,405,454,510,572,641,718,803,
    898,1004,1123,1254,1401,1564,1746,1949,2175,2427,2707,3019,3367,3755,4187,4667,5203,5800,6465,7205,8030,8949,
    9973,11113,12384,13799,15375,17131,19088,21267,23694,26399,29411,32767 };
static int32_t se_curve(const sampedit *e, int32_t t)            /* t, result: Q15 (0..32768) */
{
    if (!e->fd_curve) return t;
    const int16_t *c = e->fd_curve == 2 ? se_qexp : se_qsin;
    int32_t x = t * 64, i = x >> 15, f = x & 0x7FFF;              /* interpolated table */
    if (i >= 64) return 32767;
    return c[i] + (((c[i + 1] - c[i]) * f) >> 15);
}
/* gain (Q15) at sample i of the selection [a, b) */
int32_t se_fade_gain(const sampedit *e, int32_t i, int32_t a, int32_t b)
{
    int32_t n = b - a, len = e->fd_shape == 2 ? n / 2 : n;
    len = (int32_t)((int64_t)len * e->fd_pct / 100);
    if (len < 1) return 32768;
    int32_t g = 32768, p = i - a;
    if (e->fd_shape != 1 && p < len) g = se_curve(e, (int32_t)(((int64_t)p << 15) / len));                 /* in */
    if (e->fd_shape != 0 && b - 1 - i < len) {                                                                /* out */
        int32_t go = se_curve(e, (int32_t)(((int64_t)(b - 1 - i) << 15) / len));
        if (go < g) g = go;
    }
    return g;
}
int se_fade_apply(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3));
    if (b - a < 2) return 0;
    se_edit(e);
    for (int32_t i = a; i < b; i++) e->d[i] = (int16_t)((e->d[i] * se_fade_gain(e, i, a, b)) >> 15);
    e->cache_len = -1; e->on_dirty = 1;
    return 1;
}
void se_fade_len(sampedit *e, int32_t steps)                      /* blue in the fade mode: 2 % per step */
{
    int32_t v = e->fd_pct + 2 * steps;
    e->fd_pct = (int16_t)(v < 1 ? 1 : v > 100 ? 100 : v);
}

/* ---- clipboard (the stock audio clipboard, as a single-track tape lift leaves it; docs/27) ---- */
#ifdef OP1_HOST
extern int16_t host_clip[];
extern int32_t host_clip_len, host_clip_kind;
#define CLIP_READY()     1
#define CLIP_BUF()       host_clip
#define CLIP_MAX         (1 << 20)
static void clip_set(int32_t n) { host_clip_len = n; host_clip_kind = 1; }
static const int16_t *clip_get(int32_t *n) { *n = host_clip_kind == 1 ? host_clip_len : 0; return host_clip; }
#else
#define CLIP_READY()     (*(volatile int32_t *)0x01AA7330 == *(volatile int32_t *)0x01AA7334)   /* queue idle */
#define CLIP_BUF()       ((int16_t *)0x02040010)                  /* audio_clipboard 0x0191C9FC */
#define CLIP_MAX         0x3C8FE7
static void clip_set(int32_t n)
{
    int32_t *tab = (int32_t *)0x02040000;
    tab[0] = 0x02040010; tab[1] = tab[2] = tab[3] = 0;
    *(volatile int32_t *)0x01AA7100 = 0;                         /* source channel */
    *(volatile int32_t *)0x01AA7104 = n;                         /* length */
    *(volatile int32_t *)0x01AA7108 = 1;                         /* tape audio */
    *(volatile int32_t *)0x01AA710C = 0;                         /* single track (-1: all four, mixed) */
    *(volatile int32_t *)0x01AA7110 = n;
    *(volatile int32_t *)0x01AA7114 = 1;
}
static const int16_t *clip_get(int32_t *n)                       /* tape audio only (kind 1, one channel) */
{
    int32_t ch = *(volatile int32_t *)0x01AA7100;
    if (*(volatile int32_t *)0x01AA7108 != 1 || ch < 0 || ch > 3) { *n = 0; return 0; }
    *n = *(volatile int32_t *)0x01AA7104;
    return (const int16_t *)((int32_t *)0x02040000)[ch];
}
#endif
int se_copy(sampedit *e)                                          /* lift */
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3)), n = b - a;
    if (n < 2 || n > CLIP_MAX || !CLIP_READY()) return 0;
    int16_t *c = CLIP_BUF();
    for (int32_t i = 0; i < n; i++) c[i] = e->d[a + i];
    clip_set(n);
    return 1;
}
int se_cut(sampedit *e)                                           /* scissors: copy, remove, close the gap */
{
    if (!se_copy(e)) return 0;
    se_edit(e);
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3));
    if (e->drum) {                                                /* drum: the other pads stay where they are: zero */
        for (int32_t i = a; i < b; i++) e->d[i] = 0;
        e->cache_len = -1; e->on_dirty = 1;
        return 1;
    }
    for (int32_t i = b; i < SE_N; i++) e->d[a + i - b] = e->d[i];
    for (int32_t i = SE_N - (b - a); i < SE_N; i++) e->d[i] = 0;
    int32_t ew = SE_GET(e, 3) - (SE_GET(e, 3) - SE_GET(e, 0));                   /* selection collapses at the start */
    SE_SET(e, 3, (ew + 1 > e->umax ? e->umax : ew + 1));
    e->cache_len = -1; e->on_dirty = 1;
    return 1;
}
int se_paste(sampedit *e)                                         /* drop: insert at the start marker */
{
    int32_t n; const int16_t *c = clip_get(&n);
    int32_t a = U2S(e, SE_GET(e, 0));
    if (!c || n <= 0 || !CLIP_READY()) return 0;
    if (n > SE_N - a) n = SE_N - a;
    if (e->drum) { int32_t m = se_pad_room(e, a); if (n > m) n = m; }   /* drum: overwrite up to the next pad */
    if (n <= 0) return 0;
    se_edit(e);
    if (!e->drum)                                                 /* drum: overwrite (other pads keep their audio) */
        for (int32_t i = SE_N - 1; i >= a + n; i--) e->d[i] = e->d[i - n];   /* push the rest right (cut off at 6 s) */
    for (int32_t i = 0; i < n; i++) e->d[a + i] = c[i];
    SE_SET(e, 3, S2U(e, a + n, 1));                          /* the pasted part is the selection */
    if (SE_GET(e, 3) <= SE_GET(e, 0)) SE_SET(e, 3, (SE_GET(e, 0) + 1));
    e->cache_len = -1; e->on_dirty = 1;
    return 1;
}

/* ---- drum: fit, auto-cut ---- */
#define SE_SIL      103                      /* -50 dBFS: "silent" for fit and the pad ends */
static int32_t se_abs(int16_t v) { return v < 0 ? -v : v; }
/* T1 (drum): shrink the pad to its audible part (start on the preceding zero crossing) */
int se_fit(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3)), i = a, j = b - 1;
    while (i < b && se_abs(e->d[i]) < SE_SIL) i++;
    while (j > i && se_abs(e->d[j]) < SE_SIL) j--;
    if (i >= b) return 0;
    int32_t z = se_zero_cross_dir(e->d, i, -1);
    if (z >= a && z <= i) i = z;
    if (i == a && j + 1 == b) return 0;                          /* already tight */
    SE_SET(e, 0, i); SE_SET(e, 3, j + 1);
    return 1;
}
/* end of a pad starting at s: the next cut, or earlier where the sound stays below SE_SIL until it */
static int32_t se_pad_end(const sampedit *e, int32_t s, int32_t next)
{
    int32_t j = next - 1;
    while (j > s && se_abs(e->d[j]) < SE_SIL) j--;
    return j + 1 > s + 64 ? j + 1 : (next > s + 64 ? next : s + 64);
}
/* compute the proposed cuts (preview) */
static void se_tap_cuts(sampedit *e);
void se_tm_cuts(sampedit *e);
void se_ac_compute(sampedit *e)
{
    if (e->ac_method == SE_AC_TAP) { se_tap_cuts(e); return; }     /* tap: the cuts are the taps */
    if (e->ac_method == SE_AC_TIME) { se_tm_cuts(e); return; }     /* time: a note-value grid */
    int32_t last = SE_N - 1;
    while (last > 0 && se_abs(e->d[last]) < SE_SIL) last--;
    int32_t st[24], n = 0;
    if (e->ac_method == 0) {
        se_transients(e);
        for (int i = 0; i < e->n_on && n < 24; i++) if (e->on[i] < last) st[n++] = e->on[i];   /* first 24 */
    } else if (last > e->ac_parts * 64) {
        for (n = 0; n < e->ac_parts; n++) {
            int32_t p = (int32_t)((int64_t)(last + 1) * n / e->ac_parts);
            int32_t z = n ? se_zero_cross_dir(e->d, p, -1) : 0;
            st[n] = z >= 0 && p - z < 1024 ? z : p;
        }
    }
    for (int i = 0; i < n; i++) {
        int32_t next = i + 1 < n ? st[i + 1] : last + 1;
        e->ac_cut[i][0] = st[i];
        e->ac_cut[i][1] = e->ac_method ? next : se_pad_end(e, st[i], next);
    }
    e->ac_n = (int16_t)n;
}
static void se_pad_set_pair(sampedit *e, int pad, int32_t a, int32_t b)
{
    int keep = e->pad; e->pad = (uint8_t)pad;
    se_pad_set(e, 0, a); se_pad_set(e, 1, b);
    e->pad = (uint8_t)keep;
}
/* T1 in the auto-cut mode: write the pads (from pad 1 upwards), keep the old regions for undo */
int se_tap_restore(sampedit *e);
int se_ac_apply(sampedit *e)
{
    se_tap_restore(e);                                            /* the carrier's own words first: undo keeps those */
    if (!e->drum || !e->ac_n) return 0;
    int keep = e->pad;
    for (int i = 0; i < 24; i++) { e->pad = (uint8_t)i; e->ac_old[i][0] = se_pad_get(e, 0); e->ac_old[i][1] = se_pad_get(e, 1); }
    e->pad = (uint8_t)keep;
    for (int i = 0; i < e->ac_n; i++) se_pad_set_pair(e, i, e->ac_cut[i][0], e->ac_cut[i][1]);
    e->ac_undo = 1; e->tn_undo = 0;                               /* one undo: the last change */
    return 1;
}
int se_ac_undo(sampedit *e)
{
    if (!e->ac_undo) return 0;
    for (int i = 0; i < 24; i++) se_pad_set_pair(e, i, e->ac_old[i][0], e->ac_old[i][1]);
    e->ac_undo = 0;
    return 1;
}

/* ---- drum: tap (lazy chop), auto-cut method 2 ----
 * The whole sound plays from its start through R246's own drum voice: the edited pad (the carrier) points at
 * [0, tp_end) for the pass, at its own pitch 0, gate playmode (key held = plays) and forward. Its 8 words are saved
 * first; se_tap_restore puts them back, and every way out runs it (ok, cancel, another method, close, se_markers)
 * before anything writes the patch: the temporary region is never saved. A key tap drops a cut at the voice's play
 * position less SE_TAP_LAG (what the output plays then), snapped (T3) to the nearest transient within SE_TAP_WIN.
 * Slice i = [cut i, cut i + 1), the last one closed where the pass stops (stop key, ok) or at the end of the sound;
 * ends stop before trailing silence, as the hits method's do. A 25th tap closes slice 24 and ends the pass. */
/* SE_TAP_LAG: a key press to the sample leaving SPORT0, measured in the emulator (2026-11-11, OP1-Emulator
 * run/lazy-chop-2026-11-11): about 4 ms, +- 1 ms (the voice's position at three taps against what SPORT0 sent at
 * the press, ~154..198 samples by where the pass audio lines up; a pad's sound starts 160..200 frames after its
 * press). Key path, render and output buffers only: no reaction time, no codec, the unit may differ. */
#define SE_TAP_LAG   192                     /* samples (4.4 ms) */
#define SE_TAP_WIN   1323                    /* snap window: +- 30 ms */
#define SE_TAP_MIN   64                      /* shortest slice */
#define SE_TAP_GATE  4096                    /* pad playmode word: gate (value >> 13 = 0; 8192 one-shot, 16384 loop) */
int se_tap_restore(sampedit *e)
{
    if (!e->tp_temp) return 0;
    int16_t *p = e->pt + e->tp_pad * 8;
    for (int i = 0; i < 8; i++) p[i] = e->tp_saved[i];
    e->tp_temp = 0;
    return 1;
}
static void se_pad_put(sampedit *e, int pad, int k, int32_t s)    /* se_pad_set for any pad, e->pad untouched */
{
    int16_t *p = e->pt + pad * 8;
    int64_t v = (((int64_t)s << 31) + SE_CAP_DRUM / 2) / SE_CAP_DRUM;
    if (v > 0x7FFFFFFF) v = 0x7FFFFFFF;
    p[k ? 2 : 1] = (int16_t)(v >> 16); p[k ? 6 : 5] = (int16_t)((v & 0xFFFF) >> 1);
}
/* a new pass: the carrier plays [0, end of the sound); 0 if the sample is silent */
int se_tap_begin(sampedit *e)
{
    if (!e->drum) return 0;
    se_tap_restore(e);
    int32_t end = SE_N - 1;
    while (end > 0 && se_abs(e->d[end]) < SE_SIL) end--;
    end++;
    e->tp_state = 0; e->tp_n = 0; e->tp_nraw = 0; e->tp_close = -1; e->tp_pos = 0; e->ac_n = 0;
    if (end < 2 * SE_TAP_MIN) return 0;
    if (!e->tp_nosnap && e->on_dirty) se_transients(e);           /* before the sound starts, not at a tap */
    e->tp_end = end;
    int pad = e->pad;
    int16_t *p = e->pt + pad * 8;
    for (int i = 0; i < 8; i++) e->tp_saved[i] = p[i];
    e->tp_pad = (uint8_t)pad; e->tp_temp = 1;                     /* saved before anything is written */
    p[0] = 0; p[3] = SE_TAP_GATE; p[4] &= 0x3FFF;                 /* pitch 0, gate, forward (reverse = word >> 14) */
    se_pad_put(e, pad, 0, 0); se_pad_put(e, pad, 1, end);
    e->view0 = 0; e->view_len = end > SE_COLS ? end : SE_COLS;    /* the whole sound in view */
    e->tp_state = 1;
    return 1;
}
/* the first key of a pass (armed or stopped -> playing): as se_tap_begin, and pad 1 starts at 0 whatever the key's
 * time (no snap, no lag); later taps mark pads 2.. */
int se_tap_first(sampedit *e)
{
    if (!se_tap_begin(e)) return 0;
    e->tp_cut[0] = 0; e->tp_n = 1;
    se_tap_cuts(e);
    return 1;
}
/* where a tap at play position raw cuts: compensated, snapped, after the previous cut */
static int32_t se_tap_place(sampedit *e, int32_t raw)
{
    int32_t s = raw - SE_TAP_LAG, prev = e->tp_n ? e->tp_cut[e->tp_n - 1] : -1;
    if (s < 0) s = 0;
    if (!e->tp_nosnap) {
        if (e->on_dirty) se_transients(e);
        int32_t best = -1, bd = SE_TAP_WIN + 1;
        for (int i = 0; i < e->n_on; i++) {
            int32_t d = e->on[i] > s ? e->on[i] - s : s - e->on[i];
            if (d < bd && e->on[i] > prev) { bd = d; best = e->on[i]; }   /* never the previous cut's transient */
        }
        if (best >= 0) s = best;
    }
    return s;
}
/* the slices from the cuts (preview and what ok writes) */
static void se_tap_cuts(sampedit *e)
{
    int32_t close = e->tp_close >= 0 ? e->tp_close : e->tp_end;
    for (int i = 0; i < e->tp_n; i++) {
        int32_t s = e->tp_cut[i], next = i + 1 < e->tp_n ? e->tp_cut[i + 1] : close;
        e->ac_cut[i][0] = s;
        e->ac_cut[i][1] = se_pad_end(e, s, next > s ? next : s + SE_TAP_MIN);
    }
    e->ac_n = e->tp_n;
}
/* stop the pass: the last slice closes at raw less the lag (raw < 0: at the end of the sound). The carrier keeps the
 * temporary region until se_tap_restore (the firmware waits for the voice's release); returns 0 if not playing */
int se_tap_stop(sampedit *e, int32_t raw)
{
    if (e->tp_state != 1) return 0;
    e->tp_state = 2;
    int32_t c = raw < 0 ? e->tp_end : raw - SE_TAP_LAG;
    int32_t lo = e->tp_n ? e->tp_cut[e->tp_n - 1] + SE_TAP_MIN : 0;
    e->tp_close = c > e->tp_end ? e->tp_end : c < lo ? lo : c;
    se_tap_cuts(e);
    return 1;
}
/* a key tap at play position raw (samples): 1 if it cut. Past the end of the sound it ends the pass; the 25th tap
 * closes slice 24 there and ends it too. */
int se_tap_at(sampedit *e, int32_t raw)
{
    if (e->tp_state != 1 || raw < 0) return 0;
    if (e->tp_nraw < 25) e->tp_raw[e->tp_nraw] = raw;
    e->tp_nraw++;
    if (raw >= e->tp_end) { se_tap_stop(e, -1); return 0; }
    int32_t s = se_tap_place(e, raw);
    if (e->tp_n && s < e->tp_cut[e->tp_n - 1] + SE_TAP_MIN) return 0;   /* a double tap */
    if (s >= e->tp_end - SE_TAP_MIN) { se_tap_stop(e, -1); return 0; }
    if (e->tp_n == 24) { se_tap_stop(e, s + SE_TAP_LAG); return 1; }   /* (stop takes a play position) */
    e->tp_cut[e->tp_n++] = s;
    se_tap_cuts(e);
    return 1;
}
/* leaving the tap method (ok, cancel, another method, close): stopped, the carrier's own words back */
void se_tap_exit(sampedit *e)
{
    se_tap_stop(e, -1);
    se_tap_restore(e);
    e->tp_state = 0;
}
/* ---- drum: time, auto-cut method SE_AC_TIME ----
 * Cuts on a grid of one note value (1/1 .. 1/32, 1/8 and 1/16 triplets). At the OP-1's tempo (4/4) the grid starts at
 * the first audible sample. With tm_bars = N (owner 2026-11-12) the sample's whole length is N bars: from sample 0 to
 * the later of its last audible sample and the furthest pad end (the buffer has no length of its own; the kit's pads
 * span the file after an import), so a loop that starts or ends on a rest keeps its grid. Grid line
 * k is one rational product from the start (no rounded slice length added up). Snap moves each cut to the nearest
 * zero crossing or hit within SE_TAP_WIN, never to or before the previous cut + SE_TAP_MIN. Slices are contiguous: a
 * pad ends where the next grid slice starts, the last at the end of the sound. Past 24 slices pads 1..24 get slices
 * tm_from + 1 .. tm_from + 24 and the rest stay uncut (shown grey). Cuts are strictly ascending with slices of at least
 * SE_TAP_MIN: where the grid is finer than that (a short sound taken as many bars), the cuts stop there. */
static const uint8_t se_tm_div[8] = { 1, 2, 4, 8, 12, 16, 24, 32 };     /* slices per bar */
#define SE_TM_NOTES  8
#define SE_TM_MAX    1024                    /* grid lines counted (12 s at 1/32 and 220 BPM is 352) */
#define SE_BAR_BPM10 105840000LL             /* samples per 4/4 bar x tempo x 10: 44100 x 60 x 4 x 10 */
static int se_sound_range(sampedit *e)                            /* tm_start / tm_end; 0 if silent */
{
    int32_t a = 0, b = SE_N - 1;
    while (a < SE_N && se_abs(e->d[a]) < SE_SIL) a++;
    while (b > a && se_abs(e->d[b]) < SE_SIL) b--;
    if (a >= SE_N || b + 1 - a < 2 * SE_TAP_MIN) return 0;
    int32_t z = se_zero_cross_dir(e->d, a, -1);
    if (z >= 0 && a - z <= 2 * SE_TR_BLK) a = z;
    e->tm_start = a; e->tm_end = b + 1;
    return 1;
}
int32_t se_tm_grid(const sampedit *e, int32_t k)                  /* grid line k (samples, unsnapped) */
{
    int64_t num, den;
    if (e->tm_bars) { num = (int64_t)k * (e->tm_end - e->tm_start); den = (int64_t)e->tm_bars * se_tm_div[e->tm_note]; }
    else { num = (int64_t)k * SE_BAR_BPM10; den = (int64_t)e->tm_bpm10 * se_tm_div[e->tm_note]; }
    return e->tm_start + (int32_t)((num + den / 2) / den);
}
static int32_t se_tm_snap(sampedit *e, int32_t p, int32_t prev)
{
    int32_t s = p;
    if (e->tm_snap == 1) {
        int32_t z = se_zero_cross(e->d, p);
        if (z >= 0 && (z > p ? z - p : p - z) <= SE_TAP_WIN) s = z;
    } else if (e->tm_snap == 2) {
        int32_t bd = SE_TAP_WIN + 1;
        for (int i = 0; i < e->n_on; i++) {
            int32_t d = e->on[i] > p ? e->on[i] - p : p - e->on[i];
            if (d < bd && e->on[i] > prev + SE_TAP_MIN) { bd = d; s = e->on[i]; }
        }
    }
    return s > prev + SE_TAP_MIN ? s : p;                         /* (the grid is >= 180 samples past a snapped prev) */
}
void se_tm_cuts(sampedit *e)
{
    e->ac_n = 0; e->tm_total = 0;
    if (!se_sound_range(e)) return;
    if (e->tm_bars) {                                             /* bars: the whole sample, rests included */
        e->tm_start = 0;
        for (int p = 0; p < 24; p++) { int32_t pe = se_pad_get_at(e, p, 1); if (pe > e->tm_end) e->tm_end = pe; }
    }
    if (e->tm_bpm10 < 400 || e->tm_bpm10 > 2200) e->tm_bpm10 = 1200;   /* (the OP-1's range is 40 .. 220) */
    int32_t n = 0;
    while (n < SE_TM_MAX && se_tm_grid(e, n) < e->tm_end - SE_TAP_MIN) n++;
    e->tm_total = (int16_t)n;
    if (e->tm_from > n - 1) e->tm_from = (int16_t)(n - 1);
    if (e->tm_from < 0) e->tm_from = 0;
    int32_t m = n - e->tm_from;
    if (m > 24) m = 24;
    if (e->tm_snap == 2 && e->on_dirty) se_transients(e);
    int32_t st[25], prev = -SE_TAP_MIN - 1;
    for (int32_t i = 0; i <= m; i++) {
        int32_t k = e->tm_from + i;
        st[i] = k >= n ? e->tm_end : se_tm_snap(e, se_tm_grid(e, k), prev);
        if (i && st[i] <= prev + SE_TAP_MIN) { m = i - 1; break; }   /* slices under 64 samples (short sound, many bars): stop */
        prev = st[i];
        if (k >= n) break;
    }
    for (int32_t i = 0; i < m; i++) {
        e->ac_cut[i][0] = st[i];
        e->ac_cut[i][1] = st[i + 1] < e->tm_end ? st[i + 1] : e->tm_end;
    }
    e->ac_n = (int16_t)m;
    e->view0 = 0; e->view_len = e->tm_end > SE_COLS ? e->tm_end : SE_COLS;   /* the whole sound in view */
}
void se_tm_note(sampedit *e, int32_t steps)                       /* blue: note value, right = shorter */
{
    int32_t v = e->tm_note + steps;
    e->tm_note = (uint8_t)(v < 0 ? 0 : v >= SE_TM_NOTES ? SE_TM_NOTES - 1 : v);
    se_ac_compute(e);
}
void se_tm_source(sampedit *e, int32_t steps)                     /* green: the OP-1's tempo, then 1 .. 8 bars */
{
    int32_t v = e->tm_bars + steps;
    e->tm_bars = (uint8_t)(v < 0 ? 0 : v > 8 ? 8 : v);
    se_ac_compute(e);
}
void se_tm_shift(sampedit *e, int32_t steps)                      /* white: the slice pad 1 gets */
{
    int32_t v = e->tm_from + steps;
    e->tm_from = (int16_t)(v < 0 ? 0 : v > SE_TM_MAX ? SE_TM_MAX : v);
    se_ac_compute(e);                                             /* (clamped to the slices there are) */
}

/* ---- drum: tune (Shift + T4), mode 3 ----
 * Word 0 of a pad is R246's coarse pitch: 512 per semitone (the voice plays (word >> 9) semitones), stock range
 * SE_PITCH_LO .. SE_PITCH_HI (-48 .. +48; the patch saves the word as it is, negative too). Moves are whole
 * semitones of what plays (word >> 9): the word moves by 512 a step, keeping its low bits, and is clamped into the
 * stock range at the ends (-24320 still plays -48, 24832 +48). Blue moves the edited pad, green every pad together: a
 * move that would take any pad past -48 / +48 stops at the last step that fits, so each pad keeps its offset to the
 * others. T2 gives every pad this pad's pitch, T3 sets them all to 0. Changes are live (heard at once);
 * T1 keeps them, T4 puts the words back as they were when the mode opened. drum+ fine tune (its own data) stays. */
#define SE_PITCH_LO  (-24320)                /* R246's knob range for drum key pitch (table 0x01DE5890, type 8) */
#define SE_PITCH_HI  24832
#define SE_SEMI      512
void se_tn_begin(sampedit *e)
{
    for (int p = 0; p < 24; p++) e->tn_old[p] = e->pt[p * 8];
    e->tn_all = 0;
}
static int32_t se_tn_fit(const sampedit *e, int p0, int p1, int32_t st)   /* st limited so pads p0..p1 stay in range */
{
    for (int p = p0; p <= p1; p++) {
        int32_t w = e->pt[p * 8] >> 9;                            /* semitones played */
        int32_t up = 48 - w, dn = w + 48;
        if (up < 0) up = 0;
        if (dn < 0) dn = 0;
        if (st > up) st = up;
        if (st < -dn) st = -dn;
    }
    return st;
}
static void se_tn_move(sampedit *e, int p, int32_t st)           /* (word >> 9) + st exactly, within the stock range */
{
    int32_t w = e->pt[p * 8] + st * SE_SEMI;
    e->pt[p * 8] = (int16_t)(w < SE_PITCH_LO ? SE_PITCH_LO : w > SE_PITCH_HI ? SE_PITCH_HI : w);
}
int se_tn_pad(sampedit *e, int32_t steps)                         /* blue: this pad, semitones */
{
    int32_t st = se_tn_fit(e, e->pad, e->pad, steps);
    if (!st) return 0;
    se_tn_move(e, e->pad, st);
    return 1;
}
int se_tn_all(sampedit *e, int32_t steps)                         /* green: every pad, semitones, offsets kept */
{
    int32_t st = se_tn_fit(e, 0, 23, steps);
    if (!st) return 0;
    for (int p = 0; p < 24; p++) se_tn_move(e, p, st);
    e->tn_all = (int8_t)(e->tn_all + st);
    return 1;
}
int se_tn_same(sampedit *e)                                       /* T2: every pad at this pad's pitch */
{
    int16_t w = e->pt[e->pad * 8]; int ch = 0;
    for (int p = 0; p < 24; p++) { ch |= e->pt[p * 8] != w; e->pt[p * 8] = w; }
    e->tn_all = 0;
    return ch;
}
int se_tn_zero(sampedit *e)                                       /* T3: every pad at 0 */
{
    int ch = 0;
    for (int p = 0; p < 24; p++) { ch |= e->pt[p * 8] != 0; e->pt[p * 8] = 0; }
    e->tn_all = 0;
    return ch;
}
void se_tn_cancel(sampedit *e)                                    /* T4: the words as they were */
{
    for (int p = 0; p < 24; p++) e->pt[p * 8] = e->tn_old[p];
    e->tn_all = 0;
}
int se_tn_ok(sampedit *e)                                         /* T1: keep; 1 if anything changed (undo then) */
{
    int ch = 0;
    for (int p = 0; p < 24; p++) ch |= e->pt[p * 8] != e->tn_old[p];
    if (!ch) return 0;
    for (int p = 0; p < 24; p++) e->tn_prev[p] = e->tn_old[p];
    e->tn_undo = 1; e->ac_undo = 0;                               /* one undo: the last change */
    return 1;
}
int se_tn_undo(sampedit *e)
{
    if (!e->tn_undo) return 0;
    for (int p = 0; p < 24; p++) e->pt[p * 8] = e->tn_prev[p];
    e->tn_undo = 0;
    return 1;
}
int se_drum_undo(sampedit *e) { return e->tn_undo ? se_tn_undo(e) : se_ac_undo(e); }   /* Shift + left (drum) */

/* closing the editor: tap restored, trim and attenuation final; returns 1 if the audio changed */
int se_close(sampedit *e)
{
    if (e->drum) se_tap_exit(e);
    int was = e->trimmed;
    se_finalize(e);
    was |= se_apply_att(e);
    return was;
}
/* transient snap sensitivity (Shift + red while tr is on): right = more hits; shown as "tr 1".."tr 7" */
void se_tr_sens(sampedit *e, int32_t steps)
{
    int32_t v = (e->ac_sens ? e->ac_sens : 4) - steps;
    e->ac_sens = (int8_t)(v < 2 ? 2 : v > 8 ? 8 : v);
    e->on_dirty = 1;                                              /* re-detect (once, lazily) */
}
void se_ac_parts(sampedit *e, int32_t steps)                      /* blue in the auto-cut mode (equal): 1..24 parts */
{
    int32_t v = e->ac_parts + steps;
    e->ac_parts = (int8_t)(v < 1 ? 1 : v > 24 ? 24 : v);
    se_ac_compute(e);
}
void se_ac_sens(sampedit *e, int32_t steps)                       /* blue in the auto-cut mode (hits) */
{
    int32_t v = (e->ac_sens ? e->ac_sens : 4) - steps;            /* right: more hits (lower ratio) */
    e->ac_sens = (int8_t)(v < 2 ? 2 : v > 8 ? 8 : v);
    se_ac_compute(e);
}

/* the selection not (fully) visible: zoom / scroll so it fills ~2/3 of the view */
void se_show_region(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3));
    if (a >= e->view0 && b <= e->view0 + e->view_len) return;
    int32_t len = (b - a) * 3 / 2;
    if (len < SE_COLS) len = SE_COLS;
    if (len > SE_N) len = SE_N;
    e->view_len = len;
    e->view0 = a - (len - (b - a)) / 2;
    if (e->view0 < 0) e->view0 = 0;
    if (e->view0 + len > SE_N) e->view0 = SE_N - len;
}

/* T4: reverse the selection (in place; reversing again restores it) */
int se_reverse_sel(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3));
    if (b - a < 2) return 0;
    se_edit(e);
    se_reverse(e->d, a, b);
    e->cache_len = -1; e->on_dirty = 1;
    return 1;
}

/* T2: silence the selection */
int se_zero(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3));
    if (b <= a) return 0;
    se_edit(e);
    for (int32_t i = a; i < b; i++) e->d[i] = 0;
    e->cache_len = -1; e->on_dirty = 1;
    return 1;
}
/* T3: scale the selection so its loudest sample reaches full scale (gain once, Q16; no division per sample) */
int se_normalize(sampedit *e)
{
    int32_t a = U2S(e, SE_GET(e, 0)), b = U2S(e, SE_GET(e, 3)), peak = 0;
    for (int32_t i = a; i < b; i++) { int32_t v = e->d[i] < 0 ? -e->d[i] : e->d[i]; if (v > peak) peak = v; }
    if (peak == 0 || peak >= 32767) return 0;
    se_edit(e);
    int32_t g = (int32_t)(((int64_t)32767 << 16) / peak);
    for (int32_t i = a; i < b; i++) {
        int32_t v = (int32_t)(((int64_t)e->d[i] * g + 0x8000) >> 16);
        e->d[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    e->cache_len = -1; e->on_dirty = 1;
    return 1;
}
/* synth: loop points stay inside start..end (as in the stock sampler), loop start < loop end */
static void se_loop_clamp(sampedit *e)
{
    if (e->drum) return;
    int16_t *w = e->w;
    if (w[1] < w[0]) w[1] = w[0];
    if (w[1] > w[3] - 1) w[1] = (int16_t)(w[3] - 1);
    if (w[2] > w[3]) w[2] = w[3];
    if (w[2] < w[1] + 1) w[2] = (int16_t)(w[1] + 1);
}
/* Shift + white: move the selection, length kept (ZC: the start lands on a crossing in the turning direction) */
void se_shift_sel(sampedit *e, int32_t steps)
{
    int32_t len = SE_GET(e, 3) - SE_GET(e, 0);
    int32_t per = S2U(e, e->view_len, 0) / 200 > 1 ? S2U(e, e->view_len, 0) / 200 : 1;
    int32_t w0 = SE_GET(e, 0) + steps * per;
    if (e->snap && steps) {
        int dir = steps > 0 ? 1 : -1;
        int32_t s = U2S(e, w0), wz = SE_GET(e, 0);
        for (int tries = 0; tries < 64 && wz == SE_GET(e, 0); tries++) {
            int32_t z = se_snap_next(e, s, dir);
            if (z < 0) break;
            wz = S2U(e, z, 0); s = z + dir;
        }
        if (wz != SE_GET(e, 0)) w0 = wz;
    }
    if (w0 < 0) w0 = 0;
    if (w0 + len > e->umax) w0 = e->umax - len;
    SE_SET(e, 0, w0); SE_SET(e, 3, (w0 + len));
    se_loop_clamp(e);
}

/* move marker m (0 start, 1 end) by delta knob steps (fine: 1 word, else ~1/200 of the view) */
void se_move(sampedit *e, int m, int32_t steps, int fine)
{
    int lp = e->loopsel && !e->drum, idx = lp ? 1 + m : m ? 3 : 0, oth = lp ? 2 - m : m ? 0 : 3;
    int32_t per = fine ? 1 : (S2U(e, e->view_len, 0) / 200 > 1 ? S2U(e, e->view_len, 0) / 200 : 1);
    int32_t w = SE_GET(e, idx) + steps * per;
    int32_t lo = m ? SE_GET(e, oth) + 1 : lp ? SE_GET(e, 0) : 0, hi = m ? (lp ? SE_GET(e, 3) : e->umax) : SE_GET(e, oth) - 1;
    w = w < lo ? lo : w > hi ? hi : w;
    if (e->snap && steps) {
        /* the next crossing in the turning direction whose stored position differs from the old one (positions are
         * ~8-sample words): always moves on, zoomed in from crossing to crossing (hardware: "nearest" snapped back) */
        int dir = steps > 0 ? 1 : -1, old = SE_GET(e, idx);
        int32_t s = U2S(e, w), wz = old;
        for (int tries = 0; tries < 64 && wz == old; tries++) {
            int32_t z = se_snap_next(e, s, dir);
            if (z < 0) break;
            wz = S2U(e, z, 0);
            s = z + dir;
        }
        if (wz != old && wz >= lo && wz <= hi) w = wz;
    }
    SE_SET(e, idx, w);
    se_loop_clamp(e);                                             /* start / end moves push the loop along */
    if (lp) e->w[4 + idx] = 0;                                    /* fine word 5 / 6 off: the loop point is where it is drawn */
    e->last = (uint8_t)m;
}

/* zoom by factor 2 steps around the last moved marker; scroll by 1/8 view */
void se_zoom(sampedit *e, int steps)
{
    int32_t c = U2S(e, SE_GET(e, e->loopsel && !e->drum ? 1 + e->last : e->last ? 3 : 0));
    int32_t len = e->view_len;
    for (; steps > 0 && len > SE_COLS; steps--) len /= 2;
    for (; steps < 0 && len < SE_N; steps++) len *= 2;
    if (len > SE_N) len = SE_N;
    if (len < SE_COLS) len = SE_COLS;
    e->view_len = len;
    e->view0 = c - len / 2;
    if (e->view0 < 0) e->view0 = 0;
    if (e->view0 + len > SE_N) e->view0 = SE_N - len;
}
void se_scroll(sampedit *e, int steps)
{
    e->view0 += steps * (e->view_len / 8);
    if (e->view0 < 0) e->view0 = 0;
    if (e->view0 + e->view_len > SE_N) e->view0 = SE_N - e->view_len;
}

/* min / max per column for the current view (recomputed only when the view or the audio changed) */
void se_columns(sampedit *e)
{
    if (e->cache_v0 == e->view0 && e->cache_len == e->view_len) return;
    for (int c = 0; c < SE_COLS; c++) {
        int32_t s0 = e->view0 + (int32_t)((int64_t)e->view_len * c / SE_COLS);
        int32_t s1 = e->view0 + (int32_t)((int64_t)e->view_len * (c + 1) / SE_COLS);
        if (s1 <= s0) s1 = s0 + 1;
        int16_t lo = 32767, hi = -32768;
        for (int32_t i = s0; i < s1 && i < SE_N; i++) { if (e->d[i] < lo) lo = e->d[i]; if (e->d[i] > hi) hi = e->d[i]; }
        e->col_min[c] = lo; e->col_max[c] = hi;
    }
    e->cache_v0 = e->view0; e->cache_len = e->view_len;
}

/* ---- screen ---- */
#define SE_T_LEN  0
#define SE_T_ZC   1
#define SE_T_UNDO 2
#define SE_T_ATT  7
#define SE_T_TR   8
#define SE_T_PAD  9
#define SE_T_KEY  3                          /* + 0..3: labels above T1..T4 (each key ~ a quarter of the display) */
#define SE_TEXT_SIZE 12
static const char *const se_label[4] = { "trim", "zero", "norm", "rev" };
static uint32_t se_txt[SE_T_PAD + 1][OP1_TEXT_SIZE / 4];
static const char *se_shown_lbl[4];
#ifdef OP1_HOST
int se_host_shift;
static int se_shift_held(void) { return se_host_shift; }
#else
static int se_shift_held(void) { return *(volatile uint8_t *)0x01DD7F78; }
#endif
static const int32_t se_ident[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
static const uint8_t c_blue[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, c_green[4] = { 0x00, 0xED, 0x95, 0xFF },
                     c_white[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, c_grey[4] = { 0x6F, 0x71, 0x73, 0xFF },
                     c_red[4] = { 0xFF, 0x3A, 0x5D, 0xFF }, c_loop[4] = { 0xAE, 0xB1, 0xDC, 0xFF };
static void se_ln(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    sq_line(r, x0, y0, x1, y1, w, c);                              /* whole px, at least 2, on the panel's grid */
}
static int32_t se_x(const sampedit *e, int32_t s)                 /* sample -> x Q10 (may be off screen) */
{
    return OP1_Q10(SE_X0) + (int32_t)(((int64_t)(s - e->view0) * SE_COLS << 10) / e->view_len);
}

/* tune: one bar per pad from the zero line, 2 px a semitone (clipped at +-19), the edited pad white */
static void se_tn_chart(const sampedit *e, void *r)
{
    se_ln(r, OP1_Q10(SE_X0), OP1_Q10(SE_YMID), OP1_Q10(SE_X1), OP1_Q10(SE_YMID), 0x400, c_grey);
    for (int p = 0; p < 24; p++) {
        int32_t st = e->pt[p * 8] >> 9, x = OP1_Q10(SE_X0) + (int32_t)((OP1_Q10(SE_COLS) * (2 * p + 1)) / 48);
        int32_t dy = st * OP1_Q10(2);
        dy = dy > OP1_Q10(SE_YAMP) ? OP1_Q10(SE_YAMP) : dy < -OP1_Q10(SE_YAMP) ? -OP1_Q10(SE_YAMP) : dy;
        int32_t y = OP1_Q10(SE_YMID) - dy;
        if (y > OP1_Q10(SE_YMID) - 0x200 && y < OP1_Q10(SE_YMID) + 0x200) y = OP1_Q10(SE_YMID) - 0x400;   /* 0: a stub */
        se_ln(r, x, OP1_Q10(SE_YMID), x, y, 0x1400, p == e->pad ? c_white : c_loop);
    }
}
static char *se_num(char *t, int32_t v, int sign)                 /* decimal, '+' for > 0 if sign; returns the end */
{
    char d[12]; int n = 0;
    if (v < 0) { *t++ = '-'; v = -v; } else if (sign && v) *t++ = '+';
    do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *t++ = d[--n];
    *t = 0;
    return t;
}
static const char *const se_tm_lbl[SE_TM_NOTES] = { "1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };

void se_draw(sampedit *e, void *r)
{
    int32_t a = 0, b = 0, cs;
    if (e->mode == 3) {                                            /* tune: the pads' pitches instead of the waveform */
        se_tn_chart(e, r);
        if (e->tn_all) {
            char t[12] = { 'A', 'L', 'L', ' ' }; se_num(t + 4, e->tn_all, 1);
            sq_text(r, OP1_Q10(92), OP1_Q10(6), OP1_Q10(5) / 4, t, 0x300, c_green);
        }
        cs = 300000 + 100 + (e->pt[e->pad * 8] >> 9);
        goto texts;
    }
    se_columns(e);
    a = U2S(e, SE_GET(e, 0)); b = U2S(e, SE_GET(e, 3));
    int tap = e->drum && e->mode == 2 && e->ac_method == SE_AC_TAP;  /* tap: white = chopped so far, no pad markers */
    int tm = e->drum && e->mode == 2 && e->ac_method == SE_AC_TIME;  /* time: white = what gets cut, grid in grey */
    if (tap) {
        a = e->tp_n ? e->tp_cut[0] : 0;
        b = !e->tp_n ? 0 : e->tp_state == 1 ? e->tp_pos - SE_TAP_LAG : e->tp_close >= 0 ? e->tp_close : 0;
    }
    if (tm) { a = e->ac_n ? e->ac_cut[0][0] : 0; b = e->ac_n ? e->ac_cut[e->ac_n - 1][1] : 0; }
    for (int c = 0; c < SE_COLS; c++) {                            /* waveform: one vertical line per column */
        int32_t s = e->view0 + (int32_t)((int64_t)e->view_len * c / SE_COLS);
        const uint8_t *col = s >= a && s < b ? c_white : c_grey;
        int32_t amp = e->att_amp;
        if (e->mode == 1 && s >= a && s < b) amp = (int32_t)(((int64_t)amp * se_fade_gain(e, s, a, b)) >> 15);
        int32_t hi = (int32_t)(((int64_t)e->col_max[c] * amp) >> 16), lo = (int32_t)(((int64_t)e->col_min[c] * amp) >> 16);
        hi = hi > 32767 ? 32767 : hi; lo = lo < -32768 ? -32768 : lo;  /* louder: clipped peaks stay in the area */
        int32_t y0 = OP1_Q10(SE_YMID) - (hi * SE_YAMP >> 5);         /* * 1024 / 32768 */
        int32_t y1 = OP1_Q10(SE_YMID) - (lo * SE_YAMP >> 5);
        if (y1 - y0 < 0x400) { y0 -= 0x200; y1 += 0x200; }        /* >= 1 px: zero-length lines are dropped */
        sq_vbar(r, OP1_Q10(SE_X0 + c), y0, OP1_Q10(SE_X0 + c), y1, col);      /* 1 px wide on the column's left pixel edge */
    }
    if (!e->drum) {                                                /* sampler loop points (words 1 / 2); blue / green while edited */
        int32_t ls = se_w2s(e->w[1]), le = se_w2s(e->w[2]), yb = OP1_Q10(SE_YMID + SE_YAMP + 2);
        if (le > ls) {
            int32_t xs = se_x(e, ls), xe = se_x(e, le), x0 = OP1_Q10(SE_X0), x1 = OP1_Q10(SE_X1);
            int32_t ca = xs < x0 ? x0 : xs, cb = xe > x1 ? x1 : xe;
            if (cb > ca) se_ln(r, ca, yb, cb, yb, 0x300, c_loop);   /* loop span along the bottom */
            for (int m = 0; m < 2; m++) {                          /* line + flag at the bottom: [ ... ] */
                int32_t x = m ? xe : xs;
                if (x < x0 || x > x1) continue;
                const uint8_t *lc = !e->loopsel ? c_loop : m ? c_green : c_blue;
                se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP), x, yb, e->loopsel ? 0x600 : 0x400, lc);
                se_ln(r, x, yb, x + (m ? -OP1_Q10(5) : OP1_Q10(5)), yb, 0x600, lc);
            }
        }
    }
    for (int m = 0; m < 2 && !tap && !tm; m++) {                   /* markers: line + flag at the top */
        int32_t x = se_x(e, m ? b : a);
        if (x < OP1_Q10(SE_X0) || x > OP1_Q10(SE_X1)) continue;
        const uint8_t *col = e->loopsel && !e->drum ? c_grey : m ? c_green : c_blue;
        se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP - 6), x, OP1_Q10(SE_YMID + SE_YAMP + 2), 0x600, col);
        int32_t f = m ? -OP1_Q10(5) : OP1_Q10(5);
        se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP - 6), x + f, OP1_Q10(SE_YMID - SE_YAMP - 6), 0x600, col);
    }
    if (e->mode == 1) {                                            /* fade: the gain curve over the selection */
        int32_t px = -1, py = 0;
        for (int c = 0; c <= SE_COLS; c += 2) {
            int32_t s = e->view0 + (int32_t)((int64_t)e->view_len * c / SE_COLS);
            if (s < a || s >= b) { px = -1; continue; }
            int32_t x = OP1_Q10(SE_X0 + c);
            int32_t y = OP1_Q10(SE_YMID + SE_YAMP) - (int32_t)(((int64_t)se_fade_gain(e, s, a, b) * OP1_Q10(2 * SE_YAMP)) >> 15);
            if (px >= 0 && (x != px || y != py)) se_ln(r, px, py, x, y, 0x600, c_blue);
            px = x; py = y;
        }
    }
    if (e->drum) {                                                 /* drum: every pad's start as a tick below */
        int keep = e->pad;
        for (int i = 0; i < 24; i++) {
            int32_t x = se_x(e, se_pad_get_at(e, i, 0));
            if (x < OP1_Q10(SE_X0) || x > OP1_Q10(SE_X1)) continue;
            se_ln(r, x, OP1_Q10(SE_YMID + SE_YAMP + 1), x, OP1_Q10(SE_YMID + SE_YAMP + 5), 0x400, i == keep ? c_white : c_grey);
        }
    }
    if (tm) {                                                      /* time: the grid lines no pad gets */
        for (int32_t k = 0; k < e->tm_total; k++) {
            if (k >= e->tm_from && k < e->tm_from + e->ac_n) continue;
            int32_t x = se_x(e, se_tm_grid(e, k));
            if (x < OP1_Q10(SE_X0) || x > OP1_Q10(SE_X1)) continue;
            se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP - 2), x, OP1_Q10(SE_YMID + SE_YAMP + 2), 0x400, c_grey);
        }
        char t[24], *o = t;                                        /* readout: note value, tempo or bars */
        for (const char *q = se_tm_lbl[e->tm_note]; *q; q++) *o++ = *q;
        *o++ = ' '; *o++ = ' ';
        if (e->tm_bars) { o = se_num(o, e->tm_bars, 0); for (const char *q = e->tm_bars > 1 ? " BARS" : " BAR"; *q; q++) *o++ = *q; }
        else {
            o = se_num(o, e->tm_bpm10 / 10, 0);
            if (e->tm_bpm10 % 10) { *o++ = '.'; *o++ = (char)('0' + e->tm_bpm10 % 10); }
            for (const char *q = " BPM"; *q; q++) *o++ = *q;
        }
        *o = 0;
        sq_text(r, OP1_Q10(92), OP1_Q10(6), OP1_Q10(5) / 4, t, 0x300, c_blue);   /* (after "24 of 37") */
    }
    if (e->mode == 2) {                                            /* auto-cut: the proposed cuts */
        int32_t lx = 0;                                            /* tap, time: pad numbers above, where they fit */
        for (int i = 0; i < e->ac_n; i++) {
            int32_t x = se_x(e, e->ac_cut[i][0]);
            if (x < OP1_Q10(SE_X0) || x > OP1_Q10(SE_X1)) continue;
            se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP - 2), x, OP1_Q10(SE_YMID + SE_YAMP + 2), 0x400, c_blue);
            if ((tap || tm) && x >= lx) {
                char t[3] = { (char)(i + 1 >= 10 ? '0' + (i + 1) / 10 : '0' + i + 1), (char)(i + 1 >= 10 ? '0' + (i + 1) % 10 : 0), 0 };
                lx = sq_text(r, x + OP1_Q10(1), OP1_Q10(SE_YMID - SE_YAMP - 9), OP1_Q10(1), t, 0x300, c_blue) + OP1_Q10(2);
            }
        }
        if (tap && e->tp_state == 1) {                             /* tap: what plays now */
            int32_t x = se_x(e, e->tp_pos - SE_TAP_LAG);
            if (x >= OP1_Q10(SE_X0) && x <= OP1_Q10(SE_X1))
                se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP), x, OP1_Q10(SE_YMID + SE_YAMP), 0x400, c_red);
        }
    }
    if ((e->snap == 2 && !tm) || (tm && e->tm_snap == 2)) {        /* transients: ticks above the waveform */
        if (e->on_dirty) se_transients(e);
        for (int i = 0; i < e->n_on; i++) {
            int32_t x = se_x(e, e->on[i]);
            if (x < OP1_Q10(SE_X0) || x > OP1_Q10(SE_X1)) continue;
            se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP - 4), x, OP1_Q10(SE_YMID - SE_YAMP + 1), 0x400, c_grey);
        }
    }
    /* overview bar (whole buffer, the view as a bracket) */
    int32_t oy = OP1_Q10(112), ox0 = OP1_Q10(SE_X0), ow = SE_COLS;
    se_ln(r, ox0, oy, OP1_Q10(SE_X1), oy, 0x400, c_grey);
    int32_t sa = ox0 + (int32_t)(((int64_t)a * ow << 10) / SE_N), sb = ox0 + (int32_t)(((int64_t)b * ow << 10) / SE_N);
    if (sb - sa < 0x400) sb = sa + 0x400;
    se_ln(r, sa, oy, sb, oy, 0x600, c_white);
    int32_t va = ox0 + (int32_t)(((int64_t)e->view0 * ow << 10) / SE_N);
    int32_t vb = ox0 + (int32_t)(((int64_t)(e->view0 + e->view_len) * ow << 10) / SE_N);
    se_ln(r, va, oy - OP1_Q10(4), va, oy + OP1_Q10(4), 0x400, c_grey);
    se_ln(r, vb, oy - OP1_Q10(4), vb, oy + OP1_Q10(4), 0x400, c_grey);
    /* texts in the stock font (firmware Text objects; lowercase = the font's capitals) */
    int capped = tm && e->ac_n < e->tm_total;                      /* time past 24: "24 of 37" */
    cs = e->mode == 2 && tap && e->tp_state == 0 ? 400000 : e->mode == 2 ? 100000 + e->ac_n + (capped ? 32 * e->tm_total : 0) : (int32_t)((int64_t)(b - a) * 100 / 44100);
texts:
    if (cs >= 300000 && cs < 400000 && cs != e->shown_cs) {       /* tune: the edited pad's pitch, semitones */
        char t[8]; se_num(t, cs - 300100, 1);
        op1_text_set(se_txt[SE_T_LEN], t);
        e->shown_cs = cs;
    }
    if (cs == 400000 && cs != e->shown_cs) {                      /* tap, armed: waits for the first key */
        op1_text_set(se_txt[SE_T_LEN], "press a key");
        e->shown_cs = cs;
    } else if (cs >= 100000 && cs < 300000 && cs != e->shown_cs) {   /* auto-cut: number of pads */
        char t[16]; int n = e->ac_n;
        if (cs >= 100000 + 32) { char *o = se_num(t, n, 0); o[0] = ' '; o[1] = 'o'; o[2] = 'f'; o[3] = ' '; se_num(o + 4, (cs - 100000 - n) / 32, 0); }
        else { char *o = se_num(t, n, 0); o[0] = ' '; o[1] = 'p'; o[2] = 'a'; o[3] = 'd'; o[4] = 's'; o[5] = 0; }
        op1_text_set(se_txt[SE_T_LEN], t);
        e->shown_cs = cs;
    }
    if (cs != e->shown_cs) {                                      /* x.xx seconds */
        char t[8];
        t[0] = (char)('0' + cs / 100 % 10); t[1] = '.'; t[2] = (char)('0' + cs / 10 % 10); t[3] = (char)('0' + cs % 10); t[4] = 0;
        op1_text_set(se_txt[SE_T_LEN], t);
        e->shown_cs = cs;
    }
    op1_text_draw(se_txt[SE_T_LEN], r, se_ident);
    int quiet = e->mode == 3 || (e->mode == 2 && e->ac_method == SE_AC_TIME);   /* the readout's place (x 92 ..) */
    if (e->snap == 1 && !quiet) op1_text_draw(se_txt[SE_T_ZC], r, se_ident);
    if (e->snap == 2 && !quiet) {                                            /* "tr N": sensitivity 1..7 (= 9 - rise ratio) */
        int s = 9 - (e->ac_sens ? e->ac_sens : 4);
        if (s != e->shown_sens) {
            char t[5] = { 't', 'r', ' ', (char)('0' + s), 0 };
            op1_text_set(se_txt[SE_T_TR], t);
            e->shown_sens = (int8_t)s;
        }
        op1_text_draw(se_txt[SE_T_TR], r, se_ident);
    }
    if (e->att && !quiet) {                                       /* -x.x db / +x.x db */
        if (e->att != e->shown_att) {
            char t[12]; int n = 0, db10 = (e->att < 0 ? -e->att : e->att) * 5;
            t[n++] = e->att < 0 ? '+' : '-'; if (db10 >= 100) t[n++] = (char)('0' + db10 / 100);
            t[n++] = (char)('0' + db10 / 10 % 10); t[n++] = '.'; t[n++] = (char)('0' + db10 % 10);
            t[n++] = ' '; t[n++] = 'd'; t[n++] = 'b'; t[n] = 0;
            op1_text_set(se_txt[SE_T_ATT], t);
            e->shown_att = e->att;
        }
        op1_text_draw(se_txt[SE_T_ATT], r, se_ident);
    }
    if (e->trimmed || (e->drum && (e->ac_undo || e->tn_undo))) op1_text_draw(se_txt[SE_T_UNDO], r, se_ident);
    if (e->drum) {                                                /* pad number */
        if (e->pad != e->shown_pad) {
            char t[8]; int n = e->pad + 1;
            t[0] = 'p'; t[1] = 'a'; t[2] = 'd'; t[3] = ' '; t[4] = n >= 10 ? (char)('0' + n / 10) : (char)('0' + n);
            t[5] = n >= 10 ? (char)('0' + n % 10) : 0; t[6] = 0;
            op1_text_set(se_txt[SE_T_PAD], t);
            e->shown_pad = e->pad;
        }
        op1_text_draw(se_txt[SE_T_PAD], r, se_ident);
    }
    static const char *const shift_lbl[4] = { "dc", "fade", 0, 0 }, *const shift_lbl_d[4] = { "dc", "fade", "auto", "tune" };
    static const char *const drum_lbl[4] = { "fit", "zero", "norm", "rev" }, *const ac_lbl[4] = { "hits", "equal", "tap", "time" };
    static const char *const tap_snap_lbl[2] = { "snap", "no snap" }, *const tm_snap_lbl[3] = { "no snap", "snap zc", "snap hits" };
    static const char *const tn_lbl[4] = { "ok", "same", "zero", "cancel" };
    static const char *const hits_lbl[7] = { "hits 1", "hits 2", "hits 3", "hits 4", "hits 5", "hits 6", "hits 7" };
    static const char *const fd_shape_lbl[3] = { "in", "out", "both" }, *const fd_curve_lbl[3] = { "linear", "power", "exp" };
    int shift = se_shift_held();
    for (int k = 0; k < 4; k++) {
        const char *l = e->mode == 3 ? tn_lbl[k]
                      : e->mode == 1 ? (k == 0 ? "ok" : k == 1 ? fd_shape_lbl[e->fd_shape] : k == 2 ? fd_curve_lbl[e->fd_curve] : "cancel")
                      : e->mode == 2 ? (k == 0 ? "ok" : k == 1 ? (e->ac_method ? ac_lbl[e->ac_method] : hits_lbl[8 - (e->ac_sens ? e->ac_sens : 4)])   /* hits N: sensitivity, blue */
                                       : k == 2 ? (e->ac_method == SE_AC_TAP ? tap_snap_lbl[e->tp_nosnap]
                                                   : e->ac_method == SE_AC_TIME ? tm_snap_lbl[e->tm_snap % 3] : 0) : "cancel")
                      : shift ? (e->drum ? shift_lbl_d[k] : shift_lbl[k]) : e->drum ? drum_lbl[k] : se_label[k];
        if (!l) continue;
        if (l != se_shown_lbl[k]) { op1_text_set(se_txt[SE_T_KEY + k], l); se_shown_lbl[k] = l; }
        op1_text_draw(se_txt[SE_T_KEY + k], r, se_ident);
    }
}

/* GUI thread, once (screen init): the Text objects */
void se_texts_init(void)
{
    op1_text_ctor(se_txt[SE_T_LEN], OP1_Q10(SE_X0), 4, SE_TEXT_SIZE, c_white);
    op1_text_ctor(se_txt[SE_T_ZC], OP1_Q10(150), 4, SE_TEXT_SIZE, c_red);
    op1_text_set(se_txt[SE_T_ZC], "zc");
    op1_text_ctor(se_txt[SE_T_TR], OP1_Q10(150), 4, SE_TEXT_SIZE, c_red);
    op1_text_set(se_txt[SE_T_TR], "tr");
    op1_text_ctor(se_txt[SE_T_PAD], OP1_Q10(200), 4, SE_TEXT_SIZE, c_white);
    op1_text_ctor(se_txt[SE_T_ATT], OP1_Q10(64), 4, SE_TEXT_SIZE, c_red);
    op1_text_ctor(se_txt[SE_T_UNDO], OP1_Q10(254), 4, SE_TEXT_SIZE, c_red);
    op1_text_set(se_txt[SE_T_UNDO], "undo");
    for (int k = 0; k < 4; k++) {                                 /* text set when drawn (labels change) */
        op1_text_ctor(se_txt[SE_T_KEY + k], OP1_Q10(40 + 80 * k), SE_KEY_Y, SE_TEXT_SIZE, c_white);
        *(int32_t *)((uint8_t *)se_txt[SE_T_KEY + k] + 0x60) = 1;              /* centred on x (docs/23) */
        se_shown_lbl[k] = 0;
    }
}

static void se_open_common(sampedit *e, int16_t *data);
void se_open(sampedit *e, int16_t *data, int16_t *words)
{
    e->drum = 0; e->umax = 32767; se_n = SE_N_SYNTH;
    e->w7 = words[7]; e->w = words;
    se_open_common(e, data);
}
/* drum: the slot's live pad table (24 x 8 int16), the pad being edited */
void se_open_drum(sampedit *e, int16_t *data, int16_t *table, int pad)
{
    e->drum = 1; se_n = SE_N_DRUM; e->umax = SE_N_DRUM; e->w = 0;
    e->pt = table; e->pad = (uint8_t)(pad < 0 || pad > 23 ? 0 : pad);
    e->ac_undo = 0; if (!e->ac_sens) e->ac_sens = 4;
    e->tp_state = 0; e->tp_temp = 0; e->tp_n = 0; e->tp_nraw = 0;
    if (!e->ac_parts) e->ac_parts = 24;
    if (!e->tm_init) { e->tm_init = 1; e->tm_note = 5; e->tm_snap = 1; e->tm_bpm10 = 1200; }   /* 1/16, zero crossings */
    e->tn_undo = 0; e->tm_from = 0;
    se_open_common(e, data);
}
static void se_open_common(sampedit *e, int16_t *data)
{
    e->shown_cs = -1; e->shown_att = 0x7FFF; e->shown_pad = -1; e->shown_sens = -1; e->mode = 0; e->loopsel = 0;
    if (!e->ac_sens) e->ac_sens = 4;
    if (!e->fd_pct) e->fd_pct = 100;
    e->on_dirty = 1; e->n_on = 0;
    e->att = 0; e->att_amp = 65536;
    e->d = data;
    e->view0 = 0; e->view_len = SE_N; e->last = 0; e->trimmed = 0; e->cache_len = -1; e->cache_v0 = -1;
    for (int i = 0; i < 4; i++) e->acc[i] = 0;
}

#ifndef OP1_HOST
#include "../op1_feature.h"
#include "../op1_feature_midi.h"
/* ---- firmware glue: synth / drum key + scissors on the sampler (screen 6) / drum (screen 0x10) page ---- */
#define SE_SET_KNOBS     ((void (*)(void *, const int16_t *))0x01A00D14)
#define SE_PATCH_S(s)    ((void *)(0x01DDD7E8 + ((s) & 7) * 0x38))
#define SE_PATCH_D(s)    ((void *)(0x01DDD9A8 + ((s) & 7) * 0x38))
#define SE_DIRTY_S       ((void (*)(int))0x019412AC)              /* bg saver: synth_<slot>.raw */
#define SE_DIRTY_D       ((void (*)(int))0x01941286)              /* bg saver: drum_<slot>.raw */
#define SE_DRUM_TO_PATCH ((void (*)(void *))0x019FFC50)           /* live pad table -> patch JSON (+ changed) */
#define SE_DRUM_PAD      (*(volatile int *)0xFF801044)            /* last played pad 0..23 */
static sampedit se;
static uint8_t *se_sb;
static int se_slot = -1;

int se_is_open(void) { return se_slot >= 0; }
int se_screen_id(void) { return se.drum ? 0x10 : 6; }
int se_open_slot(void) { return se_slot; }                      /* the slot being edited, -1: closed */

static void se_peaks(void)                                        /* as SampleBuffer::load_file does */
{
    int16_t *all = *(int16_t **)se_sb, *pk = (int16_t *)(se_sb + 4);
    int32_t cap = *(int32_t *)(se_sb + 0x1038);
    for (int i = 0; i < OP1_PEAK_BUCKETS; i++) pk[i] = 0;
    for (int32_t i = 0; i < cap; i++) if (all[i] > pk[i >> 8]) pk[i >> 8] = all[i];
}
static void se_tap_end(int32_t raw);
static void se_markers(void)                                      /* persist the markers */
{
    if (se.drum && se.tp_temp) { se_tap_end(-1); se_tap_restore(&se); }   /* never the tap's temporary region */
    se_loop_clamp(&se);                                           /* also after trim / cut / paste */
    if (se.drum) SE_DRUM_TO_PATCH(SE_PATCH_D(se_slot)); else SE_SET_KNOBS(SE_PATCH_S(se_slot), se.w);
}
static void se_store(int audio)                                   /* persist markers (+ audio) */
{
    se_markers();
    if (audio) { se_peaks(); if (se.drum) SE_DIRTY_D(se_slot); else SE_DIRTY_S(se_slot); }
}
extern int32_t op1_tape_bpm10(void);                              /* kennel/kn_tapes.c: the OP-1's tempo x 10 */
static void se_tm_tempo(void) { int32_t v = op1_tape_bpm10(); se.tm_bpm10 = v >= 400 && v <= 2200 ? v : 1200; }
static void se_follow_pad(void)                                   /* drum: edit the pad played last */
{
    int p = SE_DRUM_PAD;
    if (se.drum && (se.mode == 0 || se.mode == 3) && p >= 0 && p < 24 && p != se.pad) {   /* (tune: blue tunes it) */
        se.pad = (uint8_t)p; se.last = 0;
        if (se.mode == 0) se_show_region(&se);
    }
}

/* ---- tap (lazy chop) glue: the carrier plays as a pad note, as kennel's sequencers play drums (kn_seq.c: note
 * key + 0x35, param = -drum octave * 12 = the pad's own pitch); its play position is the drum voice's in L1 (12 x
 * 0x14 at 0xFFB00000: +4 sampler object, obj[0] = the SampleBuffer, +8 position, sample = pos >> 11), found by the
 * voice's active flag (0xFF801070[v]) and key index (0xFF801334[v] = pad, docs/firmware/audio-graph.md). */
#define SE_DRUM_ACTIVE   ((volatile uint8_t *)0xFF801070)
#define SE_DRUM_KEYIX    ((volatile int32_t *)0xFF801334)
#define SE_DRUM_OCT()    (((const volatile int *)0x01DFE500)[*(volatile int *)0xFF8016D8 & 7])
#define SE_BLOCKS        (*(volatile int32_t *)0xFF8016E0)      /* audio block counter */
extern volatile int kn_src_force;                                 /* kn_midi.c: the next note's source */
static uint8_t se_tp_seen, se_tp_note;
static int16_t se_tp_wait;
static uint32_t se_tp_keys[2];                                    /* key presses tap took: their releases too */
static int32_t se_tap_voice(void)                                 /* the carrier's play position, -1: not sounding */
{
    for (int v = 0; v < 12; v++) {
        if (!SE_DRUM_ACTIVE[v] || SE_DRUM_KEYIX[v] != se.tp_pad) continue;
        volatile uint32_t *vo = (volatile uint32_t *)(0xFFB00000 + v * 0x14);
        uint32_t *obj = (uint32_t *)vo[1];
        if (!obj || (uint8_t *)obj[0] != se_sb) continue;
        return (int32_t)(vo[2] >> 11);
    }
    return -1;
}
static void se_tap_note(int on)
{
    if (!on && !se_tp_note) return;
    op1_note n = { se.tp_pad + 0x35, on ? 127 : 0, 0, { 0 }, 0 };
    int prior = kn_src_force; kn_src_force = OP1_SRC_PLAYER;      /* not a key: recorders skip it */
    if (on) op1_key_down(&n, -SE_DRUM_OCT() * 12); else op1_key_up(&n);
    kn_src_force = prior;
    se_tp_note = (uint8_t)on;
}
static void se_tap_start(void)                                    /* key thread: a new pass */
{
    se_tap_end(-1);
    if (!se_tap_first(&se)) return;
    se_tp_seen = 0; se_tp_wait = 0;
    se_tap_note(1);
}
/* stop: the last slice closes at raw (-1: the end of the sound), note off; the carrier's words come back once the
 * voice's release is over (se_tap_poll) or at once on any way out (se_tap_restore) */
static void se_tap_end(int32_t raw)
{
    se_tap_stop(&se, raw);
    se_tap_note(0);
    se_tp_wait = 0;
}
static void se_tap_poll(void)                                     /* Gfx thread, each frame */
{
    if (se.tp_state == 1) {
        int32_t p = se_tap_voice();
        if (p >= 0) { se_tp_seen = 1; se.tp_pos = p; if (p >= se.tp_end) se_tap_end(-1); }
        else if (se_tp_seen || ++se_tp_wait > 60) se_tap_end(-1);  /* played out (or never started: ~1 s) */
    } else if (se.tp_state == 2 && se.tp_temp && (se_tap_voice() < 0 || ++se_tp_wait > 90)) se_tap_restore(&se);
    /* (stopped only: a pass being set up on the key thread has tp_temp set before tp_state) */
}
static int se_note_key(int c)                                     /* the 24 keyboard keys (docs/firmware/input.md) */
{
    return (c >= 0x0D && c <= 0x0F) || (c >= 0x16 && c <= 0x20) || (c >= 0x27 && c <= 0x2A) || (c >= 0x30 && c <= 0x35);
}
/* key thread (key_event_hook, first): in the tap method a keyboard key taps (or starts a pass), stop stops; 1 = taken */
int se_tap_key(int code, int pressed)
{
    if (code < 0 || code >= 0x40) return 0;
    uint32_t bit = 1u << (code & 31), *w = &se_tp_keys[code >> 5];
    if (!pressed) { if (*w & bit) { *w &= ~bit; return 1; } return 0; }
    if (se_slot < 0 || !se.drum || se.mode != 2 || se.ac_method != SE_AC_TAP) return 0;
    if (!se_note_key(code) && code != 0x23) {
        /* any other key but Shift, T1..T4 and the encoder pushes (se_key ends the pass itself) stops it and puts the
         * carrier back before R246 sees the key: a sound key held saves the sound, 0x3F is a MIDI parameter that may
         * write the patch, rec / play / a mode key move on */
        if (se.tp_temp && code != 0x26 && !(code >= 0x06 && code <= 0x09) && !(code >= 0x3B && code <= 0x3E)) {
            se_tap_end(-1); se_tap_restore(&se);
        }
        return 0;
    }
    *w |= bit;
    if (code == 0x23) se_tap_end(se.tp_state == 1 ? se_tap_voice() : -1);   /* stop */
    else if (se.tp_state == 1) {
        int32_t p = se_tap_voice();
        se.tp_blk = SE_BLOCKS;
        if (p >= 0) { se_tap_at(&se, p); if (se.tp_state != 1) se_tap_end(-1); }
    } else se_tap_start();                                        /* waiting or stopped: tapping starts over */
    return 1;
}

/* key thread: synth / drum key held + scissors; returns 1 if consumed */
int se_open_close(int drum)
{
    if (se_slot >= 0) {                                           /* close: tap stopped and restored, trim / attenuation final */
        se_tap_end(-1);
        se_store(se_close(&se));
        se_slot = -1;
        return 1;
    }
    int slot = *(volatile int *)(drum ? 0xFF8016D8 : 0xFF8016D4) & 7;
    int type = *(volatile int *)((drum ? 0xFF801704 : 0xFF8016E4) + slot * 4);
    if (type != (drum ? 8 : 6) || *(volatile int *)0x018B65C8 != (drum ? 0x10 : 6)) return 0;
    if (drum) {
        uint32_t *obj = ((uint32_t **)0x01CC10CC)[slot];         /* DrumSampler (0x01978DA8) */
        se_sb = obj ? (uint8_t *)obj[0] : 0;
        if (!se_sb) return 0;
        se_open_drum(&se, *(int16_t **)se_sb + OP1_SAMPLE_GUARD, (int16_t *)(0x01AAADB4 + slot * 0x180), SE_DRUM_PAD);
    } else {
        se_sb = (uint8_t *)op1_sample_buffer(slot);
        if (!se_sb) return 0;
        se_open(&se, *(int16_t **)se_sb + OP1_SAMPLE_GUARD, (int16_t *)op1_synth_knobs(slot));
    }
    se_slot = slot;
    return 1;
}
void se_key(int code)                                             /* pressed keys while open */
{
    int shift = *(volatile uint8_t *)0x01DD7F78;
    se_follow_pad();
    if (se.mode == 1) {                                           /* fade mode: T1 ok, T2 shape, T3 curve, T4 cancel */
        if (code == 0x06) { if (se_fade_apply(&se)) se_store(1); se.mode = 0; }
        else if (code == 0x07) se.fd_shape = (uint8_t)((se.fd_shape + 1) % 3);
        else if (code == 0x08) se.fd_curve = (uint8_t)((se.fd_curve + 1) % 3);
        else if (code == 0x09) se.mode = 0;
        return;
    }
    if (se.mode == 3) {                                           /* tune: T1 ok, T2 same, T3 zero, T4 cancel */
        if (code == 0x06) { if (se_tn_ok(&se)) se_store(0); se.mode = 0; }
        else if (code == 0x07) se_tn_same(&se);
        else if (code == 0x08) se_tn_zero(&se);
        else if (code == 0x09) { se_tn_cancel(&se); se.mode = 0; }
        return;
    }
    if (se.mode == 2) {                                           /* auto-cut: T1 ok, T2 hits / equal / time / tap, T4 cancel */
        if (code == 0x06) {                                       /* (tap: stops where it plays, then writes) */
            if (se.ac_method == SE_AC_TAP) { se_tap_end(se_tap_voice()); se_tap_restore(&se); }
            if (se_ac_apply(&se)) se_store(0);
            se.mode = 0;
        }
        else if (code == 0x07) {
            static const uint8_t next[4] = { SE_AC_EQUAL, SE_AC_TIME, SE_AC_HITS, SE_AC_TAP };   /* hits, equal, time, tap */
            if (se.ac_method == SE_AC_TAP) { se_tap_end(-1); se_tap_exit(&se); }
            se.ac_method = next[se.ac_method & 3];
            se_tm_tempo();
            se.tp_state = 0; se.tp_n = 0;                         /* tap: armed, the first key starts the sound */
            se_ac_compute(&se);
        }
        else if (code == 0x08 && se.ac_method == SE_AC_TAP) se.tp_nosnap ^= 1;   /* T3 (tap): snap to transients on / off */
        else if (code == 0x08 && se.ac_method == SE_AC_TIME) {   /* T3 (time): grid, zero crossings, hits */
            se.tm_snap = (uint8_t)((se.tm_snap + 1) % 3); se_ac_compute(&se);
        }
        else if (code == 0x09) { se_tap_end(-1); se_tap_exit(&se); se.mode = 0; }
        return;
    }
    if (code == 0x07 && shift) { se.mode = 1; return; }            /* Shift + T2: fade mode */
    if (code == 0x08 && shift && se.drum) {                     /* Shift + T3: auto-cut (tap: armed, waits for a key) */
        se.mode = 2; se.tp_state = 0; se.tp_n = 0; se_tm_tempo(); se_ac_compute(&se); return;
    }
    if (code == 0x09 && shift && se.drum) { se_tn_begin(&se); se.mode = 3; return; }   /* Shift + T4: tune */
    if (code == 0x06 && shift) { if (se_dc(&se)) se_store(1); }   /* Shift + T1: DC offset */
    else if (code == 0x06 && se.drum) { if (se_fit(&se)) se_store(0); }   /* T1 (drum): fit */
    else if (code == 0x06) { if (se_trim(&se)) se_store(1); }     /* T1: trim (+ de-click) */
    else if (code == 0x07) { if (se_zero(&se)) se_store(1); }     /* T2: zero */
    else if (code == 0x08) { if (se_normalize(&se)) se_store(1); } /* T3: normalize */
    else if (code == 0x09) { if (se_reverse_sel(&se)) se_store(1); } /* T4: reverse */
    else if (code == 0x24 && shift) {                             /* Shift + left: undo (trim / auto-cut) */
        if (se.drum ? se_drum_undo(&se) : se_undo(&se)) se_store(!se.drum);
    }
    else if (code == 0x0A) se_copy(&se);                          /* lift: copy the selection */
    else if (code == 0x0C) { if (se_cut(&se)) se_store(1); }      /* scissors: cut (drum: copy + zero) */
    else if (code == 0x0B) { if (se_paste(&se)) se_store(1); }    /* drop: paste (drum: overwrite) */
    else if (code == 0x3B && !se.drum) { se.loopsel ^= 1; se.last = 0; }   /* blue press: loop points <-> start / end */
    else if (code == 0x3E) se.snap = (uint8_t)((se.snap + 1) % 3); /* red press: zc -> transients -> off */
}
void se_knob(int knob, int delta)
{
    int shift = *(volatile uint8_t *)0x01DD7F78;
    se_follow_pad();
    int32_t *acc = &se.acc[knob & 3];
    if ((*acc > 0 && delta < 0) || (*acc < 0 && delta > 0)) *acc = 0;
    *acc += delta;
    int unit = knob < 2 && se.mode < 2 ? 256 : 1024;              /* markers: 4 steps per detent; auto-cut, tune: one */
    int st = *acc / unit; if (!st) return;
    *acc -= st * unit;
    if (se.mode == 1) { if (knob == 0) se_fade_len(&se, st); return; }    /* fade mode: blue = fade length */
    if (se.mode == 3) {                                           /* tune: blue = this pad, green = every pad (live) */
        if (knob == 0) se_tn_pad(&se, st); else if (knob == 1) se_tn_all(&se, st);
        return;
    }
    if (se.mode == 2) {                                           /* auto-cut: blue = sensitivity (hits) / parts (equal) */
        if (se.ac_method == SE_AC_TIME) {                         /* time: blue note value, green tempo / bars, white from */
            se_tm_tempo();
            if (knob == 0) se_tm_note(&se, st); else if (knob == 1) se_tm_source(&se, st); else if (knob == 2) se_tm_shift(&se, st);
            return;
        }
        if (knob == 0) { if (se.ac_method == SE_AC_EQUAL) se_ac_parts(&se, st); else if (se.ac_method == SE_AC_HITS) se_ac_sens(&se, st); }
        return;
    }
    /* drum: marker moves change the live pad table at once (heard), the patch is written on close / edits */
    if (knob < 2) { se_move(&se, knob, st, shift); if (!se.drum) se_markers(); }
    else if (knob == 2 && shift) { se_shift_sel(&se, st); if (!se.drum) se_markers(); }
    else if (knob == 2) se_zoom(&se, st);
    else if (shift && se.snap == 2) se_tr_sens(&se, st);          /* red + Shift with tr: detection sensitivity */
    else if (shift) se_scroll(&se, st);                           /* red + Shift: scroll */
    else { se_attenuate(&se, -st); if (!se.drum) se_markers(); }  /* red: volume (right: less attenuation) */
}
/* play position: sampler voices in L1 (synth 6 x 0x10, vtable 0x019119F4, index = pos >> 12; drum 12 x 0x14,
 * vtable 0x0190FAC4, index = pos >> 11), +4 = the slot's sampler object (obj[0] = SampleBuffer), +8 = position.
 * A red line per voice of this buffer whose position moved since the last frame (stopped voices draw nothing). */
static void se_playheads(void *r)
{
    static int32_t prev[12];
    if (se.mode == 3 || (se.mode == 2 && se.ac_method == SE_AC_TAP)) return;   /* tap draws its own line; tune no waveform */
    int n = se.drum ? 12 : 6, stride = se.drum ? 0x14 : 0x10, sh = se.drum ? 11 : 12;
    uint32_t vt = se.drum ? 0x0190FAC4 : 0x019119F4;
    for (int v = 0; v < n; v++) {
        volatile uint32_t *vo = (volatile uint32_t *)(0xFFB00000 + v * stride);
        int32_t pos = (int32_t)vo[2], moved = pos != prev[v];
        prev[v] = pos;
        uint32_t *obj = (uint32_t *)vo[1];
        if (vo[0] != vt || !obj || (uint8_t *)obj[0] != se_sb || !moved) continue;
        int32_t x = se_x(&se, pos >> sh);
        if (x < OP1_Q10(SE_X0) || x > OP1_Q10(SE_X1)) continue;
        se_ln(r, x, OP1_Q10(SE_YMID - SE_YAMP), x, OP1_Q10(SE_YMID + SE_YAMP), 0x400, c_red);
    }
}
static void se_init_screen(void *scr) { (void)scr; se_texts_init(); }
static void se_update(void *scr, int dt)
{
    op1_screen_draw(scr, dt);
    if (se_slot >= 0) { se_follow_pad(); se_tap_poll(); void *r = op1_raster(); se_draw(&se, r); se_playheads(r); }
}
const op1_screen_t SCREEN_sampedit = { se_init_screen, se_update };
#endif
