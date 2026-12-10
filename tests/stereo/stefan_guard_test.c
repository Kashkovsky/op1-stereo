/* Host test: the STEFAN switch (tape/tm_on.c kn_stefan_set) against a take in progress, and the record hook's two
 * owners through kennel/kn_rec.c's real install path over kennel/kn_l1rt.c's host L1 image.
 *
 * Why it matters: a toggle hands R246's record call over between STEFAN's writer and the pair writer, and changes
 * which owners want the hook in L1 at all. A take latches its lanes at its first block, so a toggle inside one
 * would leave the rest of that take with the other writer - one track of a pair at best. So kn_stefan_set refuses
 * while the tape or the album records, and the switch's row shows "stop recording first" (screens/tfscreen.c).
 * The other half of the test is the rollback: a failed L1 write must leave L1 as R246 had it and no owner wanting
 * a hook that is not there.
 * Usage: stefan_guard_test (tests/stereo/run.sh).
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- kennel/kn_l1rt.c's host L1 image stands in for the DTEST path ---- */
#include "../../ext/kennel/synth_sdk/kennel/kn_l1rt.c"

/* ---- kennel/kn_rec.c, with R246's recorder and the transport faked ---- */
#include "../../ext/kennel/synth_sdk/tape/tm.h"
#include "../../ext/kennel/synth_sdk/op1_feature_tape.h"     /* OP1_TAPE_RECORDING: what the guard asks for */
volatile uint8_t kn_pair_link;
static uint32_t host_run, host_sel, host_mode, host_src;
static int32_t host_written, host_phase, host_dir;
static uint32_t host_node;
static int16_t host_gain, host_tail[18];
static uint8_t host_started;
static int stock_calls;
static void host_stock(void *b) { (void)b; stock_calls++; }
#define REC_STOCK(b)  host_stock(b)
#define TAPE_RUN      host_run
#define SEL_TRACK     host_sel
#define POS_WRITTEN   host_written
#define GAIN_TO       host_gain
#define REC_STARTED   host_started
#define REC_PHASE     host_phase
#define REC_DIR       host_dir
#define REC_NODE      host_node
#define WIN_TAIL      host_tail
#define INPUT_MODE    host_mode
#define INPUT_SOURCE  host_src
#define STEFAN_LIVE   tm_live
#define STEFAN_REC(b) tm_rec_entry(b)
#include "../../ext/kennel/synth_sdk/kennel/kn_rec.c"

/* ---- tape/tm_on.c ---- */
kn_side_t kn_side;
volatile uint8_t kn_side_ran, kn_side_shed;
volatile uint32_t tm_cyc, tm_blocks, tm_loads, tm_rec_written, tm_rec_missed;
volatile uint8_t tm_on, tm_live, tm_rec_enable, tm_sel, tm_sel_own, tm_scrub_track, tm_hold_heads, tm_svc_busy;
volatile int32_t tm_xoff;
/* tape/tm_l1.S's block. The host build has no assembler for it, so tape/tm_on.c takes it as bytes and offsets and
 * this gives it a block of its own: that lets stefan_on run all the way to the record hook, which is where the
 * rollback under test is. The bytes themselves are never executed here. */
static uint8_t l1_block[0x348];
const uint8_t *tm_host_l1 = l1_block;
uint32_t tm_host_l1_len = sizeof l1_block, tm_host_l1_tpskip = 0x20, tm_host_l1_hloop = 0x40;
static int attached, detached;
int tm_attach(int16_t *m, int n) { (void)m; (void)n; attached++; return 0; }
int16_t *tm_detach(void) { detached++; return 0; }
void tm_rec_entry(void *bus) { (void)bus; }
tm_hloop_fn tm_hloop_l1;
void tm_hloop_c(const int16_t *d, int32_t r, int32_t st, uint32_t g, int32_t sh, int32_t *l, int32_t *rr, int16_t *o)
{ (void)d; (void)r; (void)st; (void)g; (void)sh; (void)l; (void)rr; (void)o; }
static uint8_t heap[0x200000];
static void *h_malloc(uint32_t n) { return n <= sizeof heap ? heap : 0; }
static void h_free(void *p) { (void)p; }
void *(*tm_host_malloc)(uint32_t) = h_malloc;
void (*tm_host_free)(void *) = h_free;
uint32_t tm_host_heap_free = 0x300000;
uint32_t tm_host_album;                                  /* the album state the switch's guard reads */
/* R246's two tape words, and the accessor the guard goes through, with kennel/kn_tapesvc.c's own mapping: so a case
 * below can be written as the pair of words the OP-1 really holds, the punch-quantize window included. They keep
 * the tm_host_ name tape/tm_on.c's other host stand-ins have, so a build of it that reads the run state straight
 * (as this one did before) still links against this test and fails its punch-window cases. */
uint32_t tm_host_run, tm_host_state;
int op1_tape_transport(void)
{
    if (tm_host_run == 1 || tm_host_state == 4 || tm_host_state == 5) return OP1_TAPE_RECORDING;
    if (tm_host_state == 9 || tm_host_state == 10) return OP1_TAPE_PLAYING;
    return OP1_TAPE_STOPPED;
}
void tm_host_delay(void) {}
/* tape/tm_on.c is compiled as its own translation unit (tests/stereo/run.sh): it has a static site table and poke
 * of its own for the gather-head call, and kennel/kn_rec.c has one for the two record calls.
 * (the toast the switch's row shows for this refusal is in screens/tfscreen.c; tests/stereo/run.sh greps for it) */

#define SITE_A 0xFFA0217Au
#define SITE_B 0xFFA02DCAu
#define SITE_G 0xFFA06E04u                               /* STEFAN's own site: the gather head (tape/tm_on.c) */
#define L1_ROOM_ADDR 0xFFA01D60u
#define L1_ROOM_LEN  0x348u                              /* the range STEFAN's block goes over */
static const uint8_t orig_a[4] = { 0x00, 0xE3, 0xDD, 0x20 }, orig_b[4] = { 0x00, 0xE3, 0xB5, 0x1A },
                     orig_g[4] = { 0x30, 0xE4, 0x1A, 0x00 };
static uint32_t fnv1a(const uint8_t *p, uint32_t n)      /* tape/tm_on.c's own, to set the FNV it expects */
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}
static void l1_reset(void)                               /* R246's L1 as the hook expects to find it */
{
    memset(kn_l1rt_host_l1, 0x11, sizeof kn_l1rt_host_l1);
    memcpy(kn_l1rt_host_l1 + (SITE_A - 0xFFA00000u), orig_a, 4);
    memcpy(kn_l1rt_host_l1 + (SITE_B - 0xFFA00000u), orig_b, 4);
    memcpy(kn_l1rt_host_l1 + (SITE_G - 0xFFA00000u), orig_g, 4);
    kn_stefan_expect = fnv1a(kn_l1rt_host_l1 + (L1_ROOM_ADDR - 0xFFA00000u), L1_ROOM_LEN);
    kn_l1rt_host_blocks = 0;
    kn_l1rt_host_fail_write = -1;
    kn_l1rt_host_fail_mode = 0;
}
static int site_stock(uint32_t a, const uint8_t *o) { return !memcmp(kn_l1rt_host_l1 + (a - 0xFFA00000u), o, 4); }
static int l1_stock(void) { return site_stock(SITE_A, orig_a) && site_stock(SITE_B, orig_b); }
static int room_stock(void)                              /* R246's own range, by the FNV stefan_on checked it with */
{
    return fnv1a(kn_l1rt_host_l1 + (L1_ROOM_ADDR - 0xFFA00000u), L1_ROOM_LEN) == kn_stefan_expect;
}
static void owners_clear(void) { kn_rec_hook(KN_REC_PAIRS, 0); kn_rec_hook(KN_REC_STEFAN, 0); }

int main(void)
{
    /* 1. the record hook's owners over the real install path */
    l1_reset();
    CHECK(l1_stock(), "R246's bytes to start with");
    CHECK(kn_rec_hook(KN_REC_PAIRS, 1) == 0 && !l1_stock(), "a link puts the two CALLs in");
    CHECK(kn_rec_hook(KN_REC_STEFAN, 1) == 0 && !l1_stock(), "STEFAN wants them too: still in");
    CHECK(kn_rec_hook(KN_REC_PAIRS, 0) == 0 && !l1_stock(), "the link lets go: STEFAN still wants them");
    CHECK(kn_rec_hook(KN_REC_STEFAN, 0) == 0 && l1_stock(), "both let go: R246's bytes are back");

    /* 2. bytes that are not R246's: nothing is written at all */
    l1_reset();
    kn_l1rt_host_l1[SITE_B - 0xFFA00000u] = 0x55;
    CHECK(kn_rec_hook(KN_REC_PAIRS, 1) == KN_REC_EL1 && site_stock(SITE_A, orig_a), "another firmware: nothing written");
    CHECK(kn_rec_hook(KN_REC_PAIRS, 0) == 0, "and the wish goes back with no write");

    /* 3. a write that does not read back: both sites go back, the failed one included.
     *    Mode 0 drops the data, so the site keeps R246's bytes whatever the rollback does; mode 1 leaves the wrong
     *    bytes there, so only a rollback that rewrites the site it failed on puts R246's instruction back. (The
     *    other four bytes of that 8-byte block stay wrong in mode 1: a poke owns four bytes and mends only those.) */
    for (int mode = 0; mode < 2; mode++)
        for (int nth = 0; nth < 2; nth++) {
            l1_reset();
            owners_clear();
            kn_l1rt_host_fail_mode = mode;
            kn_l1rt_host_fail_write = kn_l1rt_host_writes + nth;   /* that block write goes wrong: site 0 or site 1 */
            CHECK(kn_rec_hook(KN_REC_PAIRS, 1) == KN_REC_EWRITE, "mode %d write %d fails: reported", mode, nth);
            kn_l1rt_host_fail_write = -1;
            CHECK(l1_stock(), "mode %d write %d fails: R246's bytes at both sites", mode, nth);
            CHECK(kn_rec_state[1] == 0, "mode %d write %d fails: the hook is not marked in", mode, nth);
            CHECK(kn_rec_hook(KN_REC_PAIRS, 0) == 0 && l1_stock(), "mode %d write %d fails: unwanted, still stock",
                  mode, nth);
        }

    /* 4. a take in progress: the switch is refused before it touches anything. The last case is the punch-quantize
     *    fade-out window, where R246's run state already reads 2 (playing) but the tape state still says the take
     *    is finishing: a bare read of the run state would let a toggle through there.
     *    kn_stefan[0] is set here rather than by a real stefan_on, which section 6 does: what is under test is the
     *    guard, and it is the first thing kn_stefan_set does. */
    struct { const char *name; uint32_t run, state, album; } rec[] = {
        { "the tape records", 1, 0, 0 },
        { "the album records", 0, 0, 6 },
        { "the album mixes down", 0, 0, 7 },
        { "the punch-quantize fade-out", 2, 4, 0 },
        { "the punch-quantize fade-out, late", 2, 5, 0 },
    };
    for (int c = 0; c < (int)(sizeof rec / sizeof rec[0]); c++) {
        l1_reset();
        owners_clear();
        tm_host_run = rec[c].run; tm_host_state = rec[c].state; tm_host_album = rec[c].album;
        const int a0 = attached, d0 = detached;
        kn_stefan[0] = 0;
        CHECK(kn_stefan_set(1) == KN_STEFAN_EREC, "%s: turning on is refused", rec[c].name);
        CHECK(kn_stefan[0] == 0 && attached == a0 && l1_stock() && kn_rec_state[0] == 0,
              "%s: nothing attached, nothing poked", rec[c].name);
        CHECK(kn_stefan[1] == (uint32_t)KN_STEFAN_EREC, "%s: the last result says why", rec[c].name);
        kn_stefan[0] = 1;                                /* as if it were on */
        CHECK(kn_stefan_set(0) == KN_STEFAN_EREC, "%s: turning off is refused too", rec[c].name);
        CHECK(kn_stefan[0] == 1 && detached == d0, "%s: still on, nothing detached", rec[c].name);
        kn_stefan[0] = 0;
    }

    /* 5. asking for the state it is already in is never refused, recording or not */
    tm_host_run = 1; tm_host_state = 0; tm_host_album = 0;
    kn_stefan[0] = 0;
    CHECK(kn_stefan_set(0) == 0 && kn_stefan[0] == 0, "off while off: nothing to refuse");
    kn_stefan[0] = 1;
    CHECK(kn_stefan_set(1) == 0 && kn_stefan[0] == 1, "on while on: nothing to refuse");
    kn_stefan[0] = 0; tm_host_run = 0;

    /* 6. the tape only playing: the guard lets the change through, and the whole of stefan_on runs */
    l1_reset();
    owners_clear();
    tm_host_run = 2; tm_host_state = 9;
    {
        const int a0 = attached, d0 = detached;
        CHECK(kn_stefan_set(1) == 0 && kn_stefan[0] == 1 && tm_on, "playing: the guard lets STEFAN on");
        CHECK(attached == a0 + 1 && !site_stock(SITE_G, orig_g), "on: attached, the gather head poked");
        CHECK(!l1_stock() && kn_rec_state[0] == 1 << KN_REC_STEFAN, "on: STEFAN owns the record hook");
        CHECK(kn_stefan_set(0) == 0 && kn_stefan[0] == 0 && !tm_on, "off again");
        CHECK(detached == d0 + 1 && site_stock(SITE_G, orig_g) && l1_stock() && room_stock(),
              "off: detached, every byte R246's again");
        CHECK(kn_rec_state[0] == 0, "off: nobody owns the record hook");
    }

    /* 7. stefan_on with the record hook refusing it: another firmware's bytes at one record site. Everything
     *    stefan_on had already done must come back, the STEFAN wish included - or the pokes would outlive the
     *    owner that asked for them and a later unlink would leave the hook in L1 with nobody owning it. */
    l1_reset();
    owners_clear();
    tm_host_run = 0; tm_host_state = 0;
    kn_l1rt_host_l1[SITE_B - 0xFFA00000u] = 0x55;        /* kn_rec_hook will not write over bytes it does not know */
    {
        const int d0 = detached;
        CHECK(kn_stefan_set(1) == KN_STEFAN_EWRITE, "the record hook refuses: stefan_on gives up");
        CHECK(kn_stefan[0] == 0 && !tm_on && detached == d0 + 1, "refused: not on, detached again");
        CHECK(site_stock(SITE_G, orig_g) && room_stock(), "refused: the gather head and R246's range are back");
        CHECK(kn_rec_state[0] == 0 && kn_rec_state[1] == 0, "refused: no owner wants the record hook");
    }
    memcpy(kn_l1rt_host_l1 + (SITE_B - 0xFFA00000u), orig_b, 4);
    CHECK(kn_rec_hook(KN_REC_PAIRS, 1) == 0 && !l1_stock(), "a link after it puts the hook in");
    CHECK(kn_rec_hook(KN_REC_PAIRS, 0) == 0 && l1_stock(), "and the unlink takes it out: no STEFAN wish left");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
