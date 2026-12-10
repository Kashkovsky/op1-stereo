/* STEFAN, the free tape machine (tape/tm.c, tape/tm_on.c, tape/tm_l1.S; after op1r-src tape/tm.c by xoza).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef TM_H
#define TM_H
#include <stdint.h>

#define TM_SLOTS_MAX 32                                          /* 32 x 64 KB = 2 MiB; tm_on.c falls back to 16 */
#define TM_CHUNKS    0x1E5                                       /* chunks per track (R246) */

/* per track: speed Q16 (negative = reverse); own loop in / out (samples) and on; lset: loop in set (marker shown);
 * mute; stop: the head stands, silent (Shift + STOP / PLAY on STEFAN's screen) */
typedef struct { int32_t speed; int32_t lin, lout; uint8_t lon, lset, mute, stop; } tm_track;
extern volatile tm_track tm_tr[4];
extern volatile uint8_t tm_on, tm_live, tm_rec_enable, tm_sel, tm_sel_own, tm_scrub_track, tm_hold_heads, tm_svc_busy;
extern volatile int8_t tm_scrub;
extern volatile int32_t tm_xoff;                                 /* the transport's keep-alive jumps undone (tape/tm.c) */
extern volatile uint32_t tm_cyc, tm_blocks, tm_miss, tm_loads;

typedef void (*tm_hloop_fn)(const int16_t *d, int32_t r, int32_t st, uint32_t gains, int32_t shift, int32_t *accL,
                            int32_t *accR, int16_t *out);
extern tm_hloop_fn tm_hloop_l1;
void tm_hloop_c(const int16_t *d, int32_t r, int32_t st, uint32_t gains, int32_t shift, int32_t *accL, int32_t *accR, int16_t *out);

int tm_attach(int16_t *mem, int nslots);
int16_t *tm_detach(void);
int tm_slots(void);
void tm_block(void);                                             /* audio ISR (fxroute.c fr_snap) */
void tm_rec_entry(void *bus);                                    /* audio ISR (kennel/kn_rec.c kn_rec_block) */
int tm_service(void);                                            /* main loop (kn_tape.c ci_service) */
void tm_tape_switch(void);                                       /* kn_tapes.c do_switch */
void tm_range_changed(int t, int32_t a, int32_t b);              /* kn_tape.c op1_tape_restore: reread those chunks */
void tm_set_head(int t, int32_t pos);
int32_t tm_head_pos(int t);
int tm_span(int t, int32_t *lo, int32_t *hi);
int tm_scrubbing(void);

/* on / off (tape/tm_on.c): 0 done (or already so), else one of these; the settings switch (step C) shows a toast */
#define KN_STEFAN_ENOMEM  -1                                     /* heap 0 has less than 1 MiB (+ reserve) to give */
#define KN_STEFAN_EL1     -2                                     /* R246's L1 bytes differ (another firmware, a damaged image) */
#define KN_STEFAN_EWRITE  -3                                     /* an L1 write did not read back (R246's bytes restored) */
#define KN_STEFAN_EREC    -4                                     /* the tape or the album records: nothing changed */
int kn_stefan_set(int on);
void kn_stefan_service(void);                                    /* main loop: kn_stefan_req (test poke) */
extern volatile uint8_t kn_stefan_req;                           /* 1 on, 2 off: done by the main loop */
extern volatile int32_t kn_stefan_res;                           /* its result */
extern volatile uint32_t kn_stefan[6];
extern uint32_t kn_stefan_expect;                                /* the FNV of R246's range stefan_on insists on */
#endif
