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
/* tape/tm_l1.S's symbols. Their spacing is the assembler's there, so tm_l1_end - tm_l1_start means nothing here
 * and stefan_on stops at its own first check: this test never lets it get further, which is the point - what it
 * checks is the guard in front of it. */
const uint8_t tm_l1_start[0x348], tm_l1_end[1], tm_l1_tpskip[1], tm_hloop[1];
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
uint32_t tm_host_run, tm_host_album;                     /* the transport the switch's guard reads */
void tm_host_delay(void) {}
/* tape/tm_on.c is compiled as its own translation unit (tests/stereo/run.sh): it has a static site table and poke
 * of its own for the gather-head call, and kennel/kn_rec.c has one for the two record calls.
 * (the toast the switch's row shows for this refusal is in screens/tfscreen.c; tests/stereo/run.sh greps for it) */

#define SITE_A 0xFFA0217Au
#define SITE_B 0xFFA02DCAu
static const uint8_t orig_a[4] = { 0x00, 0xE3, 0xDD, 0x20 }, orig_b[4] = { 0x00, 0xE3, 0xB5, 0x1A };
static void l1_reset(void)                               /* R246's L1 as the hook expects to find it */
{
    memset(kn_l1rt_host_l1, 0x11, sizeof kn_l1rt_host_l1);
    memcpy(kn_l1rt_host_l1 + (SITE_A - 0xFFA00000u), orig_a, 4);
    memcpy(kn_l1rt_host_l1 + (SITE_B - 0xFFA00000u), orig_b, 4);
    kn_l1rt_host_blocks = 0;
    kn_l1rt_host_fail_write = -1;
}
static int site_stock(uint32_t a, const uint8_t *o) { return !memcmp(kn_l1rt_host_l1 + (a - 0xFFA00000u), o, 4); }
static int l1_stock(void) { return site_stock(SITE_A, orig_a) && site_stock(SITE_B, orig_b); }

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

    /* 3. a write that does not read back: both sites go back, the failed one included */
    for (int nth = 0; nth < 2; nth++) {
        l1_reset();
        kn_l1rt_host_fail_write = kn_l1rt_host_writes + nth;   /* that block write loses its data: site 0 or site 1 */
        CHECK(kn_rec_hook(KN_REC_PAIRS, 1) == KN_REC_EWRITE, "write %d fails: reported", nth);
        kn_l1rt_host_fail_write = -1;
        CHECK(l1_stock(), "write %d fails: R246's bytes at both sites", nth);
        CHECK(kn_rec_state[1] == 0, "write %d fails: the hook is not marked in", nth);
        CHECK(kn_rec_hook(KN_REC_PAIRS, 0) == 0 && l1_stock(), "write %d fails: unwanted again, still stock", nth);
    }

    /* 4. a take in progress: the switch is refused before it touches anything.
     *    kn_stefan[0] is set here rather than by a real stefan_on, which would need tape/tm_l1.S's block: what is
     *    under test is the guard, and it is the first thing kn_stefan_set does. */
    struct { const char *name; uint32_t run, album; } rec[] = { { "the tape records", 1, 0 },
                                                               { "the album records", 0, 6 },
                                                               { "the album mixes down", 0, 7 } };
    for (int c = 0; c < 3; c++) {
        l1_reset();
        kn_rec_hook(KN_REC_PAIRS, 0); kn_rec_hook(KN_REC_STEFAN, 0);
        tm_host_run = rec[c].run; tm_host_album = rec[c].album;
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
    tm_host_run = 1; tm_host_album = 0;
    kn_stefan[0] = 0;
    CHECK(kn_stefan_set(0) == 0 && kn_stefan[0] == 0, "off while off: nothing to refuse");
    kn_stefan[0] = 1;
    CHECK(kn_stefan_set(1) == 0 && kn_stefan[0] == 1, "on while on: nothing to refuse");
    kn_stefan[0] = 0; tm_host_run = 0;

    /* 6. with the tape stopped the guard lets the change through, as far as stefan_on's own first check: this build
     *    has no real tape/tm_l1.S block, so that is KN_STEFAN_EL1 and not the guard's refusal */
    CHECK(kn_stefan_set(1) == KN_STEFAN_EL1 && kn_stefan[0] == 0, "stopped: the guard lets the change through");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
