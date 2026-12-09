/* "trigguard": the trigger guard, a bounce guard for the keyboard's 24 note keys (plan: OP1-Emulator
 * docs/trigger-guard-preset-tools-plan-2026-11-09.md, section 1). A worn key switch bounces: one press arrives as
 * press, release, press within a few ms, and the OP-1 plays, records and sends the note twice. Our own design (kennel
 * branch keyguard, 2026-11-09, then core code; a feature plugin since 2026-11-14).
 *
 * Where: the core's key filter (op1_keyfilter.h): dispatcher.c's key_event_hook calls tg_key first with every key
 * event, before every consumer (menu, the core's pages, the features, synth, drums, sequencers, USB MIDI out, CC
 * feedback, key holds); what passes goes on through `deliver`. Only the note keys (R246 key_is_note_key 0x019C316C:
 * 0x0D-0x0F, 0x16-0x20, 0x27-0x2A, 0x30-0x35) are guarded; jacks (0x38+), encoders, Shift, transport and mode keys
 * pass untouched, and so does every event kennel pushed itself (marked: MIDI keys, the CC map, op1_stock_seq_key).
 *
 * Rule, window W ms (setting "ms", default 50, 10..300):
 *   HOLD RELEASE on (default): a note key's release is held back for W. A press of the same key inside W drops both
 *   (the note just continues); with no press the held release is delivered when W has passed. A second press with
 *   no release between (a stuck-scan glitch) is dropped.
 *   HOLD RELEASE off: releases pass at once (no latency); a press within W of the key's last release is dropped,
 *   and so is the release that follows it.
 *   WINDOWS ALL: one window shared by all note keys as well: a press of another key within W of the last release of
 *   any note key (when it physically came, held or not) is dropped, and so is that key's release; a held release of
 *   the first key is still delivered when due. Same-key bounces work as in PER NOTE.
 *   TRIG. GUARD off: everything passes (a release whose press was dropped is still dropped; held releases go out).
 * Delivery of a held release: on the KeyHandler thread, in time order, before the event being handled (so a press
 * at W + 1 ms gets the release first), through `deliver` like any key. When no key follows, the main loop
 * (OP1_EV_SERVICE) pushes a private wake event (code 0x3F, pressed TG_TOKEN) into R246's queue (op1_key_push), and the
 * guard delivers the due releases when it arrives. All guard state lives on the KeyHandler thread; the main loop only
 * reads the earliest due time and the settings.
 * Time: CYCLES2:CYCLES (400 MHz), 64 bits (CYCLES alone wraps every 10.7 s).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#pragma GCC optimize("no-tree-loop-distribute-patterns")          /* the firmware has no memcpy / memset */
#include "../../op1_feature.h"
#include "../../op1_keyfilter.h"

#define CYC_MS     400000u                                       /* core cycles per ms (400 MHz) */
#define TG_MS_DEFAULT 50
#define TG_MS_MIN  10
#define TG_MS_MAX  300
#define TG_TOKEN_CODE 0x3F                                       /* the main loop's wake event: 0x3F | 0xA6 << 8 */
#define TG_TOKEN   0xA6                                          /* (kennel's MIDI param key is 0xA5) */

#ifdef OP1_HOST
uint64_t tg_host_cycles;                                         /* harness/keyguard_test.c sets the clock */
static uint64_t now(void) { return tg_host_cycles; }
#else
static uint64_t now(void)
{
    uint32_t lo, hi, hi2;
    do {                                                         /* CYCLES2 changes when CYCLES wraps */
        __asm__ volatile("%0 = CYCLES2;" : "=d"(hi));
        __asm__ volatile("%0 = CYCLES;" : "=d"(lo));
        __asm__ volatile("%0 = CYCLES2;" : "=d"(hi2));
    } while (hi != hi2);
    return (uint64_t)hi << 32 | lo;
}
#endif

/* code -> note key index + 1 (0: not a note key), from key_is_note_key */
static const uint8_t note_idx[0x40] = {
    [0x0D] = 1, [0x0E] = 2, [0x0F] = 3,
    [0x16] = 4, [0x17] = 5, [0x18] = 6, [0x19] = 7, [0x1A] = 8, [0x1B] = 9, [0x1C] = 10, [0x1D] = 11, [0x1E] = 12,
    [0x1F] = 13, [0x20] = 14,
    [0x27] = 15, [0x28] = 16, [0x29] = 17, [0x2A] = 18,
    [0x30] = 19, [0x31] = 20, [0x32] = 21, [0x33] = 22, [0x34] = 23, [0x35] = 24 };
static uint8_t key_code[24];                                     /* index -> code */

/* settings (written on the main loop, read on the KeyHandler) */
static volatile uint8_t tg_on = 1, tg_rel = 1, tg_all;
static volatile uint16_t tg_ms = TG_MS_DEFAULT;

/* per note key (KeyHandler thread) */
static uint8_t down[24];                                         /* consumers saw the press and not yet its release */
static uint8_t held[24];                                         /* a release is held back until due[] */
static uint8_t swallow[24];                                      /* drop the next release (its press was dropped) */
static uint64_t due[24], last_up[24];                            /* last_up: the last release consumers saw */
static uint64_t any_up;                                          /* WINDOWS ALL: when the last note-key release came */
static uint8_t any_up_set;

/* for the main loop */
static volatile uint8_t tg_pending;                              /* a held release waits */
static volatile uint32_t tg_due32;                               /* the earliest due time, low 32 bits of the clock */
static volatile uint8_t tg_token;                                /* a wake event is in the queue */
volatile uint32_t tg_dropped;                                    /* events dropped since boot (debugger, tests) */

static uint64_t window(void) { return (uint64_t)tg_ms * CYC_MS; }

static void publish(void)                                        /* the earliest held release for the main loop */
{
    int any = 0;
    uint64_t m = 0;
    for (int i = 0; i < 24; i++) if (held[i] && (!any || due[i] < m)) { m = due[i]; any = 1; }
    tg_due32 = (uint32_t)m;
    tg_pending = (uint8_t)any;
}

/* due held releases (all of them when the guard or the release hold is off), in time order */
static void flush(uint64_t t, op1_key_deliver deliver)
{
    if (!tg_pending) return;
    const int all = !tg_on || !tg_rel;
    for (;;) {
        int k = -1;
        for (int i = 0; i < 24; i++) if (held[i] && (all || due[i] <= t) && (k < 0 || due[i] < due[k])) k = i;
        if (k < 0) break;
        held[k] = 0; down[k] = 0; last_up[k] = t;
        deliver(key_code[k], 0);
    }
    publish();
}

/* the key filter (KeyHandler): every key event */
static void tg_key(int code, int pressed, int marked, op1_key_deliver deliver)
{
    if (!key_code[0]) for (int c = 0; c < 0x40; c++) if (note_idx[c]) key_code[note_idx[c] - 1] = (uint8_t)c;
    if (code == TG_TOKEN_CODE && pressed == TG_TOKEN) {          /* our own wake event: never passed on */
        tg_token = 0;
        flush(now(), deliver);
        return;
    }
    const uint64_t t = now();
    flush(t, deliver);                                           /* releases that came due go first */
    tg_token = 0;                                                /* a wake event lost to a queue reset never blocks the next */
    const int i = code >= 0 && code < 0x40 ? note_idx[code] - 1 : -1;
    if (marked || i < 0) { deliver(code, pressed); return; }
    pressed = pressed != 0;
    if (!pressed && swallow[i]) { swallow[i] = 0; tg_dropped++; return; }
    if (!tg_on) {
        down[i] = (uint8_t)pressed;
        if (!pressed) last_up[i] = t;
        deliver(code, pressed);
        return;
    }
    if (pressed) {
        if (held[i]) { held[i] = 0; publish(); tg_dropped += 2; return; }      /* bounce: the note continues */
        if (down[i]) { tg_dropped++; return; }                                  /* a second press, no release */
        if (!tg_rel && last_up[i] && t - last_up[i] < window()) {               /* bounce, releases not held */
            swallow[i] = 1; tg_dropped++; return;
        }
        if (tg_all && any_up_set && t - any_up < window()) {                    /* ALL: inside the shared window */
            swallow[i] = 1; tg_dropped++; return;
        }
        down[i] = 1;
        deliver(code, 1);
        return;
    }
    if (held[i]) { tg_dropped++; return; }                       /* a second release */
    any_up = t; any_up_set = 1;                                  /* a real release: the shared window starts */
    if (down[i] && tg_rel) { held[i] = 1; due[i] = t + window(); publish(); return; }
    down[i] = 0; last_up[i] = t;                                 /* not held (or its press came before we knew): pass */
    deliver(code, 0);
}

/* main loop: wake the KeyHandler when a held release is due (at once when the guard or the hold went off) */
static void tg_service(void)
{
    if (!tg_pending || tg_token) return;
    if (tg_on && tg_rel && (int32_t)((uint32_t)now() - tg_due32) < 0) return;
    tg_token = 1;
    if (!op1_key_push(TG_TOKEN_CODE, TG_TOKEN)) tg_token = 0;   /* queue full: the next pass tries again */
}

static void tg_read_settings(void)
{
    tg_on = op1_setting_value("trigguard", "on") != 0;
    const int32_t ms = op1_setting_value("trigguard", "ms");
    tg_ms = (uint16_t)(ms < TG_MS_MIN ? TG_MS_MIN : ms > TG_MS_MAX ? TG_MS_MAX : ms);
    tg_all = op1_setting_value("trigguard", "windows") == 1;
    tg_rel = op1_setting_value("trigguard", "release") != 0;
}

static void tg_event(int id, int32_t arg)
{
    (void)arg;
    if (id == OP1_EV_BOOT_DONE) {
        tg_read_settings();
        op1_key_filter.fn = tg_key;
    } else if (id == OP1_EV_SETTING)
        tg_read_settings();
    else if (id == OP1_EV_SERVICE)
        tg_service();
}

const op1_feature_t FEATURE_trigguard = { .api = OP1_FEATURE_API, .priority = 1000, .name = "trigguard",
                                          .event = tg_event };
