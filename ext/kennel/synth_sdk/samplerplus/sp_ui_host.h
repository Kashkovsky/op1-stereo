/*
 * The R246 state samplerplus/sp_ui.c reads, for host tests (OP1_HOST, harness/sp_ui_test.c): the test fills these
 * and provides the functions.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifndef SP_UI_HOST_H
#define SP_UI_HOST_H
#include <stdint.h>
extern void *spu_host_table[0x44];             /* the screen table */
extern int spu_host_screen, spu_host_synth;    /* current screen id; keyboard on synth */
extern int32_t spu_host_type[8];               /* synth slot types (6 sampler) */
extern uint8_t spu_host_voice_on[6];
extern uint8_t spu_host_patch[8][0x38];        /* synth patch objects (JSON at +4) */
extern int16_t spu_host_adsr[8][8];            /* the slots' ADSR words */
void spu_host_set_knobs(void *patch, const int16_t *words);
void spu_host_queue(int sel, int slot);
const void *spu_host_jv_cget(const void *json, const char *key);
void *spu_host_screen_ctor(void *obj, int id, const char *svg);
void *spu_host_svg_load(void *doc);
extern const uint32_t spu_host_iter_vt[10];
#define SCREEN_TABLE    spu_host_table
#define CURRENT_SCREEN  spu_host_screen
#define SYNTH_MODE      (spu_host_synth)
#define SLOT_CUR        (host_slot & 7)
#define SHIFT_HELD      host_shift
#define SLOT_TYPE       spu_host_type
#define VOICE_ON        spu_host_voice_on
extern uint32_t *spu_host_sobj[16];           /* the slot table 0x01DF6F78 (8) and the R246 words after it */
const int16_t *spu_host_peaks(const uint32_t *obj);   /* obj[0]: a SampleBuffer handle -> its overview */
#define SAMPLER_TABLE   spu_host_sobj
#define SB_PEAKS(o)     spu_host_peaks(o)
#define PATCH_OBJ(s)    ((void *)spu_host_patch[(s) & 7])
#define PATCH_SET_KNOBS spu_host_set_knobs
#define QUEUE_TYPE_JOB  spu_host_queue
#define JV_CGET         spu_host_jv_cget
#define ADSR_W(s)       ((const int16_t *)spu_host_adsr[(s) & 7])
#define SCREEN_CTOR     spu_host_screen_ctor
#define SVG_LOAD        spu_host_svg_load
#define ITER_SCREEN_VT  spu_host_iter_vt
#endif
