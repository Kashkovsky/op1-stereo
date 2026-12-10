/* Host test: a stereo FX in the synth / drum slot (kennel/kn_side.h, kennel/kn_side.c, dispatcher.c fx_render_dispatch).
 *   cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I tests/stereo \
 *      -I ext/kennel/synth_sdk tests/stereo/slot_stereo_test.c <juni_chorus, warble, crush sources> -o /tmp/slot_stereo_test
 * A block as the callback runs it: fr_snap starts it (kn_side_block), the slot FX renders as dispatcher.c does (the
 * stereo entry with L = R = the bus and the split, or the mono render), R246's loop 1 adds the bus to tape L / R at the
 * selected track's gains, then ci_metro_render's kn_side_monitor. Checks are on what a listener and the tape get: the
 * bus (what a single-track take records) and tape L / R.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../ext/kennel/synth_sdk/kennel/kn_side.c"
#include "../../ext/kennel/synth_sdk/kennel/kn_declick.h"
#include "../../ext/kennel/synth_sdk/op1_plugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t host_fx_scratch[3][176460];
volatile uint8_t op1_fx_page[3][4];
volatile uint8_t kn_pair_link;
int16_t kn_side_host_tape[2][KN_SIDE_N], kn_side_host_vol[4], kn_side_host_lev[4], kn_side_host_pan[4], kn_side_host_tl;
int32_t kn_side_host_track;
extern const op1_fx_stereo_t FX_juni_chorus, FX_warble, FX_crush;

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rng = 12345;
static int16_t rnd(void) { rng = rng * 1664525u + 1013904223u; return (int16_t)(rng >> 16); }
static int32_t q15(int32_t a, int32_t b) { return (a * b) >> 15; }

/* a stereo FX with a known output: L = x, R = -x / 2 + 1000 (wide, never L = R) */
static void wide_init(int pos) { (void)pos; }
static void wide_mono(int pos, int16_t *b, const int16_t *p) { (void)pos; (void)b; (void)p; }
static void wide_stereo(int pos, int16_t *l, int16_t *r, const int16_t *p)
{
    (void)pos; (void)p;
    for (int i = 0; i < 64; i++) r[i] = (int16_t)(-l[i] / 2 + 1000);
}
static const op1_fx_stereo_t FX_wide = { { wide_init, wide_mono, { 0, 0, 0, 0 } }, wide_stereo };

/* one callback: fr_snap, the slot FX (render 0: none, as an FX off or being swapped), loop 1, the metronome entry.
 * Track gains: the selected track's (R246's loop 1 and kn_side_monitor read the same words) */
static int16_t bus[64], tape0[2][64];
static void callback(const op1_fx_stereo_t *fx, int fold, const int16_t *p)
{
    kn_side_block(&kn_side);                                   /* fr_snap */
    if (fx) {                                                  /* dispatcher.c fx_render_dispatch */
        static int16_t r[64];
        if (fold != KN_FOLD_MONO) {
            for (int i = 0; i < 64; i++) r[i] = bus[i];
            fx->render_stereo(0, bus, r, p);
            kn_side_split(&kn_side, bus, r, fold);
        } else fx->mono.render(0, bus, p);
    }
    int32_t gl = 0, gr = 0;                                    /* R246's loop 1: the bus at the selected track's gains */
    kn_side_gains(kn_side_host_track, kn_side_host_vol, kn_side_host_lev, kn_side_host_pan, kn_side_host_tl, &gl, &gr);
    for (int i = 0; i < 64; i++) {
        kn_side_host_tape[0][i] = kn_side_sat(tape0[0][i] + q15(bus[i], gl));
        kn_side_host_tape[1][i] = kn_side_sat(tape0[1][i] + q15(bus[i], gr));
    }
    kn_side_monitor();                                         /* ci_metro_render */
}
static void fill(int16_t *b, int amp) { for (int i = 0; i < 64; i++) b[i] = (int16_t)(rnd() * amp >> 15); }
static void gains_set(int16_t vol, int16_t pan)
{
    for (int t = 0; t < 4; t++) { kn_side_host_vol[t] = vol; kn_side_host_lev[t] = 0x7FFF; kn_side_host_pan[t] = pan; }
    kn_side_host_tl = 0x7FFF;
}

int main(void)
{
    static const int16_t p[8] = { 20000, 26000, 12000, 30000 };
    gains_set(0x7FFF, 0);

    /* 1. mid / side: the bus is the fold, bus + dl = L and bus + dr = R exactly, a full-scale opposite pair too */
    {
        int16_t l[64], r[64], b[64]; int ok_mid = 1, ok_left = 1;
        kn_side.now = KN_SIDE_FX;
        for (int n = 0; n < 2000; n++) {
            fill(l, 32767); fill(r, 32767);
            if (n == 0) for (int i = 0; i < 64; i++) { l[i] = i & 1 ? 32767 : -32768; r[i] = (int16_t)(-1 - l[i]); }
            const int fold = n & 1 ? KN_FOLD_LEFT : KN_FOLD_MID;
            memcpy(b, l, sizeof b);
            kn_side_block(&kn_side);
            kn_side_split(&kn_side, b, r, fold);
            for (int i = 0; i < 64; i++) {
                if (fold == KN_FOLD_MID) ok_mid &= b[i] == (l[i] + r[i]) >> 1 && b[i] + kn_side.dl[i] == l[i] && b[i] + kn_side.dr[i] == r[i];
                else ok_left &= b[i] == l[i] && kn_side.dl[i] == 0 && b[i] + kn_side.dr[i] == r[i];
            }
        }
        CHECK(ok_mid, "MID: bus = (L + R) / 2, bus + dl = L, bus + dr = R");
        CHECK(ok_left, "LEFT: bus = L, bus + dr = R (differences past 16 bits kept)");
    }

    /* 2. heard live: tape L / R carry the FX's L and R at the selected track's gains (pan centred, then hard left) */
    {
        kn_side.now = kn_side.prev = KN_SIDE_NONE;
        memset(tape0, 0, sizeof tape0);
        int16_t x[64]; int ok = 1, hard = 1;
        for (int n = 0; n < 200; n++) {
            fill(bus, 20000); memcpy(x, bus, sizeof x);
            gains_set(0x7FFF, n < 100 ? 0 : -0x4000);
            int32_t gl, gr; kn_side_gains(0, kn_side_host_vol, kn_side_host_lev, kn_side_host_pan, kn_side_host_tl, &gl, &gr);
            callback(&FX_wide, KN_FOLD_MID, p);
            if (n == 0) continue;                              /* the first block fades in (check 4) */
            for (int i = 0; i < 64; i++) {
                const int32_t wl = q15(x[i], gl), wr = q15(-x[i] / 2 + 1000, gr);
                const int32_t el = kn_side_host_tape[0][i] - wl, er = kn_side_host_tape[1][i] - wr;
                ok &= el >= -1 && el <= 1 && er >= -1 && er <= 1;
                if (n >= 100) hard &= kn_side_host_tape[1][i] == 0;
            }
        }
        CHECK(ok, "tape L / R = the FX's L / R at the track's gains, within 1 LSB");
        CHECK(hard, "pan hard left: nothing reaches R");
    }

    /* 3. stale guard: a block with no render adds no old difference, only one block of the last one fading to 0, then
     *    nothing at all, byte for byte */
    {
        gains_set(0x7FFF, 0);
        fill(bus, 20000); callback(&FX_wide, KN_FOLD_MID, p);
        fill(bus, 20000); callback(&FX_wide, KN_FOLD_MID, p);
        const int32_t last_l = kn_side.dl[63], last_r = kn_side.dr[63];
        int16_t want[2][64];
        fill(bus, 20000);                                      /* the FX switched: no render this block */
        int32_t gl, gr; kn_side_gains(0, kn_side_host_vol, kn_side_host_lev, kn_side_host_pan, kn_side_host_tl, &gl, &gr);
        for (int i = 0; i < 64; i++) {
            want[0][i] = kn_side_sat(q15(bus[i], gl) + (last_l * (63 - i) >> 6) * gl / 32768);
            want[1][i] = kn_side_sat(q15(bus[i], gr) + (last_r * (63 - i) >> 6) * gr / 32768);
        }
        callback(0, 0, p);
        int fade = 1;
        for (int i = 0; i < 64; i++) fade &= abs(kn_side_host_tape[0][i] - want[0][i]) <= 1 && abs(kn_side_host_tape[1][i] - want[1][i]) <= 1;
        CHECK(last_l && fade, "the block after: the last difference fades to 0 (last %d)", (int)last_l);
        int same = 1;
        for (int n = 0; n < 1000; n++) {
            fill(bus, 32767); fill(tape0[0], 32767); fill(tape0[1], 32767);
            for (int i = 0; i < 64; i++) { kn_side.dl[i] = rnd(); kn_side.dr[i] = rnd(); }   /* old buffers, any value */
            callback(0, 0, p);
            for (int i = 0; i < 64; i++)
                same &= kn_side_host_tape[0][i] == kn_side_sat(tape0[0][i] + q15(bus[i], gl)) &&
                        kn_side_host_tape[1][i] == kn_side_sat(tape0[1][i] + q15(bus[i], gr));
        }
        CHECK(same, "blocks with no render: tape L / R exactly loop 1's, whatever the buffers hold");
        memset(tape0, 0, sizeof tape0);
    }

    /* 4. a side that starts fades in over its first block */
    {
        fill(bus, 20000);
        int16_t l[64], r[64]; memcpy(l, bus, sizeof l);
        for (int i = 0; i < 64; i++) r[i] = (int16_t)(-l[i] / 2 + 1000);
        callback(&FX_wide, KN_FOLD_MID, p);
        int ok = 1;
        for (int i = 0; i < 64; i++) { const int32_t full = l[i] - ((l[i] + r[i]) >> 1); ok &= kn_side.dl[i] == full * (i + 1) >> 6; }
        CHECK(ok, "the first block's difference ramps in");
    }

    /* 5. which FX run stereo in the slot: the firmware's own, by name; any other file (a third-party stereo FX, or one
     *    named like ours in plugins/) keeps the mono render op1_plugin.h promises. No stereo entry, a shed or a post-FX
     *    insert keep the mono render too */
    {
        CHECK(kn_side_fold("juni_chorus", 1) == KN_FOLD_LEFT && kn_side_fold("warble", 1) == KN_FOLD_LEFT, "juni_chorus, warble: LEFT");
        CHECK(kn_side_fold("crush", 1) == KN_FOLD_MONO && kn_side_fold("ente", 1) == KN_FOLD_MONO, "crush, ente: mono");
        CHECK(kn_side_fold("father", 1) == KN_FOLD_MID && kn_side_fold("plate", 1) == KN_FOLD_MID && kn_side_fold("sister", 1) == KN_FOLD_MID &&
              kn_side_fold("rackverb", 1) == KN_FOLD_MID && kn_side_fold("steve", 1) == KN_FOLD_MID, "the other shipped stereo FX: MID");
        CHECK(kn_side_fold("juni", 1) == KN_FOLD_MONO && kn_side_fold("widener", 1) == KN_FOLD_MONO && kn_side_fold(0, 1) == KN_FOLD_MONO,
              "a name not on the list: mono");
        CHECK(kn_side_fold("sister", 0) == KN_FOLD_MONO && kn_side_fold("juni_chorus", 0) == KN_FOLD_MONO && kn_side_fold("widener", 0) == KN_FOLD_MONO,
              "a file not shipped with the firmware, ours by name or not: mono");
        CHECK(kn_side_slot(KN_FOLD_MID, 0, 0, 0) == KN_FOLD_MONO, "no stereo entry: the mono render");
        CHECK(kn_side_slot(KN_FOLD_LEFT, 1, 0, 0) == KN_FOLD_LEFT && kn_side_slot(KN_FOLD_MID, 1, 0, 0) == KN_FOLD_MID, "a stereo entry: its fold");
        CHECK(kn_side_slot(KN_FOLD_MID, 1, 1, 0) == KN_FOLD_MONO && kn_side_slot(KN_FOLD_MID, 1, 0, 1) == KN_FOLD_MONO &&
              kn_side_slot(KN_FOLD_LEFT, 1, 1, 1) == KN_FOLD_MONO, "shed, or a MID FX with a post-FX bus insert on: the mono render");
        CHECK(kn_side_slot(KN_FOLD_LEFT, 1, 0, 1) == KN_FOLD_FEED && kn_side_slot(KN_FOLD_MONO, 1, 0, 1) == KN_FOLD_MONO,
              "a LEFT FX with a post-FX bus insert on: FEED");
    }

    /* 6. the LEFT rule keeps a single-track take bit for bit: juni_chorus's and warble's bus in the slot equal their mono
     *    render; their R differs (stereo). crush is dual mono (L = R = the mono render), so it stays mono */
    {
        const op1_fx_stereo_t *fx[3] = { &FX_juni_chorus, &FX_warble, &FX_crush };
        for (int k = 0; k < 3; k++) {
            fx[k]->mono.init(0); fx[k]->mono.init(1);
            int same = 1, wide = 0, dual = 1;
            for (int n = 0; n < 400; n++) {
                int16_t x[64], m[64], l[64], r[64];
                for (int i = 0; i < 64; i++) x[i] = (int16_t)(rnd() >> 2);
                memcpy(m, x, sizeof m); memcpy(l, x, sizeof l); memcpy(r, x, sizeof r);
                fx[k]->mono.render(0, m, p);
                fx[k]->render_stereo(1, l, r, p);
                kn_side.now = KN_SIDE_FX;
                kn_side_block(&kn_side);
                kn_side_split(&kn_side, l, r, KN_FOLD_LEFT);
                for (int i = 0; i < 64; i++) { same &= l[i] == m[i]; wide |= r[i] != m[i]; dual &= r[i] == m[i]; }
            }
            if (k < 2) CHECK(same && wide, "%s: slot bus = its mono render, R differs (same %d, wide %d)", k ? "warble" : "juni_chorus", same, wide);
            else CHECK(same && dual, "crush: L = R = its mono render");
        }
    }

    /* 7. no stereo FX in the slot: tape L / R and the bus are exactly the mono path's, block for block */
    {
        kn_side.now = kn_side.prev = KN_SIDE_NONE;
        FX_crush.mono.init(0);
        int same = 1;
        for (int n = 0; n < 5000; n++) {
            gains_set((int16_t)(rnd() & 0x7FFF), (int16_t)(rnd() >> 1));
            kn_side_host_track = n & 3;
            fill(bus, 32767); fill(tape0[0], 32767); fill(tape0[1], 32767);
            callback(n % 3 ? &FX_crush : 0, KN_FOLD_MONO, p);
            int32_t gl, gr; kn_side_gains(n & 3, kn_side_host_vol, kn_side_host_lev, kn_side_host_pan, kn_side_host_tl, &gl, &gr);
            for (int i = 0; i < 64; i++)
                same &= kn_side_host_tape[0][i] == kn_side_sat(tape0[0][i] + q15(bus[i], gl)) &&
                        kn_side_host_tape[1][i] == kn_side_sat(tape0[1][i] + q15(bus[i], gr));
            same &= kn_side.now == KN_SIDE_NONE;
        }
        CHECK(same, "no stereo FX: tape L / R = loop 1 only, bit for bit");
        kn_side_host_track = 0;
        memset(tape0, 0, sizeof tape0);
    }

    /* 8. the monitor's gains: the selected track's, as R246's loop 1 adds the fold, on a linked pair too */
    {
        for (int t = 0; t < 4; t++) { kn_side_host_vol[t] = (int16_t)(8000 * (t + 1)); kn_side_host_lev[t] = 0x7FFF; kn_side_host_pan[t] = (int16_t)(-0x1000 * t); }
        kn_side_host_tl = 0x6000;
        int32_t gl, gr, el[4], er[4];
        for (int t = 0; t < 4; t++) {                          /* the requirement: vol x level x pan law x input level */
            const int32_t v = q15(kn_side_host_vol[t], 0x7FFF), pn = kn_side_host_pan[t];
            int32_t pl = 2 * (0x4000 - pn), pr = 2 * (pn + 0x4000);
            pl = pl > 0x7FFF ? 0x7FFF : pl; pr = pr > 0x7FFF ? 0x7FFF : pr < 0 ? 0 : pr;
            el[t] = q15(q15(v, pl), 0x6000); er[t] = q15(q15(v, pr), 0x6000);
        }
        int ok = 1;
        for (int t = 0; t < 4; t++) { ok &= kn_side_gains(t, kn_side_host_vol, kn_side_host_lev, kn_side_host_pan, 0x6000, &gl, &gr) && gl == el[t] && gr == er[t]; }
        CHECK(ok, "each track's own gains");
        CHECK(!kn_side_gains(4, kn_side_host_vol, kn_side_host_lev, kn_side_host_pan, 0x6000, &gl, &gr) &&
              !kn_side_gains(-1, kn_side_host_vol, kn_side_host_lev, kn_side_host_pan, 0x6000, &gl, &gr), "no track: no gains");
        /* through the monitor: track 2 selected on a linked 1 + 2 (STEFAN's screen), loop 1 adds the fold at track 2's
         * gains, so the side goes there too: tape L / R are the FX's L and R at one set of gains */
        kn_pair_link = 1; kn_side_host_track = 1;
        kn_side.now = KN_SIDE_FX;
        for (int i = 0; i < 64; i++) { kn_side.dl[i] = 10000; kn_side.dr[i] = -10000; kn_side_host_tape[0][i] = kn_side_host_tape[1][i] = 0; }
        kn_side_monitor();
        CHECK(kn_side_host_tape[0][5] == q15(10000, el[1]) && kn_side_host_tape[1][5] == q15(-10000, er[1]),
              "monitor on a linked pair: the selected track's gains, as loop 1's");
        kn_pair_link = 0; kn_side_host_track = 0;
    }

    /* 9. a switch between a MID fold and the mono render with no FX change (the shed, a post-FX insert on or off) is
     *    declicked like an FX switch: the bus does not step. The slot rule picks the fold, the identity carries it,
     *    kn_dc_run (kn_dc_mono's arithmetic) shapes the bus. FX_wide's mono render is the dry bus, its fold x / 4 + 500:
     *    on a steady input the two differ by 11500 */
    {
        kn_dc_t dc = { 0 };
        kn_side.now = kn_side.prev = KN_SIDE_NONE;
        int32_t worst = 0, last = 0; uint32_t blk = 0;
        static const uint8_t post[] = { 0, 1, 0, 0 }, shed[] = { 0, 0, 0, 1 };   /* MID, insert on, MID, shed */
        for (unsigned seg = 0; seg < sizeof post; seg++)
            for (int n = 0; n < 20; n++, blk++) {
                for (int i = 0; i < 64; i++) bus[i] = 16000;
                const int fold = kn_side_slot(KN_FOLD_MID, 1, shed[seg], post[seg]);
                const int16_t dry0 = bus[0];
                callback(&FX_wide, fold, p);
                kn_dc_run(&dc, 0x100u | kn_side_dc_id(fold), bus, 64, dry0, blk);
                for (int i = 0; i < 64; i++) {
                    const int32_t d = bus[i] - last; if (blk && abs(d) > worst) worst = abs(d);
                    last = bus[i];
                }
            }
        CHECK(worst <= 11500 / 16 + 1 && dc.switches == 3, "MID fold <-> mono render: no step over the declick's slope (%d, %u switches)",
              (int)worst, (unsigned)dc.switches);
    }

    /* 10. juni_chorus (LEFT) while a post-FX insert is on: its stereo entry keeps running (FEED), the bus is its mono
     *     render bit for bit and there is no side; when the insert goes off its R is exactly what a juni_chorus that
     *     never stopped running stereo gives, from the first block after the fade-in. A mono stretch would leave its
     *     right ring unwritten, and the side would read it */
    {
        FX_juni_chorus.mono.init(0); FX_juni_chorus.mono.init(1);
        kn_side.now = kn_side.prev = KN_SIDE_NONE;
        int bus_same = 1, no_side = 1, r_same = 1, no_switch = 1;
        static const uint8_t post[] = { 0, 1, 0 };
        for (unsigned seg = 0; seg < sizeof post; seg++)
            for (int n = 0; n < 30; n++) {
                int16_t rl[64], rr[64];
                for (int i = 0; i < 64; i++) bus[i] = (int16_t)(rnd() >> 2);
                memcpy(rl, bus, sizeof rl); memcpy(rr, bus, sizeof rr);
                FX_juni_chorus.render_stereo(1, rl, rr, p);    /* the reference: stereo all along */
                const int fold = kn_side_slot(kn_side_fold("juni_chorus", 1), 1, 0, post[seg]);
                callback(&FX_juni_chorus, fold, p);
                no_switch &= kn_side_dc_id(fold) == 0;
                for (int i = 0; i < 64; i++) bus_same &= bus[i] == rl[i];
                if (post[seg]) no_side &= fold == KN_FOLD_FEED && kn_side.now != KN_SIDE_FX && (n == 0 || kn_side.now == KN_SIDE_NONE);
                else if (seg && n > 0)                         /* (block 0 after the insert: the side fades in) */
                    for (int i = 0; i < 64; i++) r_same &= bus[i] + kn_side.dr[i] == rr[i];
            }
        CHECK(bus_same && no_switch, "juni_chorus: the bus is its left side (its mono render) all along, no declick switch");
        CHECK(no_side, "juni_chorus under a post-FX insert: FEED, the side fades out once, then none");
        CHECK(r_same, "juni_chorus after the insert: R equals a never-stopped stereo render");
    }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
