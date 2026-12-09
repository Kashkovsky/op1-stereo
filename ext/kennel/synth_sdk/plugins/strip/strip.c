/* strip: a channel strip on the synth bus and the drum bus (feature plugin, kind 3): HPF, LPF, one EQ band, tape-style
 * drive and an output level, after the instrument (and an engine's own voice-sum stage), before its FX and the tape.
 *
 * Where it runs: the core's bus insert (op1_bus.h, kennel/kn_bus.c), once a block on the bus R246 renders (the synth's
 * or the drums': one at a time), 64 samples at 44.1 kHz in place. The DSP is cs_dsp.h / cs_chain.S. One strip per
 * bus, like a console channel: they stay put across sounds and kits and are saved as kennel settings ("strip.syn",
 * "strip.drm", "strip.mst": "3:" + seven words in hex + the ON and POST digits; 3.3's "1:" rows still read), written on the main loop, never from the audio thread.
 * Without settings both are flat and OFF: nothing changes until someone switches a strip on.
 *
 * Tape strips (owner 2026-11-13, D1..D10 in the root's docs/tape-strips-plan-2026-11-13.md): the same strip on each
 * of the four tape tracks, mono, pre-fader, through the core's tape-track insert (ts_dsp.h). Their controls live in the
 * core (op1_tape_words) and are saved per tape ("strip.tp1".."tp4": "3:" + per track seven words + 0..3 for ON 1 and
 * FOLLOW 2); a tape switch saves the old tape's row and loads the new one's, and the states start afresh. At most
 * TS_MAX (2) ON at once: a third ON is refused with a message.
 * The WIDTH stop (op1-stereo, after TAPE in the Shift + T2 cycle) sets the tape strip's stereo stage (tw_dsp.h) on the
 * same track: blue WIDTH, green TIME, Shift + green ON / OFF (the same ON as the TAPE stop). WIDTH and TIME live in
 * word 7 (op1_bus.h OP1_TAPE_WIDTH / OP1_TAPE_TIME); rows with a WIDTH are saved as "4:" (word 7 in hex), else as "3:".
 *
 * Opened from the mixer (owner 2026-11-12): on the mixer's EQ page (T2), Shift + T2. It opens on the instrument that
 * plays; Shift + T2 again shows the other strip, then the TAPE stop (the tape strips, on R246's selected track: T1..T4
 * pick the track there, and Shift + green push sets whether the track follows the master LFO), then the MASTER strip,
 * and once more closes it (the EQ key with Shift: stock does nothing
 * there, and the mixer's own T1 / T3 / T4 keep their pages, so no T key of the page is free for SYNTH / DRUM). Stock R246 does nothing there
 * (the mixer's Shift handler 0x019D987E: T1..T4 with Shift mute tracks only on the mixer page, sub-page 0; Shift + T3
 * on the master FX page opens the FX list; on the EQ page every Shift + T key returns without acting), so nothing stock
 * is lost; it is the EQ key with Shift, as Shift + T3 on an FX page opens more of the FX. Any T key (but on the TAPE
 * stop) or any mode key closes it too; notes, sound keys and transport keep working with it open. While it is open:
 *   turn  blue HPF, green LPF, white FREQ, red GAIN
 *   Shift blue LEVEL, green ON / OFF (clockwise on), white Q, red DRIVE
 *   push  back to flat: blue HPF off, green LPF off, white FREQ 1 kHz, red GAIN 0 dB
 *   Shift push  blue LEVEL 0 dB, green PRE / POST FX (saved; the move fades out and in), white Q 0.71, red DRIVE 0
 * Shift + T2 on the synth or drum FX page (T3) opens that instrument's strip too; there a T key closes it and stays.
 * The MASTER strip (pos 2, stereo: st[2] L, st[3] R on the same words, "strip.mst"): Shift + T2 on the mixer's master
 * FX page; Shift + T2 cycles through every stop (synth, drum, tape, master) from the one it opened on, then closes.
 * Meters at the right edge: in and out, peak per block, a clip mark held about a second.
 * Both strips are OFF until switched on (no saved row); the knobs edit while OFF and the page shows OFF.
 * The page (the owner's design A) draws over the EQ screen: the combined response of HPF, LPF, the EQ band and the
 * level, live (the words the strip has reached), with a handle per control in its encoder's colour (HPF / LPF
 * arrowheads, the EQ ring on its GAIN stem, the Q bracket, the LEVEL tick), the drive's transfer curve top right and
 * the values in four columns along the bottom; Shift brightens its layer. While an LFO moves it, the knobs' curve
 * stays as a dim ghost and a bar under the plot runs from a frequency knob to where the sound is. Drawn only through R246's raster calls (op1_raster_line), so the screen matrix
 * scales it for every panel (the SSD1963 too) and the frame skip hashes it; every line is at most 16 px.
 *
 * LFOs: the sound's quad / pond LFO and the master LFO reach the strip's controls (targets 24..30, lfo/ql_dsp.h); the
 * core sums them (op1_bus.h) and the strip adds them to its own words for the block. Saved words are the knobs only.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#include "../../op1_synth.h"
#include "../../op1_feature.h"
#include "../../op1_bus.h"
#include "../../op1_feature_tape.h"
#include "../../screens/stroke_font.h"
#include "cs_dsp.h"
#include "ts_dsp.h"

#ifdef OP1_HOST /* harness/strip_fc_test.c: R246's bytes as host data */
extern uint8_t host_shift;
extern int host_play_mode, fc_mode, host_synth_page, host_drum_page, host_mixer_page;
extern int host_sel_track;
#define SHIFT_HELD() (host_shift)
#define PLAY_MODE()  (host_play_mode)
#define SEL_TRACK()  (host_sel_track)
#define CUR_MODE()   (fc_mode)
#define SYNTH_PAGE() (host_synth_page)
#define DRUM_PAGE()  (host_drum_page)
#define MIXER_PAGE() (host_mixer_page)
#else
#define SHIFT_HELD() (*(volatile uint8_t *)0x01DD7F78)
#define PLAY_MODE()  (*(volatile uint32_t *)0xFF801038)      /* core_play_mode: 0 synth, 1 drums, 2 game */
#define SEL_TRACK()  (*(volatile int32_t *)0xFF802964)       /* R246's selected tape track (STEFAN keeps it = its own) */
#define CUR_MODE()   (*(volatile int *)0xFF907D58)           /* ModeSwitcher: the active mode */
#define SYNTH_PAGE() (*(volatile int *)0x01B4EE88)           /* the synth controller's page: 2 = FX (T3) */
#define DRUM_PAGE()  (*(volatile int *)0x01AAB9F4)           /* the drum controller's page: 2 = FX (T3) */
#define MIXER_PAGE() (*(volatile int *)0x01AAD5F0)           /* the mixer's sub-page: 2 = master FX (T3) */
#endif
#define MASTER_PAGE 2
#define FX_PAGE 2
#define MIXER_MODE 3
#define EQ_SCREEN 32                                         /* the mixer's EQ page (T2), eq.svg */
#define KEY_T1 0x06
#define KEY_T2 0x07
#define KEY_T4 0x09
#define TAPE_STOP 3                                          /* page_bus: the tape strips (T1..T4 pick the track); 2 MASTER */
#define WIDTH_STOP 4                                         /* page_bus: the tape strips' stereo stage, same track */
#define TAPE_PAGE(b) ((b) >= TAPE_STOP)                      /* the page edits the shown track's words in the core */
#define KEY_PUSH0 0x3B                                       /* encoder pushes 0x3B..0x3E: blue, green, white, red */

/* ---- state: knob words per bus (KeyHandler writes, audio reads), the DSP's own per bus (audio) ---- */
#define NB 3                                          /* strips: synth, drum, master (stereo: st[2] L, st[3] R) */
/* the MASTER strip ships in 3.4 (owner 2026-11-18, over the 6 % headroom with an instrument strip in the same block:
 * ARCHITECTURE "Cost work"). STRIP_MASTER 0 builds it out: no page entry or cycle stop, a saved strip.mst row reads
 * OFF and is never rewritten */
#ifndef STRIP_MASTER
#define STRIP_MASTER 1
#endif
static volatile uint16_t kw[NB][CS_NP];
static volatile uint8_t kon[NB];                      /* ON per bus: OFF until switched on (owner 2026-11-12) */
static cs_state st[NB + 1];
static volatile uint8_t kpost[NB];                   /* after the FX (KeyHandler writes, the insert follows) */
static uint8_t cur_post[NB];                          /* where the insert runs now (audio) */
static volatile uint8_t loaded, dirty, page_open, page_bus, page_step, page_trk;
/* the core's idle gate (op1_bus_gate): it calls the insert for a bus only while uwake (UI: ON, or its page open) or
 * abusy (audio: still fading out, a PRE / POST move owed) is set, so an OFF strip costs the sites a branch. A strip that
 * slept takes its words at once when it wakes (rewake: valid cleared, as if its words had settled while it slept;
 * while OFF they used to glide there a quarter a block) */
static volatile uint8_t uwake[NB], abusy[NB], rewake[NB];
static void wake(void)
{
    for (int b = 0; b < NB; b++) {
        const uint8_t w = (uint8_t)(kon[b] || (page_open && page_bus == b));
        if (w && !uwake[b] && !abusy[b]) rewake[b] = 1;
        uwake[b] = w;
    }
}
#define NSTOP (4 + STRIP_MASTER)                       /* the Shift + T2 stops: synth, drum, tape, width, master */
static uint8_t page_order[NSTOP];                     /* the Shift + T2 cycle from where it opened */
static volatile uint8_t page_from;                    /* where the page was opened: 0 the mixer's EQ page, 1 synth FX, 2 drum FX,
                                                       * 3 the mixer's master FX page */
static volatile uint8_t tdirty, treset;                      /* tape rows: unsaved edits; the states to reset (audio) */
static int8_t tcur;                                          /* the tape (0..3) the tape words belong to */
/* the meters: peak in and out per block (Q15 magnitude), falling about 23 dB a second; a clip holds for about a second.
 * Only the strip on the page measures. */
static volatile uint16_t m_in[NB], m_out[NB], clip_in[NB], clip_out[NB];
static volatile int16_t lastmod[NB][CS_NP];                  /* the LFO offsets the bus had last (the page's curve) */
static uint8_t taken[0x40];                                  /* key-ups to swallow (their key-downs were the page's) */
volatile uint32_t strip_blocks[NB];                          /* emulator checks: blocks the strip processed per bus */

/* ---- audio thread: the insert ---- */
static int peak(const int16_t *x)
{
    int m = 0;
    for (int i = 0; i < CS_N; i++) { const int a = x[i] < 0 ? -x[i] : x[i]; if (a > m) m = a; }
    return m > 32767 ? 32767 : m;
}
static void meter(volatile uint16_t *m, volatile uint16_t *clip, int p)
{
    const int f = *m - (*m >> 8) - (*m > 0);                  /* down to 0, also under 256 */
    *m = (uint16_t)(p > f ? p : f);
    if (p >= 32767) *clip = 690; else if (*clip) (*clip)--;
}
static int peak2(const int16_t *l, const int16_t *r) { const int a = peak(l), b = r ? peak(r) : 0; return a > b ? a : b; }
static void strip_bus(int pos, int16_t *bus, int16_t *r, const int16_t *mod)
{
    if ((unsigned)pos >= NB) return;
    if (rewake[pos]) { rewake[pos] = 0; st[pos].valid = 0; if (r) st[NB].valid = 0; }
    uint16_t tgt[CS_NP];
    for (int k = 0; k < CS_NP; k++) { tgt[k] = (uint16_t)cs_clampw((int32_t)kw[pos][k] + mod[k]); lastmod[pos][k] = mod[k]; }
    const int sw = kpost[pos] != cur_post[pos], show = page_open && page_bus == pos, on = kon[pos] && !sw;
    if (show) meter(&m_in[pos], &clip_in[pos], peak2(bus, r));
    /* pre / post: fade out where it is, move once at rest, then the usual set-up block and fade-in at the new place.
     * The master: L and R as two states on the same words (the same coefficients, block for block) */
    int ran = cs_block(&st[pos], bus, tgt, on);
    if (r) ran |= cs_block(&st[NB], r, tgt, on);
    if (ran) strip_blocks[pos]++;
    if (sw && !st[pos].run && (!r || !st[NB].run)) { cur_post[pos] = kpost[pos]; op1_bus_post(pos, cur_post[pos]); }
    if (show) meter(&m_out[pos], &clip_out[pos], peak2(bus, r));
    abusy[pos] = (uint8_t)(st[pos].run | st[pos].on | (r ? st[NB].run | st[NB].on : 0) | (kpost[pos] != cur_post[pos]));
}

/* ---- audio thread: the tape strips (ts_dsp.h), from the core's tape-track insert ---- */
ts_bank strip_tape_bank;                                     /* emulator checks: nproc per track, nskip */
static uint8_t strip_tape(const op1_tape_blk *b)
{
    if (treset) {                                            /* another tape's rows: start every track afresh */
        treset = 0;
        for (int t = 0; t < OP1_TAPE_NTRK; t++) { cs_reset(&strip_tape_bank.st[t]); tw_reset(&strip_tape_bank.tw[t]); }
    }
    return ts_block(&strip_tape_bank, b);
}
static void tape_load(int tape);
/* the tape strips' controls live in the core (op1_tape_words: seven words + word 7 ON / FOLLOW per track), loaded
 * from the current tape's row (strip.tp1..tp4; none: flat and OFF) */
static void tape_boot(void)
{
    tcur = (int8_t)(op1_tape_current() & 3);
    tape_load(tcur);
    for (int t = 0; t < OP1_TAPE_NTRK; t++) { cs_reset(&strip_tape_bank.st[t]); tw_reset(&strip_tape_bank.tw[t]); }
    strip_tape_bank.stereo = (uint8_t)op1_tape_stereo();
    op1_tape_changed();
    if (op1_tape_insert(strip_tape)) op1_toast("strip: tape taken");
}

/* ---- controls (KeyHandler thread) ---- */
static volatile uint32_t changed_at;                         /* CYCLES of the last change (the save waits 2 s after it) */
static void touched(void) { changed_at = op1_cycles(); if (TAPE_PAGE(page_bus)) { tdirty = 1; op1_tape_changed(); } else dirty = 1; }
/* the words the page edits: a bus strip's, or the shown tape track's in the core */
static volatile uint16_t *page_words(void) { return TAPE_PAGE(page_bus) ? op1_tape_words()[page_trk] : kw[page_bus]; }
static int page_on(void) { return TAPE_PAGE(page_bus) ? op1_tape_words()[page_trk][7] & OP1_TAPE_ON : kon[page_bus]; }
/* ON / OFF; a tape track is refused ON while TS_MAX others are ON (D7: the cap, with a message) */
static void set_on(int on)
{
    if (!TAPE_PAGE(page_bus)) { if (on != kon[page_bus]) { kon[page_bus] = (uint8_t)on; touched(); } return; }
    volatile uint16_t (*w)[8] = op1_tape_words();
    if (!on == !(w[page_trk][7] & OP1_TAPE_ON)) return;
    if (on) {
        int n = 0;
        for (int t = 0; t < OP1_TAPE_NTRK; t++) n += t != page_trk && (w[t][7] & OP1_TAPE_ON);
        if (n >= TS_MAX) { op1_toast("2 tape strips at most"); return; }
    }
    w[page_trk][7] = (uint16_t)(on ? w[page_trk][7] | OP1_TAPE_ON : w[page_trk][7] & ~OP1_TAPE_ON);
    touched();
}
/* detents of each control: a word per step, so GAIN and LEVEL land on half dB and 0 dB is a detent */
static int32_t acc[4];
static int detents(int k, int delta)
{
    if ((acc[k] > 0 && delta < 0) || (acc[k] < 0 && delta > 0)) acc[k] = 0;
    acc[k] += delta;
    int n = acc[k] / 1024;
    acc[k] -= n * 1024;
    return n;
}
static void step_word(volatile uint16_t *W, int c, int n)
{
    int32_t v = W[c];
    switch (c) {
    case CS_GAIN: { int32_t i = (v - CS_P_MID + (v >= CS_P_MID ? 273 : -273)) / 546 + n;   /* half dB */
                    i = i < -30 ? -30 : i > 30 ? 30 : i; v = CS_P_MID + i * 546; break; }
    case CS_LEVEL: { int32_t i = (v - CS_P_MID + (v >= CS_P_MID ? 341 : -341)) / 683 + n;   /* half dB */
                     i = i < -24 ? -24 : i > 23 ? 23 : i; v = CS_P_MID + i * 683; break; }
    case CS_Q: v += n * 512; break;                          /* 64 steps */
    case CS_DRIVE: v += n * 655; if (v > 32700) v = 32767; break;   /* 2 % a step */
    default: v += n * 256; break;                            /* HPF, LPF, FREQ: 128 steps over the range */
    }
    v = cs_clampw(v);
    if (v != W[c]) { W[c] = (uint16_t)v; touched(); }
}
/* the WIDTH stop's controls in word 7: c 0 WIDTH (0..127, 2 a step), 1 TIME (the knob position 0..63, stored with its top
 * bit flipped: tw_dsp.h tw_pos) */
static void step_w7(volatile uint16_t *W, int c, int n)
{
    const uint16_t w7 = W[7];
    int32_t v;
    uint16_t x;
    if (!c) {
        v = ((w7 & OP1_TAPE_WIDTH) >> OP1_TAPE_WIDTH_SH) + 2 * n;
        v = v < 0 ? 0 : v > 127 ? 127 : v;
        x = (uint16_t)((w7 & ~OP1_TAPE_WIDTH) | v << OP1_TAPE_WIDTH_SH);
    } else {
        v = tw_pos(w7) + n;
        v = v < 0 ? 0 : v > 63 ? 63 : v;
        x = (uint16_t)((w7 & ~OP1_TAPE_TIME) | (v ^ 32) << OP1_TAPE_TIME_SH);
    }
    if (x != w7) { W[7] = x; touched(); }
}
static void page_close(void) { page_open = 0; wake(); op1_screen_redraw(); }
/* the page belongs where it was opened: the mixer's EQ page, or that instrument's FX page (T3) */
static int page_here(int mode, int screen)
{
    if (!page_from) return mode == MIXER_MODE && screen == EQ_SCREEN;
    if (page_from == 3) return mode == MIXER_MODE && MIXER_PAGE() == MASTER_PAGE;
    return page_from == 1 ? mode == 0 && SYNTH_PAGE() == FX_PAGE : mode == 1 && DRUM_PAGE() == FX_PAGE;
}
static int strip_input_page(const op1_input *in)
{
    if (in->type == OP1_IN_KEY && !in->pressed && in->code < 0x40 && taken[in->code]) { taken[in->code] = 0; return 1; }
    if (!page_open) {
        if (in->type != OP1_IN_KEY || !in->pressed || !in->shift || in->code != KEY_T2 || !loaded) return 0;
        /* Shift + T2: on the mixer's EQ page the strip of the instrument that plays; on the synth or drum FX page (T3)
         * that instrument's (stock does nothing with Shift + T2 on either: the controllers' Shift handlers return 0 for
         * T2 and the global Shift handler ignores T keys) */
        if (in->mode == MIXER_MODE && in->screen == EQ_SCREEN) { page_from = 0; page_bus = PLAY_MODE() == 1; }
        else if (STRIP_MASTER && in->mode == MIXER_MODE && MIXER_PAGE() == MASTER_PAGE) { page_from = 3; page_bus = 2; }
        else if (in->mode == 0 && SYNTH_PAGE() == FX_PAGE) { page_from = 1; page_bus = 0; }
        else if (in->mode == 1 && DRUM_PAGE() == FX_PAGE) { page_from = 2; page_bus = 1; }
        else return 0;
        /* the cycle: the strip it opened on, then the others in order (synth, drum, tape, width, master), then closed */
        static const uint8_t stops[5] = { 0, 1, TAPE_STOP, WIDTH_STOP, 2 };
        page_order[0] = page_bus;
        for (int i = 0, n = 1; i < NSTOP; i++) if (stops[i] != page_bus) page_order[n++] = stops[i];
        page_open = 1; page_step = 0;
        taken[KEY_T2] = 1;
        op1_screen_redraw();
        return 1;
    }
    if (!page_here(in->mode, in->screen)) { page_close(); return 0; }
    const int b = page_bus;
    volatile uint16_t *W = page_words();
    if (in->type == OP1_IN_KNOB) {
        const int n = detents(in->code & 3, in->delta);
        if (!n) return 1;
        if (b == WIDTH_STOP) {                               /* blue WIDTH, green TIME, Shift + green ON / OFF */
            if (in->shift && (in->code & 3) == 1) set_on(n > 0);
            else if ((in->code & 3) < 2) step_w7(W, in->code & 3, n);
            return 1;
        }
        static const uint8_t plain[4] = { CS_HPF, CS_LPF, CS_FREQ, CS_GAIN }, shifted[4] = { CS_LEVEL, 0xFF, CS_Q, CS_DRIVE };
        const int c = in->shift ? shifted[in->code & 3] : plain[in->code & 3];
        if (c == 0xFF) set_on(n > 0);
        else step_word(W, c, n);
        return 1;
    }
    if (in->type != OP1_IN_KEY) return 0;
    if (in->code >= KEY_PUSH0 && in->code < KEY_PUSH0 + 4) {  /* pushes: back to flat (Shift + green: pre / post FX) */
        if (in->pressed) {
            const int k = in->code - KEY_PUSH0;
            if (b == WIDTH_STOP) {                           /* blue: WIDTH 0 (mono), green: TIME 20.6 ms */
                const uint16_t x = (uint16_t)(W[7] & ~(k == 0 ? OP1_TAPE_WIDTH : k == 1 ? OP1_TAPE_TIME : 0));
                if (x != W[7]) { W[7] = x; touched(); }
                acc[k] = 0;
            } else if (in->shift && k == 1) {                    /* a bus strip: PRE / POST FX; a tape track: follow the master LFO */
                if (b == TAPE_STOP) W[7] = (uint16_t)(W[7] ^ OP1_TAPE_FOLLOW);
                else kpost[b] = (uint8_t)!kpost[b];
                touched();
            } else {
                static const uint8_t plain[4] = { CS_HPF, CS_LPF, CS_FREQ, CS_GAIN }, shifted[4] = { CS_LEVEL, 0, CS_Q, CS_DRIVE };
                const int c = in->shift ? shifted[k] : plain[k];
                if (W[c] != cs_defaults[c]) { W[c] = cs_defaults[c]; touched(); }
                acc[k] = 0;
            }
            taken[in->code] = 1;
        }
        return 1;
    }
    if (in->pressed && in->shift && in->code == KEY_T2) {   /* Shift + T2 again: the next stop, then closed */
        if (page_step + 1 < NSTOP) {
            page_bus = page_order[++page_step];
            if (page_bus == TAPE_STOP) page_trk = (uint8_t)(SEL_TRACK() & 3);
        }
        else page_close();
        for (int k = 0; k < 4; k++) acc[k] = 0;
        if (page_open) op1_screen_redraw();
        taken[KEY_T2] = 1;
        return 1;
    }
    if (in->pressed && in->code >= KEY_T1 && in->code <= KEY_T4) {
        if (TAPE_PAGE(page_bus)) {                           /* the tape and width stops: T1..T4 pick the track */
            page_trk = (uint8_t)(in->code - KEY_T1);
            for (int k = 0; k < 4; k++) acc[k] = 0;
            taken[in->code] = 1;
            op1_screen_redraw();
            return 1;
        }
        page_close();
        if (page_from) { taken[in->code] = 1; return 1; }    /* on an FX page: back to it (T3 there would switch the FX) */
        return 0;                                             /* on the mixer: closes it and acts as usual */
    }
    return 0;                                                 /* notes, sound keys, transport: as usual, the page stays
                                                               * (a mode key closes it through OP1_EV_MODE) */
}

static int strip_input(const op1_input *in) { const int r = strip_input_page(in); wake(); return r; }

/* ---- settings: "3:" + seven words (4 hex digits) + ON (0 / 1) + POST (0 / 1). 3.3's rows ("1:" + seven words + ON)
 * read as before the FX, their DRIVE word moved onto 3.4's law (drive_v1); other rows read as the defaults ---- */
static const char *const bus_key[NB] = { "syn", "drm", "mst" };
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
/* A DRIVE word saved by 3.3 (pre-gain 24 dB x w / 32767) as the word that gives the same pre-gain on 3.4's law
 * (gen_tables.py drive_db: the same to half way, then 12 + 24 u + 48 u^2 dB, u = x - 0.5): for x above half,
 * u = (sqrt(1 + 8 d) - 1) / 4 with d = x - 0.5, so w' = (W + sqrt(W (8 w - 3 W))) / 4 (W = 32767). Main loop only. */
static uint16_t drive_v1(uint32_t w)
{
    const uint32_t W = 32767;
    if (w <= W / 2) return (uint16_t)w;
    const uint64_t n = (uint64_t)W * (8 * w - 3 * W);
    uint64_t r = 0;
    for (uint64_t bit = 1ull << 17; bit; bit >>= 1) if ((r + bit) * (r + bit) <= n) r += bit;   /* floor sqrt (< 2^17) */
    return (uint16_t)((W + r + 2) / 4);
}
static void load(int b)
{
    char t[40];
    for (int k = 0; k < CS_NP; k++) kw[b][k] = cs_defaults[k];
    kon[b] = 0; kpost[b] = 0;                                /* no row: flat, OFF, before the FX */
    const int n = op1_setting_get_str("strip", bus_key[b], t, sizeof t);
    const int v1 = n == 2 + 4 * CS_NP + 1 && t[0] == '1' && t[1] == ':' && b < 2;   /* 3.3: synth and drum only */
    if (!v1 && (n != 2 + 4 * CS_NP + 2 || t[0] != '3' || t[1] != ':')) return;
    uint16_t w[CS_NP];
    for (int k = 0; k < CS_NP; k++) {
        int32_t v = 0;
        for (int d = 0; d < 4; d++) { const int h = hexv(t[2 + 4 * k + d]); if (h < 0) return; v = v << 4 | h; }
        if (v > 32767) return;
        w[k] = (uint16_t)v;
    }
    if (t[2 + 4 * CS_NP] != '0' && t[2 + 4 * CS_NP] != '1') return;
    if (!v1 && t[3 + 4 * CS_NP] != '0' && t[3 + 4 * CS_NP] != '1') return;
    if (v1) w[CS_DRIVE] = drive_v1(w[CS_DRIVE]);
    for (int k = 0; k < CS_NP; k++) kw[b][k] = w[k];
    kon[b] = t[2 + 4 * CS_NP] == '1' && (STRIP_MASTER || b != 2);
    kpost[b] = !v1 && t[3 + 4 * CS_NP] == '1';
}
static void save(int b)
{
    if (!STRIP_MASTER && b == 2) return;                     /* not reachable: its row stays as it was */
    static const char hx[] = "0123456789abcdef";
    char t[2 + 4 * CS_NP + 3];
    t[0] = '3'; t[1] = ':';
    for (int k = 0; k < CS_NP; k++)
        for (int d = 0; d < 4; d++) t[2 + 4 * k + d] = hx[(kw[b][k] >> (12 - 4 * d)) & 15];
    t[2 + 4 * CS_NP] = kon[b] ? '1' : '0';
    t[3 + 4 * CS_NP] = kpost[b] ? '1' : '0';
    t[4 + 4 * CS_NP] = 0;
    op1_setting_set_str("strip", bus_key[b], t);
}
/* tape rows "strip.tp1".."tp4": "3:" + per track seven words (4 hex digits) + word 7 (0..3: ON 1, FOLLOW 2); 3.3's
 * "2:" rows read the same with their DRIVE words moved onto 3.4's law (drive_v1). "4:" (op1-stereo, only while a track
 * has a WIDTH, so other rows stay readable by 3.4; a TIME without one is dropped): word 7 as 4 hex digits (ON, FOLLOW,
 * TIME, WIDTH) */
#define TROW (2 + OP1_TAPE_NTRK * (4 * CS_NP + 1))
#define TROW4 (2 + OP1_TAPE_NTRK * (4 * CS_NP + 4))
#define W7_SAVED (OP1_TAPE_ON | OP1_TAPE_FOLLOW | OP1_TAPE_TIME | OP1_TAPE_WIDTH)
static const char *const tape_key[4] = { "tp1", "tp2", "tp3", "tp4" };
static void tape_load(int tape)
{
    char t[TROW4 + 2];
    volatile uint16_t (*W)[8] = op1_tape_words();
    uint16_t w[OP1_TAPE_NTRK][8];
    for (int k = 0; k < OP1_TAPE_NTRK; k++) { for (int c = 0; c < CS_NP; c++) w[k][c] = cs_defaults[c]; w[k][7] = 0; }
    const int n = op1_setting_get_str("strip", tape_key[tape & 3], t, sizeof t), v4 = n == TROW4 && t[0] == '4';
    if ((v4 || (n == TROW && (t[0] == '2' || t[0] == '3'))) && t[1] == ':') {
        uint16_t r[OP1_TAPE_NTRK][8];
        int ok = 1;
        for (int k = 0; k < OP1_TAPE_NTRK && ok; k++) {
            const char *q = t + 2 + k * (4 * CS_NP + (v4 ? 4 : 1));
            for (int c = 0; c < CS_NP + v4 && ok; c++) {
                int32_t v = 0;
                for (int d = 0; d < 4; d++) { const int h = hexv(q[4 * c + d]); if (h < 0) ok = 0; v = v << 4 | (h & 15); }
                if (v > 32767 || (c == 7 && (v & ~W7_SAVED))) ok = 0;
                r[k][c] = (uint16_t)v;
            }
            if (!v4) {
                const int f = q[4 * CS_NP] - '0';
                if (f < 0 || f > 3) ok = 0;
                r[k][7] = (uint16_t)f;
            }
        }
        if (ok && t[0] == '2') for (int k = 0; k < OP1_TAPE_NTRK; k++) r[k][CS_DRIVE] = drive_v1(r[k][CS_DRIVE]);
        if (ok) for (int k = 0; k < OP1_TAPE_NTRK; k++) for (int c = 0; c < 8; c++) w[k][c] = r[k][c];
    }
    for (int k = 0; k < OP1_TAPE_NTRK; k++) for (int c = 0; c < 8; c++) W[k][c] = w[k][c];
}
static void tape_save(int tape)
{
    static const char hx[] = "0123456789abcdef";
    char t[TROW4 + 1], *q = t;
    volatile uint16_t (*W)[8] = op1_tape_words();
    int v4 = 0;
    for (int k = 0; k < OP1_TAPE_NTRK; k++) v4 |= (W[k][7] & OP1_TAPE_WIDTH) != 0;   /* a TIME alone is not heard */
    *q++ = v4 ? '4' : '3'; *q++ = ':';
    for (int k = 0; k < OP1_TAPE_NTRK; k++) {
        for (int c = 0; c < CS_NP + v4; c++) {
            const uint16_t v = c == 7 ? (uint16_t)(W[k][7] & W7_SAVED) : W[k][c];
            for (int d = 0; d < 4; d++) *q++ = hx[(v >> (12 - 4 * d)) & 15];
        }
        if (!v4) *q++ = (char)('0' + (W[k][7] & 3));
    }
    *q = 0;
    op1_setting_set_str("strip", tape_key[tape & 3], t);
}
static void strip_event(int id, int32_t arg)
{
    if (id == OP1_EV_TAPE_SWITCH) {                          /* kennel/kn_tapes.c, main loop, the tape stopped */
        const int to = (arg >> 8) & 3;
        if (arg >> 16 & 1) { if (tdirty) { tdirty = 0; tape_save(tcur); } }   /* before: the old tape's row */
        else if (to != tcur && loaded) {                     /* after: the new tape's row, the states afresh */
            tcur = (int8_t)to;
            tape_load(to);
            treset = 1;
            op1_tape_changed();
            if (page_open && TAPE_PAGE(page_bus)) op1_screen_redraw();
        }
    } else if (id == OP1_EV_BOOT_DONE) {
        for (int b = 0; b < NB; b++) load(b);
        for (int i = 0; i <= NB; i++) cs_reset(&st[i]);
        loaded = 1;
        wake();
        if (op1_bus_insert(strip_bus)) op1_toast("strip: bus taken");
        else op1_bus_gate(uwake, abusy);
        tape_boot();
    } else if (id == OP1_EV_MODE) {
        if (page_open && arg != (page_from == 0 || page_from == 3 ? MIXER_MODE : page_from - 1)) page_close();
    } else if (id == OP1_EV_SERVICE && dirty) {
        /* saved when the page closes, or 2 s after the last change while it stays open (a power-off loses at most
         * that); main loop (kennel/kn_core.c sends OP1_EV_SERVICE every pass) */
        if (!page_open || op1_cycles() - changed_at > 800000000u) { dirty = 0; for (int b = 0; b < NB; b++) save(b); }
    }
    if (id == OP1_EV_SERVICE && tdirty && (!page_open || op1_cycles() - changed_at > 800000000u)) {
        tdirty = 0; tape_save(tcur);
    }
}

/* ======================= the page (Gfx thread) ======================= */
static const uint8_t c_blue[4] = { 0x69, 0x8E, 0xFF, 0xFF }, c_green[4] = { 0x00, 0xED, 0x95, 0xFF },
                     c_white[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, c_orange[4] = { 0xFF, 0x5B, 0x37, 0xFF },
                     c_grey[4] = { 0x65, 0x65, 0x79, 0xFF }, c_dim[4] = { 0x38, 0x35, 0x72, 0xFF },
                     c_black[4] = { 0, 0, 0, 0xFF };
/* lines of at most 16 px (R246's rasterizer keeps a TE heap buffer as long as the longest line it has drawn) */
static void hline(void *r, int x0, int x1, int y, int32_t w, const uint8_t *c)
{
    for (int x = x0; x < x1; x += 16)
        sf_line(r, OP1_Q10(x), OP1_Q10(y), OP1_Q10(x + 16 < x1 ? x + 16 : x1), OP1_Q10(y), w, c);
}
#define SC_VAL 1638                                          /* 1.6 px per grid unit: 9.6 px capitals */
#define SC_LBL 1024                                          /* 6 px capitals */
static int twid(const char *t, int32_t s)                    /* ink width in px */
{
    int32_t w = -2 * s;
    for (; *t; t++) w += 6 * s;
    return (int)(w >> 10);
}
static void txt(void *r, int x, int y, int32_t s, const char *t, const uint8_t *c)
{
    sf_text(r, OP1_Q10(x), OP1_Q10(y), s, t, s >= 1500 ? 0x600 : 0x400, c);
}
static char *cat(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *num(char *p, uint32_t v) { char t[10]; int n = 0; do t[n++] = (char)('0' + v % 10); while (v /= 10); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *hz(char *p, int32_t f)                          /* 120 / 1.5K / 12K */
{
    if (f < 1000) return cat(num(p, (uint32_t)f), " HZ");
    if (f < 10000) { p = num(p, (uint32_t)f / 1000); *p++ = '.'; p = num(p, (uint32_t)(f % 1000) / 100); return cat(p, "K"); }
    return cat(num(p, (uint32_t)(f + 500) / 1000), "K");
}
static char *db(char *p, int32_t tenths)                     /* +3.5 DB, 0 DB */
{
    if (!tenths) return cat(p, "0 DB");
    *p++ = tenths < 0 ? '-' : '+';
    if (tenths < 0) tenths = -tenths;
    p = num(p, (uint32_t)tenths / 10); *p++ = '.'; p = num(p, (uint32_t)tenths % 10);
    return cat(p, " DB");
}
static int32_t lerp_s(const int32_t *t, int32_t p, int k) { const int32_t i = (p >> 7) * k, f = p & 127; return f ? t[i] + (int32_t)(((int64_t)(t[i + k] - t[i]) * f) >> 7) : t[i]; }
static int32_t lerp_i(const int32_t *t, int32_t p) { const int32_t i = p >> 7, f = p & 127; return f ? t[i] + (int32_t)(((int64_t)(t[i + 1] - t[i]) * f) >> 7) : t[i]; }

/* 10 log10(x / 2^32) in 1/100 dB, x > 0 (Gfx thread: 64-bit, no float) */
static int32_t cdb(uint64_t x)
{
    if (!x) return -9000;
    int e = 0;
    while (x >= (1ull << 33)) { x >>= 1; e++; }
    while (x < (1ull << 32)) { x <<= 1; e--; }
    /* x in [2^32, 2^33): log2(x / 2^32) by 16 steps of squaring */
    uint32_t m = (uint32_t)(x >> 1), f = 0;                  /* m in [2^31, 2^32): 1.m */
    for (int b = 0; b < 16; b++) {
        uint64_t sq = (uint64_t)m * m;                         /* [2^62, 2^64) */
        f <<= 1;
        if (sq >= (1ull << 63)) { f |= 1; m = (uint32_t)(sq >> 32); } else m = (uint32_t)(sq >> 31);
    }
    const int64_t l2 = (int64_t)e * 65536 + f;               /* log2 in Q16 */
    return (int32_t)(((l2 * 30103) >> 16) / 100);            /* 100 x 10 log10(2) = 301.03 per octave */
}
/* the combined response at t = tan(pi f / 44100) (Q27) in 1/100 dB for reached words p */
static int32_t response_t(int64_t t, const uint16_t *p)
{
    int32_t sum = 0;
    if (p[CS_HPF] > 0) {
        const int64_t g = lerp_s(cs_hp_c + 2, p[CS_HPF], 3) >> 1, u = (t << 16) / g, uc = u > (1 << 22) ? (1 << 22) : u,
                      u2 = (uc * uc) >> 16, a = 65536 - u2;
        sum += cdb((uint64_t)u2 * (uint64_t)u2) - cdb((uint64_t)(a * a + 2 * u2 * 65536));
    }
    if (p[CS_LPF] < 32767) {
        const int64_t g = lerp_s(cs_lp_c + 2, p[CS_LPF], 3) >> 1, u = (t << 16) / g, uc = u > (1 << 22) ? (1 << 22) : u,
                      u2 = (uc * uc) >> 16, a = 65536 - u2;
        sum -= cdb((uint64_t)(a * a + 2 * u2 * 65536)) - cdb(1ull << 32);
    }
    if (p[CS_GAIN] != CS_P_MID) {
        const int64_t g = lerp_i(cs_g_eq, p[CS_FREQ]), u = (t << 16) / g, uc = u > (1 << 22) ? (1 << 22) : u,
                      u2 = (uc * uc) >> 16, a = 65536 - u2;
        const int64_t kq = lerp_i(cs_kq, p[CS_Q]) >> 11, ia = lerp_s(cs_eq_ga, p[CS_GAIN], 2) >> 11;   /* Q16 */
        const int64_t k1 = (kq * ia) >> 16, ka = (kq << 16) / ia;                                 /* 1/(QA), A/Q */
        const int64_t n1 = (uc * ka) >> 16, d1 = (uc * k1) >> 16;
        sum += cdb((uint64_t)(a * a + n1 * n1)) - cdb((uint64_t)(a * a + d1 * d1));
    }
    if (p[CS_LEVEL] != CS_P_MID) sum += (int32_t)(1200 * ((int32_t)p[CS_LEVEL] - CS_P_MID) / 16384);
    return sum;
}

/* The page (the owner's design A, 2026-11-12; run/chanstrip-design-2026-11-12 in the root repo): the response curve
 * large, a handle on it per control in its encoder's colour, the drive's transfer curve top right, the values in a
 * strip of four columns along the bottom. Units are R246's 320 x 160; ink stays in x 8..317, y 3..132. */
#define PX0 12                                               /* the plot: x 12..294 for 20 Hz .. 20 kHz (3 decades), */
#define PX1 294                                              /* the LEVEL tick at 297..302, the meters at 307 and 313 */
#define PY0 22                                               /* 0 dB at y 62, 2.2 px a dB, clipped to +-18 dB */
#define PY1 102
#define PYC 62
#define DX 270                                               /* the drive inset: x 270..292, y 3..25 */
#define DY 3
#define DW 22
static int32_t y_of(int32_t cdb_v)                          /* Q10 */
{
    int32_t y = OP1_Q10(PYC) - cdb_v * 2253 / 100;            /* 2.2 px a dB */
    return y < OP1_Q10(PY0) ? OP1_Q10(PY0) : y > OP1_Q10(PY1) ? OP1_Q10(PY1) : y;
}
/* x on the plot (Q10) of a frequency word. FREQ: log10(f / 20) is linear in the word, in 1/32767 units. HPF / LPF:
 * the bent knob law (gen_tables.py), the plot's place per table entry (cs_x_hp / cs_x_lp, Q15) */
static int32_t x_lin(int32_t w, int32_t a, int32_t b)          /* log10(f / 20) = (a + b w / 32767) / 100000 */
{
    return OP1_Q10(PX0) + (int32_t)((int64_t)(PX1 - PX0) * 1024 * (a + (int64_t)b * w / 32767) / 300000);
}
static int32_t x_tab(const uint16_t *t, int32_t w)
{
    const int32_t i = w >> 7, f = w & 127, v = f ? t[i] + (((int32_t)t[i + 1] - t[i]) * f >> 7) : t[i];
    return OP1_Q10(PX0) + (int32_t)((int64_t)(PX1 - PX0) * 1024 * v >> 15);
}
#define x_hp(w) x_tab(cs_x_hp, (w))
#define X_LP(w) x_tab(cs_x_lp, (w))
#define X_EQ(w) x_lin((w), 39794, 238021)                    /* 50 Hz x 240^x */
static int32_t knee_q15(int32_t u)                           /* cs_knee: linear to half scale, a cubic to 1.25 */
{
    const int32_t a = u < 0 ? -u : u;
    int32_t r = a;
    if (a > 16384) {
        int64_t s = 2 * (int64_t)(a - 16384);
        if (s > 49152) s = 49152;                              /* 1.5 */
        r = 16384 + (int32_t)((s - (s * s / 32768) * s / 32768 * 32768 / 221184) / 2);   /* s - s^3 / 6.75 */
    }
    return u < 0 ? -r : r;
}
static void seg(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)   /* Q10 */
{
    sf_line(r, x0, y0, x1, y1, w, c);
}
/* the cover over the stock EQ page (eq.svg): only where R246 draws it, black rows 24 wide and 12 apart, so every
 * point is covered twice (on the emulator rows 12 wide and 10 apart left seams, and one pass leaves ~3 % of the ink) */
static void cover(void *r, int x0, int x1, int y0, int y1)
{
    for (int y = y0 + 12;; y += 12) {
        if (y > y1 - 12) y = y1 - 12;
        hline(r, x0, x1, y, OP1_Q10(24), c_black);
        if (y == y1 - 12) break;
    }
}
/* a line of any length as pieces of at most 16 px (Q10) */
static void lseg(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    const int32_t n = ((x1 > x0 ? x1 - x0 : x0 - x1) + (y1 > y0 ? y1 - y0 : y0 - y1)) / OP1_Q10(16) + 1;
    for (int32_t k = 0; k < n; k++)
        seg(r, x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n, x0 + (x1 - x0) * (k + 1) / n, y0 + (y1 - y0) * (k + 1) / n, w, c);
}
/* the WIDTH stop: the stereo field as a V from the bottom (L arm left, R arm right, opening with WIDTH) over the dim
 * mono axis, the values below (blue WIDTH, green TIME; Shift: green ON) */
static void width_page(void *r, uint16_t w7, int on, int sh)
{
    const int32_t v = (w7 & OP1_TAPE_WIDTH) >> OP1_TAPE_WIDTH_SH, sp = v * 114 / 127, cx = 153;
    const uint8_t *arm = on ? c_blue : c_dim;
    lseg(r, OP1_Q10(cx), OP1_Q10(30), OP1_Q10(cx), OP1_Q10(100), 0x260, c_dim);
    lseg(r, OP1_Q10(cx), OP1_Q10(100), OP1_Q10(cx - sp), OP1_Q10(30), 0x600, arm);
    lseg(r, OP1_Q10(cx), OP1_Q10(100), OP1_Q10(cx + sp), OP1_Q10(30), 0x600, arm);
    txt(r, cx - sp - 9, 22, SC_LBL, "L", arm);
    txt(r, cx + sp + 5, 22, SC_LBL, "R", arm);
    if (!on) txt(r, 160 - twid("OFF", 3072) / 2, 28, 3072, "OFF", c_green);   /* Shift + green switches it */
    char t[24], *q;
    for (int i = 0; i < 2; i++) {
        q = t;
        if (sh && i == 1) cat(q, on ? "ON" : "OFF");
        else if (!i) cat(num(q, (uint32_t)(v * 100 + 63) / 127), "%");
        else {
            const uint32_t ms10 = (uint32_t)(tw_delay(tw_pos(w7)) * 100 + 220) / 441;   /* tenths of a ms */
            q = num(q, ms10 / 10); *q++ = '.'; cat(num(q, ms10 % 10), " MS");
        }
        const uint8_t *c = on || (sh && i == 1) ? (i ? c_green : c_blue) : c_dim;
        txt(r, 8 + 80 * i, 112, SC_LBL, sh && i == 1 ? "ON" : i ? "TIME" : "WIDTH", c);
        txt(r, 8 + 80 * i, 122, SC_VAL, t, c);
    }
}
static void strip_overlay(void *r, int32_t screen)
{
    if (!page_open || !page_here(CUR_MODE(), screen)) return;
    if (!page_from) {
        /* eq.svg's ink: LOW / MID / HIGH and their shapes, the two preset boxes (MAX EQ, CLEAN) with the arrow at
         * either. 148 lines where the whole screen took 400. */
        cover(r, 12, 198, 12, 134);
        cover(r, 200, 310, 9, 36);
        cover(r, 200, 310, 105, 132);
    } else cover(r, 0, 320, 0, 160);                          /* an FX page draws anywhere: all of it (240 lines) */
    const int b = page_bus, on = page_on(), sh = SHIFT_HELD(), tp = TAPE_PAGE(b);
    const volatile uint16_t *W = page_words();
    const int fol = b == TAPE_STOP && (W[7] & OP1_TAPE_FOLLOW);
    const volatile int16_t *mod = tp ? (fol ? strip_tape_bank.lmod : 0) : lastmod[b];
    uint16_t p[CS_NP], w[CS_NP];
    int moved = 0;
    for (int k = 0; k < CS_NP; k++) {
        w[k] = W[k];
        p[k] = (uint16_t)cs_clampw((int32_t)w[k] + (on && mod ? mod[k] : 0));
        moved |= p[k] != w[k];
    }
    /* layer colours: the turned layer bright, the other half bright, all dim when OFF */
    static const uint8_t d_blue[4] = { 0x35, 0x47, 0x80, 0xFF }, d_green[4] = { 0x00, 0x77, 0x4B, 0xFF },
                         d_white[4] = { 0x80, 0x80, 0x80, 0xFF }, d_orange[4] = { 0x80, 0x2E, 0x1C, 0xFF };
#define LAYER(c, dc, shifted) (!on ? c_dim : (!!sh == (shifted)) ? (c) : (dc))
    char t[24], *q;
    static const char *const title[NB][2] = { { "SYNTH STRIP", "SYNTH STRIP POST FX" }, { "DRUM STRIP", "DRUM STRIP POST FX" },
                                              { "MASTER STRIP", "MASTER STRIP POST FX" } };
    if (!tp) {
        txt(r, 12, 6, SC_LBL, title[b][kpost[b] != 0], on ? c_grey : c_dim);
        /* the meters, in and out, at the right edge: 0 dBFS at the plot's top, -48 dB at its bottom, white to -6 dB and
         * orange above, a clip mark above (orange for about a second); 2-unit steps, so a steady level draws the same
         * frame. They replace 3.3's bus bar (R246's bus peak, one block in about 23): these see every block. */
        for (int i = 0; i < 2; i++) {
            const int x = i ? 313 : 307;
            const uint32_t m = i ? m_out[b] : m_in[b];
            int32_t d = m ? cdb((uint64_t)m * m * 4) : -9000;    /* 1/100 dB of full scale */
            if (d < -4800) d = -4800;
            const int top = PY1 - ((4800 + d) * (PY1 - PY0) / 4800) / 2 * 2;
            for (int y = PY0; y < PY1; y += 16) sf_line(r, OP1_Q10(x), OP1_Q10(y), OP1_Q10(x), OP1_Q10(y + 16 < PY1 ? y + 16 : PY1), 0x300, c_dim);
            for (int y = PY1; y > top; y -= 16)                    /* OFF: in and out are the same, grey */
                sf_line(r, OP1_Q10(x), OP1_Q10(y), OP1_Q10(x), OP1_Q10(y - 16 > top ? y - 16 : top), 0x300, !on ? c_grey : d > -600 ? c_orange : c_white);
            sf_line(r, OP1_Q10(x), OP1_Q10(PY0 - 7), OP1_Q10(x), OP1_Q10(PY0 - 3), 0x300, (i ? clip_out[b] : clip_in[b]) ? c_orange : c_dim);
        }
    } else {                                                   /* TRACK n, then a mark per track: filled = its strip ON,
                                                              * the shown one boxed; LFO when it follows the master LFO */
        static const char *const tn[4] = { "TRACK 1", "TRACK 2", "TRACK 3", "TRACK 4" };
        txt(r, 12, 6, SC_LBL, tn[page_trk & 3], on ? c_grey : c_dim);
        volatile uint16_t (*tw)[8] = op1_tape_words();
        for (int t = 0; t < OP1_TAPE_NTRK; t++) {
            const int x = 64 + 12 * t;
            if (tw[t][7] & OP1_TAPE_ON) hline(r, x, x + 6, 9, OP1_Q10(6), c_green);
            else {
                seg(r, OP1_Q10(x), OP1_Q10(6), OP1_Q10(x + 6), OP1_Q10(6), 0x200, c_grey);
                seg(r, OP1_Q10(x), OP1_Q10(12), OP1_Q10(x + 6), OP1_Q10(12), 0x200, c_grey);
                seg(r, OP1_Q10(x), OP1_Q10(6), OP1_Q10(x), OP1_Q10(12), 0x200, c_grey);
                seg(r, OP1_Q10(x + 6), OP1_Q10(6), OP1_Q10(x + 6), OP1_Q10(12), 0x200, c_grey);
            }
            if (t == page_trk) {
                const uint8_t *c = c_white;
                seg(r, OP1_Q10(x - 3), OP1_Q10(3), OP1_Q10(x + 9), OP1_Q10(3), 0x200, c);
                seg(r, OP1_Q10(x - 3), OP1_Q10(15), OP1_Q10(x + 9), OP1_Q10(15), 0x200, c);
                seg(r, OP1_Q10(x - 3), OP1_Q10(3), OP1_Q10(x - 3), OP1_Q10(15), 0x200, c);
                seg(r, OP1_Q10(x + 9), OP1_Q10(3), OP1_Q10(x + 9), OP1_Q10(15), 0x200, c);
            }
        }
        if (b == WIDTH_STOP) { txt(r, 122, 6, SC_LBL, "WIDTH", on ? c_grey : c_dim); width_page(r, W[7], on, sh); return; }
        if (fol || sh) txt(r, 122, 6, SC_LBL, "LFO", fol ? c_green : c_dim);   /* Shift + green push */
    }
    /* the drive inset: no-drive diagonal, then the transfer curve (pre-gain, knee, compensation) */
    seg(r, OP1_Q10(DX), OP1_Q10(DY + DW), OP1_Q10(DX + DW), OP1_Q10(DY), 0x200, c_dim);
    {
        const int32_t g = lerp_i(cs_drv_g, p[CS_DRIVE]), c = lerp_i(cs_drv_c, p[CS_DRIVE]);   /* Q9, Q14 */
        int32_t px = 0, py = 0;
        for (int k = 0; k <= 10; k++) {
            const int32_t xin = (k - 5) * 32768 / 5;            /* -1 .. 1, Q15 */
            int32_t v = (int32_t)(((int64_t)knee_q15((int32_t)(((int64_t)xin * g) >> 9)) * c) >> 14);
            if (v > 40960) v = 40960; else if (v < -40960) v = -40960;
            const int32_t x = OP1_Q10(DX) + k * OP1_Q10(DW) / 10,
                          y = OP1_Q10(DY + DW) - OP1_Q10(DW) / 2 - (int32_t)((int64_t)v * OP1_Q10(DW) * 2 / 5 / 32768);
            if (k) seg(r, px, py, x, y, 0x600, LAYER(c_orange, d_orange, 1));
            px = x; py = y;
        }
    }
    /* frame: 0 dB, dotted +-12 dB, ticks at 100 Hz, 1 kHz, 10 kHz */
    hline(r, PX0, PX1, PYC, 0x260, c_dim);
    for (int x = PX0; x < PX1; x += 8) {
        sf_line(r, OP1_Q10(x), y_of(1200), OP1_Q10(x + 2), y_of(1200), 0x200, c_dim);
        sf_line(r, OP1_Q10(x), y_of(-1200), OP1_Q10(x + 2), y_of(-1200), 0x200, c_dim);
    }
    for (int d = 1; d <= 3; d++) {
        const int32_t x = OP1_Q10(PX0) + (int32_t)((int64_t)(PX1 - PX0) * 1024 * (d == 1 ? 69897 : d == 2 ? 169897 : 269897) / 300000);
        sf_line(r, x, OP1_Q10(PY1 - 2), x, OP1_Q10(PY1 + 2), 0x260, c_grey);
    }
    /* an LFO on: the knobs' curve stays as a dim ghost under the live one */
    if (moved) {
        int32_t px = PX0, py = y_of(response_t(cs_plot_t[0], w));
        for (int k = 2; k < CS_PLOT; k += 2) {
            const int32_t x = PX0 + (PX1 - PX0) * k / (CS_PLOT - 1), y = y_of(response_t(cs_plot_t[k], w));
            sf_line(r, OP1_Q10(px), py, OP1_Q10(x), y, 0x400, c_dim);
            px = x; py = y;
        }
    }
    {
        const uint8_t *cc = on ? c_white : c_grey;
        int32_t px = PX0, py = y_of(response_t(cs_plot_t[0], p));
        for (int k = 2; k < CS_PLOT; k += 2) {
            const int32_t x = PX0 + (PX1 - PX0) * k / (CS_PLOT - 1), y = y_of(response_t(cs_plot_t[k], p));
            sf_line(r, OP1_Q10(px), py, OP1_Q10(x), y, on ? 0x800 : 0x4CC, cc);
            px = x; py = y;
        }
    }
    /* handles: arrowheads at the HPF (>) and LPF (<) corners; the EQ band's ring (FREQ) on an orange stem (GAIN) from
     * 0 dB, its Q bracket (an octave / Q wide) above; the LEVEL tick on the right edge. An LFO moving a frequency
     * shows a bar under the plot from the knob to where the sound is. */
    if (p[CS_HPF]) {
        const int32_t x = x_hp(p[CS_HPF]), y = y_of(response_t(lerp_s(cs_hp_c + 2, p[CS_HPF], 3) >> 1, p));
        const uint8_t *c = LAYER(c_blue, d_blue, 0);
        seg(r, x - 0x1000, y - 0x1000, x, y, 0x600, c); seg(r, x, y, x - 0x1000, y + 0x1000, 0x600, c);
    }
    if (p[CS_LPF] < 32767) {
        const int32_t x = X_LP(p[CS_LPF]), y = y_of(response_t(lerp_s(cs_lp_c + 2, p[CS_LPF], 3) >> 1, p));
        const uint8_t *c = LAYER(c_green, d_green, 0);
        seg(r, x + 0x1000, y - 0x1000, x, y, 0x600, c); seg(r, x, y, x + 0x1000, y + 0x1000, 0x600, c);
    }
    {
        const int32_t x = X_EQ(p[CS_FREQ]), y = y_of(response_t(lerp_i(cs_g_eq, p[CS_FREQ]), p));
        if (p[CS_GAIN] != CS_P_MID) seg(r, x, OP1_Q10(PYC), x, y, 0x600, LAYER(c_orange, d_orange, 0));
        static const int16_t ring[9][2] = { {3584,0},{2534,2534},{0,3584},{-2534,2534},{-3584,0},{-2534,-2534},{0,-3584},
                                            {2534,-2534},{3584,0} };
        for (int k = 0; k < 8; k++)
            seg(r, x + ring[k][0], y + ring[k][1], x + ring[k + 1][0], y + ring[k + 1][1], 0x600, LAYER(c_white, d_white, 0));
        const int32_t q100 = lerp_i(cs_q100, p[CS_Q]), bw = (int32_t)((int64_t)(PX1 - PX0) * 1024 * 30103 / 300000 * 100 / q100);
        const uint8_t *c = LAYER(c_white, d_white, 1);
        int32_t xa = x - bw, xb = x + bw;
        if (xa < OP1_Q10(PX0)) xa = OP1_Q10(PX0);
        if (xb > OP1_Q10(PX1)) xb = OP1_Q10(PX1);
        for (int32_t xs = xa; xs < xb; xs += OP1_Q10(16))
            seg(r, xs, y - 0x1C00, xs + OP1_Q10(16) < xb ? xs + OP1_Q10(16) : xb, y - 0x1C00, 0x400, c);
        seg(r, xa, y - 0x1C00, xa, y - 0x1000, 0x400, c); seg(r, xb, y - 0x1C00, xb, y - 0x1000, 0x400, c);
    }
    {
        const int32_t y = y_of(1200 * ((int32_t)p[CS_LEVEL] - CS_P_MID) / 16384);
        const uint8_t *c = LAYER(c_blue, d_blue, 1);
        seg(r, OP1_Q10(PX1 + 8), y - 0xC00, OP1_Q10(PX1 + 3), y, 0x600, c); seg(r, OP1_Q10(PX1 + 3), y, OP1_Q10(PX1 + 8), y + 0xC00, 0x600, c);
    }
    if (moved) {
        static const uint8_t fk[3] = { CS_HPF, CS_LPF, CS_FREQ };
        const uint8_t *fc[3] = { d_blue, d_green, d_white };
        for (int i = 0; i < 3; i++) {
            const int k = fk[i];
            if (p[k] == w[k]) continue;
            const int32_t xa = k == CS_HPF ? x_hp(w[k]) : k == CS_LPF ? X_LP(w[k]) : X_EQ(w[k]),
                          xb = k == CS_HPF ? x_hp(p[k]) : k == CS_LPF ? X_LP(p[k]) : X_EQ(p[k]);
            const int32_t lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
            for (int32_t xs = lo; xs < hi; xs += OP1_Q10(16))
                seg(r, xs, OP1_Q10(106), xs + OP1_Q10(16) < hi ? xs + OP1_Q10(16) : hi, OP1_Q10(106), 0x400, fc[i]);
        }
    }
    if (!on) txt(r, 160 - twid("OFF", 3072) / 2, 28, 3072, "OFF", c_green);   /* Shift + green switches it */
    /* the values: four columns of 80, the name small over the value, in the encoder's colour */
    static const char *const names[2][4] = { { "HPF", "LPF", "FREQ", "GAIN" }, { "LEVEL", "PRE FX", "Q", "DRIVE" } };
    const uint8_t *const cols[4] = { c_blue, c_green, c_white, c_orange };
    for (int i = 0; i < 4; i++) {
        q = t;
        if (!sh) {
            if (i == 0) { if (w[CS_HPF]) hz(q, lerp_i(cs_hz_hp, p[CS_HPF])); else cat(q, "OFF"); }
            else if (i == 1) { if (w[CS_LPF] < 32767) hz(q, lerp_i(cs_hz_lp, p[CS_LPF])); else cat(q, "OFF"); }
            else if (i == 2) hz(q, lerp_i(cs_hz_eq, p[CS_FREQ]));
            else db(q, (((int32_t)p[CS_GAIN] - CS_P_MID) * 150 + (p[CS_GAIN] >= CS_P_MID ? 8192 : -8192)) / 16384);
        } else {
            if (i == 0) db(q, (((int32_t)p[CS_LEVEL] - CS_P_MID) * 120 + (p[CS_LEVEL] >= CS_P_MID ? 8192 : -8192)) / 16384);
            else if (i == 1) cat(q, on ? "ON" : "OFF");
            else if (i == 2) {
                const int32_t qv = lerp_i(cs_q100, p[CS_Q]);
                q = num(q, (uint32_t)qv / 100);
                *q++ = '.';
                if (qv % 100 < 10) *q++ = '0';
                num(q, (uint32_t)qv % 100);
            } else cat(num(q, ((uint32_t)p[CS_DRIVE] * 100 + 16383) / 32767), "%");
        }
        const uint8_t *c = on || (sh && i == 1) ? cols[i] : c_dim;
        txt(r, 8 + 80 * i, 112, SC_LBL, sh && i == 1 ? (tp ? "ON" : kpost[b] ? "POST FX" : "PRE FX") : names[!!sh][i], c);
        txt(r, 8 + 80 * i, 122, SC_VAL, t, c);
    }
#undef LAYER
}
static const char *const strip_claims[] = { "key:mixer:shift+t2", "key:synth-fx:shift+t2", "key:drum-fx:shift+t2", "key:mixer-fx:shift+t2",
                                            "bus:insert", "tape:insert", 0 };
const op1_feature_t FEATURE_strip = { .api = OP1_FEATURE_API, .priority = 1100, .name = "strip",
                                      .event = strip_event, .input = strip_input, .overlay = strip_overlay,
                                      .claims = strip_claims };
