/*
 * The R246 state screens/sbrowse.c reads, for host tests (OP1_HOST): a test fills sb_host before acting and
 * provides kn_sample_engine_in() (on the firmware dispatcher.c has it).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifndef SBROWSE_HOST_H
#define SBROWSE_HOST_H
#include <stdint.h>
typedef struct {
    int sampler;                /* "type": "sampler" */
    int engine;                 /* custom engine number (0: none) */
    int16_t knobs[8], adsr[8];  /* stand for the rest of the patch JSON (knobs, ADSR, FX, LFO, "op1r") */
    int fx, lfo;
} sb_host_patch;
typedef struct {
    int slot;                   /* current synth slot */
    int synth;                  /* synth mode shown (ModeSwitcher synth, keyboard on synth) */
    int n_presets;
    const char *type[1100], *name[1100];
    sb_host_patch patch[8];     /* the live synth patches */
    sb_host_patch row[8];       /* what the DB row holds (SAVE_SLOT copies the patch) */
    int sample[8];              /* preset index whose audio the slot's buffer holds, -1 none */
    int queued[64][2], n_queued; /* QUEUE_TYPE_JOB calls: selection, slot */
    int saves, ui_refreshes, page_refreshes;
} sb_host_t;
extern sb_host_t sb_host;
#endif
