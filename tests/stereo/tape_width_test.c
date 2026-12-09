/* Host test: the tape strip's stereo stage (plugins/strip/tw_dsp.h) and its place in ts_block (ts_dsp.h).
 *   cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I tests/stereo \
 *      -I ext/kennel/synth_sdk tests/stereo/tape_width_test.c -o /tmp/tape_width_test && /tmp/tape_width_test
 * The stage: off is untouched, L = x + w d and R = x - w d with d the track D samples ago, the mono sum is the dry
 * track, the width glides, a new time moves at rest, it stops after a fade. ts_block: with every width 0 (or on a
 * mono core) the strip is bit for bit hundekraft 3.3.2's (ref_ts_block_332.h); a width makes the track stereo, one
 * stage start a block.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../ext/kennel/synth_sdk/plugins/strip/ts_dsp.h"
#include "ref_ts_block_332.h"
#include <stdio.h>
#include <string.h>

int16_t host_sine[8192], host_voice_vel[6];
uint8_t host_voice_mem[6 * 0x24];

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t rng = 777;
static int32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return (int32_t)(rng >> 8); }
static int16_t rnd16(void) { return (int16_t)(rnd() >> 8); }
#define WMAX (127 * TW_WQ)
static int32_t clamp16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* runs the stage over a signal, block by block; x: in, l / r: out; returns the blocks that came out stereo */
static int run(tw_state *s, const int16_t *x, int16_t *l, int16_t *r, int nblk, int32_t wt, int32_t dt)
{
    int st = 0;
    for (int b = 0; b < nblk; b++) {
        int16_t *L = l + 64 * b, *R = r + 64 * b;
        memcpy(L, x + 64 * b, 128);
        for (int i = 0; i < 64; i++) R[i] = 0x5555;            /* untouched marker */
        st += tw_block(s, L, R, wt, dt);
    }
    return st;
}
#define NB 200
static int16_t X[64 * NB], L[64 * NB], R[64 * NB];
static tw_state S;

static void stage_tests(void)
{
    /* off: the track is left alone, the right channel not written */
    memset(&S, 0, sizeof S);
    for (int i = 0; i < 64 * 4; i++) X[i] = rnd16();
    CHECK(run(&S, X, L, R, 4, 0, tw_delay(32)) == 0, "width 0 is mono");
    CHECK(!memcmp(L, X, 4 * 128) && R[0] == 0x5555, "width 0 leaves the track alone");

    /* the comb: after the width settles, an impulse gives L = x + w d, R = x - w d at D, for three times */
    const int pos[3] = { 0, 32, 63 };
    for (int k = 0; k < 3; k++) {
        const int32_t D = tw_delay(pos[k]);
        memset(&S, 0, sizeof S); memset(X, 0, sizeof X);
        X[64 * 20 + 5] = 10000;                                 /* after 20 blocks: the glide (12 blocks) is done */
        run(&S, X, L, R, NB, WMAX, D);
        const int32_t m = 10000 * WMAX >> 15;
        int bad = 0;
        for (int n = 0; n < 64 * NB; n++) {
            const int32_t el = n == 64 * 20 + 5 ? 10000 : n == 64 * 20 + 5 + D ? m : 0;
            const int32_t er = n == 64 * 20 + 5 ? 10000 : n == 64 * 20 + 5 + D ? -m : 0;
            bad += L[n] != el || R[n] != er;
        }
        CHECK(!bad, "time %d (D %d): impulse response off at %d samples", pos[k], (int)D, bad);
    }
    CHECK(tw_delay(32) == 908 && tw_pos(0) == 32, "a time field of 0 is 20.6 ms");
    CHECK(tw_delay(0) >= 44 && tw_delay(63) + 64 <= TW_LEN, "the times fit the line");

    /* the mono sum is the dry track (below the rails), through starts, glides and width changes */
    memset(&S, 0, sizeof S);
    int bad = 0, stereo = 0;
    for (int b = 0; b < 400; b++) {
        int16_t x[64], l[64], r[64];
        for (int i = 0; i < 64; i++) x[i] = (int16_t)(rnd16() >> 1);
        memcpy(l, x, sizeof l);
        const int32_t wt = (b / 37) % 3 == 2 ? 0 : ((b / 37) * 4111) % WMAX;
        if (tw_block(&S, l, r, wt, tw_delay((b / 50) * 9))) { stereo++; for (int i = 0; i < 64; i++) bad += l[i] + r[i] != 2 * x[i]; }
        else bad += memcmp(l, x, sizeof l) != 0;
    }
    CHECK(!bad && stereo > 100, "L + R = 2 x: %d samples off, %d stereo blocks", bad, stereo);

    /* the width glides: DC through a running stage, the side moves at most TW_STEP a block, linearly */
    memset(&S, 0, sizeof S);
    for (int i = 0; i < 64 * NB; i++) X[i] = 12000;          /* x + w x stays below the rails */
    run(&S, X, L, R, 30, 1 * TW_WQ, tw_delay(32));             /* the line full of DC at the smallest width */
    run(&S, X + 64 * 30, L + 64 * 30, R + 64 * 30, 30, WMAX, tw_delay(32));
    int jump = 0;
    for (int n = 64 * 30; n < 64 * 60; n++) { const int a = (L[n] - R[n]) / 2 - (L[n - 1] - R[n - 1]) / 2; if ((a < 0 ? -a : a) > jump) jump = a < 0 ? -a : a; }
    const int bound = 12000 * (TW_STEP / 64) / 32768 + 2;
    CHECK(jump <= bound && (L[64 * 60 - 1] - R[64 * 60 - 1]) / 2 == 12000 * WMAX >> 15, "glide: largest side step %d (bound %d)", jump, bound);

    /* a new time: the side fades to 0, the delay moves there, it fades back; no jump beyond the signal's own slope */
    memset(&S, 0, sizeof S);
    for (int i = 0; i < 64 * NB; i++) X[i] = host_sine[0] = (int16_t)(10000 * __builtin_sin(6.2831853 * 200 * i / 44100.0));
    run(&S, X, L, R, 40, WMAX, tw_delay(10));
    run(&S, X + 64 * 40, L + 64 * 40, R + 64 * 40, NB - 40, WMAX, tw_delay(50));
    int dr = 0, zero = 0;
    for (int n = 64 * 20; n < 64 * NB; n++) {
        const int a = R[n] - R[n - 1];
        if ((a < 0 ? -a : a) > dr) dr = a < 0 ? -a : a;
        zero |= n >= 64 * 40 && n < 64 * 60 && n % 64 == 63 && L[n] == R[n];   /* a block that ends at width 0 */
    }
    CHECK(dr < 600 && zero, "time change: largest step in R %d, reached rest %d", dr, zero);
    {                                                          /* and the new time is the one in use: noise (a sine
                                                                * repeats), side = w x[n - D] exactly */
        for (int i = 0; i < 64 * NB; i++) X[i] = (int16_t)(rnd16() >> 1);
        run(&S, X, L, R, NB, WMAX, tw_delay(50));
        int off = 0;
        for (int n = 64 * 60; n < 64 * NB; n++) off += L[n] - R[n] != 2 * (X[n - tw_delay(50)] * WMAX >> 15);
        CHECK(!off, "after the move: %d samples off side = w x[n - %d]", off, (int)tw_delay(50));
    }

    /* off: it fades out within 12 blocks, then mono again */
    int n_st = run(&S, X, L, R, 20, 0, tw_delay(50));
    CHECK(n_st >= 1 && n_st <= WMAX / TW_STEP + 1 && !memcmp(L + 64 * 19, X + 64 * 19, 128), "fade out took %d blocks", n_st);

    /* the rails: saturated, never wrapped */
    memset(&S, 0, sizeof S);
    for (int i = 0; i < 64 * NB; i++) X[i] = (i * 7 % 5) < 2 ? 32767 : (i % 3) ? -32768 : rnd16();
    run(&S, X, L, R, NB, WMAX, tw_delay(20));
    bad = 0;
    for (int n = 64 * 20 + tw_delay(20); n < 64 * NB; n++) {   /* steady: w = WMAX */
        const int32_t m = X[n - tw_delay(20)] * WMAX >> 15;
        bad += L[n] != clamp16(X[n] + m) || R[n] != clamp16(X[n] - m);
    }
    CHECK(!bad, "full scale: %d samples off the saturated sums", bad);
}

/* ---- ts_block: the strip on four tracks ---- */
static ts_bank kn, ko;                                         /* new and 3.3.2 */
static int16_t tn[4][64], to[4][64], trr[4][64];
static uint16_t kw[4][8];
static int16_t g[8], mod[OP1_BUS_NMOD];
static void words_flat(int t) { for (int c = 0; c < CS_NP; c++) kw[t][c] = cs_defaults[c]; kw[t][7] = 0; }
static void bank_init(ts_bank *k, int stereo)
{
    memset(k, 0, sizeof *k);
    for (int t = 0; t < 4; t++) cs_reset(&k->st[t]);
    k->stereo = (uint8_t)stereo;
}
/* random walk of the controls, mutes and mask, as a player and the core would move them */
static void scenario_step(int b, uint8_t *mask, uint8_t *outs, const int16_t **m, int widths)
{
    if (b % 7 == 0) {
        const int t = rnd() & 3, c = rnd() % CS_NP;
        kw[t][c] = (uint16_t)(rnd() % 3 ? (int32_t)cs_defaults[c] + (rnd16() >> 2) : cs_defaults[c]);
        kw[t][c] = (uint16_t)cs_clampw((int16_t)kw[t][c]);
    }
    if (b % 29 == 0) kw[rnd() & 3][7] ^= OP1_TAPE_ON;
    if (b % 31 == 0) kw[rnd() & 3][7] ^= OP1_TAPE_FOLLOW;
    if (widths && b % 13 == 0) kw[rnd() & 3][7] = (uint16_t)((kw[0][7] & 3) | (rnd() & (OP1_TAPE_WIDTH | OP1_TAPE_TIME)));
    if (b % 17 == 0) for (int i = 0; i < 8; i++) g[i] = rnd() % 4 ? rnd16() : 0;
    if (b % 23 == 0) *mask = (uint8_t)(rnd() & 15);
    if (b % 19 == 0) *outs = (uint8_t)(rnd() & 1);
    if (b % 11 == 0) { for (int c = 0; c < CS_NP; c++) mod[c] = (int16_t)(rnd16() >> 3); }
    *m = (b / 50) & 1 ? mod : 0;
}
static void block_tests(void)
{
    /* every width 0 on a stereo core, and any width on a mono core: the 3.3.2 strip bit for bit */
    for (int pass = 0; pass < 2; pass++) {
        bank_init(&kn, !pass); bank_init(&ko, 0);
        for (int t = 0; t < 4; t++) words_flat(t);
        uint8_t mask = 15, outs = 0; const int16_t *m = 0;
        int bad = 0, nonflat = 0;
        for (int b = 0; b < 6000; b++) {
            scenario_step(b, &mask, &outs, &m, pass);
            for (int t = 0; t < 4; t++) for (int i = 0; i < 64; i++) tn[t][i] = to[t][i] = (int16_t)((b & 64) ? rnd16() : 0);
            uint8_t st = 0;
            const op1_tape_blk bn = { tn, g, (const volatile uint16_t (*)[8])kw, m, mask, outs, 0, pass ? 0 : trr, pass ? 0 : &st };
            const op1_tape_blk bo = { to, g, (const volatile uint16_t (*)[8])kw, m, mask, outs, 0, 0, 0 };
            const uint8_t rn = ts_block(&kn, &bn), ro = old_ts_block(&ko, &bo);
            bad += rn != ro || memcmp(tn, to, sizeof tn) || st || kn.nskip != ko.nskip || memcmp(kn.nproc, ko.nproc, sizeof kn.nproc);
            for (int t = 0; t < 4; t++) nonflat += kn.st[t].run;
        }
        CHECK(!bad && nonflat > 1000, "%s: %d blocks differ from 3.3.2 (%d running track blocks)", pass ? "mono core, widths set" : "stereo core, widths 0", bad, nonflat);
    }

    /* a width on a flat ON track: stereo, busy, the mono sum dry */
    bank_init(&kn, 1);
    for (int t = 0; t < 4; t++) words_flat(t);
    kw[2][7] = OP1_TAPE_ON | 64 << OP1_TAPE_WIDTH_SH;
    for (int i = 0; i < 8; i++) g[i] = 0x4000;
    int bad = 0, stb = 0;
    for (int b = 0; b < 40; b++) {
        int16_t x[64];
        for (int i = 0; i < 64; i++) x[i] = tn[2][i] = (int16_t)(rnd16() >> 1);
        uint8_t st = 0;
        const op1_tape_blk bn = { tn, g, (const volatile uint16_t (*)[8])kw, 0, 4, 0, 0, trr, &st };
        const uint8_t busy = ts_block(&kn, &bn);
        stb += st == 4 && busy == 4;
        for (int i = 0; i < 64; i++) bad += tn[2][i] + trr[2][i] != 2 * x[i];
    }
    CHECK(stb == 40 && !bad, "width on a flat track: %d of 40 blocks stereo, %d samples off L + R = 2 x", stb, bad);

    /* muted with no pre-fader reader: reset, mono; heard again: starts from silence (no old echo) */
    for (int i = 0; i < 8; i++) g[i] = 0;
    {
        uint8_t st = 0;
        for (int i = 0; i < 64; i++) tn[2][i] = 1000;
        const op1_tape_blk bn = { tn, g, (const volatile uint16_t (*)[8])kw, 0, 4, 0, 0, trr, &st };
        ts_block(&kn, &bn);
        CHECK(!st && tn[2][0] == 1000 && !kn.tw[2].run, "muted: mono and reset");
        for (int i = 0; i < 8; i++) g[i] = 0x4000;
        for (int i = 0; i < 64; i++) tn[2][i] = 1000;
        ts_block(&kn, &bn);
        CHECK(st == 4 && tn[2][63] == 1000 && trr[2][63] == 1000, "unmuted: stereo from a silent line (L %d R %d)", tn[2][63], trr[2][63]);
    }

    /* OFF with a width set: fades, then mono, and no longer busy */
    kw[2][7] &= (uint16_t)~OP1_TAPE_ON;
    int blocks = 0; uint8_t busy = 4;
    while (busy && blocks < 40) {
        uint8_t st = 0;
        for (int i = 0; i < 64; i++) tn[2][i] = (int16_t)rnd16();
        const op1_tape_blk bn = { tn, g, (const volatile uint16_t (*)[8])kw, 0, 4, 0, 0, trr, &st };
        busy = ts_block(&kn, &bn);
        blocks++;
    }
    CHECK(!busy && blocks <= WMAX / TW_STEP + 2, "OFF: the stage let go after %d blocks", blocks);

    /* two widths switched on in the same block: one stage starts (clears its line), the other stays mono and busy and
     * starts the next block; each starts from a silent line, and the mono sum stays the dry track throughout */
    bank_init(&kn, 1);
    for (int t = 0; t < 4; t++) words_flat(t);
    memset(kn.tw, 0x55, sizeof kn.tw);                         /* stale lines: a start that skips its clear echoes */
    for (int t = 0; t < 4; t++) kn.tw[t].run = 0;
    kw[1][7] = kw[3][7] = OP1_TAPE_ON | 127 << OP1_TAPE_WIDTH_SH;
    for (int i = 0; i < 8; i++) g[i] = 0x4000;
    uint8_t seen = 0, first[4] = { 0 };
    int starts_ok = 1, sum_bad = 0, echo = 0;
    for (int b = 0; b < 20; b++) {
        int16_t x[4][64];
        for (int t = 0; t < 4; t++) for (int i = 0; i < 64; i++) x[t][i] = tn[t][i] = (int16_t)(rnd16() >> 1);
        uint8_t st = 0;
        const op1_tape_blk bn = { tn, g, (const volatile uint16_t (*)[8])kw, 0, 0xA, 0, 0, trr, &st };
        busy = ts_block(&kn, &bn);
        starts_ok &= __builtin_popcount(st & ~seen) <= 1 && busy == 0xA;
        for (int t = 1; t < 4; t += 2) {
            if (st >> t & 1) {
                for (int i = 0; i < 64; i++) sum_bad += tn[t][i] + trr[t][i] != 2 * x[t][i];
                if (!(seen >> t & 1)) { first[t] = (uint8_t)b; for (int i = 0; i < 64; i++) echo += tn[t][i] != trr[t][i]; }
            } else sum_bad += memcmp(tn[t], x[t], sizeof x[t]) != 0;
        }
        seen |= st;
    }
    CHECK(starts_ok && seen == 0xA && first[1] != first[3] && (first[1] | first[3]) <= 1 && !sum_bad && !echo,
          "stage starts: one a block (tracks 2 / 4 at blocks %d / %d), %d samples off, %d echoes of a stale line",
          first[1], first[3], sum_bad, echo);
}

int main(void)
{
    stage_tests();
    block_tests();
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
