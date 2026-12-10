/* Host test: the tape mix with stereo tracks (op1_bus.h op1_tape_stereo, screens/usbtrack.c).
 *   cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I tests/stereo \
 *      -I ext/kennel/synth_sdk tests/stereo/usbtrack_stereo_test.c -o /tmp/usbtrack_stereo_test && /tmp/usbtrack_stereo_test
 * The fast path (tp_resample with a tape insert) against the mix as it was before stereo tracks (ref_mix below is the
 * old tp_mix C reference, copied unchanged from hundekraft 3.3.2): mono tracks bit for bit, stereo tracks summed with
 * the right channel from tr_r, the stereo flag cleared every block, and the wanted mask for a width-only track.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../ext/kennel/synth_sdk/screens/usbtrack.c"
#include <stdio.h>
#include <string.h>

int16_t host_sine[8192], host_voice_vel[6];
uint8_t host_voice_mem[6 * 0x24];
uint32_t kd_host_now;
static int16_t coef[16 * 64];
const int16_t *tr_host_coef = coef;
int16_t tr_host_gain = 32767;
volatile uint8_t sc_blk, tr_at;
int fr_tracks_needed(void) { return 0; }
volatile uint8_t kn_pair_link;                       /* kennel/kn_pairs.c: nothing linked */

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the old mix (hundekraft 3.3.2 usbtrack.c tp_mix, C path), on explicit sources ---- */
static inline int16_t ref_rmul(int16_t g, int16_t h)
{
    if (g == -32768 && h == -32768) return 32767;
    const int32_t p = 2 * (int32_t)g * h, q = p >> 16, r = p & 0xFFFF;
    return (int16_t)(r > 0x8000 || (r == 0x8000 && (q & 1)) ? q + 1 : q);
}
static int16_t ref_sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
static void ref_mix(int16_t *L, int16_t *R, const int16_t *g, int16_t (*src_l)[64], int16_t (*src_r)[64])
{
    for (int n = 0; n < 64; n++) {
        int32_t l = 0, r = 0;
        for (int t = 0; t < 4; t++) {
            l = ref_sat16(l + ref_rmul(g[t], src_l[t][n]));
            r = ref_sat16(r + ref_rmul(g[4 + t], src_r[t][n]));
        }
        L[n] = (int16_t)l; R[n] = (int16_t)r;
    }
}

/* ---- a test insert: writes the scenario's tracks, and (if asked) R and the stereo bit ---- */
static uint32_t rng = 12345;
static int16_t rnd16(void) { rng = rng * 1664525u + 1013904223u; return (int16_t)(rng >> 16); }
static int16_t want_l[4][64], want_r[4][64];
static uint8_t ins_stereo, ins_calls, ins_saw_ext;
static uint8_t test_insert(const op1_tape_blk *b)
{
    ins_calls++;
    ins_saw_ext = b->tr_r != 0 && b->stereo != 0 && *b->stereo == 0 && (void *)b->tr_r != (void *)b->tr;
    for (int t = 0; t < 4; t++) {
        memcpy(b->tr[t], want_l[t], sizeof want_l[t]);
        if (ins_stereo >> t & 1) { memcpy(b->tr_r[t], want_r[t], sizeof want_r[t]); *b->stereo |= (uint8_t)(1 << t); }
    }
    return 0;
}
/* a 3.3.2-style insert: knows nothing of the extension, processes in place */
static uint8_t old_insert(const op1_tape_blk *b)
{
    for (int t = 0; t < 4; t++) memcpy(b->tr[t], want_l[t], sizeof want_l[t]);
    return 0;
}

static void fill(int kind)
{
    for (int t = 0; t < 4; t++)
        for (int n = 0; n < 64; n++) {
            int16_t a = rnd16(), c = rnd16();
            if (kind == 1) { a = (n & 1) ? 32767 : -32768; c = (n & 2) ? -32768 : 32767; }   /* rails: saturating sums */
            if (kind == 2) { a >>= 4; c >>= 4; }                                           /* quiet */
            want_l[t][n] = a; want_r[t][n] = c;
        }
}
static void gains(int kind)
{
    static const int16_t edge[] = { 0, 1, -1, 32767, -32768, 16384, 0x5A82, -0x5A82 };
    for (int i = 0; i < 8; i++) tm_g[i] = kind ? edge[(rnd16() & 0x7FFF) % 8] : rnd16();
}
/* one fast-path block: the core's own path (tp_decide made it the fast path) */
static void block(void) { tp_resample(0, 64, 0); }

int main(void)
{
    kn_tape_kw[0][7] = OP1_TAPE_ON; kn_tape_kw[0][OP1_BUS_HPF] = 100;   /* one track wanted: the takeover's fast path */
    CHECK(op1_tape_insert(test_insert) == 0, "insert registers");
    op1_tape_changed();
    tp_decide();
    CHECK(tp_on && tp_fast, "a wanted tape strip takes the fast path");
    CHECK(op1_tape_stereo() == 1, "the core says it has stereo tape tracks");
    kn_tape_mask = 15;                                   /* every track processed (the insert's own choice) */
    int16_t L[64], R[64];

    /* 1. every track mono: bit for bit the old mix, all kinds of signal and gain */
    for (int it = 0; it < 3000; it++) {
        fill(it % 3); gains(it & 1); ins_stereo = 0;
        block();
        ref_mix(L, R, (const int16_t *)tm_g, want_l, want_l);
        CHECK(!memcmp(L, tp_host_out[0], sizeof L) && !memcmp(R, tp_host_out[1], sizeof R), "mono block %d differs from the old mix", it);
        if (fails > 20) break;
    }
    CHECK(ins_saw_ext, "the insert gets tr_r and a cleared stereo flag");

    /* 2. a 3.3.2-style insert (no stereo fields read or written): the old mix */
    op1_tape_insert(0);
    CHECK(op1_tape_insert(old_insert) == 0, "old insert registers");
    for (int it = 0; it < 500; it++) {
        fill(it % 3); gains(it & 1);
        for (int t = 0; t < 4; t++) for (int n = 0; n < 64; n++) tr_r[t][n] = rnd16();   /* stale right channels */
        block();
        ref_mix(L, R, (const int16_t *)tm_g, want_l, want_l);
        CHECK(!memcmp(L, tp_host_out[0], sizeof L) && !memcmp(R, tp_host_out[1], sizeof R), "old insert block %d", it);
        if (fails > 20) break;
    }
    op1_tape_insert(0);
    op1_tape_insert(test_insert);

    /* 3. stereo tracks, every mask: L = the old sum of the left channels, R = the old sum with stereo tracks' tr_r */
    for (int it = 0; it < 4000; it++) {
        fill(it % 3); gains(it & 1); ins_stereo = (uint8_t)(it & 15);
        block();
        int16_t src_r[4][64];
        for (int t = 0; t < 4; t++) memcpy(src_r[t], (ins_stereo >> t & 1) ? want_r[t] : want_l[t], sizeof src_r[t]);
        ref_mix(L, R, (const int16_t *)tm_g, want_l, src_r);
        CHECK(!memcmp(L, tp_host_out[0], sizeof L), "stereo mask %x block %d: L", ins_stereo, it);
        CHECK(!memcmp(R, tp_host_out[1], sizeof R), "stereo mask %x block %d: R", ins_stereo, it);
        if (fails > 20) break;
    }

    /* 4. a stereo track whose right channel equals its left mixes exactly as mono */
    fill(0); gains(0); ins_stereo = 5;
    memcpy(want_r, want_l, sizeof want_r);
    block();
    ref_mix(L, R, (const int16_t *)tm_g, want_l, want_l);
    CHECK(!memcmp(L, tp_host_out[0], sizeof L) && !memcmp(R, tp_host_out[1], sizeof R), "R = L is mono");

    /* 5. the flag is per block: stereo, then a block where the insert leaves it: mono again */
    fill(0); gains(0); ins_stereo = 15; block();
    fill(0); gains(0); ins_stereo = 0; block();
    ref_mix(L, R, (const int16_t *)tm_g, want_l, want_l);
    CHECK(!memcmp(L, tp_host_out[0], sizeof L) && !memcmp(R, tp_host_out[1], sizeof R), "the stereo flag starts at 0 each block");

    /* 6. a stereo bit for a track outside the mask is not taken */
    kn_tape_mask = 1;
    fill(0); gains(0); ins_stereo = 2; block();
    ref_mix(L, R, (const int16_t *)tm_g, want_l, want_l);
    CHECK(!memcmp(R, tp_host_out[1], sizeof R), "a track outside the mask stays mono");

    /* 7. the wanted mask: ON with only a width is wanted, ON and flat without one is not, OFF with a width is not */
    memset((void *)kn_tape_kw, 0, sizeof kn_tape_kw);
    for (int t = 0; t < 4; t++) { kn_tape_kw[t][OP1_BUS_LPF] = 32767; kn_tape_kw[t][OP1_BUS_GAIN] = 16384; kn_tape_kw[t][OP1_BUS_LEVEL] = 16384; }
    kn_tape_kw[1][7] = OP1_TAPE_ON | 40 << OP1_TAPE_WIDTH_SH;
    kn_tape_kw[2][7] = OP1_TAPE_ON | 5 << OP1_TAPE_TIME_SH;
    kn_tape_kw[3][7] = 40 << OP1_TAPE_WIDTH_SH;
    kn_tape_busy = 0;
    op1_tape_changed(); tp_decide();
    CHECK(kn_tape_mask == 2, "wanted mask %x, expected 2 (track 2: ON + width)", kn_tape_mask);
    CHECK(tp_on && tp_fast, "a width-only track takes the fast path");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
