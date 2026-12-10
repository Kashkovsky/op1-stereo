/* Host test: a stereo take on a linked pair through R246's own recorder (kennel/kn_rec.c).
 *   cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I tests/stereo \
 *      -I ext/kennel/synth_sdk tests/stereo/pairs_rec_test.c -o /tmp/pairs_rec_test
 *
 * tests/stereo/model_r246_rec.h stands in for R246's tape_record_block: the same five stages and the same state
 * between calls. The checks are on what the tape gets. The one that matters is the comparison: a pair take's odd
 * lane must hold what a mono take of the left side holds, and its even lane what a mono take of the right side
 * holds, with the same extent, dirty lanes, flush requests and written position. "Mono take" means the same model
 * driven the same way with one lane, which is exactly what R246 does with the hook out of L1.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "model_r246_rec.h"
#include "../../ext/kennel/synth_sdk/kennel/kn_l1rt.c"         /* the host L1 image the two pokes go into */

m_rec m_r;

/* ---- the firmware kennel/kn_rec.c talks to ---- */
static int stefan_live, stefan_calls, stock_calls;
static const void *stefan_bus;
static void stefan_rec(void *b) { stefan_calls++; stefan_bus = b; }
/* the lane buses R246's routine was handed, with the track it was told to write: the hand-computed fixture reads
 * these instead of the tape, so what it pins is kn_rec.c's arithmetic and nothing of the model's */
static int cap_on, cap_n;
static int16_t cap_bus[4][64];
static uint32_t cap_sel[4];
static void stock(void *b)
{
    stock_calls++;
    if (cap_on && cap_n < 4) { memcpy(cap_bus[cap_n], b, sizeof cap_bus[0]); cap_sel[cap_n] = m_r.sel; cap_n++; }
    m_rec_block(b);
}
/* the three buffers R246 points its input-frames local at, here the test's own (kn_rec.c KN_REC_FRAMES_OK) */
static int32_t rx_a[128], rx_b[128], rx_usb[128];
#define KN_REC_FRAMES_OK(a) ((a) == (uint32_t)(uintptr_t)rx_a || (a) == (uint32_t)(uintptr_t)rx_b \
                          || (a) == (uint32_t)(uintptr_t)rx_usb)
static uint32_t host_in_mode, host_in_src = 1;                  /* mode 0, line in */
#define REC_STOCK(b)  stock(b)
#define TAPE_RUN      m_r.run
#define SEL_TRACK     m_r.sel
#define POS_WRITTEN   m_r.written
#define GAIN_TO       m_r.gain[0]
#define REC_STARTED   m_r.started
#define REC_PHASE     m_r.phase
#define REC_DIR       m_r.dir
#define REC_NODE      m_r.node
#define WIN_TAIL      (m_r.win + (M_WIN - M_TAIL))
#define INPUT_MODE    host_in_mode
#define INPUT_SOURCE  host_in_src
#define STEFAN_LIVE   stefan_live
#define STEFAN_REC(b) stefan_rec(b)
#include "../../ext/kennel/synth_sdk/kennel/kn_rec.c"

volatile uint8_t kn_pair_link;
kn_side_t kn_side;
volatile uint8_t kn_side_ran, kn_side_shed;
volatile uint32_t tm_cyc, tm_blocks, tm_loads, tm_rec_written, tm_rec_missed;   /* tape/tm.c, for kn_rec_stats */
volatile uint8_t tm_on;

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* R246's two CALL sites in kennel/kn_l1rt.c's host L1 image (kennel/kn_rec.c's site table) */
#define SITE_A 0xFFA0217Au
#define SITE_B 0xFFA02DCAu
static const uint8_t orig_a[4] = { 0x00, 0xE3, 0xDD, 0x20 }, orig_b[4] = { 0x00, 0xE3, 0xB5, 0x1A };
static void l1_reset(void)
{
    memset(kn_l1rt_host_l1, 0x11, sizeof kn_l1rt_host_l1);
    memcpy(kn_l1rt_host_l1 + (SITE_A - 0xFFA00000u), orig_a, 4);
    memcpy(kn_l1rt_host_l1 + (SITE_B - 0xFFA00000u), orig_b, 4);
    kn_l1rt_host_blocks = 0; kn_l1rt_host_fail_write = -1;
}
static int l1_stock(void)
{
    return !memcmp(kn_l1rt_host_l1 + (SITE_A - 0xFFA00000u), orig_a, 4)
        && !memcmp(kn_l1rt_host_l1 + (SITE_B - 0xFFA00000u), orig_b, 4);
}

static uint32_t rng = 20261210;
static int32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return (int32_t)(rng >> 1); }
static int16_t r16(void) { return (int16_t)(rnd() >> 14); }
/* a codec frame word: the sample in the top 16 bits, as the RX frames hold it */
static int32_t up16(int16_t v) { return (int32_t)((uint32_t)(uint16_t)v << 16); }

/* ---- a take: a head path and, per block, the bus, the slot FX's differences and the input frames ---- */
#define NB 40
#define FIRST_CHUNK 2
typedef struct {
    int32_t step;                                                /* head advance per block, 1/64 sample */
    int nblk, start_blk, stop_blk;                               /* run == 1 from start_blk up to stop_blk */
    int32_t head0;
    int flip_at;                                                 /* block at which the rate's sign flips (-1: never) */
    int unloaded;                                                /* a node index whose chunk is not loaded (-1: none) */
    uint8_t loop_on; int32_t loop_in, loop_out;
} take;
static int16_t bus[NB][64], win0[M_WIN];
static int32_t sdl[NB][64], sdr[NB][64];
static int32_t frames[NB][128];
static int side_fx, side_in;

/* the slot FX's side differences for this block, as kn_side.h leaves them */
static void side_set(int b)
{
    if (side_fx) {
        memcpy(kn_side.dl, sdl[b], sizeof kn_side.dl);
        memcpy(kn_side.dr, sdr[b], sizeof kn_side.dr);
        kn_side.now = kn_side.prev = KN_SIDE_FX;                 /* steady: no fade in or out */
    } else {
        memset(kn_side.dl, 0, sizeof kn_side.dl);
        memset(kn_side.dr, 0, sizeof kn_side.dr);
        kn_side.now = kn_side.prev = KN_SIDE_NONE;
    }
}

static void gen(void)
{
    for (int i = 0; i < M_WIN; i++) win0[i] = (int16_t)(r16() >> 3);
    for (int b = 0; b < NB; b++)
        for (int i = 0; i < 64; i++) {
            bus[b][i] = r16();
            sdl[b][i] = r16() >> 2; sdr[b][i] = r16() >> 2;
            frames[b][2 * i] = up16(r16()); frames[b][2 * i + 1] = up16(r16());
        }
}

/* the state R246 and the hook start a run from */
static void rec_reset(m_tape *t, const take *k)
{
    memset(&m_r, 0, sizeof m_r);
    m_tape_init(t, FIRST_CHUNK, k->unloaded);
    m_r.tape = t;
    m_r.lvl[0] = m_r.lvl[1] = 0x6000;
    m_r.dir = 0x800;
    m_r.head = k->head0;
    m_r.written = k->head0 - 0x800;
    m_r.phase = 0x1280;
    m_r.rate = 0x1000;
    m_r.loop_on = k->loop_on; m_r.loop_in = k->loop_in; m_r.loop_out = k->loop_out;
    m_ext_reset();
    for (int i = 0; i < M_WIN; i++) m_r.win[i] = win0[i];        /* a window left by whatever came before */
    take_lanes = 0;
    kn_rec_lanes = 0;
    kn_rec_skip = 0;
}

/* one block of a run: set the inputs, then call the hook (which is what R246's CALL reaches) */
static void run_block(const take *k, int b, const int16_t *b_in)
{
    m_r.run = (uint32_t)(b >= k->start_blk && b < k->stop_blk ? 1 : 2);
    if (k->flip_at >= 0 && b >= k->flip_at) { m_r.rate = -0x1000; m_r.neg[0] = m_r.neg[1] = 0; }
    side_set(b);
    /* the frames where R246 puts them: the codec RX ping-pong, a different half each block */
    int32_t *rx = 0;
    if (side_in) { rx = b & 1 ? rx_b : rx_a; memcpy(rx, frames[b], sizeof rx_a); }
    kn_rec_block((void *)b_in, rx);
    m_r.head += k->flip_at >= 0 && b >= k->flip_at ? -k->step : k->step;
}

/* the pair run: the hook with the pair linked, from the selected track sel */
static void run_pair(m_tape *t, const take *k, int sel)
{
    rec_reset(t, k);
    m_r.sel = (uint32_t)sel;
    kn_pair_link = (uint8_t)(sel < 2 ? 1 : 2);
    for (int b = 0; b < k->nblk; b++) run_block(k, b, bus[b]);
}

/* a mono run of the same model: one lane, with that lane's bus (the mono bus plus that side's difference) */
static void run_mono(m_tape *t, const take *k, int lane, int right)
{
    static int16_t one[64];
    rec_reset(t, k);
    m_r.sel = (uint32_t)lane;
    kn_pair_link = 0;
    for (int b = 0; b < k->nblk; b++) {
        for (int i = 0; i < 64; i++) {
            int32_t d = 0;
            if (side_fx) d += right ? sdr[b][i] : sdl[b][i];
            if (side_in) {
                const int32_t s = ((frames[b][2 * i] >> 16) - (frames[b][2 * i + 1] >> 16)) >> 1;
                d += right ? -s : s;
            }
            one[i] = kn_side_sat(bus[b][i] + d);
        }
        run_block(k, b, one);
    }
}

typedef struct { int32_t ext[2], written; uint16_t seam; uint8_t flush[M_NODES], dirty[M_NODES]; } snap;
static void take_snap(snap *s, m_tape *t)
{
    s->ext[0] = m_r.ext[0]; s->ext[1] = m_r.ext[1]; s->written = m_r.written; s->seam = m_r.seam;
    for (int i = 0; i < M_NODES; i++) { s->flush[i] = t->n[i].flush; s->dirty[i] = (uint8_t)t->n[i].dirty; }
}

/* a pair take against two mono takes of its sides */
static void compare(const char *name, const take *k, int sel)
{
    static m_tape tp, tl, tr;
    const int odd = sel & ~1;
    snap sp, sl, sr;
    run_pair(&tp, k, sel);          take_snap(&sp, &tp);
    const uint8_t lanes = kn_rec_lanes;
    run_mono(&tl, k, odd, 0);       take_snap(&sl, &tl);
    run_mono(&tr, k, odd + 1, 1);   take_snap(&sr, &tr);

    CHECK(m_lane_eq(&tp, odd, &tl, odd), "%s: the odd lane is not a mono take of the left side", name);
    CHECK(m_lane_eq(&tp, odd + 1, &tr, odd + 1), "%s: the even lane is not a mono take of the right side", name);
    for (int l = 0; l < 4; l++)
        if (l != odd && l != odd + 1) CHECK(m_lane_silent(&tp, l), "%s: lane %d was written", name, l);
    CHECK(sp.ext[0] == sl.ext[0] && sp.ext[1] == sl.ext[1], "%s: extent %d..%d, mono %d..%d", name,
          sp.ext[0], sp.ext[1], sl.ext[0], sl.ext[1]);
    CHECK(sp.ext[0] == sr.ext[0] && sp.ext[1] == sr.ext[1], "%s: extent differs from the right side's", name);
    CHECK(sp.written == sl.written && sp.written == sr.written, "%s: written position differs", name);
    for (int i = 0; i < M_NODES; i++) {
        CHECK(sp.flush[i] == sl.flush[i], "%s: node %d flush %d, mono %d", name, i, sp.flush[i], sl.flush[i]);
        CHECK(sp.dirty[i] == (uint8_t)(sl.dirty[i] | sr.dirty[i]), "%s: node %d dirty %#x, mono %#x | %#x", name, i,
              sp.dirty[i], sl.dirty[i], sr.dirty[i]);
    }
    CHECK(sp.seam == (uint16_t)(3u << odd), "%s: seam mask %#x, want %#x", name, sp.seam, 3u << odd);
    CHECK(m_r.panics == 0, "%s: the resampler's assert tripped", name);
    if (k->stop_blk > k->start_blk) CHECK(lanes == (uint8_t)(3u << odd), "%s: lanes %#x, want %#x", name, lanes,
                                          3u << odd);
}

int main(void)
{
    gen();
    l1_reset();
    static m_tape tp, tl, tr;
    const take plain = { 0x1000, 20, 2, 18, FIRST_CHUNK * M_CHUNK * 64 + 0x800, -1, -1, 0, 0, 0 };

    /* 1. the plain pair take, from either track of either pair, with every stereo source on and off */
    for (int s = 0; s < 4; s++) {
        side_fx = s & 1; side_in = s >> 1 & 1;
        char nm[48]; snprintf(nm, sizeof nm, "plain fx=%d in=%d", side_fx, side_in);
        for (int sel = 0; sel < 4; sel++) compare(nm, &plain, sel);
    }

    /* 2. every speed, forward, and a reverse take */
    side_fx = 1; side_in = 1;
    for (int sp = 0; sp < 5; sp++) {
        static const int32_t step[5] = { 0x400, 0x800, 0x1000, 0x1800, 0x2000 };   /* 0.25x .. 2x */
        take k = plain; k.step = step[sp];
        char nm[48]; snprintf(nm, sizeof nm, "speed %#x", step[sp]);
        compare(nm, &k, 0);
    }
    { take k = plain; k.head0 = (FIRST_CHUNK + 5) * M_CHUNK * 64; k.flip_at = 8;
      compare("reverse mid-take", &k, 2); }

    /* 3. over a chunk boundary, so the node cache is dropped and looked up again mid-block */
    { take k = plain; k.head0 = (FIRST_CHUNK + 1) * M_CHUNK * 64 - 40 * 64; k.step = 0x1000; k.nblk = 30;
      k.stop_blk = 28; compare("chunk boundary", &k, 0); }

    /* 4. an own loop: the write position wraps at the loop's end */
    { take k = plain; k.loop_on = 1; k.loop_in = FIRST_CHUNK * M_CHUNK; k.loop_out = FIRST_CHUNK * M_CHUNK + 700;
      k.head0 = FIRST_CHUNK * M_CHUNK * 64 + 0x800; compare("own loop", &k, 0); }

    /* 5. a chunk that is not loaded: R246 drops the rest of the block, on both lanes */
    { take k = plain; k.unloaded = 1; k.head0 = (FIRST_CHUNK + 1) * M_CHUNK * 64 - 40 * 64; k.nblk = 30;
      k.stop_blk = 28; compare("unloaded chunk", &k, 0); }

    /* 6. punch: two takes in one run, each latching its own lanes */
    { take k = plain;
      side_fx = 1; side_in = 0;
      rec_reset(&tp, &k); m_r.sel = 0; kn_pair_link = 1;
      for (int b = 0; b < 20; b++) { m_r.run = (uint32_t)((b >= 2 && b < 8) || (b >= 11 && b < 17) ? 1 : 2);
          side_set(b);
          kn_rec_block((void *)bus[b], 0);
          m_r.head += k.step; }
      CHECK(kn_rec_lanes == 3, "punch: lanes %#x", kn_rec_lanes);
      CHECK(!m_lane_silent(&tp, 0) && !m_lane_silent(&tp, 1), "punch: a lane is empty");
      CHECK(m_lane_silent(&tp, 2) && m_lane_silent(&tp, 3), "punch: tracks 3 and 4 were written"); }

    /* 7. not linked: one call, and the lane is what R246 alone writes */
    { take k = plain;
      side_fx = 1; side_in = 1;
      rec_reset(&tp, &k); m_r.sel = 0; kn_pair_link = 0; stock_calls = 0;
      for (int b = 0; b < k.nblk; b++) run_block(&k, b, bus[b]);
      const int calls = stock_calls;
      rec_reset(&tr, &k); m_r.sel = 0; kn_pair_link = 0;
      for (int b = 0; b < k.nblk; b++) run_block(&k, b, bus[b]);
      CHECK(calls == k.nblk, "unlinked: %d stock calls for %d blocks", calls, k.nblk);
      CHECK(m_lane_eq(&tp, 0, &tr, 0), "unlinked: not reproducible");
      CHECK(m_lane_silent(&tp, 1), "unlinked: the partner lane was written");
      CHECK(kn_rec_lanes == 0, "unlinked: lanes %#x", kn_rec_lanes); }

    /* 8. a pair with no side at all gets the bus on both lanes, and the odd lane is a stock mono take */
    { take k = plain;
      side_fx = 0; side_in = 0;
      run_pair(&tp, &k, 0);
      rec_reset(&tl, &k); m_r.sel = 0; kn_pair_link = 0;
      for (int b = 0; b < k.nblk; b++) run_block(&k, b, bus[b]);
      CHECK(m_lane_eq(&tp, 0, &tl, 0), "centred: the odd lane is not a stock take");
      CHECK(m_lane_eq(&tp, 1, &tl, 0), "centred: the lanes differ"); }

    /* 9. the input: the mic is never split, Ear has no side, and a centred input has none either */
    { take k = plain;
      side_fx = 0; side_in = 1;
      host_in_src = 0;                                             /* mic */
      run_pair(&tp, &k, 0);
      CHECK(m_lane_eq(&tp, 0, &tp, 1), "mic: the lanes differ");
      host_in_src = 1; host_in_mode = 1;                           /* Ear */
      run_pair(&tl, &k, 0);
      CHECK(m_lane_eq(&tl, 0, &tl, 1), "Ear: the lanes differ");
      host_in_mode = 0;
      run_pair(&tr, &k, 0);
      CHECK(!m_lane_eq(&tr, 0, &tr, 1), "line in: the lanes are the same");
      for (int b = 0; b < NB; b++) for (int i = 0; i < 64; i++) frames[b][2 * i + 1] = frames[b][2 * i];
      run_pair(&tp, &k, 0);
      CHECK(m_lane_eq(&tp, 0, &tp, 1), "centred input: the lanes differ");
      gen(); }

    /* 10. STEFAN live: the dispatcher hands the block over and touches nothing of R246's */
    { take k = plain;
      side_fx = 1; side_in = 1;
      rec_reset(&tp, &k); m_r.sel = 1; kn_pair_link = 1; stefan_live = 1; stefan_calls = stock_calls = 0;
      for (int b = 0; b < k.nblk; b++) run_block(&k, b, bus[b]);
      CHECK(stefan_calls == k.nblk && stock_calls == 0, "STEFAN: %d of %d blocks", stefan_calls, k.nblk);
      /* STEFAN's writer takes one bus and no frames, so a STEFAN take of the external input stays centred: the
       * block it is handed is R246's own bus, never a split lane bus (docs/stereo/stereo-pairs.md). */
      CHECK(stefan_bus == (const void *)bus[k.nblk - 1], "STEFAN: the bus was split before it got there");
      CHECK(m_r.sel == 1 && m_r.written == k.head0 - 0x800 && !m_r.started, "STEFAN: R246's state moved");
      CHECK(m_lane_silent(&tp, 0) && m_lane_silent(&tp, 1), "STEFAN: a lane was written");
      stefan_live = 0; }

    /* 11. what each word the hook puts back is for. One take that drifts the resampler's phase (a speed whose
     *     division is not exact), crosses a chunk boundary and flips direction, so every word is in play. */
    { static const char *const what[7] = { "written position", "resampler phase", "direction latch", "record node",
                                           "gain target", "take started", "filter history" };
        take k = plain;
        k.step = 0x0A00;                                         /* 40 samples a block: the phase does not come back */
        k.head0 = (FIRST_CHUNK + 1) * M_CHUNK * 64 - 300 * 64;   /* the take crosses into the next chunk */
        k.nblk = 24; k.start_blk = 2; k.stop_blk = 22; k.flip_at = 14;
        side_fx = 1; side_in = 1;
        run_pair(&tp, &k, 0);
        snap good; take_snap(&good, &tp);
        const int32_t good_lookups = m_r.lookups;
        CHECK(good_lookups > 2, "the take never looked a node up");
        for (int bit = 0; bit < 7; bit++) {
            rec_reset(&tl, &k); m_r.sel = 0; kn_pair_link = 1; kn_rec_skip = (uint8_t)(1u << bit);
            for (int b = 0; b < k.nblk; b++) run_block(&k, b, bus[b]);
            snap bad; take_snap(&bad, &tl);
            const int same_audio = m_lane_eq(&tp, 0, &tl, 0) && m_lane_eq(&tp, 1, &tl, 1);
            const int same = same_audio && bad.ext[0] == good.ext[0] && bad.ext[1] == good.ext[1]
                           && bad.written == good.written && m_r.panics == 0;
            if (bit == 3) {
                /* The node is a cache, not state the audio depends on: R246 checks the offset against the chunk
                 * and looks a node up again when it is out of range, so a stale one costs a lookup in the audio
                 * ISR and a flush request, and corrupts nothing. */
                CHECK(same, "skipping the %s changed the take", what[bit]);
                CHECK(m_r.lookups > good_lookups, "skipping the %s cost no extra lookup", what[bit]);
            } else {
                CHECK(!same, "skipping the %s changed nothing", what[bit]);
            }
            kn_rec_skip = 0;
        } }

    /* 12. hand-computed: the odd lane gets L, the even lane R, and each lane saturates on its own.
     *     R246's fold is a saturating sum halved into the bus, so a source at L = +a, R = -a leaves the bus at 0
     *     and the halved difference is a: the odd lane's bus must read +a and the even lane's -a. */
    { take k = plain; k.nblk = 6; k.start_blk = 2; k.stop_blk = 6;
      side_fx = 0; side_in = 1; host_in_mode = 0; host_in_src = 1;
      struct { const char *name; int l, r, bus, dl, dr, want0, want1; } f[] = {
          { "a hard-panned pair",   1000,  -1000,     0,    0,    0,  1000, -1000 },
          { "left only",            2000,      0,  1000,    0,    0,  2000,     0 },
          { "right only",              0,  -4000, -2000,    0,    0,     0, -4000 },
          { "centred",              1500,   1500,  1500,    0,    0,  1500,  1500 },
          { "the slot FX's side",      0,      0,   100,  500, -700,   600,  -600 },
          { "both sources",          600,   -600,   200,  500, -700,  1300, -1100 },
          { "the odd lane clips",   2000,  -2000, 32000,    0,    0, 32767, 30000 },
          { "the even lane clips", -2000,   2000,-32000,    0,    0,-32768,-30000 },
      };
      for (int c = 0; c < (int)(sizeof f / sizeof f[0]); c++) {
          static int16_t one[64];
          side_fx = f[c].dl || f[c].dr;
          for (int i = 0; i < 64; i++) {
              one[i] = (int16_t)f[c].bus;
              rx_a[2 * i] = up16((int16_t)f[c].l); rx_a[2 * i + 1] = up16((int16_t)f[c].r);
              sdl[2][i] = f[c].dl; sdr[2][i] = f[c].dr;
          }
          rec_reset(&tp, &k); m_r.sel = 0; kn_pair_link = 1;
          for (int b = 0; b < 3; b++) {                          /* block 2 is the take's first, and the one read */
              m_r.run = (uint32_t)(b >= k.start_blk ? 1 : 2);
              if (b == k.start_blk) { cap_on = 1; cap_n = 0; }
              side_set(2);
              kn_rec_block((void *)one, rx_a);
              m_r.head += k.step;
          }
          cap_on = 0;
          CHECK(cap_n == 2, "%s: %d calls", f[c].name, cap_n);
          CHECK(cap_sel[0] == 0 && cap_sel[1] == 1, "%s: tracks %u then %u", f[c].name, cap_sel[0], cap_sel[1]);
          CHECK(cap_bus[0][0] == f[c].want0 && cap_bus[0][63] == f[c].want0,
                "%s: the odd lane got %d, want %d", f[c].name, cap_bus[0][0], f[c].want0);
          CHECK(cap_bus[1][0] == f[c].want1 && cap_bus[1][63] == f[c].want1,
                "%s: the even lane got %d, want %d", f[c].name, cap_bus[1][0], f[c].want1);
      }
      gen(); side_fx = 0; side_in = 0; }

    /* 13. the frames pointer: only R246's own three buffers are read, and anything else is counted */
    { take k = plain; k.nblk = 5; k.start_blk = 2; k.stop_blk = 5;
      static int16_t one[64];
      static int32_t other[128];
      side_fx = 0; side_in = 1; host_in_mode = 0; host_in_src = 1;
      int32_t *const buf[4] = { rx_a, rx_b, rx_usb, other };
      for (int i = 0; i < 64; i++) one[i] = 0;
      for (int c = 0; c < 4; c++) {
          for (int i = 0; i < 64; i++) { buf[c][2 * i] = up16(1000); buf[c][2 * i + 1] = up16(-1000); }
          rec_reset(&tp, &k); m_r.sel = 0; kn_pair_link = 1;
          uint32_t bad0 = 0;
          for (int b = 0; b < 3; b++) { m_r.run = (uint32_t)(b >= 2 ? 1 : 2); side_set(0);
                                        if (b == 2) { cap_on = 1; cap_n = 0; bad0 = kn_rec_badptr; }
                                        kn_rec_block((void *)one, buf[c]); m_r.head += k.step; }
          cap_on = 0;
          const int split = cap_bus[0][0] == 1000 && cap_bus[1][0] == -1000;
          CHECK(c < 3 ? split : !split, "buffer %d: split %d", c, split);
          CHECK(kn_rec_badptr - bad0 == (c < 3 ? 0u : 1u), "buffer %d: %u refused", c, kn_rec_badptr - bad0);
      }
      CHECK(KN_REC_RX_A == 0xFF800370u && KN_REC_RX_B == 0xFF800570u && KN_REC_RX_USB == 0x01AB2E2Cu,
            "the three buffer addresses the dump gave");
      gen(); side_in = 0; }

    /* 14. the counters devupd's STATS command reads (devupd/du.h DU_STATS, group 0) */
    { uint32_t w[KN_REC_STATS_N + 1];
      CHECK(kn_rec_stats(w, KN_REC_STATS_N - 1) == -1, "a reply too small for the group: refused");
      kn_rec_cyc = 1234; kn_rec_blocks = 56; kn_rec_badptr = 7;
      kn_rec_lanes = 3; kn_pair_link = 2; tm_on = 1;
      tm_cyc = 11; tm_blocks = 12; tm_loads = 13; tm_rec_written = 14; tm_rec_missed = 15;
      kn_rec_hook(KN_REC_PAIRS, 1);
      CHECK(kn_rec_stats(w, KN_REC_STATS_N) == KN_REC_STATS_N, "every word fits");
      CHECK(w[0] == 1 && w[1] == 1 && w[2] == 0, "the hook's own three: %u %u %u", w[0], w[1], w[2]);
      CHECK(w[3] == 1234 && w[4] == 56 && w[5] == 7, "the pair writer's: %u %u %u", w[3], w[4], w[5]);
      CHECK(w[6] == (3u | 2u << 8 | 1u << 16), "lanes, link and STEFAN packed: %#x", w[6]);
      CHECK(w[7] == 11 && w[8] == 12 && w[9] == 13 && w[10] == 14 && w[11] == 15, "STEFAN's five");
      kn_rec_hook(KN_REC_PAIRS, 0);
      kn_rec_lanes = 0; kn_pair_link = 0; tm_on = 0; }

    /* 15. the hook's install, through the real L1 path: one poke pair for either owner, out again when both let go.
     *     stefan_guard_test.c carries the refusals and the rollbacks. */
    { l1_reset();
      CHECK(l1_stock(), "install: R246's bytes to start with");
      CHECK(!kn_rec_hook(KN_REC_PAIRS, 1) && !l1_stock(), "install: pairs");
      CHECK(!kn_rec_hook(KN_REC_STEFAN, 1) && !l1_stock(), "install: STEFAN too");
      CHECK(!kn_rec_hook(KN_REC_PAIRS, 0) && !l1_stock(), "install: STEFAN still wants it");
      CHECK(!kn_rec_hook(KN_REC_STEFAN, 0) && l1_stock(), "install: out again");
      CHECK(kn_rec_state[0] == 0 && kn_rec_state[1] == 0, "install: state %d %d", kn_rec_state[0], kn_rec_state[1]);
      CHECK(!kn_rec_hook(KN_REC_OWNERS, 1) && l1_stock(), "install: an owner out of range"); }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
