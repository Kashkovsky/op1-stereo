/* The tape record call hook (kennel/kn_rec.c, docs/stereo/stereo-pairs.md "How the stock take writes both tracks").
 * R246's recorder tape_record_block takes one mono bus and writes one track. A take on a linked pair needs two
 * tracks, so the hook runs R246's own routine once per lane with the state it keeps between calls put back in
 * between (docs/stereo/r246-record-storage.md section 1).
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef KN_REC_H
#define KN_REC_H
#include <stdint.h>

/* who wants the hook in L1. Each owner writes its own byte, so the main loop and the KeyHandler thread never lose
 * each other's change, and kn_rec_hook then makes L1 match. */
enum { KN_REC_PAIRS, KN_REC_STEFAN, KN_REC_OWNERS };

/* set owner's wish and install or take out the two L1 pokes to match. Main loop or KeyHandler thread, never the
 * audio ISR. Returns 0 when L1 matches the wish, else KN_REC_E*. */
#define KN_REC_EL1     -1                 /* R246's bytes at a call site differ (another firmware, a damaged image) */
#define KN_REC_EWRITE  -2                 /* a poke did not read back; what was written is put back */
int kn_rec_hook(int owner, int on);

/* [0] the owners' wishes as bits, [1] 1 while the pokes are in L1, [2] the last kn_rec_hook result */
extern volatile int32_t kn_rec_state[3];
/* the lanes the take in progress has written (bit t). kennel/kn_tape.c clears it at a take's start and adds the
 * pair's other clip row from it; both writers set it (this one and STEFAN's tape/tm.c). */
extern volatile uint8_t kn_rec_lanes;
/* the pair writer's cycles and blocks, and blocks whose input-frames pointer was not one of the three buffers
 * below. Read on the unit with devupd's STATS command (docs/stereo/stereo-pairs.md "Reading the counters"). */
extern volatile uint32_t kn_rec_cyc, kn_rec_blocks, kn_rec_badptr;

/* The three buffers R246 points core_block_process's input-frames local at, each 64 frames of two int32 words,
 * left then right, the sample in the top 16 bits (docs/stereo/r246-record-storage.md section 3). The hook splits
 * the input only when the local holds one of them. */
#define KN_REC_RX_A    0xFF800370u        /* codec RX ping-pong, first half */
#define KN_REC_RX_B    0xFF800570u        /* .. second half */
#define KN_REC_RX_USB  0x01AB2E2Cu        /* USB audio in */

/* STATS group 0 (devupd/du.h DU_STATS): the counters above plus STEFAN's, as u32 words. kennel/kn_rec.c. */
#define KN_REC_STATS_N 12
int kn_rec_stats(uint32_t *out, int cap);

/* the audio ISR's entry, from hook.S _kn_rec_site: bus = R246's mono bus, frames = core_block_process's
 * input-frames local (this block's stereo input frames, 0 with no input) */
void kn_rec_block(void *bus, const int32_t *frames);
#endif
