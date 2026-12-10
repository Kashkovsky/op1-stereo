/* The stereo part of a stereo FX in the synth or drum slot (docs/stereo/stereo-instrument.md). R246's instrument bus
 * 0xFF800BB4 is mono: its FX render, the master mix stage's loop 1 (the bus into tape L / R at the selected track's
 * gains) and the tape record all take one channel. The firmware's own stereo FX (kn_side_fold) run their stereo entry
 * in the slot with L = R = the bus. The bus gets the fold (what a single-track take records), and this block keeps
 * each side's difference to it: L = bus + dl, R = bus + dr. ci_metro_render adds the differences to tape L / R after
 * loop 1 (kn_side_monitor), and a STEFAN take on a linked pair records bus + dl and bus + dr (tape/tm.c).
 * A block's differences are used in that block only: fr_snap starts each block with none, the FX render fills them.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef KN_SIDE_H
#define KN_SIDE_H
#include <stdint.h>

#define KN_SIDE_N 64
/* How a stereo FX folds into the mono bus: MID (L + R) / 2; LEFT its left side, which is its mono render bit for bit
 * (juni_chorus, warble: their two sides are opposite LFO phases, and (L + R) / 2 cancels most of the movement); MONO:
 * the mono render, no stereo (crush, ente: for a mono input their stereo entry gives L = R; every FX not listed).
 * FEED (kn_side_slot only): a LEFT FX while a post-FX bus insert is on. Its stereo entry runs and the bus keeps its left
 * side (its mono render, bit for bit), with no side: its right state stays current, so the side that comes back when
 * the insert goes off reads no stale delay line (juni_chorus's right ring is written by its stereo entry only). */
enum { KN_FOLD_MID, KN_FOLD_LEFT, KN_FOLD_MONO, KN_FOLD_FEED };
/* a block's state: no side, the FX's side, or the fade of the last FX block's side to 0 (the FX stopped) */
enum { KN_SIDE_NONE, KN_SIDE_FX, KN_SIDE_FADE };
typedef struct {
    int32_t dl[KN_SIDE_N], dr[KN_SIDE_N];   /* L - bus and R - bus, the bus as the FX left it */
    uint8_t now, prev;                      /* this block's and the block before's: KN_SIDE_* */
} kn_side_t;
extern kn_side_t kn_side;
extern volatile uint8_t kn_side_ran;        /* a stereo slot FX rendered since kn_bypass_tick read it (kennel/kn_shed.c) */
extern volatile uint8_t kn_side_shed;       /* the overload guard (kn_shed.c) turned slot stereo off, latched until the
                                             * slot's FX changes (dispatcher.c fx_init): a load near the limit cannot flap it */

static inline int kn_side_streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
/* the fold of the FX named name in the synth / drum slot. shipped: its file is one of the firmware's own
 * (kennel/kn_boot.c kn_fx_shipped). Only the stereo FX shipped with the firmware whose stereo entry was checked per
 * position run it in a slot; any other FX (a file of the same name in plugins/, an .op1p, a foreign plugin, a name not
 * listed) is KN_FOLD_MONO: op1_plugin.h promises a slot calls only mono.render */
static inline int kn_side_fold(const char *name, int shipped)
{
    static const struct { const char *name; uint8_t fold; } rule[] = {
        { "sister", KN_FOLD_MID }, { "father", KN_FOLD_MID }, { "plate", KN_FOLD_MID }, { "rackverb", KN_FOLD_MID },
        { "steve", KN_FOLD_MID }, { "juni_chorus", KN_FOLD_LEFT }, { "warble", KN_FOLD_LEFT },
        { "crush", KN_FOLD_MONO }, { "ente", KN_FOLD_MONO },
    };
    for (unsigned i = 0; shipped && name && i < sizeof rule / sizeof rule[0]; i++)
        if (kn_side_streq(name, rule[i].name)) return rule[i].fold;
    return KN_FOLD_MONO;
}

/* the slot's fold for an FX with name rule rule: its mono render without a stereo entry, while the overload guard has
 * shed slot stereo, and while a post-FX bus insert is on (it processes the bus only, so it would miss the side) */
static inline int kn_side_slot(int rule, int has_stereo, int shed, int post_on)
{
    if (!has_stereo || shed || rule == KN_FOLD_MONO) return KN_FOLD_MONO;
    if (post_on) return rule == KN_FOLD_LEFT ? KN_FOLD_FEED : KN_FOLD_MONO;
    return rule;
}
/* the slot FX's bit in the declick's identity (dispatcher.c fx_render, kennel/kn_declick.c kn_dc_mono): set while the
 * bus holds a MID fold, which is not the FX's mono render. A switch between the two with no FX change (the shed, a
 * post-FX insert going on or off) then counts as an FX switch, and its step is taken out the same way. LEFT and FEED
 * give the mono render bit for bit: no step, no switch */
static inline uint32_t kn_side_dc_id(int fold) { return fold == KN_FOLD_MID ? 0x80u : 0; }

static inline int16_t kn_side_sat(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

/* the block's start (fr_snap) */
static inline void kn_side_block(kn_side_t *s) { s->prev = s->now; s->now = KN_SIDE_NONE; }
/* after the stereo render: bus holds L, r holds R. The bus becomes the fold, s the differences. A side that starts
 * (no FX side the block before) fades in over the block, as the bus's own switch declick does */
static inline void kn_side_split(kn_side_t *s, int16_t *bus, const int16_t *r, int fold)
{
    if (fold == KN_FOLD_FEED) return;                /* the bus keeps the left side, no side this block */
    const int in = s->prev != KN_SIDE_FX;
    for (int i = 0; i < KN_SIDE_N; i++) {
        const int32_t l = bus[i], b = fold == KN_FOLD_LEFT ? l : (l + r[i]) >> 1;
        int32_t dl = l - b, dr = r[i] - b;
        if (in) { dl = dl * (i + 1) >> 6; dr = dr * (i + 1) >> 6; }
        bus[i] = (int16_t)b; s->dl[i] = dl; s->dr[i] = dr;
    }
    s->now = KN_SIDE_FX;
}
/* 1 if the block has differences to add. An FX side that stopped (no render this block: the FX switched or turned
 * off) gets one block of its last differences fading to 0, so the image does not jump. Each consumer calls it, the
 * fade is made once */
static inline int kn_side_take(kn_side_t *s)
{
    if (s->now == KN_SIDE_NONE && s->prev == KN_SIDE_FX && (s->dl[KN_SIDE_N - 1] | s->dr[KN_SIDE_N - 1])) {
        const int32_t l = s->dl[KN_SIDE_N - 1], r = s->dr[KN_SIDE_N - 1];
        for (int i = 0; i < KN_SIDE_N; i++) { s->dl[i] = l * (KN_SIDE_N - 1 - i) >> 6; s->dr[i] = r * (KN_SIDE_N - 1 - i) >> 6; }
        s->now = KN_SIDE_FADE;
    }
    return s->now != KN_SIDE_NONE;
}

static inline int32_t kn_side_q15(int32_t a, int32_t b) { return (a * b) >> 15; }
/* the monitor's gains of the instrument on tape L / R: the selected track t's volume x level x pan x the input level
 * tl, the gains R246's loop 1 adds the bus at (screens/fxroute.c fr_route_aux), so the side stays with the fold. On a
 * linked pair too: loop 1 does not know the pair, and the selected track is the odd one except on STEFAN's screen.
 * Returns 0 (no gains) for t outside 0..3 */
static inline int kn_side_gains(int t, const volatile int16_t *vol, const volatile int16_t *lev,
                                const volatile int16_t *pan, int32_t tl, int32_t *gl, int32_t *gr)
{
    if (t < 0 || t > 3) return 0;
    const int32_t v = kn_side_q15(vol[t], lev[t]), p = pan[t];
    int32_t pl = 2 * (0x4000 - p), pr = 2 * (p + 0x4000);
    pl = pl > 0x7FFF ? 0x7FFF : pl < 0 ? 0 : pl; pr = pr > 0x7FFF ? 0x7FFF : pr < 0 ? 0 : pr;
    *gl = kn_side_q15(kn_side_q15(v, pl), tl); *gr = kn_side_q15(kn_side_q15(v, pr), tl);
    return 1;
}
/* the differences into tape L / R at the gains (a difference is at most 65535: x 32767 stays in 32 bits) */
static inline void kn_side_add(const kn_side_t *s, int16_t *l, int16_t *r, int32_t gl, int32_t gr)
{
    for (int i = 0; i < KN_SIDE_N; i++) {
        l[i] = kn_side_sat(l[i] + (s->dl[i] * gl >> 15));
        r[i] = kn_side_sat(r[i] + (s->dr[i] * gr >> 15));
    }
}

void kn_side_monitor(void);                 /* kennel/kn_side.c: ci_metro_render, before fr_capture */
#endif
