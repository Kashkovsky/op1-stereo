/* Punch in / out at tape markers (docs/26). Tape held + REC toggles punch mode. While on, the next marker crossed in
 * the direction of travel (forward or reverse, any speed, across the loop wrap) punches in, the one after punches out
 * and punch mode turns off. PLAY / STOP turn it off. The punches are the stock manual ones (REC held while playing:
 * tape state 10 -> 5, release 5 -> 10), made from the main loop.
 * Quantized punch (settings page PUNCH: punch.quant, punch.grid; 2026-11-17, branch tape-quant): every take starts
 * and ends on the tape's beat grid (from 0:00, as MIDI Tape quantizes). The tape records from REC as before, but the
 * record node writes nothing until the next step; REC released / STOP run on to the next step. ARCHITECTURE.md
 * "Quantized punch" has the R246 record-node words this uses. */
#include "../op1_synth.h"
#include "../op1_feature_tape.h"
#include "../op1_feature_midi.h"

#define PU_OFF  0
#define PU_ARM  1                            /* waiting for the "in" marker */
#define PU_REC  2                            /* punched in, waiting for the "out" marker */
#define PU_JUMP (64 * 16)                    /* a position step bigger than this (16x speed) is a jump, not travel */

#ifdef OP1_HOST
extern int32_t host_tape_state, host_tape_pos, host_loop_in, host_loop_out, host_loop_on, host_run;
int host_clips_ok(void);                           /* the stock REC-press checks (punch_test.c) */
void host_set_mode(void);
void host_dispatch_key(int code, int pressed);
#define TAPE_STATE  host_tape_state
#define TAPE_POS    host_tape_pos
#define LOOP_IN     host_loop_in
#define LOOP_OUT    host_loop_out
#define LOOP_ON     host_loop_on
#define CLIPS_OK()  host_clips_ok()
#define SET_MODE()  host_set_mode()
/* the record node's words and the other inputs, as plain data for the tests */
uint8_t pq_host_started, pq_host_recflag, pq_host_stefan, pq_host_view, pq_host_ci;
int16_t pq_host_target;
int32_t pq_host_node, pq_host_ext[2], pq_host_speed = 1;
uint32_t pq_host_bpm = 0x42F00000;                        /* 120.0f */
#define TAPE_RUN    host_run
#define REC_STARTED pq_host_started
#define REC_NODE    pq_host_node
#define REC_TARGET  pq_host_target
#define REC_FLAG    pq_host_recflag
#define EXT_LO      pq_host_ext[0]
#define EXT_HI      pq_host_ext[1]
#define FWD()       (pq_host_speed >= 0)
#define BPM_BITS    pq_host_bpm
#define KEY_DISPATCH host_dispatch_key
#define STEFAN()    pq_host_stefan
#define VIEW_OPEN() pq_host_view
#define CI_PENDING() pq_host_ci
static uint32_t irq_off(void) { return 0; }
static void irq_on(uint32_t m) { (void)m; }
#else
#define TAPE_STATE  (*(volatile int32_t *)0x018C17D4)
#define TAPE_POS    (*(volatile int32_t *)0xFF802974)     /* 1/64 samples */
#define LOOP_IN     (*(volatile int32_t *)0x01B4EF34)     /* samples (tape_c 0x01A53DA0) */
#define LOOP_OUT    (*(volatile int32_t *)0x01B4EF38)     /* samples (tape_c 0x01A53D88) */
#define LOOP_ON     (*(volatile uint8_t *)0xFF8029C5)
/* the stock REC-press checks (on_key 0x21): clips left, clipboard idle */
static int pu_clips_ok(void)
{
    if (*(int32_t *)((uint8_t *)((void *(*)(void))0x0195BBB4)() + 0x1A00) < 1) return 0;
    return ((int (*)(void))0x0191C750)() != 0 && ((int (*)(void))0x0191554C)() == 0;
}
#define CLIPS_OK()  pu_clips_ok()
#define SET_MODE()  (((void (*)(void))0x01A581F4)())      /* TapeController::set_mode */
/* the record node (L1 0xFFA06334, after the tape block hook in each audio callback) and set_mode's words */
#define TAPE_RUN    (*(volatile int32_t *)0xFF802960)     /* 1 recording, 2 playing: set_mode makes a clip only from 1 */
#define REC_STARTED (*(volatile uint8_t *)0x018C17D8)     /* the node's started flag: 0 + run 1 = its start path */
#define REC_NODE    (*(volatile int32_t *)0x018C17EC)     /* the node's cache entry (0: looked up again) */
#define REC_TARGET  (*(volatile int16_t *)0xFF8029E0)     /* the node's gain target (0x7FFF from its start path) */
#define REC_FLAG    (*(volatile uint8_t *)0xFF8029EC)     /* the extent grows only while 1 (0x01A54BB4) */
#define EXT_LO      (*(volatile int32_t *)0xFF8029E4)     /* the recorded extent: set_mode's clip */
#define EXT_HI      (*(volatile int32_t *)0xFF8029E8)
#define FWD()       (*(volatile uint8_t *)0x018C17D0 != 0)   /* tape_direction_forward: set_mode's speed sign */
#define BPM_BITS    (*(volatile uint32_t *)0x018C1878)    /* tempo, float 40..220 */
#define KEY_DISPATCH ((void (*)(int, int))0x019B6C74)     /* KeyHandler::dispatch_key, below the key hooks */
#define STEFAN()    op1_tape_stefan()
#define VIEW_OPEN() op1_tape_view_open()
#define CI_PENDING() op1_countin_pending()
static uint32_t irq_off(void) { uint32_t m; __asm__ volatile ("cli %0;" : "=d"(m)); return m; }
static void irq_on(uint32_t m) { __asm__ volatile ("sti %0;" : : "d"(m)); }
#endif

/* tm_pos / tm_n: the markers (tape/markers.c), pu_mode PU_OFF / PU_ARM / PU_REC (drawn by the markers): core data,
 * op1_feature_tape.h */
static volatile uint8_t pu_req;              /* 1 punch in, 2 punch out (main loop) */
static int32_t pu_prev = -1;
static uint8_t pu_hold;                      /* punch mode off by PLAY, the recording continues */                 /* tape position (samples) at the last block */

/* ---- quantized punch ----
 * Audio thread (pq_block, before the record node in the same callback):
 *   take start (run became 1)  not on a step: hold (node flag 1, node 0, target 0: it runs at gain 0, and OP-1
 *                               recording adds, so nothing changes on the track); on a step: let it run
 *   block before the start step flag 0: the node's own start path resets the extent and fades in over the block,
 *                               so the gain is full from the step
 *   first block at the end step save the extent, run 2: the node's stop path fades out; then it writes nothing
 * Main loop (pq_finish): flag 1, target 0, extent frozen at [start, end] and run 1 again with interrupts masked, then
 * the stock stop (5 -> 10 + set_mode, or STOP), so set_mode makes the clip and sends REC after as usual.
 * Stands down for count-in takes, STEFAN, the MIDI Tape view and mic takes (state 8). */
enum { PQ_IDLE, PQ_HOLD, PQ_REC, PQ_CLOSED, PQ_SKIP };
#define PQ_SNAP   32                         /* samples after a step that still count as on it */
#define PQ_SNAP_STILL 1024                   /* the same for a take from a standing start: the transport's own latency
                                              * (the key, set_mode, the first blocks) has moved the playhead past the step */
#define PQ_CI     64                         /* blocks: a take this soon after a count-in was pending is the count-in's */
static volatile uint8_t pq, pq_stop, pq_now, pq_then_stop, pq_fwd, pq_jump, pq_opened, pq_prev_run, pq_ci = 0xFF;
static volatile int32_t pq_step;             /* grid step (samples), 0 = off: main loop, from the settings and tempo */
static int32_t pq_tstep, pq_snap = PQ_SNAP;   /* the step latched, the snap window of the take at hand */
static uint8_t pq_still;                     /* the playhead didn't move in the block before: a standing start */
                    /* the step latched for the take at hand */
static volatile int32_t pq_in, pq_out = -1, pq_last, pq_lo, pq_hi;
static uint8_t pq_on, pq_grid, pq_swallow;   /* settings; keys swallowed until their release (bit 0 REC, 1 STOP) */
static uint32_t pq_bpm_seen;

static int pq_rec_state(int s) { return s == 4 || s == 5 || s == 7; }
/* the step at or after p in the direction of travel (a step up to PQ_SNAP behind p counts). Inside a loop the loop
 * end counts as a step: a step past it is never reached (a loop with no step inside it still opens and closes) */
static int32_t pq_next(int32_t p, int fwd)
{
    int32_t st = pq_tstep, g;
    if (fwd) { int32_t x = p - pq_snap; g = x <= 0 ? 0 : (x + st - 1) / st * st; }
    else g = (p + pq_snap) / st * st;
    if (LOOP_ON && LOOP_OUT > LOOP_IN && p >= LOOP_IN && p <= LOOP_OUT) {
        if (fwd && g > LOOP_OUT) g = LOOP_OUT;
        if (!fwd && g < LOOP_IN) g = LOOP_IN;
    }
    return g;
}
/* open in the last block that ends at or before the step (its fade-in ends there): full gain from the step on */
static int pq_reached(int32_t pos, int32_t at, int32_t blk) { return pq_fwd ? pos + 2 * blk > at : pos - 2 * blk < at; }

void pq_block(void)
{
    int run = TAPE_RUN, st = TAPE_STATE, prev_run = pq_prev_run;
    int32_t pos = TAPE_POS >> 6, d = pos - pq_last;
    int was_still = pq_still;
    pq_still = d == 0;
    pq_prev_run = (uint8_t)run;
    pq_last = pos;
    if (CI_PENDING()) pq_ci = 0; else if (pq_ci < 0xFF) pq_ci++;
    if (pq == PQ_IDLE) {
        if (run != 1 || prev_run == 1 || !pq_rec_state(st) || REC_STARTED) return;    /* not a take's first block */
        if (!pq_step || pq_ci < PQ_CI || STEFAN() || VIEW_OPEN()) { pq = PQ_SKIP; return; }
        pq_tstep = pq_step; pq_snap = was_still ? PQ_SNAP_STILL : PQ_SNAP; pq_fwd = (uint8_t)FWD(); pq_jump = 0; pq_stop = pq_now = pq_then_stop = 0; pq_out = -1;
        pq_in = pq_next(pos, pq_fwd);
        if (pq_fwd ? pq_in <= pos : pq_in >= pos) { pq = PQ_REC; pq_opened = 1; return; }   /* on a step: as stock */
        REC_STARTED = 1; REC_NODE = 0; REC_TARGET = 0;                                /* hold at gain 0 */
        pq = PQ_HOLD; pq_opened = 0;
        return;
    }
    if (pq == PQ_SKIP) { if (run != 1 || !pq_rec_state(st)) pq = PQ_IDLE; return; }
    if (!pq_rec_state(st) || (run != 1 && pq != PQ_CLOSED)) { pq = PQ_IDLE; return; } /* ended elsewhere: stock */
    if (pq == PQ_CLOSED) { if (run == 1) TAPE_RUN = 2; return; }   /* a set_mode from elsewhere: stay closed */
    int32_t blk = d < 0 ? -d : d;
    if (blk > PU_JUMP) {                                     /* a loop wrap or a locate: the steps from here */
        pq_jump = 1; blk = 64;
        if (pq == PQ_HOLD) pq_in = pq_next(pos, pq_fwd);
        if (pq_out >= 0) pq_out = pq_next(pos, pq_fwd);
    }
    if (!blk) blk = 64;
    if (pq == PQ_HOLD) {
        REC_TARGET = 0;
        if (pq_now) { TAPE_RUN = 2; pq = PQ_CLOSED; return; }   /* STOP twice before the start: no take */
        if (!pq_reached(pos, pq_in, blk)) return;
        REC_STARTED = 0;                                     /* the node's start path: extent from here, fade in */
        pq = PQ_REC; pq_opened = 1;
    }
    if (pq_stop && pq_out < 0) {                             /* REC released / STOP: the next step after the start */
        int32_t o = pq_next(pos, pq_fwd);
        if (!pq_jump && (pq_fwd ? o <= pq_in : o >= pq_in)) o = pq_next(pq_in + (pq_fwd ? pq_tstep : -pq_tstep), pq_fwd);
        pq_out = o;
    }
    if (pq_now) pq_out = pos;                                /* STOP again: now */
    int32_t late = LOOP_ON && pq_out == (pq_fwd ? LOOP_OUT : LOOP_IN) ? blk : 0;   /* the loop end: the tape wraps
                                                              * before it, so close in the block that reaches it */
    if (pq_out >= 0 && (pq_now || (pq_fwd ? pos + late >= pq_out : pos - late <= pq_out))) {
        pq_lo = EXT_LO; pq_hi = EXT_HI;
        TAPE_RUN = 2;                                        /* the node's stop path: the fade-out starts at the step
                                                              * (this block's start), then it writes nothing */
        pq = PQ_CLOSED;
    }
}

/* main loop: the stock stop once the gate is closed */
static void pq_finish(void)
{
    if (pq != PQ_CLOSED) return;
    int st = TAPE_STATE;
    uint32_t m = irq_off();
    REC_STARTED = 1; REC_TARGET = 0; REC_NODE = 0; REC_FLAG = 0;   /* run 1 again without the start path, extent frozen */
    if (!pq_opened) { EXT_LO = 0x7FFFFFFF; EXT_HI = (int32_t)0x80000000; }   /* never opened: no clip (empty extent) */
    else if (pq_jump) { EXT_LO = pq_lo; EXT_HI = pq_hi; }      /* looped or jumped: R246's own range */
    else { EXT_LO = pq_in < pq_out ? pq_in : pq_out; EXT_HI = pq_in < pq_out ? pq_out : pq_in; }
    TAPE_RUN = 1; pq_prev_run = 1;
    pq = PQ_SKIP;                                            /* until this take has ended */
    irq_on(m);
    int stop = pq_then_stop;
    if (st == 5) { TAPE_STATE = 10; SET_MODE(); }            /* as REC released (a punch-out) */
    else if (pq_rec_state(st)) stop = 1;
    else { SET_MODE(); stop = 0; }                           /* stopped meanwhile (flash full): the clip, run as the state */
    if (stop) { KEY_DISPATCH(0x23, 1); KEY_DISPATCH(0x23, 0); }   /* as STOP */
}

/* main loop: the grid step from the settings and the tempo (midiseq's ms_grid_step for 1/4..1/16) */
static int32_t pq_bpm_q8(uint32_t b)
{
    int e = (int)((b >> 23) & 0xFF) - 127;
    if ((b >> 31) || e < 5 || e > 7) return 120 << 8;
    return (int32_t)(((b & 0x7FFFFF) | 0x800000) >> (15 - e));
}
static void pq_tempo(void)
{
    uint32_t b = BPM_BITS;
    if (b == pq_bpm_seen && (pq_step != 0) == (pq_on != 0)) return;
    pq_bpm_seen = b;
    uint32_t q8 = (uint32_t)pq_bpm_q8(b), g = pq_grid > 3 ? 0 : pq_grid;   /* 0 BAR, 1 1/4, 2 1/8, 3 1/16 */
    pq_step = !pq_on ? 0 : g == 0 ? (int32_t)(677376000u / q8) * 4 : (int32_t)(677376000u / (q8 << (g - 1)));
}
static void pq_settings(void)
{
    pq_on = op1_setting_value("punch", "quant") != 0;
    pq_grid = (uint8_t)op1_setting_value("punch", "grid");
    pq_bpm_seen = ~BPM_BITS;                                 /* recompute */
    pq_tempo();
}
/* this take's stop goes through the grid (REC released, STOP, a marker punch-out) */
static int pq_takes_stop(void) { return pq == PQ_HOLD || pq == PQ_REC; }
static void pq_request_stop(void) { pq_stop = 1; }
/* key thread, before the marker keys: a quantized take's REC release and STOP wait for the grid */
static int pq_key(int code, int pressed)
{
    if (!pressed && code == 0x23 && (pq_swallow & 2)) { pq_swallow &= (uint8_t)~2; return 1; }
    int live = pq_takes_stop();
    if (!live && pq != PQ_CLOSED) return 0;
    int st = TAPE_STATE;
    if (code == 0x21 && !pressed && st == 5) { if (live) pq_request_stop(); return 1; }   /* REC released: 5 -> 10 */
    if (code == 0x23 && pressed && (st == 4 || st == 7 || (st == 5 && (pu_mode == PU_REC || pu_hold || pq_stop || pq == PQ_CLOSED)))) {
        if (live) { if (pq_stop) pq_now = 1; else pq_request_stop(); }                  /* again: at once */
        if (st == 5) { pq_then_stop = 1; pu_mode = PU_OFF; pu_req = 0; pu_hold = 0; }  /* punch out, then STOP */
        pq_swallow |= 2;
        return 1;
    }
    return 0;
}

/* markers in the travelled stretch from a (exclusive) to b (inclusive), forward if a < b */
static int pu_crossed(int32_t a, int32_t b)
{
    for (int i = 0; i < tm_n; i++) {
        int32_t m = tm_pos[i];
        if (a < b ? (m > a && m <= b) : (m < a && m >= b)) return 1;
    }
    return 0;
}

static void pu_cross(void)
{
    if (pu_mode == PU_ARM) { pu_mode = PU_REC; pu_req = 1; }
    else if (pu_mode == PU_REC) { pu_mode = PU_OFF; pu_req = 2; }
}

/* audio thread, once per block (tape hook `block`) */
void pu_block(void)
{
    pq_block();
    if (pu_mode == PU_OFF) return;                              /* (pu_toggle sets pu_prev when arming) */
    int32_t pos = TAPE_POS >> 6, prev = pu_prev;
    pu_prev = pos;
    if (prev < 0 || pos == prev) return;
    int32_t d = pos - prev;
    if (d <= PU_JUMP && d >= -PU_JUMP) { if (pu_crossed(prev, pos)) pu_cross(); return; }
    /* a jump: the loop wrap (travelled to one loop end, continued from the other), else a locate (no crossing) */
    if (!LOOP_ON || LOOP_OUT <= LOOP_IN) return;
    int fwd = d < 0;                                          /* forward travel wraps back down to the loop in */
    int32_t a_end = fwd ? LOOP_OUT : LOOP_IN, b_start = fwd ? LOOP_IN : LOOP_OUT;
    if (pu_crossed(prev, a_end)) { pu_cross(); if (pu_mode == PU_OFF) return; }
    if (pu_crossed(fwd ? b_start - 1 : b_start + 1, pos)) pu_cross();
}

/* main loop (tape hook `service`): the stock punch state changes. The request is taken and acted on with the
 * interrupts off, punch mode re-checked: a key (pu_toggle / pu_filter) in between would leave the tape recording with
 * punch mode off, or lose its request (op1r 0956f94). */
void pu_service(void)
{
    pq_tempo();
    pq_finish();
    if (!pu_req) return;
    int ok = pu_req == 1 && CLIPS_OK();                       /* (stock calls: before the interrupts go off) */
    uint32_t m = irq_off();
    uint8_t r = pu_req;
    int mode = 0;
    pu_req = 0;
    if (r == 1 && pu_mode == PU_REC) {
        if (TAPE_STATE == 10 && ok) { TAPE_STATE = 5; mode = 1; }                       /* as REC held while playing */
        else pu_mode = PU_OFF;                                                          /* not playing / no clips */
    }
    if (r == 2 && pq_takes_stop()) pq_request_stop();                                   /* on the grid */
    else if (r == 2 && TAPE_STATE == 5) { TAPE_STATE = 10; mode = 1; }                  /* as REC released */
    irq_on(m);
    if (mode) SET_MODE();
}

/* key thread */
void pu_toggle(void)
{
    pu_hold = 0;
    if (pu_mode == PU_REC && TAPE_STATE == 5) {                                        /* stop a running punch */
        if (pq_takes_stop()) pq_request_stop(); else { TAPE_STATE = 10; SET_MODE(); }
    }
    pu_mode = pu_mode == PU_OFF ? PU_ARM : PU_OFF;
    pu_req = 0;
    pu_prev = TAPE_POS >> 6;                                  /* the current stretch never counts */
}
static void pu_out(void)
{
    if (TAPE_STATE != 5) return;
    if (pq_takes_stop()) pq_request_stop(); else { TAPE_STATE = 10; SET_MODE(); }
}

/* key thread, before the stock key; returns 1 if the key is consumed (press and release).
 * PLAY while punched in: 1st press punch mode off (still recording), 2nd press punch out (still playing).
 * STOP while recording by a punch: punch out first (state 5 = "REC held": the stock STOP skips it), then the stock
 * STOP. STOP while armed and stopped: punch mode off. */
int pu_key(int code)
{
    if (code == 0x22) {
        if (pu_mode == PU_REC) { pu_mode = PU_OFF; pu_req = 0; pu_hold = 1; return 1; }
        if (pu_hold) { pu_hold = 0; pu_out(); return 1; }
        return 0;
    }
    if (code == 0x23) {
        if (pu_mode == PU_REC || pu_hold) { pu_out(); pu_mode = PU_OFF; pu_req = 0; pu_hold = 0; }
        else if (pu_mode == PU_ARM && TAPE_STATE != 10) { pu_mode = PU_OFF; pu_req = 0; }
    }
    return 0;
}

/* key thread (tape hook `key`): tape held + REC toggles punch mode; PLAY / STOP as pu_key */
static uint8_t tape_held, rec_swallow, play_swallow;
static int pu_filter(int code, int pressed, int tape_screen)
{
    (void)tape_screen;
    if (code == 0x04) tape_held = (uint8_t)pressed;
    if (code == 0x21 && !pressed && rec_swallow) { rec_swallow = 0; return 1; }   /* tape + REC's own release */
    if (pq_key(code, pressed)) return 1;
    if (code == 0x21) {
        if (pressed && tape_held) { pu_toggle(); rec_swallow = 1; return 1; }
    }
    if (code == 0x22 || code == 0x23) {
        if (!pressed && code == 0x22 && play_swallow) { play_swallow = 0; return 1; }
        if (pressed && pu_key(code)) { if (code == 0x22) play_swallow = 1; return 1; }
    }
    return 0;
}

static void pu_event(int id, int32_t arg)
{
    (void)arg;
    if (id == OP1_EV_BOOT_DONE || id == OP1_EV_SETTING) pq_settings();
}
static const struct op1_tape_hooks pu_hooks = { .block = pu_block, .service = pu_service, .key = pu_filter };
const op1_feature_t FEATURE_punch = { .api = OP1_FEATURE_API, .priority = 410, .name = "punch", .tape = &pu_hooks,
                                      .event = pu_event };
