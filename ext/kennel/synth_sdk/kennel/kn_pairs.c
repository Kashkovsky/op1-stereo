/* Linked track pairs (kn_pairs.h, docs/stereo/stereo-pairs.md): the link state, its keys, its mark on the tape screen
 * and its setting. The mix (screens/usbtrack.c, tape/tm.c) and the tape edits (kennel/kn_tape.c) read kn_pair_link.
 *
 * Keys, on the tape screen, after the tape features' key hooks (so tape + T, the MIDI tape view and the rest keep
 * theirs): hold T1 and press T2 (either order) to link or unlink tracks 1 + 2, T3 with T4 for 3 + 4. While a pair is
 * linked, its even key acts as its odd key (select, Shift + T mute), so the pair is selected and muted as one track.
 * STEFAN's screen keeps its own track keys: there the chord still links, and T2 / T4 select their own track.
 * Lift on a linked pair whose clip at the playhead is 45 s or longer is refused with a toast (a pair lift holds under
 * 45 s a side: R246's lift takes one sample more than the clip, kennel/kn_tape.c).
 * Saved per tape in the core settings (op1.db, "pairs.link1" .. "pairs.link4", bits as kn_pair_link), read at boot and
 * after each tape switch. No row: 0, every track mono as in stock.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "kn_pairs.h"
#include "../op1_feature_tape.h"

int32_t op1_setting_get(const char *feature, const char *key, int32_t def);
void op1_setting_set(const char *feature, const char *key, int32_t value);
void op1_toast(const char *text);

#define KEY_T1 0x06
#define KEY_T4 0x09
#define KEY_LIFT 0x0A
#define PAIR_HALF 0x1E47F4                                          /* samples: a pair lift's room (kennel/kn_tape.c) */
int32_t kn_clip_len_at(int track, int32_t pos);                    /* kennel/kn_clips.c */
#ifdef OP1_HOST
void host_dispatch_key(int code, int pressed);
extern uint8_t host_shift;
#define KEY_DISPATCH host_dispatch_key
#define SHIFT        host_shift
#else
#define KEY_DISPATCH ((void (*)(int, int))0x019B6C74)                /* KeyHandler::dispatch_key, below the key hooks */
#define SHIFT        (*(volatile uint8_t *)0x01DD7F78)
#endif

volatile uint8_t kn_pair_link;
int op1_tape_partner(int track) { return kn_pair_partner(kn_pair_link, track); }

static char key_of[] = "link1";
static const char *link_key(void) { key_of[4] = (char)('1' + (op1_tape_current() & 3)); return key_of; }

void kn_pair_load(void)
{
    const int32_t v = op1_setting_get("pairs", link_key(), 0);
    kn_pair_link = (uint8_t)(v & 3);
}

/* T keys (bit k: T(k + 1)): down as this handler saw them, taken (press consumed, so the release is too), and sent as
 * their pair's odd key (the release goes the same way, even if the pair is unlinked meanwhile) */
static uint8_t held, taken, redir;
static const char *const msg[2][2] = { { "tracks 1+2 unlinked", "tracks 1+2 linked: stereo" },
                                       { "tracks 3+4 unlinked", "tracks 3+4 linked: stereo" } };

static uint8_t lift_taken;
int kn_pair_key(int code, int pressed, int tape_screen)
{
    if (code == KEY_LIFT) {
        if (!pressed) { const int t = lift_taken; lift_taken = 0; return t; }
        const int sel = op1_tape_track();
        if (!tape_screen || SHIFT || kn_pair_partner(kn_pair_link, sel) < 0 ||
            kn_clip_len_at(sel, op1_tape_pos_get()) < PAIR_HALF) return 0;
        op1_toast("linked lift: 45 s at most");
        lift_taken = 1;
        return 1;
    }
    if (code < KEY_T1 || code > KEY_T4) return 0;
    const int k = code - KEY_T1, mate = k ^ 1, p = k >> 1;
    const uint8_t bit = (uint8_t)(1 << k);
    if (!pressed) {
        held &= (uint8_t)~bit;
        if (taken & bit) { taken &= (uint8_t)~bit; return 1; }
        if (redir & bit) { redir &= (uint8_t)~bit; KEY_DISPATCH(KEY_T1 + mate, 0); return 1; }
        return 0;
    }
    if (!tape_screen) return 0;
    if (!SHIFT && (held >> mate & 1)) {                         /* the chord: link or unlink the pair */
        held |= bit; taken |= bit;
        const uint8_t now = (uint8_t)(kn_pair_link ^ (1 << p));
        kn_pair_link = now;
        op1_setting_set("pairs", link_key(), now);
        op1_toast(msg[p][now >> p & 1]);
        if ((now >> p & 1) && op1_tape_track() == 2 * p + 1 && !op1_tape_stefan()) {   /* the pair is selected by its odd track */
            KEY_DISPATCH(KEY_T1 + 2 * p, 1); KEY_DISPATCH(KEY_T1 + 2 * p, 0);
        }
        return 1;
    }
    held |= bit;
    if ((k & 1) && (kn_pair_link >> p & 1) && !op1_tape_stefan()) {   /* the even key of a linked pair: its odd key */
        redir |= bit;
        KEY_DISPATCH(KEY_T1 + mate, 1);
        return 1;
    }
    return 0;
}

/* a bracket at the left edge joining the pair's two track lanes (the tracks lie in y 124..146, R246's tape screen) */
#ifndef OP1_HOST
#include "../op1_plugin.h"
void kn_pair_draw(void)
{
    const uint8_t lk = kn_pair_link;
    if (!lk || op1_tape_stefan()) return;
    static const uint8_t white[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    void *r = op1_raster();
    for (int p = 0; p < 2; p++) {
        if (!(lk >> p & 1)) continue;
        const int32_t y0 = OP1_Q10(125) + p * OP1_Q10(11), y1 = y0 + OP1_Q10(9), x0 = OP1_Q10(1.5), x1 = OP1_Q10(4);
        const op1_pt a = { x1, y0 }, b = { x0, y0 }, c = { x0, y1 }, d = { x1, y1 };
        op1_raster_line(r, &a, &b, 0x400, white);
        op1_raster_line(r, &b, &c, 0x400, white);
        op1_raster_line(r, &c, &d, 0x400, white);
    }
}
#else
void kn_pair_draw(void) {}
#endif
