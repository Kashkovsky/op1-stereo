/* Master FX source (docs/54): Shift + mixer T2 page. Blue chooses what the master FX processes: "master" (the whole
 * mix, stock) or "instrument" (the live synth / drum bus only: out = mix + FX(inst) - inst). Saved in op1rsettings
 * (key 'mfxsrc').
 * The instrument's stereo part is not in a buffer of its own: tape L / R is copied right after tape_play_mix (the
 * LFO / sequencer tick 0x019C9D04, fr_snap) and subtracted from tape L / R at the metronome entry 0x019DE548
 * (fr_capture), after Core_mix_master has added the instrument. Exact unless the mix clipped there.
 * Output (green, instrument source only): "stereo master" (the FX's stereo result replaces the dry instrument in
 * the master, not recorded: stock) or "mono tape": the FX runs on the raw instrument bus (l = r = bus) and its mono
 * sum is written back into the bus, which tape_record_block records after Core_mix_master; the monitor hears it with
 * the track's volume / pan, estimated per block as gain = sum(inst * bus) / sum(bus^2) (one division per block).
 * "aux": the tape tracks' sends (mixer T1, screens/mixaux.c) from the track outs (screens/usbtrack.c tr_out, pre-fader)
 * x vol x level x mute fade x send; stereo master adds FX(aux) - aux, mono tape adds the FX's mono output to the
 * recorded bus (the selected track's own send muted: no feedback). Every master FX type is routed: type 5 (the stock
 * filter and every plugin master FX) through dispatcher.c fx_render_stereo, the seven other stock types through their
 * stereo render slots (vt + 0x14, make_firmware.py SLOTS ml_st_* -> screens/mlfo.c ML_WRAP -> fr_route; op1r 52
 * e8cce4f's fr_st_* idea). R246's output stage runs the metronome (fr_capture) before its one master render call, for
 * any type (OP1-Emulator docs/firmware/audio-graph.md, core_master_mix_stage steps 4 and 6). The track work (while a
 * send is up) and the tape snapshots run only while the routing can be used: master FX on (op1r 46 3acee57).
 *
 * From op1r-src bf808cf (op1r 44, pcppcp; GPL-3.0-or-later with the OP-1 firmware permission). Kennel adaptation
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE):
 * - core code (not a feature file): the master FX buffers, the tape-mix snapshot and the track outs have no feature
 *   hook. Called from dispatcher.c (fx_render_stereo, the page on signal-flow slot 0x30, the mixer keys),
 *   kennel/kn_tape.c (ci_metro_render -> fr_capture) and hook.S (.hook_frsnap at 0x019C9D04 -> fr_snap).
 * - fr_route wraps kennel's whole master dispatch (stock filter, mono plugin FX, native stereo plugin FX with KN flag
 *   4): the FX is opaque here, every kind gets the same l / r buffers.
 * - saved with the core settings service (op1_setting_get / _set, keys "fxroute.src" 0..5 and "fxroute.sends", the
 *   four sends 7 bits each), not upstream's raw 'mfxsrc' / 'auxsend' rows. No row: master (stock).
 * - the audio scratch is static (audio thread only) instead of on the audio stack, which also carries the plugin's.
 * - nothing here writes the tape file: mono tape changes the bus R246's own tape record stage reads; the write-back
 *   stays the hardened kn_tape_write path (kennel/kn_tape.c). */
#include "../op1_synth.h"
#include "../kn_mem.h"                 /* kn_audio_text */
#include "../kennel/kn_src.h"            /* page 7's named sources (test build) */
#include "../op1_feature.h"
#include "../kennel/kn_side.h"          /* a stereo FX in the synth / drum slot */
#define SF_SHARED                         /* sf_text: kennel/kn_text.c's copy in the firmware (core image budget) */
#include "stroke_font.h"

#define FR_N OP1_FX_BLOCK                                   /* 64: the master FX block */
uint8_t fr_src kn_hot;                                      /* 0 master, 1 instrument, 2 aux */
uint8_t fr_out;                                             /* instrument / aux: 0 stereo master, 1 mono tape */
uint8_t fr_send[4];                                         /* aux sends 0..100 */
volatile uint8_t fr_aux_live;                               /* aux with a send up: track outs needed */
extern int16_t tr_out[4][64];
static void fr_live(void) { fr_aux_live = fr_src == 2 && (fr_send[0] | fr_send[1] | fr_send[2] | fr_send[3]); }
#ifdef OP1_HOST
uint8_t fr_host_mfx = 1;
#define MFX_ON() fr_host_mfx
#else
#define MFX_ON() (*(volatile uint8_t *)0x01AAAC40)           /* master FX on (any type: all are routed) */
#endif
volatile uint8_t sc_want kn_hot;                                 /* a sidechain asked for track outs: blocks left (op1_sc_source) */
volatile uint8_t sc_blk kn_hot, tr_at kn_hot;                           /* block counter (fr_snap) / block of the last track outs (usbtrack.c) */
int fr_tracks_needed(void) { return (fr_aux_live && MFX_ON()) || sc_want; }   /* screens/usbtrack.c: the track work for aux */
static int16_t fr_snl[FR_N], fr_snr[FR_N], fr_il[FR_N], fr_ir[FR_N];
static int16_t fr_x[FR_N], fr_a[FR_N], fr_b[FR_N];          /* route scratch (audio thread only) */
static volatile uint8_t fr_snapped kn_hot, fr_have kn_hot;

#ifdef OP1_HOST
int16_t fr_host_tape[2][64];
int16_t fr_host_bus[64];
int16_t fr_host_input[64];
#define INPUT  fr_host_input
#define TAPE_L fr_host_tape[0]
#define TAPE_R fr_host_tape[1]
#define BUS    fr_host_bus
int16_t fr_host_meter[4], fr_host_peak, fr_host_level = 0x7FFF; uint8_t fr_host_mflag = 1; int32_t fr_host_track;
#define METER     fr_host_meter
#define PEAK      fr_host_peak
#define TAPE_LVL  fr_host_level
#define METER_ON  fr_host_mflag
#define TRACK     fr_host_track
int16_t fr_host_vol[4] = { 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF }, fr_host_lev[4] = { 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF },
        fr_host_mute[4] = { 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF }, fr_host_pan[4];
#define T_VOL     fr_host_vol
#define T_LEV     fr_host_lev
#define T_MUTE    fr_host_mute
#define T_PAN     fr_host_pan
#else
#define T_VOL     ((volatile int16_t *)0xFF801928)          /* per track, as Core_mix_master / tape_play_mix use them */
#define T_LEV     ((volatile int16_t *)0xFF8018B4)
#define T_MUTE    ((volatile int16_t *)0xFF8018C4)          /* mute fade (Core::update_mutes 0x01967ED0) */
#define T_PAN     ((volatile int16_t *)0xFF801930)
#define TAPE_L ((int16_t *)0xFF800D34)
#define TAPE_R ((int16_t *)0xFF800DB4)
#define BUS    ((int16_t *)0xFF800BB4)                       /* synth_mix_bus: recorded after Core_mix_master */
#define INPUT  ((int16_t *)0xFF800CB4)                       /* input_mono_buf: R246's input block (mic / line / USB) */
/* the record meter (Core_mix_master loop 1): block peak W[0xFF801084] = max |bus x tape level [0x01B4EF6E]|, then
 * the selected track's meter W[0xFF802990 + 2t] += peak if B[0xFF80103C] (0xFFA00FE0..0xFFA01002) */
#define METER     ((volatile int16_t *)0xFF802990)
#define PEAK      (*(volatile int16_t *)0xFF801084)
#define TAPE_LVL  (*(volatile int16_t *)0x01B4EF6E)
#define METER_ON  (*(volatile uint8_t *)0xFF80103C)
#define TRACK     (*(volatile int32_t *)0xFF802964)
#endif

#if KN_DIAG
static void fr_snap_body(void);
kn_audio_text void fr_snap(void)                                          /* audio ISR, after the tape mix */
{
    KD_T0(t0);
    fr_snap_body();
    KD_LEAF(KD_SRC_KN, t0);                     /* test build: page 7's KN */
}
kn_audio_text static void fr_snap_body(void)
#else
kn_audio_text void fr_snap(void)                                          /* audio ISR, after the tape mix */
#endif
{
#ifndef OP1_HOST
    *(volatile uint8_t *)0x01DD591E = 0;                    /* the stock body of 0x019C9D04 */
#endif
    sc_blk++;                                               /* once per block, after the tape mix (sidechain freshness) */
    kn_side_block(&kn_side);                                /* a slot FX's stereo part: none until this block's render */
    if (sc_want) sc_want--;
#ifndef OP1_HOST
    {                                                       /* STEFAN (tape/tm.c): its mix over tape L / R, the next
                                                             * block's tm_live; off: two byte tests */
        extern volatile uint8_t tm_on, tm_live; extern void tm_block(void);
        if (tm_on | tm_live) tm_block();
    }
#endif
    { extern void tp_decide(void); tp_decide(); }           /* the tape mix path for the next block (usbtrack.c) */
    if (fr_src != 1 || !MFX_ON()) return;               /* fr_capture follows (fr_snapped) */
    for (int i = 0; i < FR_N; i++) { fr_snl[i] = TAPE_L[i]; fr_snr[i] = TAPE_R[i]; }
    fr_snapped = 1;
}

kn_audio_text void fr_capture(void)                                       /* audio ISR, after the instrument was mixed in */
{
    if (!fr_snapped) return;
    fr_snapped = 0;
    for (int i = 0; i < FR_N; i++) { fr_il[i] = (int16_t)(TAPE_L[i] - fr_snl[i]); fr_ir[i] = (int16_t)(TAPE_R[i] - fr_snr[i]); }
    fr_have = 1;
}

static void fr_meter(int32_t pk)                            /* record meter: the wet peak instead of the dry one */
{
    if (pk > 32767) pk = 32767;
    uint32_t t = (uint32_t)TRACK;
    if (METER_ON && t < 4) METER[t] = op1_sat16(METER[t] - PEAK + pk);
    PEAK = (int16_t)pk;
}

static inline int32_t q15(int32_t a, int32_t b) { return (a * b) >> 15; }

typedef void (*fr_fx_t)(void *, int16_t *, int16_t *, const int16_t *);

static void fr_route_aux(fr_fx_t fx, void *self, int16_t *l, int16_t *r, const int16_t *params)
{
    /* every send at 0: nothing is sent. The FX still runs, on silence (gains 0, tr_out not read for anything else), so
     * a tail fades out. It used to run on the whole master here, which made send 0 sound like "full send" and any
     * send up like "FX off" (2026-11-05 user report) */
    uint32_t sel = fr_out ? (uint32_t)TRACK : 4;            /* mono tape: the recording track's send muted */
    int32_t g[4];
    for (int t = 0; t < 4; t++)                             /* post-fader send gain, Q15 */
        g[t] = t == (int)sel ? 0 : q15(q15(q15(T_VOL[t], T_LEV[t]), T_MUTE[t]), fr_send[t] * 327);
    int16_t *x = fr_x, *a = fr_a, *b = fr_b;
    for (int i = 0; i < FR_N; i++) {
        int32_t v = (tr_out[0][i] * g[0] + tr_out[1][i] * g[1] + tr_out[2][i] * g[2] + tr_out[3][i] * g[3]) >> 15;
        x[i] = a[i] = b[i] = op1_sat16(v);
    }
    fx(self, a, b, params);
    if (!fr_out) {                                          /* stereo master: the FX's change added */
        for (int i = 0; i < FR_N; i++) { l[i] = op1_sat16(l[i] + a[i] - x[i]); r[i] = op1_sat16(r[i] + b[i] - x[i]); }
        return;
    }
    uint32_t t = (uint32_t)TRACK;                           /* mono tape: FX output into the recorded bus */
    int32_t gl = 0, gr = 0, pk = 0, tl = TAPE_LVL;
    if (t < 4) {                                            /* monitor at the track's gains (Core_mix_master loop 1) */
        int32_t v = q15(T_VOL[t], T_LEV[t]), p = T_PAN[t];
        int32_t pl = 2 * (0x4000 - p), pr = 2 * (p + 0x4000);
        pl = pl > 0x7FFF ? 0x7FFF : pl < 0 ? 0 : pl; pr = pr > 0x7FFF ? 0x7FFF : pr < 0 ? 0 : pr;
        gl = q15(q15(v, pl), tl); gr = q15(q15(v, pr), tl);
    }
    for (int i = 0; i < FR_N; i++) {
        int32_t w = (a[i] + b[i]) >> 1;
        int16_t m = op1_sat16(BUS[i] + w);
        int32_t pv = q15(m, tl); if (pv < 0) pv = -pv; if (pv > pk) pk = pv;
        BUS[i] = m;
        l[i] = op1_sat16(l[i] + q15(w, gl));
        r[i] = op1_sat16(r[i] + q15(w, gr));
    }
    fr_meter(pk);
}

/* master FX call: run fx on the instrument part only when chosen and captured this block, else on l / r */
static void fr_route_fx(fr_fx_t fx, void *self, int16_t *l, int16_t *r, const int16_t *params)
{
    if (fr_src == 2) { fr_route_aux(fx, self, l, r, params); return; }
    if (!fr_src || !fr_have) { fx(self, l, r, params); return; }
    fr_have = 0;
    int16_t *a = fr_a, *b = fr_b;
    if (fr_out) {                                           /* mono to tape */
        int32_t sl = 0, sr = 0, sm = 0;
        for (int i = 0; i < FR_N; i++) {
            int32_t m = BUS[i]; a[i] = b[i] = (int16_t)m;
            sl += (fr_il[i] * m) >> 8; sr += (fr_ir[i] * m) >> 8; sm += (m * m) >> 8;
        }
        fx(self, a, b, params);
        static int32_t gl, gr;                              /* Q14 track gain of the bus in the mix: kept while the
                                                               bus is quiet (FX tail), smoothed (crackle) */
        if (sm > 2048) {
            while (sm >= 1 << 15) { sm >>= 1; sl >>= 1; sr >>= 1; }   /* sl * 16384 stays in 32 bits */
            sl = sl > 2 * sm ? 2 * sm : sl < -2 * sm ? -2 * sm : sl;
            sr = sr > 2 * sm ? 2 * sm : sr < -2 * sm ? -2 * sm : sr;
            gl += (sl * 16384 / sm - gl) >> 2; gr += (sr * 16384 / sm - gr) >> 2;   /* once per block */
        }
        int32_t pk = 0, tl = TAPE_LVL;
        for (int i = 0; i < FR_N; i++) {
            int32_t w = (a[i] + b[i]) >> 1, d = w - BUS[i];
            int32_t v = (w * tl) >> 15; if (v < 0) v = -v; if (v > pk) pk = v;
            BUS[i] = (int16_t)w;
            l[i] = op1_sat16(l[i] + ((d * gl) >> 14));
            r[i] = op1_sat16(r[i] + ((d * gr) >> 14));
        }
        fr_meter(pk);
        return;
    }
    for (int i = 0; i < FR_N; i++) { a[i] = fr_il[i]; b[i] = fr_ir[i]; }
    fx(self, a, b, params);
    for (int i = 0; i < FR_N; i++) { l[i] = op1_sat16(l[i] + a[i] - fr_il[i]); r[i] = op1_sat16(r[i] + b[i] - fr_ir[i]); }
}
#ifdef OP1_HOST
#define fr_click_after(l, r) ((void)(l), (void)(r))
#define kn_dc_master(fx, l, r, l0, r0) ((void)(fx), (void)(l0), (void)(r0))
#define kn_bus_master_after_fx(l, r) ((void)(l), (void)(r))
#else
void kn_bus_master_after_fx(int16_t *l, int16_t *r);        /* kennel/kn_bus.c: a post-FX master insert */
void fr_click_after(int16_t *l, int16_t *r);                /* kennel/kn_tape.c: the metronome, after the master FX */
void kn_dc_master(const void *fx, int16_t *l, int16_t *r, int16_t l0, int16_t r0);   /* kennel/kn_declick.c */
#endif
void fr_route(fr_fx_t fx, void *self, int16_t *l, int16_t *r, const int16_t *params)
{
    int16_t l0 = l[0], r0 = r[0];
    fr_route_fx(fx, self, l, r, params);
    kn_dc_master((const void *)fx, l, r, l0, r0);              /* FX switch declick, on the routed result */
    kn_bus_master_after_fx(l, r);                              /* the master strip after the FX (when post) */
    fr_click_after(l, r);
}

static void fr_decode(int v) { if (v >= 0 && v <= 3) { fr_src = v & 1; fr_out = (uint8_t)(v >> 1); } else if (v == 4 || v == 5) { fr_src = 2; fr_out = (uint8_t)(v - 4); } }
static void fr_decode_sends(int32_t v) { for (int t = 0; t < 4; t++) { int s = v >> (7 * t) & 127; fr_send[t] = (uint8_t)(s > 100 ? 100 : s); } }
static int fr_code(void) { return fr_src == 2 ? 4 + fr_out : fr_src + 2 * fr_out; }   /* old values 0..3 stay valid */
static int32_t fr_sends_code(void) { return fr_send[0] | fr_send[1] << 7 | fr_send[2] << 14 | fr_send[3] << 21; }
/* core settings service (kennel/kn_settings.c): main loop / KeyHandler only, never the audio thread */
void fr_load(void)                                          /* boot: screens_load_hook, before any audio routing */
{
    int32_t v = op1_setting_get("fxroute", "src", 0);
    if (v >= 0 && v <= 5) fr_decode(v);
    int32_t s = op1_setting_get("fxroute", "sends", -1);
    if (s >= 0) fr_decode_sends(s);
    fr_live();
}
static void fr_save(void) { op1_setting_set("fxroute", "src", fr_code()); }
void fr_save_sends(void) { op1_setting_set("fxroute", "sends", fr_sends_code()); }   /* KeyHandler, after a change */
uint8_t fr_send_dirty;                                       /* set by MIDI: saved at the next key event (dispatcher.c) */
void fr_set_send(int t, int v)                              /* MIDI PARAM CC 114..117 (kennel/kn_mx.c), KeyHandler thread */
{
    if (t < 0 || t > 3) return;
    fr_send[t] = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
    fr_live(); fr_send_dirty = 1;
}
static uint8_t fr_dirty;
void fxroute_flush(void) { if (fr_dirty) { fr_dirty = 0; fr_save(); } }   /* at the next key event, not per detent (op1r 45) */

static int32_t sacc[4];
void fr_send_turn(int t, int delta)                         /* mixer T1, Shift + turn: send 0..100 */
{
    if (t < 0 || t > 3) return;
    if ((sacc[t] > 0 && delta < 0) || (sacc[t] < 0 && delta > 0)) sacc[t] = 0;
    sacc[t] += delta;
    int st = sacc[t] / 1024; if (!st) return;
    sacc[t] -= st * 1024;
    int v = fr_send[t] + st;
    fr_send[t] = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
    fr_live();
}

static int32_t acc;
void fxroute_turn(int knob, int delta)                      /* blue: source, green: output (instrument / aux) */
{
    if (knob < 0 || knob > 1 || (knob == 1 && !fr_src)) return;
    static int8_t last = -1;
    if (knob != last) { acc = 0; last = (int8_t)knob; }
    if ((acc > 0 && delta < 0) || (acc < 0 && delta > 0)) acc = 0;
    acc += delta;
    int st = acc / 1024; if (!st) return;
    acc = 0;
    uint8_t *t = knob ? &fr_out : &fr_src;
    int v = *t + (st > 0 ? 1 : -1);
    if (v < 0 || v > (knob ? 1 : 2)) return;
    *t = (uint8_t)v; fr_have = fr_snapped = 0;
    fr_live();
    fr_dirty = 1;
}

static const uint8_t c_blue[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, c_green[4] = { 0x00, 0xED, 0x95, 0xFF };
#define FR_S   OP1_Q10(5) / 2                               /* as the settings page */
#define FR_W   0x600
#define FR_LX  OP1_Q10(24)
#define FR_Y1  OP1_Q10(50)
#define FR_Y2  OP1_Q10(80)
#define FR_Y3  OP1_Q10(102)
#define FR_Y0  OP1_Q10(28)

static void fr_init(void *scr) { (void)scr; }               /* loaded at boot by the core (fr_load) */
static void fr_update(void *scr, int dt)
{
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
    sf_text(r, FR_LX, FR_Y0, FR_S, "FX2 SOURCE", FR_W, c_blue);
    static const char *const src[3] = { "MASTER", "INSTRUMENT", "AUX" };
    sf_text(r, FR_LX, FR_Y1, FR_S, src[fr_src > 2 ? 0 : fr_src], FR_W, c_blue);
    if (!fr_src) return;                                    /* master source: stereo to master only */
    sf_text(r, FR_LX, FR_Y2, FR_S, "FX2 OUTPUT", FR_W, c_green);
    sf_text(r, FR_LX, FR_Y3, FR_S, fr_out ? "MONO TAPE" : "STEREO MASTER", FR_W, c_green);
}
const op1_screen_t SCREEN_fxroute = { fr_init, fr_update };

/* Sidechain sources for plugins (op1_plugin.h op1_sc_source, kn_exports.c; op1r 52 61a1ccd, pcppcp): this block's 64
 * samples of a signal other than the FX's own input. Tracks are pre-fader (tr_out): asking keeps the track work on for
 * 32 blocks; until fresh track outs exist for this block (tr_at, set by tr_resample for the block fr_snap counts next)
 * and for an unknown source: zeros, returns 0. R246 plays the tape (tr_resample) and runs fr_snap (block steps 5 and 6)
 * before the instrument render and FX (step 9) and the output stage (step 12), so synth, drum and master FX all get
 * this block's track outs (OP1-Emulator docs/firmware/audio-graph.md "Block order"). */
/* The tape's pre-fader mix (op1_sc_source TAPE) without the tracks in skip (bit t = track t). Asking
 * keeps the track work on for 32 blocks; zeros and 0 until this block's track outs exist (the first block after the
 * work was off). */
int fr_tape_feed(int16_t *out, unsigned skip)
{
    sc_want = 32;
    if (tr_at != sc_blk) { for (int i = 0; i < FR_N; i++) out[i] = 0; return 0; }
    for (int i = 0; i < FR_N; i++) {
        int32_t v = 0;
        for (int t = 0; t < 4; t++) if (!(skip >> t & 1)) v += tr_out[t][i];
        out[i] = op1_sat16(v);
    }
    return 1;
}

/* The input engines' Ear feed (kennel/kn_input.c, mode 1): the tape as it reaches the master, without the tracks in
 * skip (the armed / recording track, kn_input_ear.h kn_ear_skip). Each track out x the gains R246's tape mix used for
 * it this block (tm_g, screens/usbtrack.c, copied by the mix hooks / STEFAN's tm_l1_tpskip): L = vol x level x
 * sat(2 sat(0x4000 - pan)) x W[0xFF802998 + 2t], R the same with pan + 0x4000 (0xFFA06D3E; vol 0xFF801928, level
 * 0xFF8018B4 = the mute fade: x 0x5000 a block when muted, 0xFF8018BC/C4), so a muted track fades out as in the
 * master. Mono as R246's resample (output stage step 9): (L + R) / 2, so a hard-panned track is 6 dB down. Not
 * applied: the master EQ, FX, dynamics and the resample's level 0x01B4EF6E (that one scales the instrument path, the
 * engine's own output, already). Same freshness rule as fr_tape_feed. */
#ifdef OP1_HOST          /* host builds that link fxroute.c without usbtrack.c (golden_frames): a weak, silent copy */
__attribute__((weak)) volatile int16_t tm_g[8];
#else
extern volatile int16_t tm_g[8];
#endif
int fr_ear_feed(int16_t *out, unsigned skip)
{
    sc_want = 32;
    if (tr_at != sc_blk) { for (int i = 0; i < FR_N; i++) out[i] = 0; return 0; }
    int32_t g[4];                                           /* L + R, Q15 sum (0..65534): x g >> 16 = (xL + xR) / 2 */
    int n = 0; const int16_t *src[4];
    for (int t = 0; t < 4; t++) {
        const int32_t s = (int32_t)tm_g[t] + tm_g[4 + t];
        if (skip >> t & 1 || s <= 0) continue;              /* gains are 0..0x7FFF: <= 0 is silent */
        g[n] = s; src[n++] = tr_out[t];
    }
    for (int i = 0; i < FR_N; i++) {
        int32_t v = 0;
        for (int k = 0; k < n; k++) v += src[k][i] * g[k] >> 16;   /* |x g| < 2^31; four terms < 2^17 */
        out[i] = op1_sat16(v);
    }
    return 1;
}

int op1_sc_source(int src, int16_t *out)
{
    if (src == OP1_SC_TAPE) return fr_tape_feed(out, 0);
    if (src >= OP1_SC_T1 && src <= OP1_SC_T4) {
        sc_want = 32;
        if (tr_at != sc_blk) { for (int i = 0; i < FR_N; i++) out[i] = 0; return 0; }
        const int16_t *t = tr_out[src - OP1_SC_T1]; for (int i = 0; i < FR_N; i++) out[i] = t[i];
        return 1;
    }
    const int16_t *b = src == OP1_SC_IN ? INPUT : src == OP1_SC_INST ? BUS : 0;
    for (int i = 0; i < FR_N; i++) out[i] = b ? b[i] : 0;
    return b != 0;
}
