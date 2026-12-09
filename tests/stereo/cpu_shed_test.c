/* Host test: the overload guard sheds the tape's stereo stages before it blames a plugin (kennel/kn_shed.c
 * kn_bypass_tick, screens/usbtrack.c kn_tape_shed).
 *   cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I tests/stereo \
 *      -I ext/kennel/synth_sdk -I ext/kennel/synth_sdk/plugins/strip tests/stereo/cpu_shed_test.c -o /tmp/cpu_shed_test
 * The core's insert path (kn_tape_run, tp_decide) with the real strip (ts_block) and the guard's count, block by block
 * as the callback runs them: the tape mix, the next block's decision, then kn_audio_end's kn_bypass_tick (1 = blame).
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../ext/kennel/synth_sdk/screens/usbtrack.c"
#include "../../ext/kennel/synth_sdk/kennel/kn_shed.c"
#include "../../ext/kennel/synth_sdk/plugins/strip/ts_dsp.h"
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
volatile uint8_t kn_pair_link;
int32_t host_vs[6 * 6];
uint8_t host_active[6];
int host_play_mode;
#define BLOCK 580499u
uint32_t kn_audio_block_cycles(void) { return BLOCK; }
static int toasts;
static char toast_text[64];
void op1_toast(const char *text) { toasts++; snprintf(toast_text, sizeof toast_text, "%s", text); }

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static ts_bank bank;
static uint8_t strip_insert(const op1_tape_blk *b) { return ts_block(&bank, b); }

/* one callback: the tape mix through the insert, the next block's mask, the guard at the end. Returns the guard's
 * verdict (1: blame a plugin); *st: the tracks that came out stereo */
static uint32_t rng = 99;
static int guard_block(uint32_t used, uint8_t *st)
{
    for (int t = 0; t < 4; t++) for (int n = 0; n < 64; n++) { rng = rng * 1664525u + 1013904223u; tr_out[t][n] = (int16_t)(rng >> 18); }
    *st = kn_tape_run(tr_out, tm_g, 0);
    tp_decide();
    return kn_bypass_tick(used);
}
static void set_track(int t, uint16_t w7, uint16_t drive)
{
    kn_tape_kw[t][OP1_BUS_HPF] = 0; kn_tape_kw[t][OP1_BUS_LPF] = 32767; kn_tape_kw[t][OP1_BUS_GAIN] = 16384;
    kn_tape_kw[t][OP1_BUS_DRIVE] = drive; kn_tape_kw[t][OP1_BUS_LEVEL] = 16384; kn_tape_kw[t][7] = w7;
    op1_tape_changed();
}

int main(void)
{
    bank.stereo = 1;
    for (int i = 0; i < 8; i++) tm_g[i] = 20000;
    CHECK(op1_tape_insert(strip_insert) == 0, "insert registers");
    const uint16_t wide = OP1_TAPE_ON | (100 << OP1_TAPE_WIDTH_SH);
    uint8_t st = 0;
    int blamed = 0, stereo = 0;

    /* 1. overload with WIDTH on: the stages go first, no plugin is blamed while they run or fade */
    set_track(0, wide, 0);
    tp_decide();
    for (int b = 0; b < 20; b++) { blamed |= guard_block(100000, &st); stereo |= st & 1; }
    CHECK(stereo && !blamed && !toasts, "a width runs under load (stereo %d, blamed %d, toasts %d)", stereo, blamed, toasts);
    blamed = 0;
    for (int b = 0; b < 64; b++) blamed |= guard_block(BLOCK + 1000, &st);
    CHECK(!blamed, "64 overruns with a width running: no plugin blamed");
    CHECK(toasts == 1 && !strcmp(toast_text, "tape width off: CPU"), "one toast for the shed (%d: '%s')", toasts, toast_text);
    int mono_at = -1;
    blamed = 0;
    for (int b = 0; b < 63; b++) { blamed |= guard_block(BLOCK + 1000, &st); if (mono_at < 0 && !(st & 1)) mono_at = b; }
    CHECK(!blamed, "no plugin blamed in the 63 overruns after the shed");
    CHECK(mono_at >= 0 && mono_at <= 13, "the stage fades out within 13 blocks (mono from block %d)", mono_at);
    CHECK(!st && !kn_tape_mask, "folded to mono, the width-only track leaves the takeover (st %x, mask %x)", st, kn_tape_mask);
    CHECK(guard_block(BLOCK + 1000, &st) == 1, "overruns go on with the width shed: a plugin is blamed at block 64");
    CHECK(toasts == 1, "the shed toasts once (%d)", toasts);
    CHECK(kn_tape_kw[0][7] == wide, "the player's width stays as set (%04x)", kn_tape_kw[0][7]);

    /* 2. latched: the load going away does not bring the width back; the player touching WIDTH does */
    stereo = 0;
    for (int b = 0; b < 300; b++) { guard_block(100000, &st); stereo |= st; }
    CHECK(!stereo, "the shed holds under low load");
    set_track(0, OP1_TAPE_ON | (90 << OP1_TAPE_WIDTH_SH), 0);
    tp_decide();
    stereo = 0;
    for (int b = 0; b < 4; b++) { guard_block(100000, &st); stereo |= st & 1; }
    CHECK(stereo, "a width turned by the player plays again");

    /* 3. overload with no width running: the guard's decisions are the base count's, block for block */
    set_track(0, OP1_TAPE_ON, 3000);                       /* a strip with drive and no width: the insert runs mono */
    for (int b = 0; b < 20; b++) guard_block(100000, &st);
    uint16_t ref = 0;
    int same = 1, blames = 0, toasts0 = toasts;
    uint32_t r = 4242;
    for (int b = 0; b < 20000; b++) {
        r = r * 1664525u + 1013904223u;
        const uint32_t used = (r >> 28) ? BLOCK + (r >> 20 & 0xFFF) : BLOCK - (r >> 20 & 0xFFF);   /* runs of overruns */
        const int got = guard_block(used, &st), want = kn_overrun_tick(&ref, used);
        same &= got == want && !st;
        blames += got;
    }
    CHECK(same && blames > 10, "no width: blame on the base count's blocks (same %d, blames %d)", same, blames);
    CHECK(toasts == toasts0, "no width: no shed toast");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
