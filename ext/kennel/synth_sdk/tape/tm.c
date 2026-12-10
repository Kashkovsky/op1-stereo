/* STEFAN, the free tape machine (op1r-src tape/tm.c by xoza, pcppcp/op1r-src e844ccf..cb1de26, 2a3c807, 1ec8b53, and
 * tencur's dd24caf / PR #55; origin/main 3ec1f3e; GPL-3.0-or-later with the OP-1 firmware permission, PROVENANCE.md).
 * The four tracks play with their own speed, loop, direction, mute and stop. R246's tape keeps running (transport,
 * position, loop markers, UI); while STEFAN is live, tm_block (audio ISR, from fxroute.c fr_snap right after the tape
 * mix) overwrites R246's tape output L / R 0xFF800D34 / DB4 with its own mix, and R246's 4-track gather is skipped
 * (tape/tm_l1.S tm_l1_tpskip at 0xFFA06E04).
 * Data: its own single-track chunk cache (tm_nslots x 64 KB from heap 0, attached by tape/tm_on.c only while STEFAN is
 * on), filled by tm_service (main loop, kn_tape.c ci_service): a chunk R246's clip cache holds is copied from there
 * (fresh recordings), else read from tape_c.raw (R246's layout: track t, chunk c at TRACK_BASE[t] + c * 0x10000).
 * Heads: Q32.32 samples. Each track has its own loop (in / out in samples, on / off); without it the head runs free from
 * the transport position. Each block every head moves by the transport speed x the track's speed; a locate or a
 * (re)start resyncs them to the transport.
 * Mix: 4-point Hermite interpolation, R246's per-block track gains (tm_g: screens/usbtrack.c, filled by tm_l1_tpskip),
 * saturating sums, start / stop fades, a loop crossfade.
 *
 * Kennel's changes to op1r's file (step B of the port, 2026-11-13):
 * - Off costs nothing: nothing here runs while tm_on and tm_live are 0 (fr_snap and ci_service test the two bytes);
 *   the cache is not ours until tm_on.c attaches it (32 slots = 2 MiB, or 16 = 1 MiB).
 * - tm_live is latched: tm_l1_tpskip (start of the block's tape mix) and tm_block (its end) see the same value, and
 *   tm_block sets the next block's. While R246 records, STEFAN records (tm_rec_enable, on since step D: REC writes at
 *   the active head, its speed, direction and own loop; kennel/kn_tape.c holds its nodes' saves by op1r's rule). With
 *   tm_rec_enable 0 (a test poke) it is not live while R246 records, so R246 gathers and records as stock.
 * - tm_fast runs in SDRAM; only tm_hloop (tape/tm_l1.S) runs in L1, called through tm_hloop_l1 (set by tm_on.c).
 * - The selected track follows R246's until a STEFAN screen takes it (tm_sel_own; step C).
 * - Statics in .farbss (off the hot lines); tm_g is usbtrack.c's; while live, the track outs and meters come from tm_v
 *   (tm_outs, step D).
 * - Step D: tm_mask_cache runs from kennel/kn_tape.c kn_tape_read (R246's chunk load), and a changed clip list reloads
 *   R246's clean nodes too (tm_service).
 * - tm_tape_switch: a tape switch drops the cache and resets the heads and tracks (kn_tapes.c do_switch). */
#include <stdint.h>
#include "../kn_mem.h"
#include "tm.h"
#include "../kennel/kn_pairs.h"                                  /* linked track pairs: their gains */
#include "../kennel/kn_side.h"                                   /* a stereo slot FX: a pair take's two sides */

#define CHUNK      0x8000                                        /* samples */

volatile tm_track tm_tr[4] = { { 0x10000, 0, 0, 0, 0, 0, 0 }, { 0x10000, 0, 0, 0, 0, 0, 0 },
                               { 0x10000, 0, 0, 0, 0, 0, 0 }, { 0x10000, 0, 0, 0, 0, 0, 0 } };
volatile uint8_t tm_on;                                          /* STEFAN selected (tm_on.c) */
volatile uint8_t tm_rec_enable = 1;                              /* STEFAN records at its active head (step D: on); 0, a test
                                                                  * poke: R246 records as stock at its transport */
volatile uint8_t tm_sel_own;                                     /* a STEFAN screen owns the active track (step C) */

#ifdef OP1_HOST
extern uint8_t host_tm_xport[0x80]; extern int32_t host_tm_loop[2]; extern uint8_t host_tm_loopon;
extern int16_t host_tm_out[2][64];
extern int host_tm_read(int t, int chunk, int16_t *dst);         /* fills 64 KB, returns 1 */
#define X          host_tm_xport
#define LOOP_S     host_tm_loop[0]
#define LOOP_E     host_tm_loop[1]
#define LOOP_ON    host_tm_loopon
#define OUT_L      host_tm_out[0]
#define OUT_R      host_tm_out[1]
static int16_t host_bus[64];
#define BUS        host_bus
volatile int16_t tm_g[8];                                        /* (device: screens/usbtrack.c) */
#ifndef SEL_TRACK
static int32_t host_sel_track;
#define SEL_TRACK  host_sel_track
#endif
#else
#define X          ((volatile uint8_t *)0xFF802960)              /* R246's transport (docs/firmware/tape.md) */
#define LOOP_S     (*(volatile int32_t *)0x01B4EF34)
#define LOOP_E     (*(volatile int32_t *)0x01B4EF38)
#define LOOP_ON    (*(volatile uint8_t *)0xFF8029C5)             /* loop on (0x018C17F4 is not it) */
#define OUT_L      ((volatile int16_t *)0xFF800D34)
#define OUT_R      ((volatile int16_t *)0xFF800DB4)
#define BUS        ((const volatile int16_t *)0xFF800BB4)        /* the instrument bus R246 records */
#define Y_LSEEK    ((int (*)(int, int, int))0x01A9A0E4)
#define Y_READ     ((int (*)(int, void *, unsigned))0x01A99C90)
#define TAPE_FD    (*(volatile int *)0x01B4EF44)
#define TRACK_BASE ((volatile int *)0x018C1810)
#define CLIP_IDX   (*(uint8_t **volatile *)0x01B4EF48)           /* chunk -> R246 clip entry */
#define SEL_TRACK  (*(volatile int32_t *)0xFF802964)
#define DISK_ACTIVE (*(volatile uint8_t *)0xFF906EF9)            /* disk mode: the tape file is closed */
extern volatile int16_t tm_g[8];                                 /* screens/usbtrack.c, filled by tm_l1_tpskip */
#endif
#define MODE       (*(volatile int32_t *)(X + 0x00))             /* 0 stop, 1 rec, 2 play, 3 wind */
#define TSPEED     (*(volatile int32_t *)(X + 0x08))             /* 1x = 0x08000000; winding 0x40000000 = 8x */
#define TPOS       (*(volatile int32_t *)(X + 0x14))             /* samples << 6 */
/* this block's gains: tm_g, with linked pairs' gains (kn_pairs.h kn_pair_gains; tm_block_body sets them per block).
 * A pair follows its odd track's STEFAN mute too: the odd track muted, the even track's R gain is 0 */
static int16_t tm_pg[8] kn_farbss;
#define GAIN_L(t)  (tm_pg[t])
#define GAIN_R(t)  (tm_pg[4 + (t)])

typedef struct { int16_t *data; volatile int16_t t, chunk; volatile uint8_t state; volatile uint8_t gen; volatile uint8_t refresh; uint32_t used; } tm_slot;
static tm_slot slot[TM_SLOTS_MAX] kn_farbss;                     /* state 0 free, 1 wanted, 2 loaded; refresh: loaded, reread
                                                                  * wanted (keeps playing the old data meanwhile: no gap) */
static int tm_nslots;                                            /* 32 or 16 while attached, else 0 */
static void tm_refresh_all(void)                                 /* reread every held chunk (recording, clip edits) */
{
    for (int i = 0; i < tm_nslots; i++) if (slot[i].t >= 0) { slot[i].refresh = 1; slot[i].gen++; }
}
static int8_t map[4][TM_CHUNKS] kn_farbss;                       /* chunk -> slot + 1 (0 none) */
/* main loop: track t's samples [a, b) changed in the tape file (kennel/kn_tape.c op1_tape_restore: undo / redo, merge,
 * paste, bounce). The slots holding those chunks reread (the old data plays until then, as tm_refresh_all) */
void tm_range_changed(int t, int32_t a, int32_t b)
{
    if (t < 0 || t > 3 || b <= a || a < 0) return;
    const int c0 = a / CHUNK, c1 = (b - 1) / CHUNK;
    for (int i = 0; i < tm_nslots; i++)
        if (slot[i].t == t && slot[i].chunk >= c0 && slot[i].chunk <= c1) { slot[i].refresh = 1; slot[i].gen++; }
}
static int64_t head[4] kn_farbss;
static uint32_t blk;
static uint8_t rec_seen;
volatile int8_t tm_scrub;                                        /* -1 / +1: < / > held on STEFAN's screen */
volatile uint8_t tm_scrub_track;                                 /* the active track: only it scrubs (and sounds) */
volatile uint8_t tm_hold_heads;                                  /* heads restored at boot: no resync yet */
volatile uint8_t tm_live;                                        /* this block: STEFAN plays, R246's gather skipped (latched) */
volatile uint8_t tm_sel;                                         /* the active track: what STEFAN records */
static int32_t scrub_v;                                          /* current scrub speed, Q16 (ramps to +-8x) */
int tm_scrubbing(void) { return scrub_v != 0; }
volatile uint32_t tm_miss, tm_loads;

void tm_hloop_c(const int16_t *d, int32_t r, int32_t st, uint32_t gains, int32_t shift, int32_t *accL, int32_t *accR, int16_t *out)
{                                                                /* the C of tm_l1.S tm_hloop (host, and the bcore check) */
    const int32_t gl = (int16_t)gains, gr = (int16_t)(gains >> 16);
    for (int i = 0; i < 64; i++) {
        const int32_t n = r >> 16, f = (r >> 4) & 0xFFF;
        const int32_t sm = d[n - 1], s0 = d[n], s1 = d[n + 1], s2 = d[n + 2];
        const int32_t c1 = (s1 - sm) >> 1, c2 = sm - (5 * s0 >> 1) + 2 * s1 - (s2 >> 1), c3 = ((s2 - sm) >> 1) + (3 * (s0 - s1) >> 1);
        int32_t v = (((((c3 * f >> 12) + c2) * f >> 12) + c1) * f >> 12) + s0;
        v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        accL[i] += v * gl >> shift; accR[i] += v * gr >> shift; out[i] = (int16_t)v;
        r += st;
    }
}
tm_hloop_fn tm_hloop_l1 = tm_hloop_c;                            /* device: the L1 copy (tm_on.c), while installed */

int tm_attach(int16_t *mem, int nslots)                          /* tm_on.c: the cache (nslots x 64 KB), before tm_on */
{
    if (!mem || nslots < 1 || nslots > TM_SLOTS_MAX) return 0;
    for (int i = 0; i < TM_SLOTS_MAX; i++) { slot[i].data = i < nslots ? mem + i * CHUNK : 0; slot[i].t = -1; slot[i].state = 0; slot[i].refresh = 0; slot[i].used = 0; }
    for (int t = 0; t < 4; t++) for (int c = 0; c < TM_CHUNKS; c++) map[t][c] = 0;
    tm_nslots = nslots;
    return 1;
}
int16_t *tm_detach(void)                                         /* tm_on.c, with tm_on and tm_live 0: the memory to free */
{
    int16_t *m = slot[0].data;
    for (int i = 0; i < TM_SLOTS_MAX; i++) { slot[i].data = 0; slot[i].t = -1; slot[i].state = 0; }
    for (int t = 0; t < 4; t++) for (int c = 0; c < TM_CHUNKS; c++) map[t][c] = 0;
    tm_nslots = 0;
    return m;
}
int tm_slots(void) { return tm_nslots; }

/* the slot of (t, chunk), requesting it if missing; the data only if loaded */
static const int16_t *tm_chunk(int t, int c, int want)
{
    if (c < 0 || c >= TM_CHUNKS) return 0;
    int s = map[t][c] - 1;
    if (s >= 0) { slot[s].used = blk; return slot[s].state == 2 ? slot[s].data : 0; }
    if (!want) return 0;
    int v = -1; uint32_t age = 0;                               /* LRU slot not used this block */
    for (int i = 0; i < tm_nslots; i++) {
        if (slot[i].t < 0) { v = i; break; }
        if (blk - slot[i].used > age && slot[i].used != blk) { age = blk - slot[i].used; v = i; }
    }
    if (v < 0) return 0;
    if (slot[v].t >= 0) map[slot[v].t][slot[v].chunk] = 0;
    slot[v].state = 1; slot[v].refresh = 0; slot[v].gen++;
    slot[v].t = (int16_t)t; slot[v].chunk = (int16_t)c; slot[v].used = blk;
    map[t][c] = (int8_t)(v + 1);
    return 0;
}

volatile uint32_t tm_miss_t[4];                                  /* misses per track */
static inline int16_t tm_sample(int t, int32_t i, const int16_t **cache, int32_t *cache_c)
{
    const int32_t c = i >> 15;
    if (c != *cache_c) { *cache_c = c; *cache = tm_chunk(t, c, 1); }
    if (!*cache) { tm_miss++; tm_miss_t[t & 3]++; return 0; }
    return (*cache)[i & (CHUNK - 1)];
}

static void tm_resync(int32_t pos)
{
    for (int t = 0; t < 4; t++) {
        int32_t h = pos;
        const volatile tm_track *tr = &tm_tr[t];
        if (tr->lon && tr->lout > tr->lin && (pos < tr->lin || pos >= tr->lout)) {
            const int32_t len = tr->lout - tr->lin;
            int32_t r = (pos - tr->lin) % len; if (r < 0) r += len;
            h = tr->lin + r;
        }
        head[t] = (int64_t)h << 32;
    }
    tm_xoff = 0;
}

#ifndef TM_XHI
#define TM_XHI   (5 * 60 * 44100)                                  /* transport kept below 5:00 (test builds: lower) */
#define TM_XSPAN (3 * 60 * 44100)
#endif
static int32_t xlast = -1;                                       /* transport position last block (jump detection) */
volatile int32_t tm_xoff;                                        /* samples STEFAN moved R246's transport back (the 3-min keep-alive
                                                                  * below), 0 after a resync / while R246 plays or records: the
                                                                  * transport position + tm_xoff runs on without the jump (midiseq) */
volatile int16_t tm_in_peak;                                     /* the recorded signal (the instrument bus) for the meter */
void tm_set_head(int t, int32_t pos)                             /* GUI: bar jumps (the tape end at most: no chunk after it) */
{
    head[t & 3] = (int64_t)(pos < 0 ? 0 : pos > TM_CHUNKS * CHUNK ? TM_CHUNKS * CHUNK : pos) << 32;
}

static int64_t rec_h0[4], rec_step[4], rec_lo[4], rec_hi[4];    /* this block's head path per track (for recording) */
/* one interpolated sample at h (Q32): 4-point Hermite (Catmull-Rom), coefficients ~2^18, x Q12 stays in 32 bits */
static inline int32_t tm_herm(int t, int64_t h, const int16_t **cache, int32_t *cache_c)
{
    const int32_t n = (int32_t)(h >> 32), f = (int32_t)((uint64_t)h >> 20 & 0xFFF);
    const int32_t sm = tm_sample(t, n - 1, cache, cache_c), s0 = tm_sample(t, n, cache, cache_c),
                  s1 = tm_sample(t, n + 1, cache, cache_c), s2 = tm_sample(t, n + 2, cache, cache_c);
    const int32_t c1 = (s1 - sm) >> 1, c2 = sm - (5 * s0 >> 1) + 2 * s1 - (s2 >> 1), c3 = ((s2 - sm) >> 1) + (3 * (s0 - s1) >> 1);
    int32_t s = (((((c3 * f >> 12) + c2) * f >> 12) + c1) * f >> 12) + s0;
    return s > 32767 ? 32767 : s < -32768 ? -32768 : s;
}
static int32_t fade_prev;                                        /* output gain of the last block (tm_block) */
int16_t tm_v[4][64] kn_farbss;                                   /* this block's samples per track, pre-fader (the track outs) */
/* the tracks downstream while STEFAN is live (op1r dfc93b3, xoza): R246's gather is skipped (tm_l1_tpskip), so its mixer
 * meters (W[0xFF802990 + 2t], the tape mix's block peaks) and kennel's track outs (screens/usbtrack.c tr_out: USB track
 * channels, FX2 aux, sidechain T1..T4, pre-fader) come from tm_v here, every live block (silence while stopped: the
 * outs never repeat an old block). The outs only while something wants them (usbtrack.c tp_decide gives STEFAN's blocks
 * no track pass of its own); tr_at = this block (fr_snap counted it before tm_block). */
#ifdef OP1_HOST
int16_t tr_out[4][64]; volatile int16_t tr_peak[4]; volatile uint8_t sc_blk, tr_at, usb_tracks_live;
int16_t host_tm_meter[4];
int fr_tracks_needed(void) { return 0; }
#define METER      host_tm_meter
volatile uint8_t kn_tape_mask;                                   /* screens/usbtrack.c: the tape strips' tracks this block */
void (*tm_host_strip)(int16_t (*tr)[64], const volatile int16_t *g);   /* stefan_test: the insert */
int16_t tr_r[4][64];
static uint8_t kn_tape_run(int16_t (*tr)[64], const volatile int16_t *g, int stefan) { (void)stefan; if (tm_host_strip) tm_host_strip(tr, g); return 0; }
#else
extern int16_t tr_out[4][64]; extern volatile int16_t tr_peak[4]; extern volatile uint8_t sc_blk, tr_at, usb_tracks_live;
extern int fr_tracks_needed(void);
extern volatile uint8_t kn_tape_mask; uint8_t kn_tape_run(int16_t (*tr)[64], const volatile int16_t *g, int stefan);
extern int16_t tr_r[4][64];                                      /* screens/usbtrack.c: stereo tracks' right channels */
#define METER      ((volatile int16_t *)0xFF802990)
#endif
static void tm_outs(int32_t f0, int32_t fade, int silent)
{
    const int outs = usb_tracks_live || fr_tracks_needed();
    for (int t = 0; t < 4; t++) {
        const int16_t *src = tm_v[t];
        const int muted = silent || tm_tr[t].mute;
        int32_t pk = 0;
        if (!muted) for (int i = 0; i < 64; i++) { const int32_t a = src[i] < 0 ? -src[i] : src[i]; if (a > pk) pk = a; }
        METER[t] = (int16_t)(pk > 32767 ? 32767 : pk);
        if (!outs) continue;
        int16_t *o = tr_out[t]; int32_t opk = 0;
        if (muted) for (int i = 0; i < 64; i++) o[i] = 0;
        else for (int i = 0; i < 64; i++) {
            const int16_t v = (int16_t)(src[i] * (f0 + ((fade - f0) * (i + 1) >> 6)) >> 15);
            o[i] = v; const int32_t a = v < 0 ? -v : v; if (a > opk) opk = a;
        }
        tr_peak[t] = (int16_t)(opk > tr_peak[t] ? opk : tr_peak[t] - (tr_peak[t] >> 6));
    }
    if (outs) tr_at = sc_blk;
}
#define TM_SEAM 512                                             /* seam jump threshold (sum of both sides, ~-36 dBFS) */
#define TM_XF 256                                                /* loop crossfade, samples (power of 2) */
typedef struct { int32_t lo, hi, lin, lout; int64_t rlo, rhi; const int16_t *d; int16_t c; int8_t s; uint8_t lon, ok; } tm_win;
uint32_t tm_fast_n, tm_fast_hit;
#ifdef OP1_HOST
int tm_nofast;                                                   /* host test (tmfast): the old path only */
#endif
static tm_win win[4] kn_farbss;
/* tape strips (op1_bus.h, kennel 2026-11-13): a track in split (kn_tape_mask, this block) renders with gains 0, so its
 * head loop only writes tm_v; tm_block_body runs the insert on tm_v and then adds tm_v x the gains with the same
 * arithmetic (acc += v g >> shift, 32-bit, unsaturated), so a strip that leaves tm_v alone gives the unsplit sum */
static uint8_t split;
static int16_t sp_gl[4], sp_gr[4]; static uint8_t sp_sh[4];
static inline uint32_t tm_gains(int t, int16_t gl, int16_t gr, int shift)
{
    if (split >> t & 1) { sp_gl[t] = gl; sp_gr[t] = gr; sp_sh[t] = (uint8_t)shift; return 0; }
    return (uint16_t)gl | (uint32_t)(uint16_t)gr << 16;
}                                  /* per track: where tm_fast may run (set by the slow path) */
/* the per-block fast path: a few 32-bit compares against the window, then the inner loop (L1) */
static int tm_fast(int t, int64_t step, int32_t *accL, int32_t *accR)
{
#ifdef OP1_HOST
    if (tm_nofast) return 0;
#endif
    tm_fast_n++;
    const tm_win *w = &win[t];
    if (!w->ok || ((blk + (uint32_t)t * 4) & 15) == 0) return 0;   /* housekeeping blocks: the slow path */
    const volatile tm_track *tr = &tm_tr[t];
    if (tr->lin != w->lin || tr->lout != w->lout || tr->lon != w->lon) return 0;
    const int64_t h = head[t], he = h + step * 64;
    const int32_t na = (int32_t)(h >> 32), nb = (int32_t)(he >> 32);
    if ((na < nb ? na : nb) < w->lo || (na < nb ? nb : na) >= w->hi) return 0;
    tm_slot *sl = &slot[w->s];
    if (sl->t != t || sl->chunk != w->c || sl->state != 2) return 0;
    sl->used = blk;
    if (MODE == 1) { rec_h0[t] = h; rec_step[t] = step; rec_lo[t] = w->rlo; rec_hi[t] = w->rhi; }
    const int16_t gl = tr->mute ? 0 : GAIN_L(t), gr = tr->mute ? 0 : GAIN_R(t);
    tm_hloop_l1(w->d, (int32_t)((h - ((int64_t)(w->c * CHUNK) << 32)) >> 16), (int32_t)(step >> 16),
                tm_gains(t, gl, gr, 15), 15, accL, accR, tm_v[t]);
    head[t] = he;
    tm_fast_hit++;
    return 1;
}
static void tm_track_block(int t, int64_t step, int loops, int gain_shift, int32_t *accL, int32_t *accR)
{
    int64_t h = head[t];
    int64_t lo = 0, hi = (int64_t)(TM_CHUNKS * CHUNK) << 32;
    if (loops && tm_tr[t].lon && tm_tr[t].lout > tm_tr[t].lin) {
        lo = (int64_t)tm_tr[t].lin << 32; hi = (int64_t)tm_tr[t].lout << 32;
        if (h < lo || h >= hi) {                                 /* loop just set: fold in. lo / hi are whole samples, so the
                                                                  * fraction stays and a 32-bit modulo of the sample does (op1r:
                                                                  * a 64-bit one, the same result; libgcc's __moddi3 not linked) */
            const int32_t len = (int32_t)((hi - lo) >> 32);
            int32_t r = (int32_t)((h - lo) >> 32) % len; if (r < 0) r += len;
            h = lo + ((int64_t)r << 32) + (int64_t)((uint64_t)h & 0xFFFFFFFFu);
        }
    }
    rec_h0[t] = h; rec_step[t] = step; rec_lo[t] = lo; rec_hi[t] = hi;
    const int16_t gl0 = tm_tr[t].mute ? 0 : GAIN_L(t), gr0 = tm_tr[t].mute ? 0 : GAIN_R(t);   /* muted: silent, the head runs */
    const uint32_t gw = tm_gains(t, gl0, gr0, gain_shift);      /* split (tape strip): 0, summed after the insert */
    const int16_t gl = (int16_t)gw, gr = (int16_t)(gw >> 16);
    const int16_t *cache = 0, *cache2 = 0; int32_t cache_c = -1, cache2_c = -1;
    int looped = hi - lo < ((int64_t)(TM_CHUNKS * CHUNK) << 32) && hi - lo > ((int64_t)(2 * TM_XF) << 32);
    /* housekeeping (seam test, prefetch) every 16 blocks per track (staggered), or at once when the loop changed */
    static int32_t hk_lo[4], hk_hi[4]; static int8_t seam[4];
    const int32_t lo32 = (int32_t)(lo >> 32), hi32 = (int32_t)(hi >> 32);
    const int hk = ((blk + (uint32_t)t * 4) & 15) == 0 || lo32 != hk_lo[t] || hi32 != hk_hi[t];
    hk_lo[t] = lo32; hk_hi[t] = hi32;
    if (looped && !hk) looped = seam[t];
    else if (looped) {                                           /* as stock: only a seam that jumps is smoothed; test = each
                                                                  * side's linear extrapolation against the other's sample */
        const int32_t a = (int32_t)(lo >> 32), b = (int32_t)(hi >> 32) - 1;
        const int32_t sa = tm_sample(t, a, &cache2, &cache2_c), sa1 = tm_sample(t, a + 1, &cache2, &cache2_c),
                      sb = tm_sample(t, b, &cache2, &cache2_c), sb1 = tm_sample(t, b - 1, &cache2, &cache2_c);
        const int32_t j1 = sa - (2 * sb - sb1), j2 = sb - (2 * sa - sa1);
        looped = seam[t] = (int8_t)((j1 < 0 ? -j1 : j1) + (j2 < 0 ? -j2 : j2) > TM_SEAM);
    }
    {                                                            /* fast path (almost every block): the 4 Hermite points of all
                                                                  * 64 samples in one loaded chunk, no wrap, no crossfade zone */
        const int64_t h_end = h + 64 * step;
        const int64_t mn = step > 0 ? h : h_end, mx = step > 0 ? h_end : h;
        const int64_t xf = looped ? (int64_t)TM_XF << 32 : 0;
        const int32_t n0 = (int32_t)(mn >> 32) - 1, n1 = (int32_t)(mx >> 32) + 2, c = n0 >> 15;
        if (n0 >= 0 && c == n1 >> 15 && mn >= lo + xf && mx < hi - xf && c < TM_CHUNKS) {
            const int16_t *d = tm_chunk(t, c, 1);
            if (d) {
                const int32_t base = c * CHUNK;
                int32_t r = (int32_t)((h - ((int64_t)base << 32)) >> 16);   /* Q16 inside the chunk (< 2^31) */
                const int32_t st = (int32_t)(step >> 16);
                tm_hloop_l1(d, r, st, gw, gain_shift, accL, accR, tm_v[t]);
                h = h_end;
                goto done;
            }
        }
    }
    for (int i = 0; i < 64; i++) {
        if (h >= hi) h -= hi - lo; else if (h < lo) h += hi - lo;
        int32_t s = tm_herm(t, h, &cache, &cache_c);
        if (looped) {                                            /* near the wrap: crossfade into what follows it */
            const int64_t xf = (int64_t)TM_XF << 32;
            int64_t d = -1, other = 0;
            if (step > 0 && h > hi - xf) { d = h - (hi - xf); other = h - (hi - lo); }        /* forward: before loop in */
            else if (step < 0 && h < lo + xf) { d = lo + xf - h; other = h + (hi - lo); }     /* reverse: after loop out */
            if (d >= 0) {
                const int32_t a = (int32_t)(d >> 25) & 0x7FFF;   /* d / TM_XF in Q15 (TM_XF = 2^8: >> 32 - 15 + 8) */
                const int32_t o = tm_herm(t, other < 0 ? 0 : other, &cache2, &cache2_c);
                s += (o - s) * a >> 15;
            }
        }
        accL[i] += s * gl >> gain_shift; accR[i] += s * gr >> gain_shift;
        tm_v[t][i] = (int16_t)s;
        h += step;
        if (h >= hi) h -= hi - lo; else if (h < lo) h += hi - lo;   /* the stored head stays inside its loop */
    }
done:
    if (h < 0) h = 0;
    head[t] = h;
    {                                                            /* the fast window for the next blocks (tm_fast) */
        tm_win *w = &win[t];
        const int32_t n = (int32_t)(h >> 32), c = n >> 15;
        const int sl = loops && c >= 0 && c < TM_CHUNKS ? map[t][c] - 1 : -1;
        w->ok = 0;
        if (sl >= 0 && slot[sl].state == 2) {
            const int32_t xf32 = looped ? TM_XF : 0, lo32w = (int32_t)(lo >> 32) + xf32, hi32w = (int32_t)(hi >> 32) - xf32;
            w->lo = c * CHUNK + 1 > lo32w ? c * CHUNK + 1 : lo32w;
            w->hi = (c + 1) * CHUNK - 3 < hi32w ? (c + 1) * CHUNK - 3 : hi32w;
            w->s = (int8_t)sl; w->c = (int16_t)c; w->d = slot[sl].data;
            w->lin = tm_tr[t].lin; w->lout = tm_tr[t].lout; w->lon = tm_tr[t].lon;
            w->rlo = lo; w->rhi = hi;
            w->ok = w->hi > w->lo;
        }
    }
    if (!hk) return;
    const int32_t d = step < 0 ? -1 : 1;                         /* prefetch ahead, and the loop start */
    /* ahead along the loop (wrapping), not past loop out: the chunks after loop in must be there at the wrap (device
     * loads take 10..15 ms; a miss plays 0 = the loop-end pop). No 64-bit modulo here (a software division per call) */
    const int32_t L0 = (int32_t)(lo >> 32), L1 = (int32_t)(hi >> 32), len = L1 - L0, hn = (int32_t)(h >> 32);
    if (len < TM_CHUNKS * CHUNK && len <= 3 * CHUNK) {           /* short loop: all of it */
        for (int k = L0 >> 15; k <= (L1 - 1) >> 15; k++) tm_chunk(t, k, 1);
    } else for (int k = 1; k <= 3; k++) {
        int32_t p = hn + k * d * CHUNK;
        if (len < TM_CHUNKS * CHUNK) { if (p >= L1) p -= len; else if (p < L0) p += len; }   /* k CHUNK <= len: one wrap */
        tm_chunk(t, p >> 15, 1);
    }
    if (hi - lo < ((int64_t)(TM_CHUNKS * CHUNK) << 32)) tm_chunk(t, (int32_t)((d > 0 ? lo : hi - 1) >> 32) >> 15, 1);
    if (looped) tm_chunk(t, (int32_t)((d > 0 ? lo - ((int64_t)TM_XF << 32) : hi + ((int64_t)TM_XF << 32)) >> 32) >> 15, 1);   /* the crossfade's other side */
}

/* stopped (kennel, step D): the chunks under each head (and the next one its way, its loop in) are requested every 16
 * blocks, so PLAY / REC after a head move while stopped (bar or marker jumps, STOP to loop in, turning STEFAN on) starts
 * from loaded chunks: before, all four tracks missed their first chunks for up to ~0.1 s (op1emu, a take on a moved
 * head: 38,400 missed samples, tracks 3 / 4 the longest). With STEFAN's recording on (tm_rec_enable), the active track's
 * chunks are kept in R246's clip cache too (touched, as the record path does): a take writes there, and a chunk not loaded at the first block was skipped (448 samples). */
#if !defined(OP1_HOST) || defined(TM_REC_HOST)
static void tm_queue_rec(int c);
#endif
static void tm_prefetch_stopped(void)
{
    for (int t = 0; t < 4; t++) {
        const volatile tm_track *tr = &tm_tr[t];
        int32_t n = (int32_t)(head[t] >> 32);
        if (tr->lon && tr->lout > tr->lin && (n < tr->lin || n >= tr->lout)) n = tr->lin;   /* folds in at loop in */
        const int c = n >> 15, d = tr->speed < 0 ? -1 : 1;
        tm_chunk(t, c, 1); tm_chunk(t, c + d, 1);
#if !defined(OP1_HOST) || defined(TM_REC_HOST)
        if (tm_rec_enable && t == (tm_sel & 3)) { tm_queue_rec(c); tm_queue_rec(c + d); }
#endif
    }
}

volatile uint32_t tm_cyc;                                        /* cycles in tm_block + recording */
volatile uint32_t tm_blocks;                                     /* blocks tm_block rendered (live) */
/* a linked pair (kn_pairs.h) runs as one track: its other track follows the active one (else the left one) in speed,
 * direction, loop, stop and head, so the pair's playback and a stereo take's two lanes stay sample-aligned. Mute stays
 * per track (the pair's mute is its left track's, tm_block_body) */
static void tm_pair_follow(void)
{
    const uint8_t lk = (uint8_t)(kn_pair_link & 3);
    for (int p = 0; p < 2; p++) if (lk >> p & 1) {
        const int a = (tm_sel & 3) >> 1 == p ? tm_sel & 3 : 2 * p, b = a ^ 1;
        tm_tr[b].speed = tm_tr[a].speed; tm_tr[b].lin = tm_tr[a].lin; tm_tr[b].lout = tm_tr[a].lout;
        tm_tr[b].lon = tm_tr[a].lon; tm_tr[b].lset = tm_tr[a].lset; tm_tr[b].stop = tm_tr[a].stop;
        head[b] = head[a];
    }
}
static void tm_block_body(void);
void tm_block(void)                                              /* audio ISR, from fr_snap after tape_play_mix, while tm_on | tm_live */
{
#ifndef OP1_HOST
    uint32_t c0; __asm__ volatile ("%0 = CYCLES;" : "=d"(c0));
    tm_block_body();
    uint32_t c1; __asm__ volatile ("%0 = CYCLES;" : "=d"(c1));
    tm_cyc += c1 - c0;
#else
    tm_block_body();
#endif
}
static void tm_block_body(void)
{
    const uint8_t live = tm_live;                                /* what tm_l1_tpskip saw in this block */
    const int32_t mode = MODE;
    /* the next block's: on, with its cache, and R246 not recording (unless STEFAN records) */
    tm_live = (uint8_t)(tm_on && tm_nslots && (mode != 1 || tm_rec_enable));
    if (!tm_nslots || (!tm_on && !live)) { fade_prev = 0; return; }   /* (the block STEFAN went off in still renders:
                                                                  * tm_l1_tpskip skipped R246's gather in it) */
    blk++;
    {                                                            /* the meter: the bus R246 records (last block's) */
        int32_t pk = tm_in_peak * 31 >> 5;
        const volatile int16_t *b = BUS;
        for (int i = 0; i < 64; i++) { int32_t v = b[i] < 0 ? -b[i] : b[i]; if (v > pk) pk = v; }
        tm_in_peak = (int16_t)(pk > 32767 ? 32767 : pk);
    }
    if (mode == 1) rec_seen = 1;                                 /* recording (R246's machine or ours) changes chunks we may hold */
    if (!live) { xlast = -1; fade_prev = 0; tm_xoff = 0; return; }            /* R246 played this block (recording): heads resync after */
    if (tm_sel_own) SEL_TRACK = tm_sel & 3;                      /* R246's selected track = ours, every block: its clipboard
                                                                  * worker (drop) and take close read it later */
    else tm_sel = (uint8_t)(SEL_TRACK & 3);                      /* no STEFAN screen yet: follow R246's */
    tm_pair_follow();
    const int32_t pos = TPOS >> 6, v = TSPEED;
    {                                                            /* the transport jumped (locate, marker): heads resync */
        int32_t d = xlast < 0 ? 0x7FFFFFFF : pos - (xlast + ((mode == 1 || mode == 2) ? v >> 21 : 0));
        if (d != 0x7FFFFFFF && LOOP_ON && LOOP_E > LOOP_S) {     /* the transport's own loop wrap is no jump */
            const int32_t L = LOOP_E - LOOP_S;
            d %= L; if (d > L / 2) d -= L; else if (d < -L / 2) d += L;
        }
        if (mode == 1 || mode == 2) tm_hold_heads = 0;
        if ((d > 1024 || d < -1024) && !tm_hold_heads) tm_resync(pos);   /* restored heads: kept until the first play */
        xlast = pos;
#ifndef OP1_HOST
        /* STEFAN runs the clock: R246's transport is kept away from the tape ends (it stops at 6:00, and STEFAN with
         * it); the heads have their own positions, so the transport is moved back by 3 min without a resync */
        if ((mode == 1 || mode == 2 || v) && !LOOP_ON) {
            /* kennel: a whole number of bars (4 beats of R246's beat clock, as count-in's accent counts them), so what
             * reads a beat or bar phase from the transport position (count-in's accent, op1_beat_clock's tape_pos in
             * matrix / in_a_room) keeps its phase across the jump; R246's own beat clock runs on its phase, not this */
            const int32_t beat = *(volatile int32_t *)(0x01AADABC + 0x1C) / 0x4000;
            int32_t span = TM_XSPAN;
            if (beat > 0 && beat < TM_XSPAN / 4) span = TM_XSPAN / (4 * beat) * (4 * beat);
            int32_t np = pos;
            if (v >= 0 && pos > TM_XHI) np = pos - span;
            else if (v < 0 && pos < 60 * 44100) np = pos + span;
            if (np != pos) { TPOS = np << 6; xlast = np; tm_xoff += pos - np; }
        }
#endif
    }
    {                                                            /* scrubbing: spin up / down to +-8x like stock winding */
        const int32_t target = tm_scrub * (8 << 16), dv = 0x2000;
        scrub_v = scrub_v < target ? (target - scrub_v < dv ? target : scrub_v + dv) : (scrub_v - target < dv ? target : scrub_v - dv);
    }
    const int playing = mode == 1 || mode == 2 || (mode == 0 && v != 0), sc = tm_scrub_track & 3;   /* stop: spin down as stock */
    if (!playing && !scrub_v) {                                  /* stopped: R246's (silent) output stays; next start ramps
                                                                  * from 0; meters and outs silent */
        fade_prev = 0;
        if (!(blk & 15)) tm_prefetch_stopped();
        if (kn_tape_mask & 15) {                                 /* tape strips: silence through them with gains 0, so a
                                                                  * strip resets (or rings out, outs on) instead of keeping
                                                                  * its tail for the next start; the output stays silent */
            static const int16_t g0[8];
            for (int t = 0; t < 4; t++) for (int i = 0; i < 64; i++) tm_v[t][i] = 0;
            kn_tape_run(tm_v, g0, 1);
        }
        tm_outs(0, 0, 1);
        return;
    }
    if (playing && rec_seen && mode == 2) {                      /* first play after a recording: reload every chunk */
        rec_seen = 0;
        tm_refresh_all();
    }
    tm_blocks++;
    {
        const uint8_t lk = (uint8_t)(kn_pair_link & 3);
        kn_pair_gains(tm_pg, tm_g, lk);
        for (int p = 0; p < 2; p++) if ((lk >> p & 1) && tm_tr[2 * p].mute) tm_pg[4 + 2 * p + 1] = 0;
    }
    int32_t accL[64], accR[64];
    for (int i = 0; i < 64; i++) accL[i] = accR[i] = 0;
    split = kn_tape_mask & 15;                                   /* tape strips: these tracks sum after the insert */
    for (int t = 0; t < 4; t++) sp_gl[t] = sp_gr[t] = 0;
    for (int t = 0; t < 4; t++) {
        if (scrub_v && t == sc) tm_track_block(t, (int64_t)scrub_v * 65536, 0, 16, accL, accR);   /* -6 dB, no loops */
        else if (tm_tr[t].stop) { rec_step[t] = 0; for (int i = 0; i < 64; i++) tm_v[t][i] = 0; }   /* stopped track: its head
                                                                  * stands, silent, no recording (tm_record: step 0) */
        else if (playing) {
            const int64_t step = ((int64_t)v * tm_tr[t].speed) >> 11;   /* (1x = 2^27) x Q16 -> Q32 */
            if (!tm_fast(t, step, accL, accR)) tm_track_block(t, step, 1, 15, accL, accR);
        }
        else for (int i = 0; i < 64; i++) tm_v[t][i] = 0;
    }
    if (split) {                                                 /* the insert on STEFAN's tracks, then their sum */
        int16_t g[8];
        for (int t = 0; t < 4; t++) { const int m = tm_tr[t].mute; g[t] = m ? 0 : GAIN_L(t); g[4 + t] = m ? 0 : GAIN_R(t); }
        const uint8_t st = kn_tape_run(tm_v, g, 1);              /* stereo tracks (op1_bus.h): R from tr_r */
        for (int t = 0; t < 4; t++) {
            if (!(split >> t & 1) || !(sp_gl[t] | sp_gr[t])) continue;
            const int32_t gl = sp_gl[t], gr = sp_gr[t], sh = sp_sh[t];
            const int16_t *v = tm_v[t], *vr = st >> t & 1 ? tr_r[t] : v;
            for (int i = 0; i < 64; i++) { accL[i] += v[i] * gl >> sh; accR[i] += vr[i] * gr >> sh; }
        }
        split = 0;
    }
    int32_t fade = 0x7FFF;                                       /* starting / stopping: below 1/4x the volume follows the speed,
                                                                  * so neither the first sample nor the held near-DC of an almost
                                                                  * stopped tape pops (R246's W[0x01B4EF78] is no fade) */
    if (!(scrub_v && !playing)) { const int32_t av = v < 0 ? -v : v; fade = av >> 10 > 0x7FFF ? 0x7FFF : av >> 10; }
    const int32_t f0 = fade_prev; fade_prev = fade;
    for (int i = 0; i < 64; i++) {
        const int32_t g = f0 + ((fade - f0) * (i + 1) >> 6);
        const int32_t l = accL[i] * g >> 15, r = accR[i] * g >> 15;
        OUT_L[i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        OUT_R[i] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
    tm_outs(f0, fade, 0);
}

/* ---- recording: the active track at its own head / speed / loop ----
 * In place of R246's tape_record_block (both CALLs 0xFFA0217A / 0xFFA02DCA -> tm_l1.S tm_l1_rec -> tm_rec_entry): the
 * bus x the record level onto the tape positions the head crossed this block (as played, tm_track_block), linear
 * between the bus samples, overdub sat16(old + new), into R246's clip cache entry of the chunk (dirty + track bit:
 * tape_c::service saves it) and our read slot. A chunk not in R246's cache is queued and that part skipped (as R246
 * does). The take: range reset at record start (0x01A54C1C), widened per block (0x01A54BB4): R246 closes it (Clips) on
 * stop, onto its selected track. Without an own loop the take ends at the tape end (either way), as stock's (R246's
 * transport stops there): a wrap to the other end would widen the range to the whole track.
 * A linked pair (kn_pairs.h; tm_block_body keeps its tracks on one path) records both lanes in the same nodes: the left
 * track the bus + the slot FX's left difference, the right track the bus + its right one (kennel/kn_side.h; none: the
 * bus on both, centred). Each lane runs the mono writer on the same path, so it gets exactly what a mono take of its
 * side writes. In Ear (input mode 1) the bus is the master's mono: both lanes take it.
 * On by default (tm_rec_enable, step D): kennel/kn_tape.c holds every recently saved node among the 12 most recent while
 * STEFAN records (op1r's rule), so its nodes are not saved on every main-loop pass. tm_rec_enable 0 (a test poke):
 * tm_live is 0 while R246 records, so this calls R246's own routine. */
#if !defined(OP1_HOST) || defined(TM_REC_HOST)                   /* host: stefan_rec_test.c fakes R246's parts */
#ifndef OP1_HOST
#define REC_LEVEL  (*(volatile int16_t *)0x01B4EF6E)
#define QUEUE_CLIP ((void (*)(int))0x01A54CD4)
#define RANGE_ADD  ((void (*)(int32_t))0x01A54BB4)
#define RANGE_RST  ((void (*)(void))0x01A54C1C)
#define REC_STOCK  ((void (*)(void *))0xFFA06334)
#define INPUT_MODE (*(volatile uint32_t *)0xFF8010B0)            /* 1: Ear, the master overwrites the bus */
#endif
volatile uint32_t tm_rec_written, tm_rec_missed;
volatile uint8_t tm_rec_lanes;                                   /* the lanes this take wrote (bit t): kn_tape.c clears it at
                                                                  * the take's start and adds a pair's other clip row from it */
static void tm_queue_rec(int c) { if (c >= 0 && c < TM_CHUNKS) QUEUE_CLIP(c); }   /* (tm_prefetch_stopped) */
static uint8_t rec_on, rec_end;                                  /* rec_end: the tape end reached (no own loop) */
/* our read copy gets the recorded samples one block late: the record track's own playback (4-point, reads n - 1 .. n + 2)
 * would otherwise hear the live input a few samples late (a comb at speeds != 1x); the next loop pass hears them,
 * R246's cache has them at once. A slot reassigned between two blocks gets one block of stray samples in our copy
 * (reloaded later). Two lanes of a pair: twice the positions */
#define PEND_MAX 1040
static int16_t *pend_d[PEND_MAX] kn_farbss; static int16_t pend_v[PEND_MAX] kn_farbss; static int pend_n;
static int16_t rec_fade;
static int32_t box_sum[4]; static uint8_t box_n[4];              /* per lane: the input since the last position (< 1x) */
/* lane t's part of the block: in[0..64] (level and fade applied) onto the positions the path from h (step a sample,
 * inside [lo, hi); full: no own loop) crosses. *first / *last: the first and last position written; *hout: the head
 * after. Returns 1 at the tape end */
static int rec_lane(int t, const int32_t *in, int64_t h, int64_t step, int64_t lo, int64_t hi, int full,
                    int32_t *first, int32_t *last, int64_t *hout)
{
    const int64_t ast = step < 0 ? -step : step;
    const uint32_t inv = (uint32_t)((((uint64_t)1 << 47) / (uint64_t)ast));   /* 2^15 / |step| in samples, Q32 -> frac Q15 */
    static int16_t recip[33];                                    /* 2^15 / k */
    if (!recip[1]) for (int k = 1; k <= 32; k++) recip[k] = (int16_t)(k == 1 ? 32767 : 32768 / k);
    const uint8_t *e = 0; int32_t ec = -1; int16_t *slot_d = 0;
    int end = 0;
    for (int i = 0; i < 64; i++) {
        const int64_t h1 = h + step;
        int32_t n = step > 0 ? (int32_t)((h + 0xFFFFFFFFLL) >> 32) : (int32_t)(h >> 32);
        int crossed = 0;
        for (int g = 0; g < 8; g++) {                            /* the integer positions crossed (at most 8: up to 4x + slack) */
            const int64_t nq = (int64_t)n * ((int64_t)1 << 32);   /* (n < 0 at 0:00 in reverse: no negative shift) */
            if (step > 0 ? nq >= h1 : nq <= h1) break;
            int32_t pn = n;
            crossed = 1;
            int64_t q = (int64_t)pn * ((int64_t)1 << 32);
            if (q >= hi || q < lo) {
                if (full) { end = 1; break; }                    /* the tape end */
                if (q >= hi) pn -= (int32_t)((hi - lo) >> 32); else pn += (int32_t)((hi - lo) >> 32);
            }
            int32_t v;
            if (ast < ((int64_t)1 << 32)) {                      /* slower than 1x: the mean of the input since the last
                                                                  * position (box filter: no aliasing from the compression) */
                v = box_n[t] ? (box_sum[t] + in[i]) * recip[box_n[t] + 1 > 32 ? 32 : box_n[t] + 1] >> 15 : in[i];
                box_sum[t] = 0; box_n[t] = 0;
            } else {
                const uint32_t fr = (uint32_t)(((uint64_t)(step > 0 ? nq - h : h - nq) >> 17) * inv >> 15) & 0x7FFF;
                v = in[i] + ((in[i + 1] - in[i]) * (int32_t)fr >> 15);
            }
            const int32_t c = pn >> 15;
            if (c != ec) {                                       /* R246's clip cache entry of this chunk, our slot */
                ec = c; e = CLIP_IDX && c >= 0 && c < TM_CHUNKS ? CLIP_IDX[c] : 0;   /* (a loop out from before the clamp) */
                if (!(e && e[0] && *(const int16_t *)(e + 6) == c)) { e = 0; if (c >= 0 && c < TM_CHUNKS) QUEUE_CLIP(c); }
                const int s = c >= 0 && c < TM_CHUNKS ? map[t][c] - 1 : -1;
                slot_d = s >= 0 && slot[s].state == 2 ? slot[s].data : 0;
            }
            if (e) {
                int16_t *d = (int16_t *)(*(uint8_t *const *)(e + 0x10) + t * 0x10000) + (pn & (CHUNK - 1));
                int32_t o = *d + v; o = o > 32767 ? 32767 : o < -32768 ? -32768 : o;
                *d = (int16_t)o;
                if (slot_d && pend_n < PEND_MAX) { pend_d[pend_n] = &slot_d[pn & (CHUNK - 1)]; pend_v[pend_n++] = (int16_t)o; }
                ((volatile uint8_t *)e)[2] = 1; *(volatile uint16_t *)(e + 4) |= (uint16_t)(1u << t);
                tm_rec_lanes |= (uint8_t)(1u << t);
                if (*first < 0) *first = pn;
                *last = pn;
                tm_rec_written++;
            } else tm_rec_missed++;
            n += step > 0 ? 1 : -1;
        }
        if (end) break;
        if (!crossed && ast < ((int64_t)1 << 32)) { box_sum[t] += in[i]; if (box_n[t] < 31) box_n[t]++; }   /* waits for the next position */
        h = h1;
        if ((h >= hi || h < lo) && full) { end = 1; break; }
        if (h >= hi) h -= hi - lo; else if (h < lo) h += hi - lo;
    }
    *hout = h;
    return end;
}
static void tm_record(const volatile int16_t *bus)
{
    const int t = tm_sel & 3;
    for (int k = 0; k < pend_n; k++) *pend_d[k] = pend_v[k];    /* last block's samples into our copy (after this block's playback) */
    pend_n = 0;
    if (MODE != 1) { rec_on = 0; return; }
    SEL_TRACK = t;                                               /* R246 closes the take onto this track */
    if (!rec_on) {
        rec_on = 1; rec_end = 0; rec_fade = 0;
        for (int k = 0; k < 4; k++) { box_sum[k] = 0; box_n[k] = 0; }   /* a take starts with no old input */
        RANGE_RST();
    }
    const int64_t step = rec_step[t], lo = rec_lo[t], hi = rec_hi[t];
    if (!step || rec_end) return;
    const int full = hi - lo >= (int64_t)(TM_CHUNKS * CHUNK) << 32;   /* no own loop */
    const int32_t lvl = REC_LEVEL < 0 ? 0 : REC_LEVEL;
    const int pair = kn_pair_partner((uint8_t)(kn_pair_link & 3), t) >= 0, lane = pair ? t & ~1 : t, nl = pair ? 2 : 1;
    const int side = pair && INPUT_MODE != 1 && kn_side_take(&kn_side);
    int32_t in[2][65];
    for (int i = 0; i < 64; i++) {                               /* level, fade-in over the first block */
        const int32_t x = bus[i];
        const int fading = rec_fade < 0x7FFF; const int32_t f = rec_fade;
        if (fading) rec_fade = (int16_t)(rec_fade + 512 > 0x7FFF ? 0x7FFF : rec_fade + 512);
        for (int k = 0; k < nl; k++) {
            int32_t s = (side ? kn_side_sat(x + (k ? kn_side.dr[i] : kn_side.dl[i])) : x) * lvl >> 15;
            if (fading) s = s * f >> 15;
            in[k][i] = s;
        }
    }
    int32_t first = -1, last = -1; int64_t h = rec_h0[t];
    int end = 0;
    for (int k = 0; k < nl; k++) { in[k][64] = in[k][63]; end |= rec_lane(lane + k, in[k], rec_h0[t], step, lo, hi, full, &first, &last, &h); }
    rec_end = (uint8_t)end;
    if (first >= 0) { RANGE_ADD(first); RANGE_ADD(last); }
    for (int k = 0; k < 2 && !rec_end; k++) {                    /* ahead (not past the tape ends) */
        const int32_t c = ((int32_t)(h >> 32) >> 15) + (k ? (step < 0 ? -1 : 1) : 0);
        if (c >= 0 && c < TM_CHUNKS) QUEUE_CLIP(c);
    }
}
static void tm_rec_body(void *bus)
{
    if (!tm_live || !tm_rec_enable || !tm_nslots) { pend_n = 0; rec_on = 0; REC_STOCK(bus); return; }
    tm_record((const volatile int16_t *)bus);
}
void tm_rec_entry(void *bus)                                     /* audio ISR, in place of tape_record_block (tm_l1.S tm_l1_rec) */
{
#ifndef OP1_HOST
    uint32_t c0; __asm__ volatile ("%0 = CYCLES;" : "=d"(c0));
    tm_rec_body(bus);
    uint32_t c1; __asm__ volatile ("%0 = CYCLES;" : "=d"(c1));
    tm_cyc += c1 - c0;
#else
    tm_rec_body(bus);
#endif
}
#endif

int32_t tm_head_pos(int t) { return (int32_t)(head[t & 3] >> 32); }   /* GUI: head in samples */
int tm_span(int t, int32_t *lo, int32_t *hi)                     /* GUI: the track's own loop (1 if on) */
{
    if (!(tm_tr[t].lon && tm_tr[t].lout > tm_tr[t].lin)) return 0;
    *lo = tm_tr[t].lin; *hi = tm_tr[t].lout;
    return 1;
}

/* a tape switch (kn_tapes.c do_switch, main loop, before the old tape is unmounted): the cache holds the old tape's
 * chunks and the loops point into it. Dropped and reset with interrupts off (the audio ISR reads the map and slots). */
void tm_tape_switch(void)
{
#ifndef OP1_HOST
    uint32_t m; __asm__ volatile ("cli %0;" : "=d"(m) : : "memory");
#endif
    for (int i = 0; i < TM_SLOTS_MAX; i++) { slot[i].t = -1; slot[i].state = 0; slot[i].refresh = 0; slot[i].gen++; }
    for (int t = 0; t < 4; t++) {
        for (int c = 0; c < TM_CHUNKS; c++) map[t][c] = 0;
        tm_tr[t].speed = 0x10000; tm_tr[t].lin = tm_tr[t].lout = 0;
        tm_tr[t].lon = tm_tr[t].lset = tm_tr[t].mute = tm_tr[t].stop = 0;
        head[t] = 0; win[t].ok = 0;
    }
    xlast = -1; fade_prev = 0; scrub_v = 0; tm_scrub = 0; tm_hold_heads = 0; rec_seen = 0; tm_xoff = 0;
#if !defined(OP1_HOST) || defined(TM_REC_HOST)
    pend_n = 0; rec_on = 0;
#endif
#ifndef OP1_HOST
    __asm__ volatile ("sti %0;" : : "d"(m) : "memory");
#endif
}

volatile uint8_t tm_reload_after_clip;                           /* lift / drop on STEFAN's screen: reload once the clipboard is done */
#ifndef OP1_HOST
#define CLIPS      ((const volatile int32_t *)0x01AA8D70)        /* 512 x { track, start, stop } (db2::Clips) */
#define CLIP_USED  ((const volatile uint8_t *)0x01AAA570)
/* as R246's player: only clips sound. Zero what no clip of track t covers in chunk c (an erase only clears the
 * clip list; the old audio stays in tape_c.raw and would click here) */
static void tm_mask_clips(int t, int c, int16_t *d)
{
    const int32_t a = c * CHUNK, b = a + CHUNK;
    int32_t x0 = 0, x1 = 0;                                      /* the take being recorded on t counts as a clip */
    if (*(volatile uint8_t *)0xFF8029EC && t == (tm_sel & 3)) { x0 = *(volatile int32_t *)0xFF8029E4; x1 = *(volatile int32_t *)0xFF8029E8 + 1; }
    int32_t cur = a;
    while (cur < b) {
        int32_t ext = cur, next = b;                             /* ext: covered up to; next: the next clip start */
        if (x0 <= cur && x1 > ext) ext = x1; else if (x0 > cur && x0 < next && x1 > x0) next = x0;
        for (int i = 0; i < 512; i++) {
            if (!CLIP_USED[i] || CLIPS[i * 3] != t) continue;
            const int32_t s0 = CLIPS[i * 3 + 1], s1 = CLIPS[i * 3 + 2];
            if (s0 <= cur && s1 > ext) ext = s1;
            else if (s0 > cur && s0 < next) next = s0;
        }
        if (ext > cur) { cur = ext; continue; }                  /* inside a clip: skip it */
        for (int32_t k = cur; k < next; k++) d[k - a] = 0;       /* a gap up to the next clip */
        cur = next;
    }
}
/* the clip list changed (erase, delete, lift, record): reload what we hold */
static uint32_t clips_hash(void)
{
    uint32_t h = 0;
    for (int i = 0; i < 512; i++) if (CLIP_USED[i]) h = h * 31 + (uint32_t)(CLIPS[i * 3] + CLIPS[i * 3 + 1] * 7 + CLIPS[i * 3 + 2] * 13);
    return h;
}
/* R246's clip cache entry just read from the file (4 tracks x 64 KB): recordings must not mix into old audio.
 * kennel/kn_tape.c kn_tape_read (R246's CALL yaffs_read at 0x01A5478C), after the fourth track's read. */
void tm_mask_cache(int c, uint8_t *data)
{
    if (tm_on) for (int t = 0; t < 4; t++) tm_mask_clips(t, c, (int16_t *)(data + t * 0x10000));
}
#endif
/* main loop (kn_tape.c ci_service, only while tm_on): one chunk per call. tm_svc_busy: tm_on.c's off waits for it
 * (set before tm_on is tested, so an off that sees it clear is never followed by a read into freed memory) */
volatile uint8_t tm_svc_busy;
int tm_service(void)
{
    tm_svc_busy = 1;
    if (!tm_on || !tm_nslots) { tm_svc_busy = 0; return 0; }
#ifndef OP1_HOST
    if (DISK_ACTIVE || TAPE_FD < 0) { tm_svc_busy = 0; return 0; }   /* disk mode: the tape file is closed */
    {
        static uint32_t last; const uint32_t h = MODE == 1 ? last : clips_hash();   /* recording: the reload follows it */
        if (h != last) {
            last = h; tm_refresh_all();
            /* R246's clean nodes were masked with the old clip list (tm_mask_cache): a clip added after its audio
             * reached the file (a drop, kennel's paste / bounce: chunks first, clip rows after) would stay zero in
             * them, and a take overdubbed there would save the zeros. Reloaded (R246's invalidate: clean nodes only) */
            ((void (*)(uint32_t, uint32_t))0x01A540C0)(0, TM_CHUNKS * CHUNK);
        }
    }
    {                                                            /* the clipboard queue empty for 0.5 s (the worker may still
                                                                  * run the job it popped): reload our chunks */
        static uint32_t idle_t; uint32_t c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c));
        if (!tm_reload_after_clip || !((int (*)(void))0x0191C750)()) idle_t = c;
        else if (c - idle_t > 200000000u) {
            tm_reload_after_clip = 0;
            tm_refresh_all();
        }
    }
#endif
    for (int k = 0; k < 2 * tm_nslots; k++) {                    /* wanted (silent) chunks first, then the rereads */
        tm_slot *s = &slot[k % tm_nslots];
        if (k < tm_nslots ? s->state != 1 : !(s->state == 2 && s->refresh)) continue;
        const uint8_t gen = s->gen; const int t = s->t, c = s->chunk;
        if (t < 0 || c < 0 || c >= TM_CHUNKS) continue;
#ifdef OP1_HOST
        host_tm_read(t, c, s->data);
#else
        const uint8_t *e = CLIP_IDX ? CLIP_IDX[c] : 0;           /* R246's clip cache holds it (fresh recordings) */
        if (e && e[0] && *(const int16_t *)(e + 6) == c) {
            const int16_t *src = (const int16_t *)(*(uint8_t *const *)(e + 0x10) + t * 0x10000);
            for (int k2 = 0; k2 < CHUNK; k2++) s->data[k2] = src[k2];
        } else {
            Y_LSEEK(TAPE_FD, TRACK_BASE[t] + c * 0x10000, 0);
            Y_READ(TAPE_FD, s->data, 0x10000);
        }
        tm_mask_clips(t, c, s->data);
#endif
        if (s->gen == gen) { s->state = 2; s->refresh = 0; }     /* reassigned meanwhile: stays wanted */
        tm_loads++;
        tm_svc_busy = 0;
        return 1;
    }
    tm_svc_busy = 0;
    return 0;
}
