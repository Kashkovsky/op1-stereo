/* VOX: a vocoder input engine. Sing or speak into the OP-1, play the keys: the voices are the carrier.
 * Original design (OP1-Emulator docs/vocoder-autotune-design-2026-11-04.md); no TE code or artwork.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 *
 * Voices (88.2 kHz, 128 samples, OP1_PITCH_INC steps): the carrier, blue WAVE sweeping saw -> square -> narrowing
 * pulse -> 3-saw stack (+-9 cents) -> noise, polyBLEP saws; the core applies the ADSR, sums the voices and decimates
 * them into decim_out_buf (0xFF801E50, 64 x int16 at 44.1 kHz), then calls process() in place of core_bus_highpass:
 * process reads that buffer as the carrier (checked in the emulator 2026-11-04: OP1-Emulator
 * run/vox-native-2026-11-04/spike) and the input as the modulator (vox_dsp.h) and writes mix_bus.
 * Knobs: blue WAVE, green FORMANT, white RESPONSE, red AIR; page 2 (blue or green pressed): blue BANDS 8/12/16/20/24,
 * green HOLD OFF/HOLD (a push on either shows both); white and red pushes set RESPONSE / AIR back to the default
 * (hk/eng_push.h); word 7 the hidden preset trim. T2: the INPUT page (vx_input_page.h). */
#include "../../op1_input.h"
#define VXIN_DELAY_MS 0
#include "vx_input_page.h"
#include "vox_dsp.h"
#include "../../hk/eng_push.h"               /* pushes: blue/green one page 2, white/red reset */
/* R246's PmSynth keeps its frame pointer in M1 across the call the input hook replaces (amp.c): never write it. */
#ifdef __bfin__
register int32_t vox_keep_m1 __asm__("M1");
#endif
#ifdef OP1_HOST
int16_t vox_host_carrier[64];                           /* host tests: this block's voice sum */
#define VX_CARRIER ((const int16_t *)vox_host_carrier)
#else
#define VX_CARRIER ((const int16_t *)0xFF801E50)       /* decim_out_buf */
#endif

/* ---- process state: in the L1 synth partition when the core gives it (op1_l1_claim_state), else here ---- */
static vx_state vox_home;
static vx_scratch vox_scratch_home;
vx_view_t vox_view;                                     /* what the screen reads: never the L1 state */
volatile uint8_t vox_gate[OP1_VOICES];                  /* note_on .. note_off per voice (HOLD, the held-key dots) */
volatile int32_t vox_inc[OP1_VOICES];                   /* each voice's pitch increment (88.2 kHz steps) */
/* a key counts only while its voice renders: vox_blk[v] is the block a voice last rendered in (process() counts the
 * blocks), so a gate left set (an engine switch with a key down, a lost note_off) holds nothing and draws no dot */
static volatile uint32_t vox_blk[OP1_VOICES], vox_blocks;
static volatile uint32_t vox_active;
static int vox_live(int v, uint32_t slack) { return vox_gate[v] && vox_blocks - vox_blk[v] <= slack; }

static vx_state *vox_claim(vx_scratch **w)
{
#ifndef __bfin__                                        /* host builds: the SDRAM copy (as eva.c) */
    *w = &vox_scratch_home; return &vox_home;
#else
    int fresh;
    uint8_t *p = op1_l1_claim_state(OP1_L1_SYNTH, &vox_home, sizeof vox_home,
                                    OP1_L1_ALIGN(sizeof vox_home) + sizeof(vx_scratch), &fresh);
    if (!p) { *w = &vox_scratch_home; return &vox_home; }
    *w = (vx_scratch *)(p + OP1_L1_ALIGN(sizeof vox_home));
    return (vx_state *)p;
#endif
}
static void reset(int slot, uint32_t rate)
{
    vx_scratch *w;
    vx_state *s = vox_claim(&w);
    vx_reset(s, rate);
    vox_active = slot >= 0;
    for (int v = 0; v < OP1_VOICES; v++) { vox_gate[v] = 0; vox_inc[v] = 0; }
    vox_blocks += 2;                                    /* no voice rendered in this block or the last */
    vxin_reset(slot >= 0);
}
static void process(const int16_t *in, int16_t *out, const int16_t *p, uint32_t rate)
{
    vx_scratch *w;
    vx_state *s = vox_claim(&w);
    if (s->rate != rate) vx_reset(s, rate);
    int keys = 0;
    for (int v = 0; v < OP1_VOICES; v++) keys |= vox_live(v, 0);   /* the voices render before process() */
    vox_blocks++;
    vx_process(s, w, in, VX_CARRIER, out, p, keys, &vox_view);
    vxin_capture(in, rate);
}
static void service(void) { vxin_service(); }

/* ---- the carrier voices ---- */
/* vt: the firmware's word, never written; wp: last block's WAVE word; po: the pulse saw's phase offset now */
typedef struct { uint32_t vt, ph, pa, pb, rng; int32_t wp; uint32_t po, spare; } vox_voice;
typedef char vox_voice_size[sizeof(vox_voice) <= OP1_VOICE_SIZE ? 1 : -1];
#define VX_VOL 9000                                     /* one voice's peak, before velocity and the ADSR */
/* The carrier is rendered at half the voice rate (64 samples at 44.1 kHz, each written twice): the core's half-band
 * decimator removes the images, and the bank keeps nothing above 9 kHz, where polyBLEP at 44.1 kHz is clean. One saw
 * at a time is added into vox_acc (tight loops); at a wrap, polyBLEP corrects this sample and the one before:
 * vx_saw_add (vox_kernel.S; vx_saw_add_c in vox_dsp.h is its reference). */
static int32_t vox_acc[64];
/* a saw whose gain ramps from g0 to g1 (Q15) across the block */
#define vox_saw_add(p, d, ri, g0, g1) vx_saw_add(vox_acc, (p), (d), (ri), (int32_t)((uint32_t)(g0) << 16), ((g1) - (g0)) * 1024)
/* WAVE (blue, the LFO reaches it) as one shape for every zone: the main saw (gain m), a second saw at phase + off
 * (gain o: saw - late saw = square / pulse), the two detuned saws (gain k) and noise (gain z), all continuous in w.
 * 0..1/4 saw -> square, 1/4..1/2 the pulse narrows 50 -> 10 %, 1/2..3/4 the pulse -> a 3-saw stack (+-9 cents),
 * 3/4..1 the stack -> noise. */
typedef struct { int32_t m, o, k, z; uint32_t off; } vox_shape;
static void vox_shape_of(int32_t w, vox_shape *h)
{
    int32_t seg = w >> 13, a = (w & 8191) << 2, b = 32768 - a;
    h->k = h->z = 0; h->off = 0x1999999Au;
    if (seg == 0) {                                     /* saw -> square: subtract a half-cycle-late saw */
        int32_t k = (32768 << 14) / (32768 + a);          /* Q14: keeps the peak about one */
        h->m = k << 1 > 32767 ? 32767 : k << 1; h->o = -((a * k) >> 14); h->off = 0x80000000u;
    } else if (seg == 1) {                              /* square -> 10 % pulse */
        h->m = 16384; h->o = -16384; h->off = 0x80000000u - (uint32_t)a * 52429u;
    } else if (seg == 2) {                              /* 10 % pulse -> 3-saw stack */
        h->k = (a * 10923) >> 15; h->m = (b >> 1) + h->k; h->o = -(b >> 1);
    } else {                                            /* 3-saw stack -> noise (whisper) */
        h->m = h->k = (b * 10923) >> 15; h->o = 0; h->z = a;
    }
}
static void voice_on(void *self, const int16_t *p)
{
    vox_voice *v = self;
    int i = op1_voice_index(self);
    vox_shape h;
    v->wp = p[0] < 0 ? 0 : p[0]; vox_shape_of(v->wp, &h); v->po = h.off;
    v->ph = 0; v->pa = 0x55555555u; v->pb = 0xAAAAAAAAu;
    v->rng = 0x9E3779B9u * (uint32_t)(i + 1);
    if (i >= 0 && i < OP1_VOICES) vox_gate[i] = 1;
}
static void voice_off(void *self)
{
    int i = op1_voice_index(self);
    if (i >= 0 && i < OP1_VOICES) vox_gate[i] = 0;
}
/* Pitch: OP1_PITCH_INC at the block's start (88.2 kHz steps; two per half-rate sample). Every gain ramps from last
 * block's WAVE to this block's, and the pulse saw's offset moves by its increment (at most a quarter of it), so a
 * turn or the LFO on WAVE has no step at the block edges. */
static void voice_render(void *self, int16_t *out, const int16_t *p)
{
    vox_voice *v = self;
    uint32_t inc = (uint32_t)OP1_PITCH_INC[0], d = inc << 1, e = d >> 14, ri = e ? 0xFFFFFFFFu / e : 0;
    int i0 = op1_voice_index(self);
    if (i0 >= 0 && i0 < OP1_VOICES) { vox_inc[i0] = (int32_t)inc; vox_blk[i0] = vox_blocks; }
    int32_t w = p[0] < 0 ? 0 : p[0];
    int32_t vol = (VX_VOL * op1_voice_vel_gain(self)) >> 15;
    uint32_t det = (d >> 15) * 171u;                    /* +-0.52 % = +-9 cents */
    vox_shape h0, h1;
    vox_shape_of(w, &h1);
    if (w != v->wp) vox_shape_of(v->wp, &h0); else h0 = h1;
    v->wp = w;
    for (int i = 0; i < 64; i++) vox_acc[i] = 0;
    if (h0.o || h1.o) {                                 /* the second saw, its offset slewing towards this w's */
        int32_t dof = (int32_t)(h1.off - v->po) >> 6, lim = (int32_t)(d >> 2);
        dof = dof > lim ? lim : dof < -lim ? -lim : dof;
        uint32_t d2 = d + (uint32_t)dof, e2 = d2 >> 14;
        vox_saw_add(v->ph + v->po, d2, dof ? (e2 ? 0xFFFFFFFFu / e2 : 0) : ri, h0.o, h1.o);
        v->po += (uint32_t)dof << 6;
    } else v->po = h1.off;
    if (h0.m || h1.m) v->ph = vox_saw_add(v->ph, d, ri, h0.m, h1.m); else v->ph += d << 6;
    if (h0.k || h1.k) {
        v->pa = vox_saw_add(v->pa, d + det, ri, h0.k, h1.k);
        v->pb = vox_saw_add(v->pb, d - det, ri, h0.k, h1.k);
    } else { v->pa += (d + det) << 6; v->pb += (d - det) << 6; }
    if (h0.z || h1.z) {
        uint32_t rng = v->rng;
        int32_t z = h1.z, dz = h1.z - h0.z;
        if (!dz) for (int i = 0; i < 64; i++) { rng = rng * 1664525u + 1013904223u; vox_acc[i] += (((int32_t)rng >> 16) * z) >> 15; }
        else {
            z = h0.z << 6;
            for (int i = 0; i < 64; i++) { rng = rng * 1664525u + 1013904223u; vox_acc[i] += (((int32_t)rng >> 16) * (z >> 6)) >> 15; z += dz; }
        }
        v->rng = rng;
    }
    for (int i = 0; i < 64; i++) {
        int32_t y = (vox_acc[i] * vol) >> 15;
        y = y > 32767 ? 32767 : y < -32768 ? -32768 : y;
        out[2 * i] = out[2 * i + 1] = (int16_t)y;
    }
}

/* ---- the screen (vox_page1.svg / vox_page2.svg in the full project docs/design/vocoder/mockups) ---- */
static const uint8_t c_blue[4] = {105, 142, 255, 255}, c_green[4] = {0, 237, 149, 255}, c_white[4] = {245, 245, 245, 255},
    c_red[4] = {255, 58, 93, 255}, c_bar[4] = {222, 215, 255, 255}, c_grey[4] = {150, 150, 172, 255};
static int32_t disp[VX_MAXB];                           /* eased bar heights, Q8 px */
static uint32_t frame;
static void *base_node;
static void init(void *s) { base_node = op1_find_node(s, "base"); for (int k = 0; k < VX_MAXB; k++) disp[k] = 0; frame = 0; }
static int32_t width(const char *t, int32_t sc) { return vxin_width(t, sc); }
static void centred(void *r, int x, int y, int32_t sc, const char *t, const uint8_t *c)
{
    sq_text(r, (x << 10) - width(t, sc) / 2, y << 10, sc, t, 1024, c);
}
static void line(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    sq_line(r, x0, y0, x1, y1, w, c);
}
/* the WAVE icon: one cycle of the carrier shape at x 8..32, y 46..74 (vox_page1.svg's saw) */
static int32_t shape(int32_t w, int32_t t)              /* t 0..32767 -> -32768..32767 */
{
    int32_t seg = w >> 13, a = (w & 8191) << 2, saw = 2 * t - 32768;
    int32_t sq = t < 16384 ? 32767 : -32768;
    if (seg == 0) return saw + (((sq - saw) * a) >> 15);
    if (seg == 1) { int32_t pw = 16384 - ((a * 13107) >> 15); return t < pw ? 32767 : -32768; }
    int32_t st = (2 * ((t * 3) & 32767) - 32768 + saw) >> 1;   /* a busier stacked saw */
    if (seg == 2) { int32_t pu = t < 3277 ? 32767 : -32768; return pu + (((st - pu) * a) >> 15); }
    uint32_t h = (uint32_t)t * 2654435761u;
    int32_t nz = (int32_t)(h >> 16) - 32768;
    return st + (((nz - st) * a) >> 15);
}
static void wave_icon(void *r, int32_t w)
{
    int32_t px = 0, py = 0;
    for (int i = 0; i <= 24; i++) {
        int32_t t = (i % 12) * 32767 / 12, y = shape(w, i == 24 ? 32767 : t);   /* two cycles */
        int32_t x = (8 << 10) + i * 1024, yy = (60 << 10) - ((y * 14) >> 5);
        if (i) line(r, px, py, x, yy, 2560, c_blue);
        px = x; py = yy;
    }
}
/* nearest MIDI note of a pitch increment */
static int note_of(int32_t inc)
{
    int lo = 0, hi = 127;
    while (lo < hi) { int m = (lo + hi) >> 1; if (vx_note_inc[m] < inc) lo = m + 1; else hi = m; }
    if (lo && inc - vx_note_inc[lo - 1] < vx_note_inc[lo] - inc) lo--;
    return lo;
}
static const char *const pcs[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
/* "C MIN7" from the held notes: the root that names the set, else the lowest note's name */
static void chord_name(const int *notes, int n, char *out)
{
    static const struct { uint16_t mask; const char *q; } q[] = {
        {0x091, "MAJ"}, {0x089, "MIN"}, {0x491, "7"}, {0x891, "MAJ7"}, {0x489, "MIN7"}, {0x0A1, "SUS4"}, {0x085, "SUS2"},
        {0x049, "DIM"}, {0x111, "AUG"}, {0x081, "5"}, {0x449, "M7B5"}, {0x249, "DIM7"}, {0x291, "6"}, {0x289, "MIN6"}};
    out[0] = 0;
    if (!n) return;
    unsigned set = 0; int low = notes[0];
    for (int i = 0; i < n; i++) { set |= 1u << (notes[i] % 12); if (notes[i] < low) low = notes[i]; }
    int r = -1; const char *name = 0;
    for (int k = 0; k < 12 && !name; k++) {
        int root = (low + k) % 12;
        if (!(set >> root & 1)) continue;
        unsigned rel = ((set >> root) | (set << (12 - root))) & 0xFFF;
        for (unsigned j = 0; j < sizeof q / sizeof q[0]; j++) if (rel == q[j].mask) { r = root; name = q[j].q; break; }
    }
    char *o = out;
    if (!name || n < 2) {                               /* one key or no chord: its note name (TE octaves) */
        char nm[8]; st_pitch_name(low, nm);
        for (char *c = nm; *c; c++) *o++ = (char)(*c >= 'a' && *c <= 'g' ? *c - 'a' + 'A' : *c);
        *o = 0; return;
    }
    for (const char *c = pcs[r]; *c; c++) *o++ = *c;
    *o++ = ' ';
    for (const char *c = name; *c; c++) *o++ = *c;
    *o = 0;
}
static eng_push_t vox_push;
static const int16_t vox_defaults[4] = {0, 16384, 16384, 8192};   /* plugin.json defaults */
static void update(void *s, int dt)
{
    eng_push(&vox_push, OP1_SCREEN_SLOT, vox_defaults);
    int16_t k4[4]; op1_synth_knobs_live(OP1_SCREEN_SLOT, k4);
    const int16_t *words = op1_synth_knobs(OP1_SCREEN_SLOT);
    int page2 = op1_eng_page[0] || op1_eng_page[1];
    if (base_node) op1_node_set_visible(base_node, !page2);
    op1_screen_draw(s, dt);
    void *r = op1_raster();
    frame++;
    int n = vox_view.n ? vox_view.n : vx_count[vx_bands_step(words[5])];
    if (n > VX_MAXB) n = VX_MAXB;
    for (int k = 0; k < n; k++) {
        int32_t t = vox_active ? vox_view.bar[k] << 8 : 0;
        disp[k] += (t - disp[k]) >> (t > disp[k] ? 1 : 3);
    }
    if (page2) {
        centred(r, 40, 8, 1024, "BANDS", c_blue);
        centred(r, 120, 8, 1024, "HOLD", c_green);
        int bi = vx_bands_step(words[5]), hold = vx_hold_step(words[6]);
        static const char *const counts[5] = {"8", "12", "16", "20", "24"};
        for (int i = 0; i < 5; i++) centred(r, 30 + 22 * i, 110, 1229, counts[i], i == bi ? c_blue : c_grey);
        line(r, (20 + 22 * bi) << 10, 124 << 10, (40 + 22 * bi) << 10, 124 << 10, 2048, c_blue);
        int nb = vx_count[bi];
        for (int k = 0; k < nb; k++) {                  /* the bank, x 14..147, live levels on a resting curve */
            int32_t x = (14 << 10) + k * (133 << 10) / (nb - 1), rest = 12 + 120 * k * (nb - 1 - k) / ((nb - 1) * (nb - 1));
            int32_t h = rest + (k < n ? (disp[k] >> 8) * 30 / 255 : 0);
            if (h > 50) h = 50;
            line(r, x, 100 << 10, x, (100 - h) << 10, nb > 16 ? 3072 : 4096, c_blue);
        }
        centred(r, 236, 50, 1638, "OFF", hold ? c_grey : c_green);
        centred(r, 236, 72, 1638, "HOLD", hold ? c_green : c_grey);
        line(r, 206 << 10, (hold ? 85 : 63) << 10, 266 << 10, (hold ? 85 : 63) << 10, 2048, c_green);
        if (hold && vox_view.frozen && (frame >> 4 & 1)) centred(r, 236, 92, 1024, "HELD", c_green);
        centred(r, 236, 128, 1024, "LAST VOWEL HOLDS", c_grey);
        return;
    }
    /* labels with each knob's value under them */
    static const char *const labels[4] = {"WAVE", "FORMANT", "RESPONSE", "AIR"};
    static const uint8_t *const cols[4] = {c_blue, c_green, c_white, c_red};
    static const char *const waves[5] = {"SAW", "SQR", "PULSE", "STACK", "NOISE"};
    for (int i = 0; i < 4; i++) {
        int32_t v = k4[i] < 0 ? 0 : k4[i];
        char t[12], *o = t;
        if (i == 0) { int w = (v + 4096) >> 13; const char *c = waves[w > 4 ? 4 : w]; while (*c) *o++ = *c++; *o = 0; }
        else if (i == 1) {                              /* semitones, as vx_process: Q8, +-12 */
            int32_t q = ((v - 16384) * 3) >> 4, st = (q + (q < 0 ? -128 : 128)) / 256;
            if (st) *o++ = st < 0 ? '-' : '+';
            vxin_num(o, st < 0 ? -st : st); while (*o) o++;
            *o++ = ' '; *o++ = 'S'; *o++ = 'T'; *o = 0;
        } else { vxin_num(o, v * 100 / 32767); while (*o) o++; *o++ = '%'; *o = 0; }
        centred(r, 40 + 80 * i, 6, 1024, labels[i], cols[i]);
        centred(r, 40 + 80 * i, 16, 1024, t, cols[i]);
    }
    wave_icon(r, k4[0] < 0 ? 0 : k4[0]);
    /* bars, x 52..262, up from y 112 (the baseline is y 116); white caps above, closer and thinner as RESPONSE
     * gets faster */
    int32_t resp = k4[2] < 0 ? 0 : k4[2], gap = 9 - ((resp * 7) >> 15), bw = n > 16 ? (n > 20 ? 4 : 5) : 7;
    int32_t xs[VX_MAXB], tops[VX_MAXB];
    for (int k = 0; k < n; k++) {
        int32_t x = (52 << 10) + k * (210 << 10) / (n - 1), h = 4 + (disp[k] >> 8) * 58 / 255;
        if (h > 62) h = 62;
        xs[k] = x; tops[k] = (112 - h) << 10;
        line(r, x, 112 << 10, x, tops[k], bw << 10, c_bar);
        line(r, x - (bw << 9) - 512, tops[k] - (gap << 10), x + (bw << 9) + 512, tops[k] - (gap << 10), resp > 16384 ? 1024 : 1536, c_white);
    }
    /* the voice's own band envelopes (before FORMANT), 8 px over the caps: dashed and dim as sung, solid where
     * FORMANT moves them (shifted sideways by its band shift, so the bars sit under the solid line); an arrow
     * between the two at the loudest band shows which way */
    int32_t st = (k4[1] < 0 ? 0 : k4[1]) - 16384, spacing = (210 << 10) / (n - 1);
    int32_t dq8 = (((st * 3) >> 4) * vx_semis[vx_bands_step(words[5])]) >> 8;   /* bands, Q8 */
    int32_t sx = (dq8 * spacing) >> 8, ys[VX_MAXB], kmax = 0;
    for (int k = 0; k < n; k++) {
        int32_t m = vox_active ? vox_view.menv[k] : 0, y = (104 - gap - m * 58 / 255) << 10;
        ys[k] = y < (28 << 10) ? 28 << 10 : y;
        if (ys[k] < ys[kmax]) kmax = k;
    }
    static const uint8_t c_dim[4] = {0, 120, 76, 255};
    for (int k = 1; k < n; k++) {                       /* as sung: dashes, two of each segment's four quarters */
        int32_t dx = (xs[k] - xs[k - 1]) >> 2, dy = (ys[k] - ys[k - 1]) >> 2;
        for (int q = 0; q < 4; q += 2)
            line(r, xs[k - 1] + q * dx, ys[k - 1] + q * dy, xs[k - 1] + (q + 1) * dx, ys[k - 1] + (q + 1) * dy, 1536, c_dim);
    }
    int32_t px = 0, py = 0, have = 0;
    for (int k = 0; k < n; k++) {
        int32_t x = xs[k] + sx;
        if (x < (44 << 10) || x > (280 << 10)) { have = 0; continue; }
        if (have) line(r, px, py, x, ys[k], 2048, c_green);
        px = x; py = ys[k]; have = 1;
    }
    if (sx > 3072 || sx < -3072) {
        int32_t ay = ys[kmax] - (6 << 10), x0 = xs[kmax], x1 = xs[kmax] + sx, dir = sx > 0 ? -1 : 1;
        if (ay < (27 << 10)) ay = 27 << 10;
        x1 = x1 < (44 << 10) ? 44 << 10 : x1 > (280 << 10) ? 280 << 10 : x1;
        line(r, x0, ay, x1, ay, 1536, c_green);
        line(r, x1, ay, x1 + dir * (3 << 10), ay - (3 << 10), 1536, c_green);
        line(r, x1, ay, x1 + dir * (3 << 10), ay + (3 << 10), 1536, c_green);
    }
    /* AIR: red sparks over the top bands, more with AIR, brighter on "s" sounds */
    int32_t air = k4[3] < 0 ? 0 : k4[3], sparks = (air * 9) >> 15, uv = vox_view.unvoiced;
    uint32_t h = frame * 2654435761u;
    for (int i = 0; i < sparks; i++) {
        h = h * 1664525u + 1013904223u;
        int32_t x = 228 + (int32_t)(h >> 27) * 50 / 32, y = 28 + (int32_t)((h >> 22) & 31) * 18 / 32;
        if (uv > 64 || (h & 0x100)) sq_dot(r, x << 10, y << 10, uv > 64 ? 3072 : 2048, c_red);
    }
    if (air && uv > 96)
        for (int i = 0; i < 10; i++) line(r, (230 + 4 * i) << 10, (i & 1 ? 48 : 52) << 10, (234 + 4 * i) << 10, (i & 1 ? 52 : 48) << 10, 1536, c_red);
    /* the held keys: blue dots under the baseline (C1 .. C7 over x 44..280) and the chord name, lavender */
    int notes[OP1_VOICES], nn = 0;
    for (int v = 0; v < OP1_VOICES; v++) if (vox_live(v, 2) && vox_inc[v] > 0) notes[nn++] = note_of(vox_inc[v]);
    for (int i = 0; i < nn; i++) {
        int32_t x = 44 + (notes[i] - 24) * 236 / 72;
        x = x < 44 ? 44 : x > 280 ? 280 : x;
        sq_dot(r, x << 10, 121 << 10, 5120, c_blue);
    }
    char name[16]; chord_name(notes, nn, name);
    if (name[0]) sq_text(r, 8 << 10, 127 << 10, 1400, name, 1200, c_bar);
    /* the strip: page 2's BANDS and HOLD, right-aligned (ink to y 134.4) */
    {
        static const char *const counts[5] = {"8", "12", "16", "20", "24"};
        const char *bn = counts[vx_bands_step(words[5])], *hn = vx_hold_step(words[6]) ? "ON" : "OFF";
        int32_t sp = 6 * 1024, wb = width("BANDS", 1024) + sp + width(bn, 1024), wh = width("HOLD", 1024) + sp + width(hn, 1024);
        int32_t x = (312 << 10) - wh;
        sq_text(r, x, 129 << 10, 1024, "HOLD", 1024, c_grey);
        sq_text(r, x + width("HOLD", 1024) + sp, 129 << 10, 1024, hn, 1024, c_green);
        x -= 3 * sp + wb;
        sq_text(r, x, 129 << 10, 1024, "BANDS", 1024, c_grey);
        sq_text(r, x + width("BANDS", 1024) + sp, 129 << 10, 1024, bn, 1024, c_blue);
    }
}
const op1_screen_t SCREEN_vox = {init, update};
const op1_input_engine_t ENGINE_vox = {{voice_on, voice_render, voice_off,
                                        {OP1_PRESS_PAGE_STEPS(VX_STEP_BANDS), OP1_PRESS_PAGE_STEPS(VX_STEP_HOLD), OP1_PRESS_PAGE, OP1_PRESS_PAGE}},
                                       reset, process, service, &vxin_screen};
