/* The stereo part of a stereo FX in the synth or drum slot: the block's state and the monitor (kn_side.h).
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "kn_side.h"
#include "kn_pairs.h"
#include "../kn_mem.h"

kn_side_t kn_side;
volatile uint8_t kn_side_ran kn_hot, kn_side_shed kn_hot;

#ifdef OP1_HOST
extern int16_t kn_side_host_tape[2][KN_SIDE_N], kn_side_host_vol[4], kn_side_host_lev[4], kn_side_host_pan[4], kn_side_host_tl;
extern int32_t kn_side_host_track;
#define TAPE_L   kn_side_host_tape[0]
#define TAPE_R   kn_side_host_tape[1]
#define T_VOL    kn_side_host_vol
#define T_LEV    kn_side_host_lev
#define T_PAN    kn_side_host_pan
#define TAPE_LVL kn_side_host_tl
#define TRACK    kn_side_host_track
#else
#define TAPE_L   ((int16_t *)0xFF800D34)
#define TAPE_R   ((int16_t *)0xFF800DB4)
#define T_VOL    ((volatile int16_t *)0xFF801928)          /* per track, as Core_mix_master's loop 1 reads them */
#define T_LEV    ((volatile int16_t *)0xFF8018B4)
#define T_PAN    ((volatile int16_t *)0xFF801930)
#define TAPE_LVL (*(volatile int16_t *)0x01B4EF6E)         /* the input level */
#define TRACK    (*(volatile int32_t *)0xFF802964)         /* the selected track */
#endif

/* ci_metro_render, first: tape L / R hold the tape and the instrument's fold (loop 1), no click yet */
kn_audio_text void kn_side_monitor(void)
{
    if (!kn_side_take(&kn_side)) return;
    int32_t gl, gr;
    if (kn_side_gains(TRACK, (uint8_t)(kn_pair_link & 3), T_VOL, T_LEV, T_PAN, TAPE_LVL, &gl, &gr))
        kn_side_add(&kn_side, TAPE_L, TAPE_R, gl, gr);
}
