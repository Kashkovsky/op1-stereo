/* Tape strips: the channel strip (cs_dsp.h, unchanged) on each of R246's four tape tracks, mono, pre-fader, through the
 * core's tape-track insert (op1_bus.h op1_tape_insert). Shared by the plugin (strip.c), the host test (strip_dsp_test)
 * and the bcore guest (tier2/strip_guest.c), so strip_check.py compares the same code bit for bit and times it.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 *
 * Per block, for each track in the core's mask (wanted: ON and not flat; or still running):
 *   - at rest and not wanted (OFF, or every control flat): nothing; the state starts from its words next time (valid 0);
 *   - its gains 0 (muted, volume 0) and no pre-fader reader (USB track outs, FX2 aux, sidechain): nothing is heard, so
 *     the state is reset and the track skipped; it starts again (set-up block, fade in) when it is heard;
 *   - starting (a set-up block, then a fade in): one track starts a block, the others wait their turn (the start is the
 *     dearest block, ~30k cold cycles);
 *   - steady, silent input and the filters' states at exact zero: the output would be the input (zeros), skipped;
 *   - else cs_block (the bus strip's DSP: stages, glides, fades, ON / OFF).
 * Then the stereo stage (tw_dsp.h, op1-stereo cores: bank.stereo) on every track in the mask whatever the strip did:
 * a track ON with a width, or still fading its width out, writes L and R and is stereo this block (muted: reset).
 * One stage starts a block (its start clears 4 KB); another that would start waits, mono, and stays in the mask.
 * Returns the tracks still running (the core keeps them in its mask for a fade out or a glide back to flat).
 * Modulation: tracks with the follow bit (word 7 OP1_TAPE_FOLLOW) add the master LFO's offsets (b->mod, 0 while it
 * publishes none); the core keeps such a track in the mask while the LFO runs, flat or not.
 */
#ifndef TS_DSP_H
#define TS_DSP_H
#include "cs_dsp.h"
#include "tw_dsp.h"
#include "../../op1_bus.h"

#ifndef TS_MAX
#define TS_MAX 2                        /* tape strips running at once (owner D7: optimise, then cap): a start waits
                                         * beyond it; the page refuses a third ON with a message (step 4). bcore cold,
                                         * uncapped: four tracks still 46.9k / moving 48.6k a block (8.1 / 8.4 %) */
#endif
typedef struct {
    cs_state st[OP1_TAPE_NTRK];
    tw_state tw[OP1_TAPE_NTRK];         /* the stereo stage per track */
    uint8_t stereo;                     /* the core has stereo tape tracks (op1_tape_stereo): the block has tr_r */
    int16_t lmod[CS_NP];                /* the master LFO's offsets last block (0 without): the page's curve */
    uint8_t rr;                         /* the track whose coefficient turn comes first next block */
    uint32_t nproc[OP1_TAPE_NTRK];      /* blocks cs_block ran per track (emulator checks) */
    uint32_t nskip;                     /* track blocks skipped: silent, muted or a start deferred */
} ts_bank;

static inline int ts_flat(const uint16_t *w)
{
    return w[CS_HPF] == 0 && w[CS_LPF] >= 32767 && w[CS_GAIN] == CS_P_MID && w[CS_DRIVE] == 0 && w[CS_LEVEL] == CS_P_MID;
}
/* steady with silent input and every running filter at exact zero: the block would give zeros (the input) */
static inline int ts_silent(const cs_state *s, const int16_t *x)
{
    for (int f = 0; f < 3; f++) if ((s->cmask >> f & 1) && (s->st[f].ic1 | s->st[f].ic2)) return 0;
    int32_t a = 0;
    for (int i = 0; i < CS_N; i++) a |= x[i];
    return !a;
}
/* the words a track reaches for this block: its knobs, plus the master LFO when it follows it */
static inline void ts_tgt(const op1_tape_blk *b, int t, uint16_t *tgt)
{
    if (b->mod && (b->kw[t][7] & OP1_TAPE_FOLLOW)) for (int c = 0; c < CS_NP; c++) tgt[c] = (uint16_t)cs_clampw((int32_t)b->kw[t][c] + b->mod[c]);
    else for (int c = 0; c < CS_NP; c++) tgt[c] = b->kw[t][c];
}
static CS_SMALL uint8_t ts_block(ts_bank *k, const op1_tape_blk *b)
{
    uint8_t busy = 0, turn = 0xFF;
    int started = 0, running = 0, wstarted = 0;
    for (int c = 0; c < CS_NP; c++) k->lmod[c] = b->mod ? b->mod[c] : 0;
    for (int t = 0; t < OP1_TAPE_NTRK; t++) running += k->st[t].run;
    for (int j = 0; j < OP1_TAPE_NTRK; j++) {              /* from rr: the first steady track whose words moved (or
                                                             * that owes one) gets this block's coefficient turn */
        const int t = (k->rr + j) & 3;
        const uint8_t bit = (uint8_t)(1 << t);
        if (!(b->mask & bit)) continue;
        cs_state *s = &k->st[t];
        uint16_t tgt[CS_NP];
        const uint16_t w7 = b->kw[t][7];
        const int on = w7 & OP1_TAPE_ON, muted = !b->outs && !b->g[t] && !b->g[4 + t];
        ts_tgt(b, t, tgt);
        if (!s->run && (!on || ts_flat(tgt))) s->valid = 0;
        else if (muted) { if (s->run | s->valid) cs_reset(s); k->nskip++; }
        else if (!s->run && (started || running >= TS_MAX)) { busy |= bit; k->nskip++; }   /* a start: one a block, and
                                                             * at most TS_MAX running */
        else {
            if (!s->run) { started = 1; running++; }
            int moved = 0;
            if (s->steady) {
                moved = s->pend;
                for (int c = 0; c < CS_NP; c++) moved |= tgt[c] != s->sp[c];
            }
            /* steady, silent and nothing to retarget: skipped. A moved target is not (a silent track whose strip was
             * just switched OFF must run on to glide back to flat and stop, or the core keeps its takeover path) */
            if (s->run && s->steady && on && !moved && ts_silent(s, b->tr[t])) { busy |= bit; k->nskip++; }
            else {
                s->hold = 1;
                if (turn == 0xFF && moved) { turn = (uint8_t)t; s->hold = 0; }
                cs_block(s, b->tr[t], tgt, on);
                k->nproc[t]++;
                if (s->run) busy |= bit;
            }
        }
        if (!k->stereo) continue;
        tw_state *v = &k->tw[t];
        const int32_t wt = on ? tw_width(w7) : 0;
        if (muted) tw_reset(v);
        else if (!v->run && wt && wstarted) busy |= bit;   /* a stage start clears its line (4 KB): one a block, the
                                                             * others mono until their turn */
        else {
            wstarted |= !v->run && wt;
            if (tw_block(v, b->tr[t], b->tr_r[t], wt, tw_delay(tw_pos(w7)))) { *b->stereo |= bit; busy |= bit; }
        }
    }
    if (turn != 0xFF) k->rr = (uint8_t)((turn + 1) & 3);
    return busy;
}
#endif
