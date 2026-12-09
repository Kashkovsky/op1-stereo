/* Count-in before recording + metronome accent (docs/25).
 * REC held + metronome: the arm is latched (tape state 6, as Shift+REC), the stock metronome counts N beats (4/8/16,
 * settings page), then PLAY is pressed from the main loop: recording runs until STOP. STOP or REC + metronome again
 * cancels. Beats come from the stock metronome's own beat clock, so count-in and metronome clicks never double;
 * the first beat of each 4/4 bar is accented (higher click), also for the normal metronome.
 * Click sound (ci_click, settings page red, 2026-11-07): 0 TONE = the stock square click; 1 TICK, 2 WOOD = an
 * unpitched noise tick or a woodblock knock from tape/click_tables.h, mixed into the output at the stock click's
 * sample, at the metronome level, accented on beat 1. The stock render still runs (phase, beat clock, sync out) with
 * its level at 0 for the block. */
#include "../op1_synth.h"
#include "../op1_feature_tape.h"

/* stock metronome state (metronome.cpp, docs/25) */
#ifdef OP1_HOST
extern uint8_t host_metro[0x40];
extern int32_t host_tape_state, host_tape_run, host_tape_speed;
void host_dispatch_key(int code, int pressed);
void host_set_mode(void);
#define SET_MODE()      host_set_mode()
extern int16_t host_out_l[64], host_out_r[64];
#define OUT_L           host_out_l
#define OUT_R           host_out_r
#define MB              host_metro
#define TAPE_STATE      host_tape_state
#define TAPE_RUN        host_tape_run
#define TAPE_SPEED      host_tape_speed
extern int32_t host_tape_pos;
#define TAPE_POS        host_tape_pos
#else
#define MB              ((volatile uint8_t *)0x01AADABC)
#define TAPE_STATE      (*(volatile int32_t *)0x018C17D4)
#define TAPE_RUN        (*(volatile int32_t *)0xFF802960)      /* 1 / 2: tape (re)started: the render resets the phase */
#define TAPE_SPEED      (*(volatile int32_t *)0xFF802970)      /* phase step while M_TAPE: (speed >> 21) * 0x4000 */
#define TAPE_POS        (*(volatile int32_t *)0xFF802974)      /* tape position, 1/64 samples (docs/22) */
#define SET_MODE()      (((void (*)(void))0x01A581F4)())        /* TapeController::set_mode */
#define OUT_L           ((int16_t *)0xFF800D34)                 /* out_l16_buf: tape + live, the metronome adds to it */
#define OUT_R           ((int16_t *)0xFF800DB4)
#endif
#include "click_tables.h"
extern uint8_t ci_click;                                        /* core data (kennel/kn_tape.c): 0 TONE, 1 TICK, 2 WOOD */
#define M_ENV     (*(volatile uint16_t *)(MB + 0x00))          /* click envelope, decays per sample */
#define M_START   (*(volatile uint16_t *)(MB + 0x02))          /* envelope start value */
#define M_LEVEL   (*(volatile int16_t  *)(MB + 0x04))          /* the render's lowpass coefficient, 0xA3 + 0x28F x volume (R246 0x019DE670); 0 = no click here */
#define M_ON      (*(volatile int16_t  *)(MB + 0x08))          /* the metronome level (0..32768: the orange knob x 0x1FF,
                                                                * metronome_set_level 0x019DE670): clicks on beat wraps only
                                                                * if != 0; the tempo screen draws it (0x019DE6F0, Q15) */
#define M_HALF    (*(volatile int32_t  *)(MB + 0x0C))          /* square half period (samples): pitch */
#define M_TAPE    (*(volatile uint8_t  *)(MB + 0x14))          /* phase follows the tape speed (0x01AADAD0) */
#define M_RESET   (*(volatile uint8_t  *)(MB + 0x16))          /* phase was reset on tape start (0x01AADAD2) */
#define M_LEN     (*(volatile int32_t  *)(MB + 0x1C))          /* beat length in phase units */
#define M_PHASE   (*(volatile int32_t  *)(MB + 0x20))          /* beat phase, counts down, wraps by the length */

#define CI_LEVEL_MIN  0x3000                 /* count-in level when the metronome level is 0 */
#define ACC_BLOCKS    12                     /* accent pitch held this many blocks (~17 ms, the click's decay) */

static volatile uint8_t ci_on, ci_play_req;  /* counting (audio), PLAY wanted (main loop) */
static volatile uint8_t ci_ext;             /* MIDI-only recording: do not arm audio tape */
static volatile int ci_left;
static int32_t bar_beat;                     /* beat in the bar, 0 = accent */
static int32_t acc_left, acc_half;
static int32_t since_wrap = 0x7FFFFFFF;      /* blocks since the last beat */
static int32_t bar_anchor;                   /* tape position (samples) of a beat 1: 0, or where a count-in recorded */

/* accent from the tape position while the beats follow the tape: the stock phase moves with the tape, so a beat
 * is a tape position; beat length in samples = len / 0x4000 (0x4000 phase units per sample at 1x) */
static int tape_accent(void)
{
    int32_t beat = M_LEN / 0x4000;                                /* (once per beat, not per sample) */
    if (beat <= 0) return 0;
    int32_t d = (TAPE_POS >> 6) - bar_anchor + beat / 2;
    int32_t idx = d >= 0 ? d / beat : -((-d + beat - 1) / beat);
    return (idx & 3) == 0;
}           /* accent: blocks left, the stock half period to restore */
static uint8_t on_forced, saved_level_set;              /* on_forced: the count turned a level of 0 to 1 */
static int16_t saved_level;

/* the TICK / WOOD click under way: table, length, position, gain (the stock click's start level, M_START) */
static const int16_t *ck_tab;
static int32_t ck_len, ck_pos, ck_gain;
static void click_start(int accent, int32_t level)
{
    if (ci_click == 1) { ck_tab = accent ? ck_tick_acc : ck_tick; ck_len = accent ? (int32_t)(sizeof ck_tick_acc / 2) : (int32_t)(sizeof ck_tick / 2); }
    else { ck_tab = accent ? ck_wood_acc : ck_wood; ck_len = accent ? (int32_t)(sizeof ck_wood_acc / 2) : (int32_t)(sizeof ck_wood / 2); }
    ck_gain = level; ck_pos = 0;                                /* the stock click's own amplitude, 0x2000 + volume / 2 */
}
static void click_mix(int from)                                 /* adds the click under way from sample `from` */
{
    if (!ck_tab) return;
    for (int i = from; i < 64 && ck_pos < ck_len; i++, ck_pos++) {
        /* tables peak at 0.99; start 0x5FE0 (volume max) gives 0.197 of full scale = the stock click's peak (native capture
         * 2026-11-14: -17.5 dBFS after the master at volume max, 3 dB lower at half volume, as 0x5FE0 : 0x3FF0) */
        int32_t v = (((int32_t)ck_tab[ck_pos] * ck_gain) >> 13) * 17 >> 8;
        v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        int32_t l = OUT_L[i] + v, r = OUT_R[i] + v;
        OUT_L[i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        OUT_R[i] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
    if (ck_pos >= ck_len) ck_tab = 0;
}


/* The count's changes back. Until 2026-11-24 the level was kept in a byte and written back whole: after any count-in
 * (REC + metronome, QUANT, the MIDI sequencer) the level word was its low byte (0x3FE0 -> 0xE0), so the tempo screen
 * showed the metronome level at 0 until orange was turned (users on 3.3.1, seen after a tape switch); the clicks kept
 * their loudness (the render takes it from 0x01AADABE). Now only a level the count raised from 0 goes back to 0. */
static void restore_metro(void)
{
    if (on_forced) { if (M_ON == 1) M_ON = 0; on_forced = 0; }
    if (saved_level_set) { M_LEVEL = saved_level; saved_level_set = 0; }
}

/* L1 audio callback, around the stock metronome::render (0x019DE548): tape hook `metro` (kennel/kn_tape.c) */
void ci_metro(void (*render)(void))
{
    /* will this block wrap (as the render computes it)? then set the accent pitch before the click starts */
    int restart = (TAPE_RUN == 1 || TAPE_RUN == 2) && !M_RESET;  /* the render resets the phase to 0 first */
    int32_t step = M_TAPE ? (TAPE_SPEED >> 21) * 0x4000 : 0x100000;   /* the render's own phase step */
    if (ci_on && step < 0x100000)                                 /* tape-synced phase stands still while stopped: */
        M_PHASE -= 0x100000 - step;                               /* count in at the tempo (the untied step) */
    int32_t before = M_PHASE;
    int will = (restart ? 0 : before) - step < 0;
    if (restart) bar_beat = 0;
    int tape_bar = M_TAPE && !ci_on;                              /* beats follow the tape: bar from its position */
    int acc_now = tape_bar ? (will && tape_accent()) : (will && bar_beat == 0);
    if (acc_now && (M_ON || ci_on) && !acc_left) {
        acc_half = M_HALF; M_HALF = acc_half > 1 ? acc_half / 2 : 1; acc_left = ACC_BLOCKS + 1;
    }
    /* the count's start beat: silent, the tape start's re-sync click (moments later, where recording really
     * starts) is beat 1 instead (hardware: a double click); the accent pitch is held until that click */
    int mute = will && ci_on && ci_left <= 0;
    int32_t on = M_ON;
    if (mute) { M_ON = 0; if (acc_left) acc_left = (M_LEN >> 21) + ACC_BLOCKS; }
    int16_t level = M_LEVEL;
    int own = ci_click == 1 || ci_click == 2;                     /* our click: the stock one silent this block */
    if (own) M_LEVEL = 0;
    render();
    if (own) M_LEVEL = level;
    if (mute) M_ON = on;
    if (own) {
        click_mix(0);                                             /* the tail of a click that started earlier */
        if (will && (on || ci_on) && !mute && level > 0) {
            int32_t per = step >> 6, at = restart ? 0 : (per > 0 ? (before + per - 1) / per : 0);   /* the wrap's sample */
            if (at < 0) at = 0;
            if (at > 63) at = 63;
            click_start(acc_left > 0, M_START);
            click_mix(at);
        }
    } else ck_tab = 0;
    int wrapped = restart || M_PHASE > before;                    /* counts down; a wrap jumps up by the length */
    if (acc_left && !--acc_left) M_HALF = acc_half;               /* accent click over: stock pitch again */
    if (since_wrap < 0x7FFFFFFF) since_wrap++;
    if (!wrapped) return;
    /* a beat less than half a beat after the previous one is the stock re-sync on tape start (the phase is reset
     * to 0): the same beat again, so the bar does not advance (hardware: else the bar after the count had 3 beats) */
    int resync = since_wrap < (M_LEN >> 21);                      /* len / 0x100000 blocks per beat, / 2 */
    since_wrap = 0;
    if (resync) {
        if (acc_left > ACC_BLOCKS) acc_left = ACC_BLOCKS;          /* the held start accent: this click, then stock */
        return;
    }
    bar_beat = restart ? 1 : (bar_beat + 1) & 3;                  /* (counted bar: count-in, untied metronome) */
    if (ci_on) {
        if (ci_left <= 0) {                                       /* the beat after the count: start recording */
            ci_on = 0; ci_play_req = 1;
        } else if (--ci_left == 0) restore_metro();               /* last count click: the start beat is stock */
    }
}

/* key thread: REC held + metronome pressed, tape armed by the held REC (state 3) */
static void ci_begin(void);
int ci_start(void)
{
    if (ci_on || ci_play_req || TAPE_STATE != 3) return 0;
    ci_ext = 0;
    TAPE_STATE = 6;                                               /* latched arm (Shift+REC): REC can be released */
    ci_begin();
    return 1;
}
static int ci_start_ext(void)
{
    if (ci_on || ci_play_req || TAPE_STATE != 0) return 0;
    ci_ext = 1; ci_begin(); return 1;
}
static void ci_begin(void)
{
    on_forced = M_ON == 0;
    if (M_LEVEL == 0) { saved_level = M_LEVEL; saved_level_set = 1; M_LEVEL = CI_LEVEL_MIN; }
    bar_beat = 0;
    since_wrap = 0x7FFFFFFF;
    bar_anchor = TAPE_POS >> 6;                                   /* recording starts here: beat 1 */
    ci_left = ci_beats;
    if (on_forced) M_ON = 1;                                      /* clicks on the stock beat clock (a level that is
                                                                   * on stays as it is: the tempo screen shows it) */
    M_PHASE = 0;                                                  /* first click on the next block */
    ci_on = 1;
}
int ci_counting(void) { return ci_on; }
static int ci_pending(void) { return ci_on || ci_play_req; }
void ci_cancel(void)
{
    if (!ci_on && !ci_play_req) return;
    if (ci_on && ci_left > 0) restore_metro();
    ci_on = 0; ci_play_req = 0; ci_ext = 0;
}

/* main loop, after the stock tape_c::service(0) (tape hook `service`): presses PLAY once the count is over */
void ci_tick(void)
{
    if (ci_play_req) {
        int ext = ci_ext; ci_ext = 0;
        if (ext ? TAPE_STATE == 0 : TAPE_STATE == 6) {                                    /* still armed (not cancelled by the stock keys) */
#ifdef OP1_HOST
            host_dispatch_key(0x22, 1); host_dispatch_key(0x22, 0);
#else
            ((void (*)(int, int))0x019B6C74)(0x22, 1);            /* KeyHandler::dispatch_key: as a user PLAY */
            ((void (*)(int, int))0x019B6C74)(0x22, 0);
#endif
        }
        ci_play_req = 0; /* clear after PLAY: pending never gaps */
    }
}

/* key thread (tape hook `key`): REC held + metronome from stop starts the count; the combo again or STOP cancels */
static uint8_t rec_held, metro_swallow;
int ci_key(int code, int pressed, int tape_screen)
{
    (void)tape_screen;
    if (code == 0x21) rec_held = (uint8_t)pressed;
    if (code == 0x01) {
        if (!pressed && metro_swallow) { metro_swallow = 0; return 1; }
        if (pressed && rec_held) {
            if (ci_counting()) {                                  /* again: cancel, disarm as a REC release would */
                ci_cancel();
                TAPE_STATE = 0;
                SET_MODE();
                metro_swallow = 1; return 1;
            }
            if (ci_start()) { metro_swallow = 1; return 1; }
        }
    }
    if (code == 0x23 && pressed) ci_cancel();                     /* STOP: the stock code disarms */
    return 0;
}

static const op1_countin_t ci_provider = { ci_start_ext, ci_pending, ci_cancel };
static void ci_event(int id, int32_t arg) { (void)arg; if (id == OP1_EV_REGISTER) op1_countin_register(&ci_provider); }

static const struct op1_tape_hooks ci_hooks = { .metro = ci_metro, .service = ci_tick, .key = ci_key };
static const char *const ci_claims[] = { "tape.metro", 0 };
const op1_feature_t FEATURE_countin = { .api = OP1_FEATURE_API, .priority = 420, .name = "countin", .tape = &ci_hooks, .event = ci_event, .claims = ci_claims };
