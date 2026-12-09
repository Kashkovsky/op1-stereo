/* Master LFO (owner 2026-11-03): four LFOs on the master FX knobs, one global set that does not belong to a sound.
 * Page: Shift + mixer (signal flow), T4 (op1r's layout, 2026-11-08; T3 until 3.2.3); T1 is the stock signal flow, T2 the
 * FX2 routing (fxroute.c); T3 on this page opens the master FX (dispatcher.c).
 *
 * Words: 8 x 16 bit in quad's format (lfo/ql_dsp.h: 4 LFOs x 30 bits, marker 0xA5 in word 7, or a mute variant of it). Targets used here:
 * 8..11 = master FX knob blue..red (quad's FX group), 12..23 = another LFO's frequency / amount / phase offset (as in
 * quad), 24..30 = the channel strip's controls on both buses (op1_bus.h; offered while the strip is loaded; ml_bus_tick
 * steps the LFOs once a block for them, master FX on or off). Every LFO runs one free phase (type FREE); rate free or tempo-synced, six waveforms, smoothing, phase offset.
 * Amount 0 on every knob target (the default) = the master FX gets its own words, nothing else runs.
 *
 * Saved with the core settings service (kennel/kn_settings.c, op1.db op1rsettings) as "mlfo.words" =
 * "1:" + 32 hex digits (words 0..7, 4 digits each). "1" is the storage version: a row that is not version 1, has the
 * wrong length or lacks the marker reads as the defaults (and stays in the table until the next edit). Global: slot,
 * sound and synth / drum mode don't change it. Written at the next key event after an edit, not per detent (as
 * fxroute.c), never from the audio thread.
 *
 * Audio (copy route, never the live words): R246's output stage calls the master FX render(this, L, R, params) with
 * params = 0xFF8016C4 (L1 0xFFA017CE..E6). Every stock stereo render reads its knobs only through that argument
 * (delay, grid, spring, cwo directly; punch, phone, nitro, filter through their mono process), so ml_params() hands
 * them a modulated copy instead. Hooks: the type-5 render (dispatcher.c fx_render_stereo: the stock filter and every
 * plugin master FX) and the other seven stock stereo vtables' render slot (ml_st_*, make_firmware.py SLOTS). The live
 * words at 0xFF8016C4, which the master save (0x019D9B94) and the screens read, keep the set values.
 * The modulation is FX_KNOB_MOD with the master type's range row (0x01DE5C50 + type * 0x30 + knob * 6), as quad does
 * for the instrument FX: the result is clamped into [min, max], so no value trips R246's range asserts. A row that
 * isn't filled (max <= min) is skipped.
 * One LFO step per master render call: 64 output frames, half of the 128-frame block the rates are in (QL_CALL_K).
 * Polarity (owner 2026-11-08, a user request): Shift + white sets each LFO to +- (the default, bipolar), + (only above the
 * set value) or - (only below). Stored in the LFO's 3-bit type field, which the master LFO otherwise doesn't use: FREE
 * (1) = +-, so every saved set reads as before; GATE (2) = +, MONO (3) = -. ml_cached reads it out and steps every
 * LFO as FREE. An older core steps 2 and 3 like FREE (ql_step only treats 1SHT and RAND apart): bipolar, harmless.
 * Unipolar travel (2026-11-08, a user: + at amount 100 opened only half the knob): + and - move as far as +- does from
 * one end to the other, so the FX knob gets twice the bipolar swing on its one side: (val + 32767) / 2 applied twice
 * through FX_KNOB_MOD (an int16 can't hold the doubled value; the range clamps after each). LFO-to-LFO targets get the
 * single (val + 32767) / 2.

 * Off (same request): T4 on this page turns the whole master LFO off and on (dispatcher.c); while off the
 * master FX gets its own words and the page shows OFF in the amount column. Saved as "mlfo.mute" (0 / 1).
 * Waves and mute (2026-11-10): red turns through all eight waves (6 / 7 Lorenz x / z, as quad: ql_step is shared). Shift + push
 * of an encoder mutes / unmutes that LFO (the marker byte's mute bits, ql_dsp.h; ml_val applies the fade gain after the
 * polarity, so a muted + / - LFO ends at the set value).
 * Threads: ml_params on the audio thread; ml_turn / ml_press / ml_flush on the KeyHandler thread; ml_load at boot;
 * the screen on the GUI thread. The KeyHandler writes the 8 words one by one: a block may read a half-written set
 * (every field is clamped by ql_dec, so at worst one block of an in-between value, as with quad).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../op1_synth.h"
#include "../op1_feature.h"

#ifndef OP1_HOST
#define TEMPO_RATE()   (*(volatile uint32_t *)0x01AADAD4)   /* metronome: phase inc per 128-frame block (two calls), 8 cycles per beat */
#define FX_KNOB_MOD    ((void (*)(int16_t *, const int16_t *, int16_t *))0x01A1DE68)   /* (&mod, range, &param) */
#define FX_RANGE(t, k) ((const int16_t *)(0x01DE5C50 + (t) * 0x30 + (k) * 6))
#define MASTER_TYPE()  (*(volatile int32_t *)0xFF801090)
#define SHIFT_HELD()   (*(volatile uint8_t *)0x01DD7F78)
static inline uint32_t ml_cycles(void) { uint32_t c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c)); return c; }
#else                                                        /* host test: harness/mlfo_test.c */
extern uint32_t ml_host_tempo; extern int32_t ml_host_type; extern uint8_t ml_host_shift;
extern int16_t ml_host_range[8][4][3];
void ml_host_knob_mod(int16_t *mod, const int16_t *rg, int16_t *p);
#define TEMPO_RATE()   (ml_host_tempo)
#define FX_KNOB_MOD    ml_host_knob_mod
#define FX_RANGE(t, k) ((const int16_t *)ml_host_range[t][k])
#define MASTER_TYPE()  (ml_host_type)
#define SHIFT_HELD()   (ml_host_shift)
static inline uint32_t ml_cycles(void) { return 0; }
#endif
#include "../lfo/ql_dsp.h"
/* the channel strip (op1_bus.h, kennel/kn_bus.c); host tests without kn_bus.c (ML_HOST_BUS unset) see none */
#if defined(OP1_HOST) && !defined(ML_HOST_BUS)
static inline int ml_bus_on(void) { return 0; }
static inline void ml_bus_set(const int16_t *m) { (void)m; }
static inline uint16_t ml_blocks(void) { return 0; }
#else
#include "../op1_bus.h"
#include "../kennel/kn_bus.h"
#define ml_bus_on() op1_bus_insert_on()
#define ml_bus_set(m) op1_bus_mod_set(OP1_BUS_SRC_MASTER, OP1_BUS_ALL, (m))
#ifndef OP1_HOST
static inline uint16_t ml_blocks(void) { return *(volatile uint16_t *)0x01AB8BAC; }   /* R246's block count */
#else
extern uint16_t kn_bus_host_blocks;
static inline uint16_t ml_blocks(void) { return kn_bus_host_blocks; }
#endif
#endif

#define ML_KNOB 8                                            /* quad's FX group: target 8 + knob */
int16_t ml_w[8];                                             /* the set (KeyHandler writes, audio reads) */
volatile uint8_t ml_mute;                                    /* T4 on the page: all off (saved) */
static int ml_pol(int type) { return type == QT_GATE ? 1 : type == QT_MONO ? -1 : 0; }   /* +1 +, -1 -, 0 +- */
static int ml_pol_type(int pol) { return pol > 0 ? QT_GATE : pol < 0 ? QT_MONO : QT_FREE; }
static int16_t ml_polar(int16_t v, int pol)                  /* the LFO's value after its polarity */
{
    if (!pol) return v;
    int32_t u = ((int32_t)v + 32767) >> 1;
    return (int16_t)(pol > 0 ? u : -u);
}
/* an LFO's value for the master: its polarity first, then the mute gain (a muted unipolar LFO must end at 0, not at
 * the polarity's centre) */
static int16_t ml_val(const ql_st *s, int pol)
{
    int16_t v = ml_polar(s->sv, pol);
    return s->mc ? (int16_t)(((int32_t)v * (int32_t)(32768 - s->mc)) >> 15) : v;
}
volatile uint8_t ml_sel;                                     /* selected LFO on the page */
static uint8_t ml_dirty;

static void ml_defaults(int16_t *w)
{
    for (int k = 0; k < 8; k++) w[k] = 0;
    for (int i = 0; i < 4; i++) {
        ql_lfo o = { 0 };
        o.rate = ql_def_rate[i]; o.type = QT_FREE; o.tgt = (uint8_t)(ML_KNOB + i); o.amt = 0;   /* LFO i -> knob i, off */
        ql_enc(&o, w, i);
    }
}

/* ---- storage: "mlfo.words" = "1:" + 32 hex digits ---- */
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static int ml_parse(const char *s, int16_t *w)
{
    if (s[0] != '1' || s[1] != ':') return 0;
    for (int k = 0; k < 8; k++) {
        uint32_t v = 0;
        for (int d = 0; d < 4; d++) { int h = hexv(s[2 + 4 * k + d]); if (h < 0) return 0; v = v << 4 | (uint32_t)h; }
        w[k] = (int16_t)v;
    }
    return !s[34] && ql_mark_quad((uint16_t)w[7] >> 8);
}
void ml_load(void)                                           /* boot (screens_load_hook), before any master render */
{
    char s[40];
    int16_t w[8];
    if (!(op1_setting_get_str("mlfo", "words", s, sizeof s) && ml_parse(s, w))) ml_defaults(w);
    for (int k = 0; k < 8; k++) ml_w[k] = w[k];
    ml_mute = op1_setting_get("mlfo", "mute", 0) == 1;
}
static void ml_save(void)
{
    static const char hx[] = "0123456789abcdef";
    char s[35];
    s[0] = '1'; s[1] = ':';
    for (int k = 0; k < 8; k++)
        for (int d = 0; d < 4; d++) s[2 + 4 * k + d] = hx[((uint16_t)ml_w[k] >> (12 - 4 * d)) & 15];
    s[34] = 0;
    op1_setting_set_str("mlfo", "words", s);
}
void ml_flush(void) { if (ml_dirty) { ml_dirty = 0; ml_save(); } }   /* key events: not per detent */
void ml_toggle_mute(void) { ml_mute = !ml_mute; op1_setting_set("mlfo", "mute", ml_mute); }   /* T4 on the page */

/* ---- audio thread ---- */
static ql_st ml_st[4];
static int16_t ml_copy[8];
static struct { int16_t w[8]; uint8_t valid, active, has_mod, any_sync, strip; int8_t pol[4]; ql_lfo L[4]; } mc;
volatile int16_t ml_a128[4];                                 /* amounts as last applied (screen) */
volatile uint32_t ml_calls;                                  /* master renders with the LFO active */
volatile uint32_t ml_cy_last, ml_cy_max;                     /* CYCLES per ml_params call (cost) */

static const ql_lfo *ml_cached(void)
{
    int i, same = mc.valid;
    for (i = 0; same && i < 8; i++) same = mc.w[i] == ml_w[i];
    if (!same) {
        for (i = 0; i < 8; i++) mc.w[i] = ml_w[i];
        mc.active = mc.has_mod = mc.any_sync = mc.strip = 0;
        if (ql_mark_quad((uint16_t)mc.w[7] >> 8))
            for (i = 0; i < 4; i++) {
                ql_dec(mc.w, i, &mc.L[i]);
                mc.pol[i] = (int8_t)ml_pol(mc.L[i].type); mc.L[i].type = QT_FREE;
                if (mc.L[i].tgt >= ML_KNOB && mc.L[i].tgt < ML_KNOB + 4 && mc.L[i].a128) mc.active = 1;
                if (ql_tgt_lfo(mc.L[i].tgt) && mc.L[i].tl != i && mc.L[i].a128) mc.has_mod = 1;
                if (ql_tgt_strip(mc.L[i].tgt) && mc.L[i].a128) mc.strip = 1;
                if (mc.L[i].sync) mc.any_sync = 1;
            }
        mc.valid = 1;
    } else if (mc.any_sync)
        for (i = 0; i < 4; i++) if (mc.L[i].sync) mc.L[i].inc = ql_div_inc(mc.L[i].rate);
    return mc.L;
}

/* one step of the four LFOs a block: from ml_bus_tick (the instrument bus, before the master FX) when an LFO reaches
 * the strip, else from ml_params; whichever comes first in the block steps, the other uses it (R246's block count) */
static uint16_t ml_stepped_at;
static uint8_t ml_stepped_any;
static const ql_lfo *ml_step(const ql_lfo *C, ql_lfo *buf)
{
    const ql_lfo *L = C;
    if (mc.has_mod) {
        int16_t src[4];
        for (int i = 0; i < 4; i++) { buf[i] = C[i]; src[i] = ml_val(&ml_st[i], mc.pol[i]); }
        ql_mod(buf, src);
        L = buf;
    }
    const uint16_t now = ml_blocks();
    if (!(mc.strip && ml_stepped_any && ml_stepped_at == now))
        for (int i = 0; i < 4; i++) ql_step(&ml_st[i], &L[i], QL_CALL_K, i);
    ml_stepped_at = now; ml_stepped_any = 1;
    return L;
}
/* the channel strip's targets (24..30): the master's LFO values for both buses, every block while an LFO reaches the
 * strip, master FX on or off (kennel/kn_bus.c, audio thread, before the insert) */
void ml_bus_tick(void)
{
    const ql_lfo *C = ml_cached();
    if (!mc.strip || ml_mute || !ml_bus_on()) return;
    ql_lfo buf[4];
    const ql_lfo *L = ml_step(C, buf);
    int32_t acc[QL_NSTRIP];
    for (int k = 0; k < QL_NSTRIP; k++) acc[k] = 0;
    for (int i = 0; i < 4; i++) {
        if (!ql_tgt_strip(L[i].tgt) || !L[i].a128) continue;
        int32_t v = ql_out(ml_val(&ml_st[i], mc.pol[i]), L[i].a128);
        if (mc.pol[i]) v *= 2;                               /* unipolar: twice the reach, as on the FX knobs */
        acc[L[i].tgt - QL_STRIP_TGT0] += v;
    }
    int16_t m[QL_NSTRIP];
    for (int k = 0; k < QL_NSTRIP; k++) m[k] = (int16_t)clampq(acc[k], -32767, 32767);
    ml_bus_set(m);
    for (int i = 0; i < 4; i++) ml_a128[i] = L[i].a128;       /* the page's ticks move with it too */
    ml_calls++;
}

/* the master FX words to render with: params itself while no LFO reaches a knob, else a modulated copy */
const int16_t *ml_params(const int16_t *params)
{
    uint32_t t0 = ml_cycles();
    const ql_lfo *C = ml_cached();
    if (!mc.active || ml_mute) return params;
    ql_lfo buf[4];
    const ql_lfo *L = ml_step(C, buf);
    for (int k = 0; k < 8; k++) ml_copy[k] = params[k];
    int32_t type = MASTER_TYPE();
    for (int i = 0; i < 4; i++) {
        ml_a128[i] = L[i].a128;
        int k = L[i].tgt - ML_KNOB;
        if (k < 0 || k > 3 || !L[i].a128 || (uint32_t)type > 7) continue;
        const int16_t *rg = FX_RANGE(type, k);
        if (rg[1] <= rg[0]) continue;                        /* range row not filled */
        int16_t mod = ql_out(ml_val(&ml_st[i], mc.pol[i]), L[i].a128);
        FX_KNOB_MOD(&mod, rg, &ml_copy[k]);
        if (mc.pol[i]) { mod = ql_out(ml_val(&ml_st[i], mc.pol[i]), L[i].a128); FX_KNOB_MOD(&mod, rg, &ml_copy[k]); }   /* unipolar: twice */
    }
    ml_calls++;
    uint32_t c = ml_cycles() - t0;
    ml_cy_last = c;
    if (c > ml_cy_max) ml_cy_max = c;
    return ml_copy;
}

/* the seven stock stereo renders other than the filter (make_firmware.py SLOTS: each vtable's render slot, vt + 0x14).
 * As fx_render_stereo for type 5: the knobs modulated first, then the FX2 routing (screens/fxroute.c fr_route) runs the
 * stock render on the whole mix, the instrument or the aux sends (op1r 52 e8cce4f's fr_st_* wrappers, merged into these). */
#ifndef OP1_HOST
typedef void (*ml_render_t)(void *, int16_t *, int16_t *, const int16_t *);
extern void fr_route(ml_render_t fx, void *self, int16_t *l, int16_t *r, const int16_t *params);
#define ML_WRAP(name, orig) \
    void name(void *self, int16_t *l, int16_t *r, const int16_t *p) { fr_route((ml_render_t)(orig), self, l, r, ml_params(p)); }
ML_WRAP(ml_st_delay,  0x0197DC42)
ML_WRAP(ml_st_grid,   0x019AF83C)
extern void coop_punch_render_st(void);   /* dsp/coop/punch_fast.S: both channels in one pass (the stock render
                                            * 0x019E662C when its switch is 0 or its checks fail) */
ML_WRAP(ml_st_punch,  coop_punch_render_st)
ML_WRAP(ml_st_phone,  0x01A1C25C)
ML_WRAP(ml_st_spring, 0x01A32FFC)
ML_WRAP(ml_st_nitro,  0x019A684C)
ML_WRAP(ml_st_cwo,    0x019450FC)
#endif

/* ---- controls (KeyHandler thread) ----
 * press blue..red: select LFO 1..4. Turn: blue rate / division, green amount, white target, red waveform.
 * Shift + turn: blue phase offset, green smoothing, white polarity (- / +- / +), red sync on / off. */
static int32_t ml_acc[4];
void ml_press(int knob)
{
    if (!SHIFT_HELD()) { ml_sel = (uint8_t)(knob & 3); return; }
    int16_t w[8];                                            /* Shift + push: mute / unmute that LFO (the selection stays) */
    for (int k = 0; k < 8; k++) w[k] = ml_w[k];
    ql_toggle_mute(w, knob & 3);
    for (int k = 0; k < 8; k++) ml_w[k] = w[k];
    ml_dirty = 1;
}
void ml_turn(int knob, int delta, int shift)
{
    if (knob < 0 || knob > 3) return;
    int32_t *acc = &ml_acc[knob];
    if ((*acc > 0 && delta < 0) || (*acc < 0 && delta > 0)) *acc = 0;
    *acc += delta;
    int st = *acc / 1024;                                    /* one step per detent */
    *acc -= st * 1024;
    if (!st) return;
    int i = ml_sel & 3;
    int16_t w[8];
    for (int k = 0; k < 8; k++) w[k] = ml_w[k];
    ql_lfo o; ql_dec(w, i, &o);
    int pol = ml_pol(o.type);
    if (!shift) switch (knob) {
        case 0: o.rate = (uint8_t)clampq(o.rate + st, 0, o.sync ? QL_DIVS - 1 : 63); break;
        case 1: o.amt = (int8_t)clampq(o.amt + st, -31, 31); break;
        case 2: {                                            /* knobs 8..11, LFO targets 12..23 without its own, the strip's */
            int t = o.tgt < ML_KNOB ? ML_KNOB + i : o.tgt, d = st > 0 ? 1 : -1;
            for (int n = st < 0 ? -st : st; n--; ) t = ql_next_tgt(t, d, i, ML_KNOB, ml_bus_on());
            o.tgt = (uint8_t)t;
            break;
        }
        default: o.wave = (uint8_t)clampq(o.wave + st, 0, 7);      /* 6 / 7: Lorenz x / z (the offset field is rho) */
    } else switch (knob) {
        case 0: o.off = (uint8_t)wrapq(o.off + st, 8); break;
        case 1: o.smooth = (uint8_t)clampq(o.smooth + st, 0, 7); break;
        case 2: pol = clampq(pol + st, -1, 1); break;      /* left -, middle +-, right + */
        default:
            if (st > 0 && !o.sync) { o.sync = 1; o.rate = 4; }    /* sync on: 1/4 */
            else if (st < 0 && o.sync) { o.sync = 0; o.rate = 31; }   /* free: ~1 Hz */
    }
    o.type = (uint8_t)ml_pol_type(pol);
    ql_enc(&o, w, i);
    for (int k = 0; k < 8; k++) ml_w[k] = w[k];
    ml_dirty = 1;
}

/* ======================= screen (GUI thread) =======================
 * quad's quadlfo.svg (four rows: a dot in the encoder colour and a lane line). Per row in code: the amount span and
 * the moving output tick on the lane, rate (blue), amount in % (green), target (white: "FX" + a dot in the knob's
 * colour, or F / A / O + the target LFO's colour) and the waveform (red). Shift: phase offset, smoothing, waveform,
 * sync. The selected row is bright with a bar under its dot, the others lilac. Shift's white column is the polarity
 * ("+-", "+", "-"); a unipolar LFO's span is drawn on its one side. Muted: no span or tick, the rows dim, OFF where the
 * amount is. */
#include "../lfo/quadlfo_geom.h"
#include "../lfo/ql_draw.h"
#define SF_SHARED                                   /* sf_text: kennel/kn_text.c's copy in the firmware (core image budget) */
#include "stroke_font.h"
#define ML_OFF_X 30                                          /* Shift table columns (as quad's) */
#define ML_SMOOTH_X 104
#define ML_WAVE_X 128
#define ML_SYNC_X 172

static void ml_init(void *scr) { (void)scr; }
static void ml_update(void *scr, int dt)
{
    static uint32_t seen;
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
    int16_t w[8];
    for (int k = 0; k < 8; k++) w[k] = ml_w[k];
    int sel = ml_sel & 3, running = ml_calls != seen;        /* ticks only while the master FX renders with it */
    seen = ml_calls;
    for (int i = 0; i < 4; i++) {
        ql_lfo o; ql_dec(w, i, &o);
        int32_t y = OP1_Q10(ql_lane_y[i]), ty = y - OP1_Q10(6);
        int on = i == sel;
        const uint8_t *tc = on ? 0 : ql_lilac;
        char t[8];
        if (SHIFT_HELD()) {                                  /* table: cover the lane, then the four columns */
            static const uint8_t black[4] = { 0, 0, 0, 0xFF };
            qline(r, OP1_Q10(QL_LANE_X0 - 1), y, OP1_Q10(QL_LANE_X1 + 1), y, 0x600, black);
            qline(r, OP1_Q10(QL_LANE_MID), y - OP1_Q10(5), OP1_Q10(QL_LANE_MID), y + OP1_Q10(5), 0x600, black);
            if (on) qline(r, OP1_Q10(QL_DOT_X - 7), y + OP1_Q10(10), OP1_Q10(QL_DOT_X + 7), y + OP1_Q10(10), 0x600, ql_col[i]);
            if (o.wave >= 6) { t[0] = 'R'; ql_num(t + 1, 28 - 2 * o.off); }   /* Lorenz: the offset field is the chaos rho 28 .. 14 */
            else ql_num(t, o.off * 45);
            const uint8_t *c0 = o.mute ? ql_dim : ql_col[0], *c1 = o.mute ? ql_dim : ql_col[1], *c2 = o.mute ? ql_dim : ql_col[2];
            sf_text(r, OP1_Q10(ML_OFF_X), ty, OP1_Q10(2), t, 0x400, c0);
            ql_num(t, o.smooth);
            sf_text(r, OP1_Q10(ML_SMOOTH_X), ty, OP1_Q10(2), t, 0x400, c1);
            { static const char *const pn[3] = { "-", "+-", "+" };
              sf_text(r, OP1_Q10(ML_WAVE_X), ty, OP1_Q10(2), pn[ml_pol(o.type) + 1], 0x400, c2); }
            sf_text(r, OP1_Q10(ML_SYNC_X), ty, OP1_Q10(2), o.mute ? "MUTE" : o.sync ? "SYNC" : "FREE", 0x400,
                    o.mute ? ql_dim : o.sync ? ql_col[3] : ql_dim);
            continue;
        }
        const int muted = ml_mute || o.mute, pol = ml_pol(o.type);   /* all off (T4) or this LFO muted (Shift + push) */
        if (muted) tc = ql_dim;
        int a128 = muted ? 0 : running ? ml_a128[i] : o.a128;
        int a = a128 < 0 ? -a128 : a128;
        int32_t span = (int32_t)(((int64_t)a * OP1_Q10(QL_LANE_HALF)) >> 7);
        if (span) {
            uint8_t dc[4];
            for (int k = 0; k < 3; k++) dc[k] = (uint8_t)(ql_col[i][k] * 3 / 8);
            dc[3] = 0xFF;
            const int side = pol * (a128 < 0 ? -1 : 1);       /* unipolar: from the lane's end, twice the reach */
            if (!side) qline(r, OP1_Q10(QL_LANE_MID) - span, y, OP1_Q10(QL_LANE_MID) + span, y, QL_SPAN_W, dc);
            else if (side > 0) qline(r, OP1_Q10(QL_LANE_X0), y, OP1_Q10(QL_LANE_X0) + 2 * span, y, QL_SPAN_W, dc);
            else qline(r, OP1_Q10(QL_LANE_X1) - 2 * span, y, OP1_Q10(QL_LANE_X1), y, QL_SPAN_W, dc);
        }
        int16_t out = running && !muted ? ql_out(ml_val(&ml_st[i], pol), a128) : 0;
        int32_t x = OP1_Q10(QL_LANE_MID) + (int32_t)(((int64_t)out * OP1_Q10(QL_LANE_HALF)) >> 15);
        if (pol && a128) {                                   /* unipolar: 0 at the lane's end, twice the reach */
            const int32_t end = (pol * (a128 < 0 ? -1 : 1)) > 0 ? OP1_Q10(QL_LANE_X0) : OP1_Q10(QL_LANE_X1);
            x = end + 2 * (int32_t)(((int64_t)out * OP1_Q10(QL_LANE_HALF)) >> 15);
        }
        qline(r, x, y - OP1_Q10(QL_TICK_H), x, y + OP1_Q10(QL_TICK_H), 0x800, ql_col[i]);
        if (on) qline(r, OP1_Q10(QL_DOT_X - 7), y + OP1_Q10(10), OP1_Q10(QL_DOT_X + 7), y + OP1_Q10(10), 0x600, ql_col[i]);
        if (o.sync) { const char *n = ql_div_name[o.rate]; int k = 0; while ((t[k] = n[k])) k++; }
        else ql_hz_text(t, o.inc);
        sf_text(r, OP1_Q10(QL_FREQ_X), ty, OP1_Q10(2), t, 0x400, tc ? tc : ql_col[0]);
        int pc = o.amt * 100 / 31; char *p = t;
        if (pc < 0) { *p++ = '-'; pc = -pc; }
        ql_num(p, pc);
        if (ml_mute) { t[0] = 'O'; t[1] = 'F'; t[2] = 'F'; t[3] = 0; }
        else if (o.mute) { t[0] = 'M'; t[1] = 'U'; t[2] = 'T'; t[3] = 'E'; t[4] = 0; }
        sf_text(r, OP1_Q10(QL_AMT_X), ty, OP1_Q10(2), t, 0x400, tc ? tc : ql_col[1]);
        int dcol;
        if (ql_tgt_strip(o.tgt)) {                           /* the strip: HP / LP / FQ / GN / Q / DR / LV */
            dcol = ql_strip_col[o.tgt - QL_STRIP_TGT0];
            sf_text(r, OP1_Q10(QL_GLYPH_X - 4), ty, OP1_Q10(2), ql_strip_short[o.tgt - QL_STRIP_TGT0], 0x400, tc ? tc : ql_white);
        } else if (o.tgt >= 12) {
            static const char *const kp[3] = { "F", "A", "O" };
            dcol = (o.tgt - 12) / 3;
            sf_text(r, OP1_Q10(QL_GLYPH_X + 2), ty, OP1_Q10(2), kp[(o.tgt - 12) % 3], 0x400, tc ? tc : ql_white);
        } else {
            dcol = o.tgt & 3;
            sf_text(r, OP1_Q10(QL_GLYPH_X - 4), ty, OP1_Q10(2), "FX", 0x400, tc ? tc : ql_white);
        }
        int32_t dx = OP1_Q10(QL_TDOT_X);                     /* dot: two crossing bars */
        qline(r, dx - OP1_Q10(3), y, dx + OP1_Q10(3), y, OP1_Q10(4), ql_col[dcol]);
        qline(r, dx, y - OP1_Q10(3), dx, y + OP1_Q10(3), OP1_Q10(4), ql_col[dcol]);
        ql_wave_glyph(r, o.wave, OP1_Q10(QL_TYPE_X), y, tc ? tc : ql_col[3]);
    }
}
const op1_screen_t SCREEN_mlfo = { ml_init, ml_update };
