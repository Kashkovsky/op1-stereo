/* Resource monitor sources, kept in the core (docs/feature-hooks.md "Clock pages"): the monitor page (screens/sysmon.c)
 * is a feature that may ship as a file, but these two hooks are patched into R246 by make_firmware.py (IMM_PATCHES
 * 0x0191AB52: the audio DMA callback pointer; HOOKS 0x01911B98: the kTE_Idle vtable run slot), so they must be core
 * symbols. The page reads the counters through kennel/kn_exports.c. Moved out of screens/sysmon.c (op1r-src 175ca8c).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#include "../op1_synth.h"
#include "../kennel/kn_wdog.h"
#include "../kn_mem.h"                                 /* kn_hot: the per-block bookkeeping, one block of lines */

#ifdef OP1_HOST
volatile uint32_t kn_bt_split[8], kn_bt_kennel[2];               /* host: kennel/kn_boottime.c's boot stage ms */
volatile uint32_t kn_lz_on;                                        /* host: kennel/kn_lzscr.c */
extern uint32_t sm_host_cycles;
#define READ_CYCLES()            (sm_host_cycles)
extern void sm_host_cb(void) __attribute__((weak));               /* a test's stand-in for R246's callback */
#undef AUDIO_CB                                                    /* (sysmon.c's, when a test includes both) */
#define AUDIO_CB(a, b, c)        (sm_host_cb ? sm_host_cb() : (void)0)
#define AUDIO_CB_FN              ((void (*)(void *, void *, void *))0)
#else
static inline uint32_t READ_CYCLES(void) { uint32_t c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c)); return c; }
#define AUDIO_CB(a, b, c)        (((void (*)(void *, void *, void *))0xFFA04804)((a), (b), (c)))
#define AUDIO_CB_FN              ((void (*)(void *, void *, void *))0xFFA04804)
#endif
#if KN_DIAG                                              /* test build only (ARCHITECTURE.md "Release and test builds") */
#include "../kennel/kn_astack.h"
#ifdef OP1_HOST
#include "../kennel/kn_astack.c"                         /* host tests include this file; the core links kn_astack.c */
#endif
#endif

volatile uint32_t sm_cy[SMC_N] kn_hot;
volatile uint32_t sm_aud_busy kn_hot, sm_aud_max kn_hot, sm_aud_last_t0 kn_hot, sm_aud_max_period kn_hot;   /* ISR side, reset by the GUI */
/* the slowest block since the page asked (sm_wb_reset): cycles of each audio class (sm_cy[SMC_*] deltas of that
 * block), the whole callback (SMC_N) and the nominal block length (SMC_N + 1, kn_audio_block_cycles()); and the
 * shortest start-to-start interval (sm_gap_min). The peak marker divides by that interval, so a callback that started
 * late makes the next one look slow; the nominal block does not. Per block: SMC_N copies at the start and two
 * compares; the split is copied only when a new worst block is seen. */
volatile uint32_t sm_wb[SMC_N + 2] kn_hot, sm_wb_reset kn_hot, sm_gap_min kn_hot;
/* FX renders, every position (dispatcher.c fx_render and fx_render_stereo, stock or plugin; the master counted since
 * 2026-11-06, before that a block with only the master FX read "fx -") and how many ran in the slowest block: page 5
 * says "fx -" when that block had none (no FX was on or reached, not a cheap one) */
volatile uint32_t sm_fx_calls kn_hot, sm_wb_fxn kn_hot;
static uint32_t wb_fx0 kn_hot;
extern uint32_t kn_audio_block_cycles(void);
static uint32_t wb_cy0[SMC_N] kn_hot;
extern void kn_audio_begin(void) __attribute__((weak));
extern void kn_audio_end(uint32_t used) __attribute__((weak));
extern void kn_sound_block_end(void);
#if KN_DIAG
extern void kd_block_begin(void) __attribute__((weak));      /* diagnostic counters (kennel/kn_diag.c), page 7 */
extern void kd_block_end(uint32_t cycles, uint32_t nominal, uint32_t fx_calls, uint32_t cb) __attribute__((weak));
#endif
kn_audio_text void sm_audio_cb(void *a, void *b, void *c)                  /* replaces the callback pointer (audio::init) */
{
    uint32_t t0 = READ_CYCLES();
    extern void kn_input_clock(uint32_t),kn_input_end(void);
    kn_input_clock(t0);
    for (int i = 0; i < SMC_N; i++) wb_cy0[i] = sm_cy[i];
    wb_fx0 = sm_fx_calls;
#if KN_DIAG
    if (kd_block_begin) kd_block_begin();
#endif
    if (kn_audio_begin) kn_audio_begin();
    { extern void kn_foreign_line_in(int32_t *) __attribute__((weak));   /* the bridge (kn_foreign.h): the line input's two
                                                                           * sides before R246 sums them */
      if (kn_foreign_line_in && b && *(volatile int32_t *)0xFF8010B4 == 1) kn_foreign_line_in((int32_t *)b); }
#if KN_DIAG
    const uint32_t cb0 = READ_CYCLES();                      /* page 7's named breakdown: R246's callback alone */
    if (kn_astack_top) {                                     /* page 7's stk switch: R246's callback on the L1 stack */
        if (AUDIO_CB_FN) kn_astack_run(AUDIO_CB_FN, a, b, c);
        kn_astack_check();                                   /* both guards; a changed word switches it off for good */
    } else
#endif
        AUDIO_CB(a, b, c);                                   /* stk off (the default) and release: exactly the old call */
#if KN_DIAG
    const uint32_t cb = READ_CYCLES() - cb0;
#endif
    kn_input_end();
    kn_sound_block_end();
    kn_wd_kick();                                            /* hang detector (kennel/kn_wdog.c): the audio runs */
    uint32_t d = READ_CYCLES() - t0, p = t0 - sm_aud_last_t0;
    if (kn_audio_end) kn_audio_end(d);
    sm_aud_last_t0 = t0;
    sm_aud_busy += d;
    if (d > sm_aud_max) { sm_aud_max = d; sm_aud_max_period = p; }
    if (sm_wb_reset) { sm_wb_reset = 0; sm_wb[SMC_N] = 0; sm_gap_min = 0xFFFFFFFFu; }
    else if (p < sm_gap_min) sm_gap_min = p;                 /* (the first interval after a reset can be stale) */
    if (d > sm_wb[SMC_N]) {
        for (int i = 0; i < SMC_N; i++) sm_wb[i] = sm_cy[i] - wb_cy0[i];
        sm_wb[SMC_N] = d; sm_wb[SMC_N + 1] = kn_audio_block_cycles();
        sm_wb_fxn = sm_fx_calls - wb_fx0;
    }
#if KN_DIAG
    if (kd_block_end) kd_block_end(d, kn_audio_block_cycles(), sm_fx_calls - wb_fx0, cb);
#endif
}

void *volatile sm_idle_obj;                                  /* kTE_Idle thread object (VDK thread) */
#ifndef OP1_HOST
void sm_idle_run(void *self)                                 /* kTE_Idle vtable run slot; never returns */
{
    sm_idle_obj = self;
    ((void (*)(void *))0x01A5E240)(self);
}
#endif

/* optional profile counters for the page's last line: weak in the core, so the pointers are 0 when absent */
#ifdef OP1_HOST
volatile uint32_t *const sm_ps_prof = 0, *const sm_dp_prof = 0;
volatile int32_t *const sm_db_err = 0;
#else
extern volatile uint32_t ps_prof[7] __attribute__((weak));   /* paulstretch phase cycles (shelved/paulstretch) */
extern volatile uint32_t dp_prof[2] __attribute__((weak));   /* drum+ voice render cycles (drumplus/dp_fw.c) */
extern int32_t op1_db_last_err __attribute__((weak));        /* last DB write error (op1_db_write) */
volatile uint32_t *const sm_ps_prof = ps_prof, *const sm_dp_prof = dp_prof;
volatile int32_t *const sm_db_err = &op1_db_last_err;
#endif
