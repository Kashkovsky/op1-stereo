/* Track outs, step 1 (docs/21): the four tape tracks resampled like the master, in parallel to it.
 * The L1 tape mix loops log, per pass and track, where the track's N samples come from (track buffer) and where they go
 * in the mixed source buffers (0x01B5F434 / 0x01B5EF84, 600 samples each); hook.S _mix_hook_fwd / _rev. At the
 * resampler call (hook.S _l1_rs_probe -> tr_resample, before the master resampler runs) the same tracks' samples are
 * gathered into per-track source buffers at the same offsets and run through the master's filter: 16 taps, 64 phases,
 * coefficients 0xFF802154 [16][64] (row stride 64), position / increment in 1/64 samples, gain ramp from
 * W[0xFF8029DC] + W[*gain_inc] per sample. Result: tr_out[4][64] per block (pre-fader), and peaks for the monitor. */
#include "../op1_synth.h"
#include "../kn_mem.h"                 /* kn_audio_text */
#include "../kennel/kn_src.h"            /* page 7's named sources (test build) */
#include "../op1_bus.h"                 /* the tape-track insert */
#include "../kennel/kn_pairs.h"          /* linked track pairs */

#define TR_SRC   600
#define TR_N     4
#ifdef OP1_HOST
typedef intptr_t tr_word;                                   /* host pointers are 64-bit */
#else
typedef int32_t tr_word;                                    /* layout written by hook.S */
#endif
volatile tr_word tr_rec[1 + 16 * 4];                      /* count, then {src, dest, track, N} (hook.S) */
int16_t tr_out[TR_N][64];
int16_t tr_r[TR_N][64];                                     /* stereo tracks' right channels (op1_bus.h op1_tape_stereo) */
volatile int16_t tr_peak[TR_N];
/* the tracks' gathered samples as pairs: word i of pair p = track 2p (low half) | track 2p + 1 (high half), so one
 * dual MAC filters two tracks (screens/tr_rs.S); the gather writes the halves through int16 views */
static uint32_t tr_pair[2][TR_SRC + 1] __attribute__((aligned(4)));   /* + 1: the kernel's last read-ahead */
static uint8_t tr_clean;                                    /* tracks whose half is all zero */
#define TR_SRC16(t) ((int16_t *)tr_pair[(t) >> 1] + ((t) & 1))     /* track t's samples, stride 2 */

#ifdef OP1_HOST
extern const int16_t *tr_host_coef; extern int16_t tr_host_gain;
#define COEF   tr_host_coef
#define GAIN0  tr_host_gain
#define SRC_L  ((uintptr_t)0x1000)
#define SRC_R  ((uintptr_t)0x2000)
#else
#define COEF   ((const int16_t *)0xFF802154)
#define GAIN0  (*(volatile int16_t *)0xFF8029DC)
#define SRC_L  ((uintptr_t)0x01B5F434)
#define SRC_R  ((uintptr_t)0x01B5EF84)
#endif

static inline int16_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }

/* One pair's 64 outputs, R246's resampler arithmetic (tape_resample_read 0xFFA06194, per channel): per output
 * p += inc, idx = p >> 6, ph = 63 - (p & 63); A = sum over k = 0..15 of 2 c[ph + 64 k] s[idx + k], saturated to 32 bits
 * after every tap (W32); out = 2 g (A >> 16) >> 16 rounded ties to even, saturated (R.H = R.L * R.H); g += gi (S).
 * idx .. idx + 15 must lie in the source for all 64 outputs (the caller checks). The C is the reference for the
 * kernel (screens/tr_rs.S, op1r-src 0f1eeea; harness/tr_rs_check.py compares them on bcore) and runs in host builds
 * and with -DTR_RS_C_REF. */
typedef struct { const uint32_t *src; const int16_t *coef; int16_t *out_a, *out_b; int32_t pos, inc; int16_t g, gi; } tr_rs_job;
static inline int32_t sat32(int64_t v) { return v > 0x7FFFFFFF ? 0x7FFFFFFF : v < -0x7FFFFFFF - 1 ? -0x7FFFFFFF - 1 : (int32_t)v; }
static inline int16_t rmul(int16_t g, int16_t h)            /* R.H = g * h, fractional, rounded ties to even (the
                                                             * Blackfin default), saturated */
{
    if (g == -32768 && h == -32768) return 32767;
    const int32_t p = 2 * (int32_t)g * h, q = p >> 16, r = p & 0xFFFF;
    return (int16_t)(r > 0x8000 || (r == 0x8000 && (q & 1)) ? q + 1 : q);
}
#if defined(__bfin__) && !defined(TR_RS_C_REF)
void tr_rs_pair(const tr_rs_job *j);                         /* screens/tr_rs.S */
#else
static void tr_rs_pair(const tr_rs_job *j)
{
    int32_t p = j->pos; int16_t g = j->g;
    for (int n = 0; n < 64; n++) {
        p += j->inc;
        const int32_t idx = p >> 6, ph = 63 - (p & 63);
        int32_t a = 0, b = 0;
        for (int k = 0; k < 16; k++) {
            const int32_t c = j->coef[ph + 64 * k], w = (int32_t)j->src[idx + k];
            const int32_t sa = (int16_t)w, sb = (int16_t)(w >> 16);   /* fractional MAC: -1 x -1 saturates */
            a = sat32((int64_t)a + (c == -32768 && sa == -32768 ? 0x7FFFFFFF : 2 * c * sa));
            b = sat32((int64_t)b + (c == -32768 && sb == -32768 ? 0x7FFFFFFF : 2 * c * sb));
        }
        j->out_a[n] = rmul(g, (int16_t)(a >> 16));
        j->out_b[n] = rmul(g, (int16_t)(b >> 16));
        g = sat16(g + j->gi);
    }
}
#endif

/* USB out setting (screens/usbout.c): 0 = master (track channels silent, no track work: saves CPU),
 * 1 = master + tracks before the mixer (pre), 2 = + tracks after their mixer volume, level and mute fade (post). Always 6 channels, so it switches at once without re-enumeration. */
volatile uint8_t usb_tracks_live kn_hot;

/* tape mix takeover (op1r-src df045d1 / 0972a75 / e2e4f4a, xoza): while the tracks are wanted (USB track outs, FX2
 * aux, sidechain) R246's mix loops only log (hook.S _mix_rec_full sets CC so their MAC loops are skipped) and the
 * resampler call runs tp_resample in place of R246's body: one gather (tp_gather) fills the track outs' sources and,
 * on the exact path, replays the skipped loops into R246's own gather buffers, then tape L / R. tp_mode (a test
 * poke, default 1 since 2026-11-14): 0 = R246's mix untouched + the track pass beside it (the old default), 1 = exact
 * takeover (R246's mix bit for bit; the default), 2 = fast takeover (L / R from the track outs x gains; rounding differs, usbtrack_test bounds it), 3 = check:
 * R246 plays, the exact path runs on shadows and is compared (tp_ck_*). Without tracks wanted every mode leaves
 * R246's path untouched and does no track work. Costs: ARCHITECTURE.md "Tape mix takeover". */
volatile uint8_t tp_mode = 1;                            /* exact takeover by default (owner, 2026-11-14) */
volatile uint8_t tp_on kn_hot, tp_check kn_hot, tp_par kn_hot;   /* this block's path (tp_decide; hook.S reads them) */
volatile int16_t tm_g[8] __attribute__((aligned(4))) kn_hot;   /* the tracks' gains L 0..3 / R 4..7 (hook.S mix hooks); 4-aligned:
                                                          * tape/tm_l1.S tm_l1_tpskip stores them as 32-bit words */
/* the tape mix's cost probe (test reading, every mode): CYCLES from the block's first mix-loop pass (hook.S
 * _mix_rec_common) to tp_decide after the tape mix, summed over the blocks that had passes: R246's gather and
 * resampler, the track pass or the takeover. tp_cyc / tp_nblk = cycles a block. */
volatile uint32_t tp_t0, tp_cyc, tp_nblk;
volatile uint8_t tp_fast kn_hot;                          /* this block's takeover is the fast path (tp_mode 2, or a tape strip) */
volatile uint8_t tp_link kn_hot;                          /* this block's linked pairs (kn_pairs.h): the fast path mixes them */

/* ---- the tape-track insert (op1_bus.h: tape strips) ----
 * kn_tape_kw: the controls per track (seven words + ON), kept here so a plugin's page and the settings write them and
 * the core can tell which tracks are wanted (ON and not flat) without calling the plugin. tp_decide latches the mask
 * for the next block: wanted | still running (the insert's return). Not 0 and STEFAN not live: the takeover's fast
 * path (tp_on + tp_fast) in every tp_mode, and tp_resample calls the insert between the gather and the gains; STEFAN
 * live: tape/tm.c calls it on its heads' tracks (kn_tape_run). 0: R246's path as without the insert. Counters for
 * the emulator checks: kn_tape_sblk (blocks taken over for the strips), kn_tape_calls, kn_tape_cyc / _cy_max. */
op1_tape_insert_fn kn_tape_fn kn_hot;                      /* (a symbol: emulator checks poke it to 0, as no insert) */
volatile uint16_t kn_tape_kw[TR_N][8];
volatile uint8_t kn_tape_dirty kn_hot, kn_tape_want kn_hot, kn_tape_busy kn_hot, kn_tape_mask kn_hot;
/* the master LFO's strip offsets (kennel/kn_bus.c op1_bus_mod_set, OP1_BUS_SRC_MASTER): kn_tape_mod_fresh = 3 on each
 * publish, one less each tp_decide, so it counts as gone two blocks after the LFO stopped (as on the buses). Tracks ON
 * with the follow bit (word 7 bit 1, kn_tape_fol) are wanted while it is fresh, flat or not, and get it as b->mod. */
int16_t kn_tape_mod[OP1_BUS_NMOD] kn_hot;
volatile uint8_t kn_tape_mod_fresh kn_hot, kn_tape_fol kn_hot;
volatile uint32_t kn_tape_sblk, kn_tape_calls, kn_tape_cyc, kn_tape_cy_max;
/* CPU shed (kennel/kn_shed.c kn_bypass_tick): an overload while a stereo stage runs folds the stages to mono before any
 * plugin is blamed. kn_tape_wide: the tracks made stereo since kn_bypass_tick last read it (once a block). While
 * kn_tape_wshed the insert sees every width 0 (the stages fade out and stop, as a width turned to 0) and a width-only
 * track is not wanted; the player's words stay as set and saved. Latched until a width changes (kn_tape_wsig): the
 * player turns the stages back on, the load never does, so a load near the limit cannot flap them on and off. */
volatile uint8_t kn_tape_wide kn_hot, kn_tape_wshed kn_hot;
static uint32_t kn_tape_wsig;
static uint32_t kn_tape_widths(void)                        /* the four widths, 7 bits each */
{
    uint32_t s = 0;
    for (int t = 0; t < TR_N; t++) s |= (uint32_t)((kn_tape_kw[t][7] & OP1_TAPE_WIDTH) >> OP1_TAPE_WIDTH_SH) << (7 * t);
    return s;
}
int kn_tape_shed(void)                                      /* 1: shed now; 0: already shed */
{
    if (kn_tape_wshed) return 0;
    kn_tape_wsig = kn_tape_widths();
    kn_tape_wshed = 1;
    kn_tape_dirty = 1;
    return 1;
}
int op1_tape_insert(op1_tape_insert_fn fn)
{
    if (fn && kn_tape_fn && kn_tape_fn != fn) return -1;
    kn_tape_fn = fn;
    if (!fn) kn_tape_busy = 0;
    kn_tape_dirty = 1;
    return 0;
}
int op1_tape_insert_on(void) { return kn_tape_fn != 0; }
int op1_tape_stereo(void) { return 1; }
volatile uint16_t (*op1_tape_words(void))[8] { return kn_tape_kw; }
void op1_tape_changed(void) { kn_tape_dirty = 1; }
static uint8_t kn_tape_wanted(void)                         /* ON and any stage off neutral (op1_bus.h); kn_tape_fol */
{
    uint8_t m = 0, f = 0;
    if (kn_tape_wshed && kn_tape_widths() != kn_tape_wsig) kn_tape_wshed = 0;   /* the player moved a width */
    const uint16_t wb = kn_tape_wshed ? 0 : OP1_TAPE_WIDTH;
    for (int t = 0; t < TR_N; t++) {
        const volatile uint16_t *w = kn_tape_kw[t];
        if (!(w[7] & OP1_TAPE_ON)) continue;
        if (w[7] & OP1_TAPE_FOLLOW) f |= (uint8_t)(1 << t);
        if (w[OP1_BUS_HPF] || w[OP1_BUS_LPF] < 32767 || w[OP1_BUS_GAIN] != 16384 || w[OP1_BUS_DRIVE] ||
            w[OP1_BUS_LEVEL] != 16384 || (w[7] & wb)) m |= (uint8_t)(1 << t);
    }
    kn_tape_fol = f;
    return m;
}
/* this block's tape insert on tr (R246's track outs or STEFAN's tm_v) with gains g (L 0..3, R 4..7); returns the
 * tracks it made stereo (their right channels in tr_r) */
kn_audio_text uint8_t kn_tape_run(int16_t (*tr)[64], const volatile int16_t *g, int stefan)
{
    extern int fr_tracks_needed(void);
    const op1_tape_insert_fn fn = kn_tape_fn;
    const uint8_t m = kn_tape_mask;
    if (!fn || !m) return 0;
    uint8_t st = 0;
    uint16_t kw0[TR_N][8];
    const volatile uint16_t (*kw)[8] = kn_tape_kw;
    if (kn_tape_wshed) {                                    /* shed: the stages see width 0 */
        for (int t = 0; t < TR_N; t++) for (int c = 0; c < 8; c++) kw0[t][c] = kn_tape_kw[t][c];
        for (int t = 0; t < TR_N; t++) kw0[t][7] &= (uint16_t)~OP1_TAPE_WIDTH;
        kw = (const volatile uint16_t (*)[8])kw0;
    }
    const op1_tape_blk b = { tr, g, kw, kn_tape_mod_fresh ? kn_tape_mod : 0, m,
                             (uint8_t)(usb_tracks_live || fr_tracks_needed()), (uint8_t)stefan, tr_r, &st };
    const uint32_t t0 = op1_cycles();
    const uint8_t busy = fn(&b);
    const uint32_t d = op1_cycles() - t0;
    kn_tape_busy = (uint8_t)(busy & m);
    kn_tape_calls++; kn_tape_cyc += d;
    if (d > kn_tape_cy_max) kn_tape_cy_max = d;
#ifndef OP1_HOST
    sm_cy[SMC_FX] += d;                                     /* the resource monitor's FX class, as the bus insert */
#endif
    kn_tape_wide |= (uint8_t)(st & m);
    return (uint8_t)(st & m);
}

/* decided once per block, after the tape mix (fxroute.c fr_snap), for the next one: the mix hooks and the resampler of
 * one block see the same choice */
kn_audio_text void tp_decide(void)
{
    extern int fr_tracks_needed(void);                      /* FX2 aux with a send up and master FX on, or a sidechain (screens/fxroute.c) */
    const uint32_t t0 = tp_t0;
    if (t0) {
        uint32_t c;
#ifdef __bfin__
        __asm__ volatile ("%0 = CYCLES;" : "=d"(c));
#else
        c = t0;
#endif
        tp_cyc += c - t0; tp_nblk++; tp_t0 = 0;
    }
    const uint8_t want = (uint8_t)(usb_tracks_live || fr_tracks_needed()), m = tp_mode;
#ifndef OP1_HOST
    extern volatile uint8_t tm_live;                        /* STEFAN skips R246's gather (tape/tm_l1.S): no takeover */
    const uint8_t own = (uint8_t)(want && !tm_live);
#else
    const uint8_t own = want;
#endif
    if (kn_tape_dirty) { kn_tape_dirty = 0; kn_tape_want = kn_tape_wanted(); }
    const uint8_t mf = kn_tape_mod_fresh;
    if (mf) kn_tape_mod_fresh = (uint8_t)(mf - 1);
    const uint8_t sm = kn_tape_fn ? (uint8_t)(kn_tape_want | kn_tape_busy | (mf ? kn_tape_fol : 0)) : 0;
    kn_tape_mask = sm;                                      /* the tape strips' tracks next block (takeover or STEFAN) */
#ifndef OP1_HOST
    const uint8_t lk = (uint8_t)(kn_pair_link & 3);         /* linked pairs: only kennel's mix can play them */
    const uint8_t strip = (uint8_t)((sm || lk) && !tm_live);  /* STEFAN live: tape/tm.c runs the insert on its heads */
#else
    const uint8_t lk = (uint8_t)(kn_pair_link & 3);
    const uint8_t strip = (uint8_t)(sm || lk);
#endif
    tp_link = lk;
    tp_on = (uint8_t)((own && (m == 1 || m == 2)) || strip);
    tp_fast = (uint8_t)(strip || m == 2);
    tp_check = (uint8_t)(own && m == 3 && !strip);
    tp_par = (uint8_t)(own && m == 0 && !strip);             /* STEFAN live: its tm_block writes the track outs (tape/tm.c) */
    if (strip) kn_tape_sblk++;
    tr_rec[0] = 0;                                          /* the hooks log every block: start the next one empty */
}

static void tr_gather_rs(int32_t pos, int32_t inc, const int16_t *gain_inc);
/* the track pass beside R246's mix (tp_mode 0; hook.S _l1_rs_probe with tp_par) */
void tr_resample(int32_t pos, int32_t inc, const int16_t *gain_inc)
{
    extern int fr_tracks_needed(void);
    if (!usb_tracks_live && !fr_tracks_needed()) { tr_rec[0] = 0; return; }   /* no track work */
    tr_gather_rs(pos, inc, gain_inc);
}

/* the 64 outputs read idx .. idx + 15 with idx = (pos + n inc) >> 6, n = 1 .. 64 (monotonic): all inside the source,
 * else that pair is silent (R246's own read is the same span; never seen out of range). The reads end before hi (+
 * the kernel's look-ahead word): a track with records is cleared and gathered only up to there (kennel, 2026-11-13:
 * clearing all 600 samples of each track every block was most of the cost). Beyond hi it may hold an older block's
 * samples, never read; a track without records is cleared in full once (tr_clean). */
#define TR_SPAN(pos, inc) \
    const int32_t i0 = ((pos) + (inc)) >> 6, i1 = ((pos) + 64 * (inc)) >> 6; \
    const int ok = i0 >= 0 && i1 >= 0 && i0 + 16 <= TR_SRC && i1 + 16 <= TR_SRC; \
    int32_t hi = (i0 > i1 ? i0 : i1) + 17; \
    if (hi > TR_SRC || hi < 0) hi = TR_SRC;
/* a record's offset in the mixed buffers (0x01B5F434 / 0x01B5EF84, either one), or -1 */
static inline int32_t tr_off(uintptr_t dst)
{
    return dst >= SRC_L && dst < SRC_L + 2 * TR_SRC ? (int32_t)(dst - SRC_L) / 2
         : dst >= SRC_R && dst < SRC_R + 2 * TR_SRC ? (int32_t)(dst - SRC_R) / 2 : -1;
}
/* after the gather: the pairs resampled (tr_out), silent halves cleared once, peaks */
static inline __attribute__((always_inline)) void tr_finish(int32_t pos, int32_t inc, const int16_t *gain_inc, uint8_t got, int ok)
{
    tr_rec[0] = 0;
    extern volatile uint8_t sc_blk, tr_at;                 /* screens/fxroute.c op1_sc_source: track outs fresh */
    tr_at = (uint8_t)(sc_blk + 1);                         /* for the block fr_snap counts next */
    for (int pr = 0; pr < 2; pr++) {
        const int a = 2 * pr, b = a + 1, ga = got >> a & 1, gb = got >> b & 1;
        for (int t = a; t <= b; t++)                       /* a half without records: silent (cleared once) */
            if (!(got >> t & 1) && !(tr_clean >> t & 1)) { int16_t *d = TR_SRC16(t); for (int i = 0; i < TR_SRC; i++) d[2 * i] = 0; tr_clean |= (uint8_t)(1 << t); }
        if ((ga | gb) && ok) {
            const tr_rs_job j = { tr_pair[pr], COEF, tr_out[a], tr_out[b], pos, inc, GAIN0, (int16_t)(gain_inc ? *gain_inc : 0) };
            tr_rs_pair(&j);
        } else for (int n = 0; n < 64; n++) tr_out[a][n] = tr_out[b][n] = 0;
    }
    for (int t = 0; t < TR_N; t++) {
        const int16_t *o = tr_out[t];
        int peak = 0;
        for (int j = 0; j < 64; j++) { const int v = o[j] < 0 ? -o[j] : o[j]; if (v > peak) peak = v; }
        tr_peak[t] = (int16_t)(peak > tr_peak[t] ? peak : tr_peak[t] - (tr_peak[t] >> 6));
    }
}

static void tr_gather_rs(int32_t pos, int32_t inc, const int16_t *gain_inc)
{
    int n = tr_rec[0] > 16 ? 16 : tr_rec[0];
    uint8_t got = 0;
    TR_SPAN(pos, inc)
    for (int r = 0; r < n; r++) {                          /* gather: same offsets as the mixed buffers */
        const volatile tr_word *e = &tr_rec[1 + 4 * r];
        const int16_t *src = (const int16_t *)(uintptr_t)(e[0] & ~(tr_word)1);   /* bit 0: loop 2 (the takeover) */
        int t = e[2], cnt = e[3];
        int32_t off = tr_off((uintptr_t)e[1]);
        if (t < 0 || t >= TR_N || off < 0 || cnt <= 0) continue;
        if (off + cnt > TR_SRC) cnt = TR_SRC - off;
        if (off >= hi) continue;
        if (off + cnt > hi) cnt = hi - off;
        int16_t *d = TR_SRC16(t);
        if (!(got >> t & 1)) { for (int i = 0; i < hi; i++) d[2 * i] = 0; got |= (uint8_t)(1 << t); tr_clean &= (uint8_t)~(1 << t); }
        for (int i = 0; i < cnt; i++) {                    /* add: at the loop wrap the mixer makes 2 passes into */
            int32_t v = d[2 * (off + i)] + src[i];            /* the same region (end + start of the loop), like L += */
            d[2 * (off + i)] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    tr_finish(pos, inc, gain_inc, got, ok);
}

/* ---- the takeover (tp_on): hook.S _tp_probe calls tp_resample in place of R246's resampler body ----
 * tp_gather: one pass over each logged record. The track's samples go into its track-out source (as tr_gather_rs:
 * up to hi); on the exact path the same samples replay R246's skipped mix loop into R246's own gather buffers
 * (zero-filled by R246 per span; the whole record, in log order): per sample buf = sat16(buf + rmul(g, s)) in both
 * buffers, gains as the loops pair them: loop 1 the logged destination g[t] and the other buffer g[4 + t], loop 2 (src
 * bit 0) the other way round. Then R246's resampler arithmetic (tr_rs_pair) on the two buffers: 0x01B5F434 -> tape R
 * 0xFF800DB4 as the low half, 0x01B5EF84 -> tape L as the high half, on an interleaved copy of the span it reads.
 * Fast path: L / R = the sum over the tracks of the track out x its gain, rounded as R246's gather (R.H = g * s),
 * saturating adds in track order. On bfin the inner loops are screens/tr_rs.S (tp_gx_s, tp_gt_s, tp_pack_s,
 * tp_mix_s); the C below is their reference (host builds, -DTR_RS_C_REF; harness/tp_mix_check.py on bcore). */
#ifdef OP1_HOST
int16_t tp_host_out[2][64];
int16_t tp_host_ga[TR_SRC + 1], tp_host_gb[TR_SRC + 1];
#define TP_L  tp_host_out[0]
#define TP_R  tp_host_out[1]
#define GB_A  tp_host_ga                                    /* 0x01B5EF84's role: -> tape L */
#define GB_B  tp_host_gb                                    /* 0x01B5F434's role: -> tape R */
#else
#define TP_L  ((volatile int16_t *)0xFF800D34)
#define TP_R  ((volatile int16_t *)0xFF800DB4)
#define GB_A  ((int16_t *)SRC_R)
#define GB_B  ((int16_t *)SRC_L)
#endif
static uint32_t tp_lr[TR_SRC + 1] __attribute__((aligned(4))) kn_farbss;

#if defined(__bfin__) && !defined(TR_RS_C_REF)
#define TP_ASM 1                                            /* screens/tr_rs.S: the loops below, bit for bit */
void tp_gx_s(const int16_t *src, int16_t *trk, int32_t nt, int16_t *a, int16_t *b, int32_t n, uint32_t g);
void tp_gt_s(const int16_t *src, int16_t *trk, int32_t n);
void tp_pack_s(uint32_t *dst, const int16_t *lo, const int16_t *hi, int32_t n);
void tp_mix_s(volatile int16_t *l, volatile int16_t *r, const volatile int16_t *g, const int16_t *tr);
#else
static void tp_gx_s(const int16_t *src, int16_t *trk, int32_t nt, int16_t *a, int16_t *b, int32_t n, uint32_t g)
{
    const int16_t ga = (int16_t)g, gb = (int16_t)(g >> 16);
    for (int32_t i = 0; i < n; i++) {
        if (i < nt) trk[2 * i] = sat16(trk[2 * i] + src[i]);
        a[i] = sat16(a[i] + rmul(ga, src[i]));
        b[i] = sat16(b[i] + rmul(gb, src[i]));
    }
}
static void tp_gt_s(const int16_t *src, int16_t *trk, int32_t n)
{
    for (int32_t i = 0; i < n; i++) trk[2 * i] = sat16(trk[2 * i] + src[i]);
}
static void tp_mix_s(volatile int16_t *l, volatile int16_t *r, const volatile int16_t *g, const int16_t *tr)
{
    int16_t gl[TR_N], gr[TR_N];
    for (int t = 0; t < TR_N; t++) { gl[t] = g[t]; gr[t] = g[4 + t]; }
    for (int n = 0; n < 64; n++) {
        int32_t a = 0, b = 0;
        for (int t = 0; t < TR_N; t++) {
            const int16_t x = tr[64 * t + n];
            a = sat16(a + rmul(gl[t], x));
            b = sat16(b + rmul(gr[t], x));
        }
        l[n] = (int16_t)a; r[n] = (int16_t)b;
    }
}
#endif

/* the takeover's gather: ba / bb = R246's buffers (or the check's shadows), 0 on the fast path */
static uint8_t tp_ncp;                                      /* this block's records (the check's coverage) */
static uint8_t tp_xf;                                       /* a loop-1 record among them */
static void tp_gather(int32_t pos, int32_t inc, const int16_t *gain_inc, int16_t *ba, int16_t *bb)
{
    const int n = tr_rec[0] > 16 ? 16 : tr_rec[0];
    TR_SPAN(pos, inc)
    uint8_t got = 0, xf = 0;
    int nv = 0;
    struct { const int16_t *src; int32_t off, cnt; uint8_t t, flip; } v[16];
    for (int r = 0; r < n; r++) {                          /* the valid records, and which tracks have any */
        const volatile tr_word *e = &tr_rec[1 + 4 * r];
        const int t = e[2]; int cnt = e[3];
        const int32_t off = tr_off((uintptr_t)e[1]);
        if (t < 0 || t >= TR_N || off < 0 || cnt <= 0) continue;
        if (off + cnt > TR_SRC) cnt = TR_SRC - off;
        const int rev = (int)(e[0] & 1), in_b = (uintptr_t)e[1] < SRC_L + 2 * TR_SRC && (uintptr_t)e[1] >= SRC_L;
        v[nv].src = (const int16_t *)(uintptr_t)(e[0] & ~(tr_word)1); v[nv].off = off; v[nv].cnt = cnt;
        v[nv].t = (uint8_t)t; v[nv].flip = (uint8_t)(rev ^ in_b); nv++;
        got |= (uint8_t)(1 << t); xf |= (uint8_t)!rev;
    }
    for (int pr = 0; pr < 2; pr++)                          /* both halves of a pair with records, up to hi (a */
        if (got >> (2 * pr) & 3)                            /* half without records stays zero there) */
            for (int i = 0; i < hi; i++) tr_pair[pr][i] = 0;
    tr_clean &= (uint8_t)~got;
    for (int r = 0; r < nv; r++) {
        const int t = v[r].t; const int32_t off = v[r].off, cnt = v[r].cnt;
        const int32_t nt = off >= hi ? 0 : off + cnt > hi ? hi - off : cnt;
        int16_t *trk = TR_SRC16(t) + 2 * off;
        if (ba) {                                           /* ba's gain: g[t], or g[4 + t] when exactly one of
                                                             * (loop 2, logged in 0x01B5F434's buffer) holds */
            const uint16_t g0 = (uint16_t)tm_g[t], g1 = (uint16_t)tm_g[4 + t];
            tp_gx_s(v[r].src, trk, nt, ba + off, bb + off, cnt, v[r].flip ? g1 | (uint32_t)g0 << 16 : g0 | (uint32_t)g1 << 16);
        } else tp_gt_s(v[r].src, trk, nt);
    }
    tp_ncp = (uint8_t)nv; tp_xf = xf;
    tr_finish(pos, inc, gain_inc, got, ok);
}
static void tp_rs_lr(const int16_t *ba, const int16_t *bb, volatile int16_t *out_l, volatile int16_t *out_r,
                     int32_t pos, int32_t inc, const int16_t *gain_inc)
{
    int32_t i0 = (pos + inc) >> 6, i1 = (pos + 64 * inc) >> 6;
    if (i1 < i0) { const int32_t x = i0; i0 = i1; i1 = x; }
    if (i0 < 0) i0 = 0;
    if (i1 + 16 > TR_SRC) i1 = TR_SRC - 16;
    const int32_t end = i1 + 16 < TR_SRC ? i1 + 16 : TR_SRC;   /* the reads and the kernel's look-ahead word */
#ifdef TP_ASM
    tp_pack_s(&tp_lr[i0], &bb[i0], &ba[i0], end - i0 + 1);
#else
    for (int32_t i = i0; i <= end; i++) tp_lr[i] = (uint16_t)bb[i] | (uint32_t)(uint16_t)ba[i] << 16;
#endif
    const tr_rs_job j = { tp_lr, COEF, (int16_t *)out_r, (int16_t *)out_l, pos, inc, GAIN0, (int16_t)(gain_inc ? *gain_inc : 0) };
    tr_rs_pair(&j);
}
/* the fast path's sum: every track mono (st 0) as before; with stereo tracks (op1_bus.h) one pass per side, the same
 * kernel: L from the track outs, R from tr_r, where a mono track's samples are copied first.
 * Linked pairs (lk, kn_pairs.h): the same sum with the pairs' gains (kn_pair_gains). A track of a pair that the insert
 * made stereo is first folded to mono, (L + R) / 2: the pair is already the stereo image (for the strip's WIDTH,
 * L + R = 2x, so the fold is the dry track) */
static int16_t tp_side[64];                                 /* the side a pass computes and drops */
static void tp_mix(volatile int16_t *L, volatile int16_t *R, uint8_t st, uint8_t lk)
{
    const volatile int16_t *g = tm_g;
    int16_t pg[8];
    if (lk) {
        const uint8_t fold = (uint8_t)(st & kn_pair_tracks(lk));
        for (int t = 0; t < TR_N; t++)
            if (fold >> t & 1) for (int n = 0; n < 64; n++) tr_out[t][n] = (int16_t)((tr_out[t][n] + tr_r[t][n]) >> 1);
        st = (uint8_t)(st & ~fold);
        kn_pair_gains(pg, tm_g, lk);
        g = pg;
    }
    if (!st) { tp_mix_s(L, R, g, tr_out[0]); return; }
    for (int t = 0; t < TR_N; t++)
        if (!(st >> t & 1)) for (int n = 0; n < 64; n++) tr_r[t][n] = tr_out[t][n];
    tp_mix_s(L, tp_side, g, tr_out[0]);
    tp_mix_s(tp_side, R, g, tr_r[0]);
}
/* The fast path's insertion point for per-track processing (the tape strips, kn_tape_run): the four track outs (pre
 * fader, 64 samples each, at 44.1 kHz after R246's resampler) after the gather and before the gains and the sum,
 * changed in place (the USB track outs, read later in the block, then carry the processed tracks). */
int32_t tp_resample(int32_t pos, int32_t inc, const int16_t *gain_inc)   /* -> pos + 64 inc, as R246's */
{
    if (tp_fast) {
        tp_gather(pos, inc, gain_inc, 0, 0);
        tp_mix(TP_L, TP_R, kn_tape_run(tr_out, tm_g, 0), tp_link);
    } else {
        tp_gather(pos, inc, gain_inc, GB_A, GB_B);
        tp_rs_lr(GB_A, GB_B, TP_L, TP_R, pos, inc, gain_inc);
    }
    return pos + 64 * inc;
}

/* tp_mode 3 (check): R246's mix and resampler play; tp_check_pre (before its resampler, hook.S _tp_probe_check)
 * runs the exact path's gather on copies of R246's gather buffers with the logged spans cleared (must give R246's
 * buffers) and resamples them into a shadow; tp_check_post (R246's resampler return, hook.S _tp_ret) compares the
 * shadow with R246's tape L / R. Counters: blocks, blocks while the tape moves, blocks with a different gather buffer /
 * output, the largest output difference; what the blocks covered (reverse, varispeed, loop, crossfade pass, wrap). */
volatile uint32_t tp_ret_to;                                /* R246's resampler return (hook.S) */
volatile uint32_t tp_ck_blocks, tp_ck_run, tp_ck_bufdiff, tp_ck_diff, tp_ck_cov[5], tp_ck_live; volatile int32_t tp_ck_max;
static int16_t tp_sh[2][64] kn_farbss, tp_ga[TR_SRC + 1] kn_farbss, tp_gb[TR_SRC + 1] kn_farbss;
static int32_t tp_ck_inc;
void tp_check_pre(int32_t pos, int32_t inc, const int16_t *gain_inc)
{
    for (int i = 0; i <= TR_SRC; i++) { tp_ga[i] = GB_A[i]; tp_gb[i] = GB_B[i]; }
    const int n = tr_rec[0] > 16 ? 16 : tr_rec[0];
    for (int r = 0; r < n; r++) {                          /* the logged spans cleared, as R246 clears them */
        const volatile tr_word *e = &tr_rec[1 + 4 * r];
        const int32_t off = tr_off((uintptr_t)e[1]); int cnt = e[3];
        if (e[2] < 0 || e[2] >= TR_N || off < 0 || cnt <= 0) continue;
        if (off + cnt > TR_SRC) cnt = TR_SRC - off;
        for (int i = 0; i < cnt; i++) { tp_ga[off + i] = 0; tp_gb[off + i] = 0; }
    }
    tp_gather(pos, inc, gain_inc, tp_ga, tp_gb);
    int bad = 0;
    for (int i = 0; i < TR_SRC; i++) bad |= tp_ga[i] != GB_A[i] || tp_gb[i] != GB_B[i];
    if (bad) tp_ck_bufdiff++;
    tp_rs_lr(tp_ga, tp_gb, tp_sh[0], tp_sh[1], pos, inc, gain_inc);
    tp_ck_inc = inc;
}
void tp_check_post(void)
{
    int32_t mx = 0;
    for (int n = 0; n < 64; n++) {
        int32_t a = TP_L[n] - tp_sh[0][n], b = TP_R[n] - tp_sh[1][n];
        if (a < 0) a = -a;
        if (b < 0) b = -b;
        if (a > mx) mx = a;
        if (b > mx) mx = b;
    }
    tp_ck_blocks++;
    if (tp_ck_inc) tp_ck_run++;
    {                                                       /* blocks with passes and sound: the ones that prove something */
        int nz = 0; for (int n = 0; n < 64; n++) nz |= TP_L[n] | TP_R[n];
        if (tp_ncp && nz) tp_ck_live++;
    }
    if (mx) tp_ck_diff++;
    if (mx > tp_ck_max) tp_ck_max = mx;
    if (tp_ck_inc < 0) tp_ck_cov[0]++;                      /* reverse */
    if (tp_ck_inc > 0 && tp_ck_inc != 64) tp_ck_cov[1]++;   /* varispeed */
#ifndef OP1_HOST
    if (*(volatile uint8_t *)0xFF8029C5) tp_ck_cov[2]++;    /* loop on */
#endif
    if (tp_xf) tp_ck_cov[3]++;                              /* a loop-1 (crossfade) pass */
    if (tp_ncp > 4) tp_ck_cov[4]++;                         /* more passes than tracks (wrap / two spans) */
}

/* ---- USB: 6 channels to the host (main L / R + tracks 1..4), docs/21. Step a: tracks sent as silence. ---- */
#ifndef OP1_HOST
#define USB_DESC_INIT   ((int (*)(void))0x01A6A2F0)                 /* usb_audio::desc_init */
#define USB_ISO_IN      ((int (*)(void *, const void *, int))0x01A6A474)   /* smxUSBD iso IN queue (dev, buf, bytes) */
#define USB_CH          6
#define USB_MAXPKT      (46 * USB_CH * 3)                            /* 828 bytes, <= 1023 (full-speed iso) */
#define T_VOL           ((volatile int16_t *)0xFF801928)              /* mixer, per track: volume */
#define T_LEV           ((volatile int16_t *)0xFF8018B4)              /* level */
#define T_MUTE          ((volatile int16_t *)0xFF8018C4)              /* mute fade (Core::update_mutes) */
static uint8_t usb6_pkt[USB_MAXPKT + 4] __attribute__((aligned(4)));

/* CALL @0x01A6ED96: after the stock template fill, widen the to-host stream */
extern int usbout_load(void);                                       /* screens/settings_store.c: saved setting */
int usb6_desc_init(void)
{
    int r = USB_DESC_INIT();
    usb_tracks_live = (uint8_t)usbout_load();
    uint8_t *ac  = *(uint8_t **)(*(uintptr_t *)0x018FF308 + 0x0C);  /* AudioControl templates (0x018C1C68) */
    uint8_t *fmt = *(uint8_t **)(*(uintptr_t *)0x018FF318 + 0x24);  /* to-host AS templates (0x018C1A38) */
    ac[0xB1]  = USB_CH;                                              /* IT 11 bNrChannels (wChannelConfig stays L R) */
    fmt[0x3D] = USB_CH;                                              /* FORMAT_TYPE I bNrChannels */
    *(volatile uint16_t *)0x018FF1CA = USB_MAXPKT;                   /* EP 0x86 wMaxPacketSize */
    return r;
}

/* Track ring, parallel to the stock to-host ring 0x01AAEB60 (512 frames, write index 0x018B5FE4, read index
 * 0x018B5FE8): written right after the stock push (same index), read by the packet builder at the same frames. */
#define RING_WR (*(volatile uint32_t *)0x018B5FE4)
#define RING_RD (*(volatile uint32_t *)0x018B5FE8)
static int16_t usb6_ring[512][TR_N];
kn_audio_text static void ring_put(uint32_t wr0, int silent)
{
    uint32_t wr1 = RING_WR;
    if (wr1 == wr0) return;                                         /* USB audio not active: nothing pushed */
    if (!usb_tracks_live) silent = 1;
    int32_t g[TR_N];                                                /* post fader (usb_tracks_live 2, op1r-src 06c0a89): the
                                                                     * track's mixer volume x level x mute fade, as
                                                                     * Core_mix_master (and the FX2 aux sends, fxroute.c); pan
                                                                     * left out (mono channels); Q15, 32768 = pre */
    for (int t = 0; t < TR_N; t++)
        g[t] = usb_tracks_live == 2 ? (((T_VOL[t] * T_LEV[t]) >> 15) * T_MUTE[t]) >> 15 : 32768;
    for (int f = 0; f < 64; f++) {
        int16_t *d = usb6_ring[(wr0 + f) & 0x1FF];
        for (int t = 0; t < TR_N; t++) d[t] = silent ? 0 : (int16_t)((tr_out[t][f] * g[t]) >> 15);
    }
}
/* L1 audio callback: CALL (P1) to usb_audio::push_lr (0xFFA049FC) / push_interleaved (0xFFA0487C, output muted) */
kn_audio_text void usb6_push_lr(void *l, void *r)
{
    uint32_t wr0 = RING_WR;
    ((void (*)(void *, void *))0x019E1B3C)(l, r);
    KD_T0(t0);
    ring_put(wr0, 0);
    KD_LEAF(KD_SRC_KN, t0);
}
kn_audio_text void usb6_push_interleaved(void *buf)
{
    uint32_t wr0 = RING_WR;
    ((void (*)(void *))0x019E1A88)(buf);
    KD_T0(t0);
    ring_put(wr0, 1);
    KD_LEAF(KD_SRC_KN, t0);
}

/* the three iso IN calls in usb_class_event_cb: 0x019E151C first packet and 0x019E1812 start-up (both silent: the
 * stock code zero-fills the buffer right before), 0x019E161C data (hardware: first build had 161C / 1812 swapped). Stock packet = frames x 6 bytes (L R, 24 bit) -> frames x 18 bytes (L R + 4 tracks). The stock
 * loop has just read `frames` frames up to the read index (an underrun repeats the last one; a resync jump is rare). */
static int iso_build(void *dev, const uint8_t *buf, int bytes, int silent)
{
    int frames = bytes / 6;
    if (frames > 46) frames = 46;
    uint32_t rd = RING_RD - (uint32_t)frames;
    uint8_t *o = usb6_pkt;
    for (int f = 0; f < frames; f++, buf += 6) {
        for (int i = 0; i < 6; i++) *o++ = buf[i];
        const int16_t *s = usb6_ring[(rd + (uint32_t)f) & 0x1FF];
        for (int t = 0; t < TR_N; t++) {                              /* 24-bit little endian, int16 << 8 */
            int16_t v = silent ? 0 : s[t];
            *o++ = 0; *o++ = (uint8_t)v; *o++ = (uint8_t)((uint16_t)v >> 8);
        }
    }
    return USB_ISO_IN(dev, usb6_pkt, frames * USB_CH * 3);
}
int usb6_iso_in(void *dev, const uint8_t *buf, int bytes) { return iso_build(dev, buf, bytes, 0); }
int usb6_iso_in_silent(void *dev, const uint8_t *buf, int bytes) { return iso_build(dev, buf, bytes, 1); }
#endif
