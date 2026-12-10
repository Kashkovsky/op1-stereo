/* Host test: STEFAN's take on a linked pair (tape/tm.c tm_record, tm_pair_follow).
 *   cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I tests/stereo \
 *      -I ext/kennel/synth_sdk tests/stereo/stefan_rec_test.c -o /tmp/stefan_rec_test
 * A model of R246's tape cache stands in for the firmware: nodes of four 64 KiB lanes found through the chunk index
 * (loaded flag, chunk, data), the take's extent (widen / reset) and the chunk queue. Checks are on what the tape gets:
 * each lane's samples, the nodes' dirty lanes and the take's extent.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int16_t rec_level = 0x6000;
uint8_t **clip_idx;
uint32_t input_mode;
static int32_t ext_lo, ext_hi;
static void r_add(int32_t p) { if (p < ext_lo) ext_lo = p; if (p > ext_hi) ext_hi = p; }
static void r_rst(void) { ext_lo = 0x7FFFFFFF; ext_hi = (int32_t)0x80000000; }
static void q_clip(int c) { (void)c; }
static void r_stock(void *b) { (void)b; }
#define REC_LEVEL  rec_level
#define QUEUE_CLIP q_clip
#define RANGE_ADD  r_add
#define RANGE_RST  r_rst
#define REC_STOCK  r_stock
#define INPUT_MODE input_mode
#define CLIP_IDX   clip_idx
#define TM_REC_HOST
#include "../../ext/kennel/synth_sdk/tape/tm.c"
#include "ref_tm_record_332.h"
#include "../../ext/kennel/synth_sdk/kennel/kn_side.c"

uint8_t host_tm_xport[0x80]; int32_t host_tm_loop[2]; uint8_t host_tm_loopon; int16_t host_tm_out[2][64];
int host_tm_read(int t, int chunk, int16_t *dst) { (void)t; (void)chunk; (void)dst; return 0; }
volatile uint8_t kn_pair_link;
volatile uint8_t kn_rec_lanes;                           /* kennel/kn_rec.c: the lanes the take wrote */
int16_t kn_side_host_tape[2][KN_SIDE_N], kn_side_host_vol[4], kn_side_host_lev[4], kn_side_host_pan[4], kn_side_host_tl;
int32_t kn_side_host_track;

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the cache model: NN nodes, chunks 0..NN-1 (chunk 3 can be unloaded) ---- */
#define NN 6
#define LANE 0x8000                                        /* samples */
typedef struct { uint8_t hdr[0x20] __attribute__((aligned(8))); int16_t *d; } node_t;
typedef struct { node_t n[NN]; } tape_t;
static uint8_t *idx[TM_CHUNKS];
static void tape_new(tape_t *t) { for (int c = 0; c < NN; c++) { t->n[c].d = malloc(4 * LANE * 2); memset(t->n[c].hdr, 0, 0x20); } }
static int16_t *lane(tape_t *t, int c, int l) { return t->n[c].d + l * LANE; }
static void tape_copy(tape_t *dst, const tape_t *src) { for (int c = 0; c < NN; c++) { memcpy(dst->n[c].d, src->n[c].d, 4 * LANE * 2); memcpy(dst->n[c].hdr, src->n[c].hdr, 0x20); } }
static void tape_use(tape_t *t, int unloaded)              /* the chunk index points at t's nodes */
{
    clip_idx = idx;
    for (int c = 0; c < NN; c++) {
        uint8_t *h = t->n[c].hdr;
        h[0] = c != unloaded; *(int16_t *)(h + 6) = (int16_t)c; *(uint8_t **)(h + 0x10) = (uint8_t *)t->n[c].d;
        idx[c] = h;
    }
}
static int lanes_equal(tape_t *a, tape_t *b, int l, int lb) { for (int c = 0; c < NN; c++) if (memcmp(lane(a, c, l), lane(b, c, lb), LANE * 2)) return 0; return 1; }
static uint16_t dirty(tape_t *t) { uint16_t m = 0; for (int c = 0; c < NN; c++) m |= *(uint16_t *)(t->n[c].hdr + 4) | (uint16_t)(t->n[c].hdr[2] << 8); return m; }

static uint32_t rng = 777;
static int32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return (int32_t)(rng >> 1); }
static int16_t r16(void) { return (int16_t)(rnd() >> 15); }

/* ---- a take: blocks of bus (and the slot FX's differences) along a head path ---- */
typedef struct { int64_t step; int32_t lo, hi; int nblk; int32_t start; } take_t;
#define NB 60
static int16_t bus[NB][64];
static int32_t dl[NB][64], dr[NB][64];
static void take_data(void)
{
    for (int b = 0; b < NB; b++) for (int i = 0; i < 64; i++) {
        bus[b][i] = r16();
        dl[b][i] = (rnd() % 80001) - 40000; dr[b][i] = (rnd() % 80001) - 40000;   /* past full scale too */
    }
}
/* which input each block records: 0 the bus, 1 / 2 the left / right side as a mono take would get it */
static void run_take(const take_t *tk, int sel, int input, int side, void (*rec)(const volatile int16_t *))
{
    const int64_t lo = (int64_t)tk->lo << 32, hi = (int64_t)tk->hi << 32;
    int64_t h = (int64_t)tk->start << 32;
    tm_sel = (uint8_t)sel;
    *(int32_t *)host_tm_xport = 1;                         /* MODE: recording */
    for (int b = 0; b < tk->nblk; b++) {
        int16_t in[64];
        for (int i = 0; i < 64; i++)
            in[i] = input == 0 ? bus[b][i] : kn_side_sat(bus[b][i] + (input == 1 ? dl[b][i] : dr[b][i]));
        kn_side.prev = kn_side.now = side ? KN_SIDE_FX : KN_SIDE_NONE;
        for (int i = 0; i < 64; i++) { kn_side.dl[i] = dl[b][i]; kn_side.dr[i] = dr[b][i]; }
        rec_h0[sel] = h; rec_step[sel] = tk->step; rec_lo[sel] = lo; rec_hi[sel] = hi;
        rec(in);
        for (int i = 0; i < 64; i++) { h += tk->step; if (h >= hi) h -= hi - lo; else if (h < lo) h += hi - lo; }
    }
    *(int32_t *)host_tm_xport = 0;                         /* stop: the take ends */
    rec(bus[0]);
}
#define FULL_HI (TM_CHUNKS * CHUNK)
static const take_t takes[] = {
    { (int64_t)1 << 31, 0, FULL_HI, NB, 70000 },                       /* 0.5x (the box filter), no own loop */
    { (int64_t)1 << 32, 0, FULL_HI, NB, 40000 },                       /* 1x */
    { ((int64_t)1 << 32) * 23 / 10, 50000, 53000, NB, 51000 },         /* 2.3x around an own loop of 3000 samples */
    { -((int64_t)1 << 32), 0, FULL_HI, NB, 132000 },                   /* reverse, into chunk 3 */
    { ((int64_t)1 << 32) * 37 / 10, 90000, 140000, NB, 95000 },        /* 3.7x, a long own loop */
    { -((int64_t)1 << 32) * 3 / 2, 0, FULL_HI, NB, 1000 },             /* reverse into the tape's start: the take ends */
};
#define NT (int)(sizeof takes / sizeof takes[0])

int main(void)
{
    tape_t s0, p, m;
    tape_new(&s0); tape_new(&p); tape_new(&m);
    for (int c = 0; c < NN; c++) for (int l = 0; l < 4; l++) for (int i = 0; i < LANE; i++) lane(&s0, c, l)[i] = (int16_t)(r16() / 4);

    /* 1. a pair take writes each lane exactly as a mono take of its side: left = bus + dl, right = bus + dr. Either
     *    track of the pair active, each speed, loop and direction, an unloaded chunk skipped on both */
    for (int k = 0; k < NT; k++) {
        take_data();
        const int unl = k == 3 ? 3 : -1, sel = k & 1;
        tape_copy(&p, &s0); tape_use(&p, unl);
        kn_pair_link = 1; r_rst();
        run_take(&takes[k], sel, 0, 1, tm_record);
        const int32_t plo = ext_lo, phi = ext_hi; const uint8_t lanes = kn_rec_lanes;
        tape_copy(&m, &s0); tape_use(&m, unl);
        kn_pair_link = 0; kn_rec_lanes = 0;
        r_rst(); run_take(&takes[k], 0, 1, 1, tm_record); const int32_t llo = ext_lo, lhi = ext_hi;
        r_rst(); run_take(&takes[k], 1, 2, 1, tm_record); const int32_t rlo = ext_lo, rhi = ext_hi;
        CHECK(lanes_equal(&p, &m, 0, 0) && lanes_equal(&p, &m, 1, 1), "take %d: each lane = a mono take of its side", k);
        CHECK(lanes_equal(&p, &s0, 2, 2) && lanes_equal(&p, &s0, 3, 3), "take %d: tracks 3, 4 untouched", k);
        CHECK(dirty(&p) == dirty(&m) && (dirty(&p) & 0xF) == 3 && lanes == 3, "take %d: lanes 1, 2 dirty and written (%x, %x)", k, dirty(&p), lanes);
        CHECK(plo == (llo < rlo ? llo : rlo) && phi == (lhi > rhi ? lhi : rhi) && plo == llo && phi == lhi,
              "take %d: the extent is each side's (%d..%d)", k, plo, phi);
        if (takes[k].hi == FULL_HI) {                      /* no own loop: nothing outside the extent changes */
            int out = 1;
            for (int c = 0; c < NN; c++) for (int l = 0; l < 2; l++) for (int i = 0; i < LANE; i++) {
                const int32_t pos = c * LANE + i;
                if ((pos < plo || pos > phi) && lane(&p, c, l)[i] != lane(&s0, c, l)[i]) out = 0;
            }
            CHECK(out && plo <= phi, "take %d: no sample outside the take's range changes", k);
        }
    }

    /* 2. no slot FX side this block, or Ear (the bus is the master's mono): both lanes get the bus, centred */
    for (int ear = 0; ear < 2; ear++) {
        take_data();
        tape_copy(&p, &s0);
        for (int c = 0; c < NN; c++) memcpy(lane(&p, c, 1), lane(&p, c, 0), LANE * 2);
        tape_use(&p, -1);
        kn_pair_link = 1; input_mode = (uint32_t)ear; r_rst();
        run_take(&takes[1], 0, 0, ear, tm_record);
        CHECK(lanes_equal(&p, &p, 0, 1) && !lanes_equal(&p, &s0, 0, 0), ear ? "Ear: the bus on both lanes" : "no side: the bus on both lanes");
        input_mode = 0;
    }

    /* 3. an unlinked take (and a take on a track of the unlinked pair) is 3.3.2's, bit for bit, side or not */
    for (int k = 0; k < NT; k++) {
        take_data();
        const int unl = k == 3 ? 3 : -1, t = k == 2 ? 3 : k & 1;
        kn_pair_link = (uint8_t)(t >= 2 ? 1 : k == 4 ? 2 : 0);
        tape_copy(&p, &s0); tape_use(&p, unl); r_rst();
        run_take(&takes[k], t, 0, 1, tm_record);
        const int32_t a = ext_lo, b = ext_hi;
        tape_copy(&m, &s0); tape_use(&m, unl); r_rst();
        run_take(&takes[k], t, 0, 1, ref_tm_record_332);
        int same = 1;
        for (int l = 0; l < 4; l++) same &= lanes_equal(&p, &m, l, l);
        CHECK(same && dirty(&p) == dirty(&m) && a == ext_lo && b == ext_hi, "take %d on track %d: as 3.3.2", k, t + 1);
    }

    /* 4. the pair follows its active track: speed, loop, stop and head; mute stays per track; an unlinked pair not */
    {
        for (int t = 0; t < 4; t++) { tm_tr[t].speed = 0x10000 * (t + 1); tm_tr[t].lin = 100 * t; tm_tr[t].lout = 1000 + t; tm_tr[t].lon = (uint8_t)(t & 1);
                                      tm_tr[t].lset = (uint8_t)(t & 1); tm_tr[t].stop = (uint8_t)(t == 1); tm_tr[t].mute = (uint8_t)(t == 1); head[t] = (int64_t)(t + 7) << 32; }
        kn_pair_link = 1; tm_sel = 1;
        tm_pair_follow();
        CHECK(tm_tr[0].speed == 0x20000 && tm_tr[0].lin == 100 && tm_tr[0].lout == 1001 && tm_tr[0].lon && tm_tr[0].lset && tm_tr[0].stop &&
              head[0] == head[1] && !tm_tr[0].mute && tm_tr[1].mute, "track 2 active: track 1 follows it, mute its own");
        CHECK(tm_tr[2].speed == 0x30000 && tm_tr[3].speed == 0x40000 && head[3] != head[2], "3 + 4 unlinked: their own");
        tm_tr[2].speed = -0x8000; kn_pair_link = 3; tm_sel = 0;
        tm_pair_follow();
        CHECK(tm_tr[3].speed == -0x8000 && head[3] == head[2] && tm_tr[1].speed == tm_tr[0].speed, "another track active: each pair follows its left track");
    }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
