/* SNAP: pitch correction of the live input (an input engine, like Amp). Your voice is snapped to the OP-1's scale
 * (scale mode's key, chord mode's key, else chromatic), and every held key adds a voice of your own singing at that
 * key's pitch, shaped by the key's envelope.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 * Design: OP1-Emulator docs/vocoder-autotune-design-2026-11-04.md (sections 3, 4, 5 and the owner's decisions, 9).
 *
 * blue   (knob 0) SPEED: how fast the pitch glides to the target, 0..400 ms (log); the left end is the hard snap
 * green  (knob 1) HUMAN: on notes held past 150 ms the glide slows up to 4x, and singing within up to +-40 cents of
 *                 the target is corrected less the closer it is (vibrato and good notes survive)
 * white  (knob 2) FORMANT: -4..+4 semitones of throat size, the pitch unchanged
 * orange (knob 3) VOICES: left your voice corrected (the lead) only, middle the lead and the key voices, right the
 *                 key voices only
 * Pressed (page 2, saved with the sound): blue TARGET (AUTO: the OP-1's scale or chromatic / CHROM / KEYS: the lead
 * sings the newest held key), green RANGE (LOW down to 70 Hz, 16 ms / MID 100 Hz, 13 ms / HIGH 150 Hz, 8 ms: the
 * fixed delay); a push on blue or green shows both. White and orange pushes set FORMANT / VOICES back to the default
 * (hk/eng_push.h). Word 7 is the hidden preset trim.
 *
 * Audio: the voices render silence; each one's render writes its pitch (OP1_PITCH_INC, 88.2 kHz steps) and envelope
 * into sn_voice with the block number, and process (after the voices of the same block) reads them: a voice that did
 * not render this block is gone. process runs snap_dsp.h's sn_block on the selected input at 44.1 kHz; at 22,050
 * (the emulator's old pacing) it passes the input through unchanged. The DSP state lives in the L1 synth partition
 * when the core gives it (op1_l1_claim_state), else in sn_home; the full-rate and mark rings are .bss. The screen and
 * the T2 INPUT page read only sn_pub (written by the audio thread, a new epoch on every reset).
 */
#if defined(OP1_HOST) && !defined(ENGINE_HOST_TEST)
#define ENGINE_HOST_TEST                      /* op1_l1.h's host stubs: the state stays in sn_home */
#endif
#include "op1_input.h"
#include "op1_feature.h"
#include "seq/seq_text.h"
#include "snap_dsp.h"
#include "../../hk/eng_push.h"               /* pushes: blue/green one page 2, white/red reset */
/* R246's PmSynth keeps its frame pointer in M1 across the call the input hook replaces (Amp's note, amp.c): keep it
 * out of GCC's hands in this whole file, the audio path included. */
#ifdef __bfin__
register int32_t sn_keep_m1 __asm__("M1");
#endif
#define BARRIER() __asm__ volatile("" ::: "memory")

#ifdef OP1_HOST
#ifndef SN_HOST_HARMONY                        /* snap_test.c brings its own */
int op1_harmony_context(int32_t out[4]) { (void)out; return 0; }
#endif
uint32_t sn_host_source;                      /* 0 mic .. 3 USB */
#define SN_SOURCE sn_host_source
#else
#define SN_SOURCE (*(volatile uint32_t *)0xFF8010B4)                                    /* kn_input.c INPUT_SOURCE */
#endif

/* ---- voices: silent, they publish pitch and level ---- */
static struct { volatile int32_t inc, gain; volatile uint32_t blk, seq; volatile uint8_t held; } sn_voice[OP1_VOICES];
static volatile uint32_t sn_blocks, sn_seq;
static void voice_on(void *self, const int16_t *p)
{
    (void)p;
    const int v = op1_voice_index(self);
    if (v >= 0 && v < OP1_VOICES) { sn_voice[v].seq = ++sn_seq; sn_voice[v].held = 1; }
}
static void voice_render(void *self, int16_t *out, const int16_t *p)
{
    (void)p;
    const int v = op1_voice_index(self);
    if (v >= 0 && v < OP1_VOICES) {
        int32_t e = OP1_VOICE_ENV[OP1_BLOCK - 1];
        e = e < 0 ? 0 : e > 32767 ? 32767 : e;
        sn_voice[v].inc = OP1_PITCH_INC[OP1_BLOCK - 1];
        sn_voice[v].gain = (e * op1_voice_vel_gain(self)) >> 15;
        sn_voice[v].blk = sn_blocks;
    }
    for (int i = 0; i < OP1_BLOCK; i++) out[i] = 0;
}
static void voice_off(void *self)
{
    const int v = op1_voice_index(self);
    if (v >= 0 && v < OP1_VOICES) sn_voice[v].held = 0;
}

/* ---- what the screens see ---- */
#define SN_HIST 256                           /* one entry per 8 blocks (11.6 ms) */
typedef struct {
    volatile uint32_t epoch, n;               /* n: entries written in this epoch */
    uint32_t h[SN_HIST][4];                   /* in (14) | lead out (14) << 14 | voiced << 28 | lead on << 29; keys: 16 bits each */
    volatile int32_t in_c, tgt_c, s, per, voiced, ap, rt_ms, rt_n, root, mask, target, range, rho;
    volatile int32_t peak, clip, gated, vpct;  /* block peak, blocks since a clip, VOICED % x 256 */
} sn_pub_t;
static sn_pub_t sn_pub;

/* ---- the DSP ---- */
static sn_state sn_home __attribute__((aligned(32)));
static int16_t sn_ring[2 * SN_RING], sn_lpr[2 * SN_LPN];
static volatile uint32_t sn_need_reset = 1, sn_enabled;
#define SN_KV 18022                           /* each key voice at 0.55 */

static int sn_step3(int16_t w, int unset) { if (w <= 0) return unset; int s = (w * 3) >> 15; return s > 2 ? 2 : s; }
static int32_t sn_formant_cents(int16_t w)    /* -400..+400, with a dead band of +-600 words at the centre */
{
    int32_t pv = w - 16384;
    pv = pv > 600 ? pv - 600 : pv < -600 ? pv + 600 : 0;
    return pv * 400 / 15784;
}
static int32_t sn_speed_us(int16_t w)         /* 0, then 1..400 ms on a log scale */
{
    if (w < 512) return 0;
    const uint32_t r = sn_exp2q16(((w - 512) * 17985) >> 10);      /* 2^(8.64 x) in Q16 */
    return (int32_t)(((r >> 6) * 1000) >> 10);
}

static void sn_controls(sn_ctl *c, const int16_t *p)
{
    c->tau_us = sn_speed_us(p[0]);
    c->human = p[1] < 0 ? 0 : p[1];
    const int32_t fc = sn_formant_cents(p[2]);
    c->rho = fc ? (int32_t)sn_exp2q16((fc * 55925) >> 10) : 65536;
    const int32_t v = p[3] < 0 ? 0 : p[3];
    c->gl = v <= 16384 ? 32768 : (32767 - v) * 2;
    c->gk = v >= 16384 ? 32768 : v * 2;
    c->trim = op1_preset_trim(p);
    c->target = sn_step3(p[5], SN_AUTO);
    c->range = sn_step3(p[6], SN_MID);
    int32_t h[4];
    if (op1_harmony_context(h)) { c->root = h[0] % 12; c->mask = (uint32_t)h[1] & 0xFFF; }
    else { c->root = 0; c->mask = 0; }
    uint32_t best = 0;
    c->newest = -1;
    for (int v2 = 0; v2 < SN_KEYS; v2++) {
        const int live = sn_voice[v2].blk == sn_blocks;
        const uint32_t inc = (uint32_t)sn_voice[v2].inc >> 8;
        c->key_on[v2] = (uint8_t)(live && inc > 0);
        if (!c->key_on[v2]) continue;
        c->key_per[v2] = sn_fold_period(0x80000000u / inc);          /* 2^31 / inc samples at 44.1 kHz, x 256, by octaves into 44..2048 */
        c->key_gain[v2] = (sn_voice[v2].gain * SN_KV) >> 15;
        if (sn_voice[v2].held && (c->newest < 0 || (int32_t)(sn_voice[v2].seq - best) > 0)) { c->newest = v2; best = sn_voice[v2].seq; }
    }
}

static void sn_publish(const sn_state *s, const sn_ctl *c, const int16_t *in)
{
    int32_t pk = 0;
    for (int i = 0; i < 64; i++) { const int32_t a = sn_abs(in[i]); if (a > pk) pk = a; }
    sn_pub.peak = pk;
    sn_pub.clip = pk >= 32700 ? 0 : sn_pub.clip + 1;
    if (s->lev >= SN_GATE) sn_pub.vpct += ((s->voiced ? 25600 : 0) - sn_pub.vpct) >> 7;
    sn_pub.gated = s->lev >= SN_GATE;
    sn_pub.in_c = s->in_c; sn_pub.tgt_c = s->tgt_c; sn_pub.s = s->s; sn_pub.per = s->per; sn_pub.voiced = s->voiced;
    sn_pub.ap = s->ap; sn_pub.root = c->root; sn_pub.mask = (int32_t)c->mask; sn_pub.target = c->target;
    sn_pub.range = c->range; sn_pub.rho = c->rho;
    if (s->voiced && s->held == 0) sn_pub.rt_n = (int32_t)sn_pub.n;   /* the target changed in this block */
    sn_pub.rt_ms = s->rt_ms;
    if (s->blk & 7) return;
    const uint32_t n = sn_pub.n;
    uint32_t *e = sn_pub.h[n & (SN_HIST - 1)];
    const int32_t ic = s->in_c >> 4, oc = (s->in_c + s->s) >> 4;
    e[0] = (uint32_t)(ic < 0 ? 0 : ic > 16383 ? 16383 : ic) | (uint32_t)(oc < 0 ? 0 : oc > 16383 ? 16383 : oc) << 14
         | (uint32_t)s->voiced << 28 | (uint32_t)(s->st[0].on && c->gl > 0) << 29;
    for (int k = 0; k < 3; k++) {
        uint32_t w = 0;
        for (int j = 0; j < 2; j++) {
            const int v = 2 * k + j;
            if (c->key_on[v] && s->st[1 + v].on && c->gk > 0) {
                int32_t kc = sn_cents(c->key_per[v]) >> 4;
                w |= ((uint32_t)(kc < 0 ? 0 : kc > 16383 ? 16383 : kc) | 0x8000u) << (16 * j);
            }
        }
        e[1 + k] = w;
    }
    BARRIER();
    sn_pub.n = n + 1;
}

static void reset(int slot, uint32_t rate)
{
    (void)rate;
    sn_enabled = slot >= 0;
    sn_need_reset = 1;                        /* the state is reset in process, through the claimed pointer */
    sn_pub.epoch++;
}
static void process(const int16_t *in, int16_t *out, const int16_t *p, uint32_t rate)
{
    if (rate != 44100) {                      /* 22,050: the emulator's old pacing; pass the input through, labelled */
        for (int i = 0; i < 64; i++) out[i] = in[i];
        sn_blocks++;
        return;
    }
    int fresh;
    uint8_t *l = op1_l1_claim_state(OP1_L1_SYNTH, &sn_home, sizeof sn_home, OP1_L1_ALIGN(sizeof sn_home) + sizeof sn_xfade, &fresh);
    sn_state *s = l ? (sn_state *)l : &sn_home;
    const int16_t *xf = sn_xfade;
    if (l) {
        int16_t *t = (int16_t *)(l + OP1_L1_ALIGN(sizeof sn_home));
        if (fresh) for (int i = 0; i < 512; i++) t[i] = sn_xfade[i];
        xf = t;
    }
    sn_ctl c;
    sn_controls(&c, p);
    if (sn_need_reset) {
        sn_need_reset = 0;
        sn_reset(s, c.range);
        for (int i = 0; i < 2 * SN_RING; i++) sn_ring[i] = 0;
        for (int i = 0; i < 2 * SN_LPN; i++) sn_lpr[i] = 0;
        sn_pub.n = 0; sn_pub.rt_ms = -1; sn_pub.rt_n = -1000;
    }
    sn_block(s, sn_ring, sn_lpr, xf, in, out, &c);
    sn_publish(s, &c, in);
    BARRIER();
    sn_blocks++;
}

/* ---- screen: the pitch lane (mockup docs/design/vocoder/mockups/snap_page1.svg in the root project) ---- */
static const uint8_t sn_blue[4] = { 105, 142, 255, 255 }, sn_green[4] = { 0, 237, 149, 255 }, sn_white[4] = { 245, 245, 245, 255 },
    sn_red[4] = { 255, 58, 93, 255 }, sn_grey[4] = { 150, 150, 172, 255 }, sn_navy[4] = { 56, 53, 114, 255 },
    sn_dark[4] = { 29, 32, 64, 255 }, sn_lav[4] = { 240, 236, 255, 255 };
static const char *const sn_names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static int32_t sn_tw(const char *t, int32_t s) { int32_t w = 0; for (; *t; t++) w += (*t == '1' || *t == '.' ? 4 : 6) * s; return w - 2 * s; }
static int32_t sn_text(void *r, int32_t xc, int32_t y, int32_t s, const char *t, int32_t w, const uint8_t *c, int align)
{   /* align: 0 left at xc, 1 centred on xc, 2 right at xc (px); y top (px); s Q10 px per font unit */
    int32_t x = xc << 10;
    if (align == 1) x -= sn_tw(t, s) / 2; else if (align == 2) x -= sn_tw(t, s);
    return sq_text(r, x, y << 10, s, t, w, c);
}
static char *sn_put(char *o, const char *t) { while (*t) *o++ = *t++; *o = 0; return o; }
static char *sn_num(char *o, int32_t v) { char b[12]; int n = 0; if (v < 0) { *o++ = '-'; v = -v; } do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *o++ = b[--n]; *o = 0; return o; }
static const char *sn_scale_name(int32_t mask)
{
    static const uint16_t m[13] = { 0xAB5, 0x5AD, 0x6AD, 0x6B5, 0xAD5, 0x5AB, 0x56B, 0x9AD, 0xAAD, 0x295, 0x4A9, 0x4E9, 0xFFF };
    static const char *const n[13] = { "MAJ", "MIN", "DOR", "MIX", "LYD", "PHR", "LOC", "HMIN", "MMIN", "PENT", "MPENT", "BLUES", "CHROM" };
    for (int i = 0; i < 13; i++) if ((uint32_t)mask == m[i]) return n[i];
    return "SCALE";
}

/* Page 1 (owner-approved UX pass, 2026-11-06): each knob's value under its label (VOICES as a small ME..KEYS
 * slider), the note lanes with the key voices as blue dashes at their pitch, the target note over a cents needle on
 * the left, and page 2's TARGET / RANGE in a strip at the bottom (ink to y 131). */
#define LANE_X0 60
#define LANE_X1 300
#define LANE_Y0 28
#define LANE_Y1 116
#define LANE_MID 72
#define NEEDLE_X 30
#define NEEDLE_Y 92
#define NEEDLE_R 22
static int32_t sn_centre;                     /* the lane's centre pitch, cents x 16, eased */
static int32_t sn_needle;                     /* the needle's cents x 16, eased */
static uint32_t sn_seen_epoch;
static int32_t sn_lane_y(int32_t c16) { return (LANE_MID << 10) - ((c16 - sn_centre) * 128) / 25; }
static void sn_lane_line(void *r, int32_t x0, int32_t c0, int32_t x1, int32_t c1, int32_t w, const uint8_t *col)
{
    const int32_t y0 = sn_lane_y(c0), y1 = sn_lane_y(c1);
    if (y0 < LANE_Y0 << 10 || y0 > LANE_Y1 << 10 || y1 < LANE_Y0 << 10 || y1 > LANE_Y1 << 10) return;
    sq_line(r, x0 << 10, y0, x1 << 10, y1, w, col);
}
/* a point on the needle's arc at c16 cents x 16 (+-800 = +-50 cents = +-45 degrees), radius rad px: Q10 x, y */
static void sn_arc_pt(int32_t c16, int32_t rad, int32_t *x, int32_t *y)
{
    c16 = c16 > 800 ? 800 : c16 < -800 ? -800 : c16;
    const int32_t a = c16 * 16, a2 = (a * a) >> 14;                 /* radians Q14 (800 -> 0.78) */
    const int32_t s = a - ((a2 * a) >> 14) / 6, c = 16384 - a2 / 2 + ((a2 * a2) >> 14) / 24;
    *x = (NEEDLE_X << 10) + ((rad * s) >> 4);
    *y = (NEEDLE_Y << 10) - ((rad * c) >> 4);
}

static void sn_value(char *o, int k, const int16_t *w)
{
    switch (k) {
    case 0: { const int32_t us = sn_speed_us(w[0]);
              if (!us) { sn_put(o, "HARD"); break; }
              const int32_t ms = (us + 500) / 1000; o = sn_num(o, ms < 1 ? 1 : ms); sn_put(o, " MS"); break; }
    case 1: o = sn_num(o, (w[1] < 0 ? 0 : w[1]) * 100 / 32767); sn_put(o, "%"); break;
    default: { const int32_t c = sn_formant_cents(w[2]), a = (sn_abs(c) + 5) / 10;   /* tenths of a semitone */
               if (!a) { sn_put(o, "0 ST"); break; }
               *o++ = c < 0 ? '-' : '+'; o = sn_num(o, a / 10); *o++ = '.'; o = sn_num(o, a % 10); sn_put(o, " ST"); }
    }
}
/* VOICES: ME (the lead alone) .. the lead and the key voices (middle) .. KEYS (the key voices alone) */
static void sn_voices(void *r, int16_t w)
{
    const int32_t v = w < 0 ? 0 : w, x = (258 << 10) + v;               /* 32 px over 0..32767 (Q10) */
    sn_text(r, 243, 16, 1024, "ME", 1024, sn_grey, 0);
    sn_text(r, 314, 16, 1024, "KEYS", 1024, sn_grey, 2);
    sq_line(r, 258 << 10, 19 << 10, 290 << 10, 19 << 10, 1024, sn_grey);
    sq_line(r, 274 << 10, 17 << 10, 274 << 10, 21 << 10, 1024, sn_grey);
    sq_line(r, x, 15 << 10, x, 23 << 10, 2048, sn_red);
}

static void init(void *scr) { (void)scr; sn_seen_epoch = sn_pub.epoch - 1; sn_needle = 0; }
static eng_push_t sn_push;
static const int16_t sn_defaults[4] = {3000, 16384, 16384, 16384};   /* plugin.json defaults */
static void update(void *scr, int dt)
{
    eng_push(&sn_push, OP1_SCREEN_SLOT, sn_defaults);
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
    int16_t k[4];
    op1_synth_knobs_live(OP1_SCREEN_SLOT, k);
    const int16_t *w = op1_synth_knobs(OP1_SCREEN_SLOT);
    const int page2 = op1_eng_page[0] || op1_eng_page[1];
    static const uint8_t *const cols[4] = { sn_blue, sn_green, sn_white, sn_red };
    static const char *const labels[4] = { "SPEED", "HUMAN", "FORMANT", "VOICES" };
    char buf[24];
    const int t = sn_step3(w[5], SN_AUTO), g = sn_step3(w[6], SN_MID);
    if (sn_pub.epoch != sn_seen_epoch) { sn_seen_epoch = sn_pub.epoch; sn_centre = 0; }
    if (page2) {
        static const char *const tg[3] = { "AUTO", "CHROM", "KEYS" }, *const rg[3] = { "LOW", "MID", "HIGH" };
        static const char *const rgd[3] = { "70 HZ UP  16 MS", "100 HZ UP  13 MS", "150 HZ UP  8 MS" };
        sn_text(r, 40, 8, 1229, "TARGET", 1024, sn_blue, 1);
        sn_text(r, 120, 8, 1229, "RANGE", 1024, sn_green, 1);
        for (int i = 0; i < 3; i++) {
            sn_text(r, 70 + 90 * i, 40, 1638, tg[i], 1100, i == t ? sn_blue : sn_grey, 1);
            sn_text(r, 70 + 90 * i, 84, 1638, rg[i], 1100, i == g ? sn_green : sn_grey, 1);
        }
        sn_text(r, 160, 62, 1229, t == SN_AUTO ? "OP-1 SCALE OR ALL 12 NOTES" : t == SN_CHROM ? "ALL 12 NOTES" : "THE NEWEST KEY YOU HOLD", 1024, sn_lav, 1);
        sn_text(r, 160, 106, 1229, rgd[g], 1024, sn_lav, 1);
        return;
    }
    for (int i = 0; i < 4; i++) {
        sn_text(r, 40 + 80 * i, 6, 1024, labels[i], 1024, cols[i], 1);
        if (i < 3) { sn_value(buf, i, k); sn_text(r, 40 + 80 * i, 16, 1229, buf, 1024, cols[i], 1); }
    }
    sn_voices(r, k[3]);
    /* copy the newest entries (the audio thread appends; an entry is final once n has passed it) */
    static uint32_t hc[120][4];
    const uint32_t n = sn_pub.n;
    BARRIER();
    const int cnt = n < 120 ? (int)n : 120;
    for (int i = 0; i < cnt; i++) for (int j = 0; j < 4; j++) hc[i][j] = sn_pub.h[(n - (uint32_t)cnt + (uint32_t)i) & (SN_HIST - 1)][j];
    BARRIER();
    const int ok = sn_pub.n - n < SN_HIST - 120;
    const int32_t voiced = sn_pub.voiced, tgt = sn_pub.tgt_c, root = sn_pub.root;
    const uint32_t mask = sn_pub.target == SN_AUTO && sn_pub.mask ? (uint32_t)sn_pub.mask : 0xFFF;
    const int sroot = sn_pub.target == SN_AUTO && sn_pub.mask ? root : 0;
    /* the lane follows the target (or the voice) */
    const int32_t want = tgt > 0 ? tgt : (sn_pub.in_c > 0 ? sn_pub.in_c : 60 * 1600);
    if (!sn_centre) sn_centre = want; else sn_centre += (want - sn_centre) / 6;
    for (int32_t m = (sn_centre - 7 * 1600) / 1600; m <= (sn_centre + 7 * 1600) / 1600; m++) {
        const int32_t y = sn_lane_y(m * 1600);
        if (y < LANE_Y0 << 10 || y > LANE_Y1 << 10) continue;
        const int pc = ((m - sroot) % 12 + 12) % 12;
        const int in = mask >> pc & 1;
        sq_line(r, LANE_X0 << 10, y, LANE_X1 << 10, y, pc == 0 ? 1536 : in ? 1536 : 1024, pc == 0 ? sn_lav : in ? sn_navy : sn_dark);
    }
    if (ok) {
        const int x0 = LANE_X1 - 2 * cnt;
        for (int i = 1; i < cnt; i++) {
            const uint32_t *a = hc[i - 1], *b = hc[i];
            const int xa = x0 + 2 * (i - 1), xb = xa + 2;
            if ((a[0] >> 28 & 1) && (b[0] >> 28 & 1))
                sn_lane_line(r, xa, (int32_t)(a[0] & 16383) << 4, xb, (int32_t)(b[0] & 16383) << 4, 1228, sn_white);
            /* the key voices (the choir): blue dashes at each sounding key voice's pitch, 4 px on, 4 px off */
            for (int j = 0; j < 6; j++) {
                const uint32_t ka = a[1 + j / 2] >> (16 * (j & 1)) & 0xFFFF, kb = b[1 + j / 2] >> (16 * (j & 1)) & 0xFFFF;
                if ((ka & 0x8000) && (kb & 0x8000) && (i & 3) < 2)
                    sn_lane_line(r, xa, (int32_t)(ka & 16383) << 4, xb, (int32_t)(kb & 16383) << 4, 1536, sn_blue);
            }
        }
        /* the corrected lead on top, merged into runs */
        for (int i = 1; i < cnt; i++) {
            const uint32_t *a = hc[i - 1], *b = hc[i];
            if (!((a[0] >> 29) & 1) || !((b[0] >> 29) & 1)) continue;
            const int xa = x0 + 2 * (i - 1);
            int j = i;
            while (j + 1 < cnt && (hc[j + 1][0] >> 29 & 1) && (hc[j + 1][0] >> 14 & 16383) == (b[0] >> 14 & 16383) && (a[0] >> 14 & 16383) == (b[0] >> 14 & 16383)) j++;
            sn_lane_line(r, xa, (int32_t)(a[0] >> 14 & 16383) << 4, x0 + 2 * j, (int32_t)(hc[j][0] >> 14 & 16383) << 4, 2560, sn_green);
            i = j;
        }
    }
    /* left column: the target note over a cents needle (how far the sung pitch is from it: flat left, sharp right,
     * +-50 cents at the arc's ends) */
    const int live = tgt > 0 && voiced;
    if (live) sn_text(r, NEEDLE_X, 32, 2400, sn_names[((tgt + 800) / 1600) % 12], 1600, sn_green, 1);
    else sn_text(r, NEEDLE_X, 32, 2400, "-", 1600, sn_grey, 1);
    {
        const int32_t want_c = live ? sn_pub.in_c - tgt : 0;
        sn_needle += ((want_c > 800 ? 800 : want_c < -800 ? -800 : want_c) - sn_needle) / 3;
        int32_t px, py, x, y;
        sn_arc_pt(-800, NEEDLE_R, &px, &py);
        for (int i = 1; i <= 10; i++) { sn_arc_pt(-800 + 160 * i, NEEDLE_R, &x, &y); sq_line(r, px, py, x, y, 1024, sn_grey); px = x; py = y; }
        sq_line(r, NEEDLE_X << 10, (NEEDLE_Y - NEEDLE_R - 5) << 10, NEEDLE_X << 10, (NEEDLE_Y - NEEDLE_R - 1) << 10, 1536, sn_lav);
        sn_arc_pt(sn_needle, NEEDLE_R - 3, &x, &y);
        sq_line(r, NEEDLE_X << 10, NEEDLE_Y << 10, x, y, 1536, live ? sn_green : sn_grey);
        sq_dot(r, NEEDLE_X << 10, NEEDLE_Y << 10, 3072, live ? sn_green : sn_grey);
    }
    /* the strip: page 2's TARGET (with the scale it follows) and RANGE */
    {
        char *o = buf;
        if (t == SN_KEYSTGT) sn_put(o, "KEYS");
        else if (t == SN_CHROM) sn_put(o, "CHROM");
        else if (sn_pub.target == SN_AUTO && sn_pub.mask && mask != 0xFFF) { o = sn_put(o, "AUTO "); o = sn_put(o, sn_names[root % 12]); *o++ = ' '; sn_put(o, sn_scale_name((int32_t)mask)); }
        else sn_put(o, "AUTO CHROM");
        const int32_t xt = sn_text(r, 8, 126, 1024, "TARGET", 1024, sn_grey, 0) + 6 * 1024;
        sq_text(r, xt, 126 << 10, 1024, buf, 1024, sn_blue);
        static const char *const rg[3] = { "LOW", "MID", "HIGH" };
        const int32_t wv = sn_tw(rg[g], 1024) + 6 * 1024;
        sn_text(r, 312 - (wv >> 10), 126, 1024, "RANGE", 1024, sn_grey, 2);
        sn_text(r, 312, 126, 1024, rg[g], 1024, sn_green, 2);
    }
}
const op1_screen_t SCREEN_snap = { init, update };

#include "sn_input_page.h"
static const op1_screen_t sn_tuner = { sn_input_init, sn_input_update };
const op1_input_engine_t ENGINE_snap = { { voice_on, voice_render, voice_off, { OP1_PRESS_PAGE_STEPS(3), OP1_PRESS_PAGE_STEPS(3), OP1_PRESS_PAGE, OP1_PRESS_PAGE } },
                                         reset, process, 0, &sn_tuner };
