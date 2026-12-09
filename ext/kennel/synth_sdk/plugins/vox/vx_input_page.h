/* The INPUT page (T2) for kennel's voice input engines (VOX; written so SNAP can include it too): the selected source
 * (MIC / LINE / RADIO / USB), INPUT GAIN (blue, kennel's per-source trim, op1_input_gain_db), a level meter with a clip mark, the detected note, cents and Hz, and the engine's delay.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 *
 * Include it once, in the engine's .c file, after op1_input.h; define before including:
 *   VXIN_DELAY_MS   the engine's added delay in ms, shown at the bottom left (default 0)
 *   VXIN_VOICED     an expression 0..100 for "VOICED nn%" at the bottom right (default: not shown)
 * The engine calls, as Amp does for its tuner (amp.c):
 *   vxin_reset()             in its reset (audio thread)
 *   vxin_capture(in, rate)   in its process, with the raw input block (audio thread; cheap: a peak and, only while
 *                            the page is shown, a copy into one of two capture windows)
 *   vxin_service()           in its service (main loop: the pitch analysis, st_pitch, a few steps per call)
 * and points op1_input_engine_t.tuner at &vxin_screen. Pitch: kennel's integer YIN (sampletools/st_pitch.c, which
 * the engine compiles in privately, as Amp does). The input source is R246's core_input_source (0xFF8010B4), as
 * kennel/kn_input.c reads it. Nothing below y 138. */
#ifndef VX_INPUT_PAGE_H
#define VX_INPUT_PAGE_H
#include "../../sampletools/st_pitch.h"
#include "../../seq/seq_text.h"
#ifndef VXIN_DELAY_MS
#define VXIN_DELAY_MS 0
#endif
#ifdef OP1_HOST
int vxin_host_source;                                       /* tests set the source */
#define VXIN_SOURCE ((uint32_t)vxin_host_source)
#else
#define VXIN_SOURCE (*(volatile uint32_t *)0xFF8010B4)
#endif
#define VXIN_BARRIER() __asm__ volatile("" ::: "memory")

static struct { int16_t x[ST_PITCH_N]; volatile uint32_t state, epoch, rate; } vxin_cap[2];
static volatile uint32_t vxin_epoch, vxin_on, vxin_result_epoch, vxin_result, vxin_hz;
static volatile int32_t vxin_peak;
static uint32_t vxin_pos, vxin_which;
static st_pitch_work vxin_work;
static int vxin_job = -1, vxin_tuning;
static uint32_t vxin_job_epoch;

static void vxin_reset(int on) { vxin_on = (uint32_t)on; vxin_epoch++; vxin_pos = 0; vxin_peak = 0; }
static void vxin_capture(const int16_t *in, uint32_t rate)
{
    int32_t pk = 0;
    for (int i = 0; i < 64; i++) { int32_t a = in[i] < 0 ? -in[i] : in[i]; if (a > pk) pk = a; }
    vxin_peak = pk;
    int want = op1_input_tuner_active();
    if (vxin_tuning != want) { vxin_tuning = want; vxin_epoch++; vxin_pos = 0; }
    if (!vxin_tuning) return;
    unsigned b = vxin_which;
    if (vxin_cap[b].state) { b ^= 1; vxin_which = b; vxin_pos = 0; }
    if (vxin_cap[b].state) return;                          /* both windows with the analysis: skip this block */
    if (!vxin_pos) { vxin_cap[b].epoch = vxin_epoch; vxin_cap[b].rate = rate; }
    for (unsigned i = 0; i < 64; i++) vxin_cap[b].x[vxin_pos + i] = in[i];
    vxin_pos += 64;
    if (vxin_pos == ST_PITCH_N) { VXIN_BARRIER(); vxin_cap[b].state = 1; vxin_which ^= 1; vxin_pos = 0; }
}
static void vxin_service(void)
{
    if (vxin_job < 0)
        for (int b = 0; b < 2; b++) if (vxin_cap[b].state == 1) {
            VXIN_BARRIER();
            if (!vxin_on || vxin_cap[b].epoch != vxin_epoch) { vxin_cap[b].state = 0; continue; }
            vxin_cap[b].state = 2; vxin_job = b; vxin_job_epoch = vxin_cap[b].epoch;
            st_pitch_begin_rate(&vxin_work, vxin_cap[b].x, 0, ST_PITCH_N, vxin_cap[b].rate);
            break;
        }
    if (vxin_job < 0) return;
    if (!st_pitch_step(&vxin_work, 4)) {
        st_pitch_result r; st_pitch_result_get(&vxin_work, &r);
        if (vxin_on && vxin_job_epoch == vxin_epoch) {
            vxin_result = (r.valid ? 0x10000u : 0) | ((uint32_t)(uint8_t)r.cents << 8) | r.note;
            vxin_hz = r.freq_q16; VXIN_BARRIER(); vxin_result_epoch = vxin_job_epoch;
        }
        VXIN_BARRIER(); vxin_cap[vxin_job].state = 0; vxin_job = -1;
    }
}

static const uint8_t vxin_white[4] = {245, 245, 245, 255}, vxin_grey[4] = {150, 150, 172, 255},
    vxin_green[4] = {0, 237, 149, 255}, vxin_red[4] = {255, 58, 93, 255}, vxin_navy[4] = {29, 32, 64, 255},
    vxin_blue[4] = {105, 142, 255, 255};
static int32_t vxin_meter, vxin_clip;                       /* eased meter position (px, Q8), clip-mark hold (frames) */
static int32_t vxin_width(const char *t, int32_t s)          /* stroke text width (sq_text: '1' and '.' are narrow) */
{
    int32_t w = 0;
    for (; *t; t++) w += (*t == '1' || *t == '.' ? 4 : *t == ' ' ? 5 : 6) * s;
    return w ? w - 2 * s : 0;
}
static void vxin_num(char *o, int32_t v)
{
    char b[12]; int n = 0;
    if (v < 0) { *o++ = '-'; v = -v; }
    do b[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *o++ = b[--n];
    *o = 0;
}
/* R246's Ear (input source 4): kennel feeds input engines the tape's pre-fader mix (kennel/kn_input.c), shown as
 * TAPE in the stroke font, right-aligned on the row the other sources use (see snap/sn_input_page.h) */
static void vxin_tape_label(void *r) { sq_text(r, (300 << 10) - vxin_width("TAPE", 1229), 13 << 10, 1229, "TAPE", 1024, vxin_grey); }
static void vxin_init(void *s) { (void)s; vxin_meter = vxin_clip = 0; }
static void vxin_update(void *s, int dt)
{
    op1_screen_draw(s, dt);
    void *r = op1_raster();
    sq_text(r, 18 << 10, 10 << 10, 2048, "INPUT", 1400, vxin_white);
    static const char *const names[4] = {"MIC", "LINE", "RADIO", "USB"};
    uint32_t src = VXIN_SOURCE;
    const char *sn = src < 4 ? names[src] : "--";
    if (src == 4) vxin_tape_label(r);                       /* Ear: the core feeds the tape's mix */
    else sq_text(r, (300 << 10) - vxin_width(sn, 1229), 13 << 10, 1229, sn, 1024, vxin_grey);
    /* INPUT GAIN (blue turns it, kennel/kn_input.c): blue label and the value in dB, centred over the meter */
    {
        char g[12]; const int db = op1_input_gain_db();
        if (db > 0) { g[0] = '+'; vxin_num(g + 1, db); } else vxin_num(g, db);
        char *o = g; while (*o) o++;
        *o++ = ' '; *o++ = 'D'; *o++ = 'B'; *o = 0;
        const int32_t wl = vxin_width("GAIN", 1229) + 10 * 1229, x0 = (160 << 10) - (wl + vxin_width(g, 1229)) / 2;
        sq_text(r, x0, 13 << 10, 1229, "GAIN", 1024, vxin_blue);
        sq_text(r, x0 + wl, 13 << 10, 1229, g, 1024, vxin_white);
    }
    /* meter: -48 .. 0 dBFS over x 18 .. 250 (the clip mark), log2 of the peak in Q8, 6.02 dB a step */
    int32_t pk = vxin_peak, e = 0;
    while ((pk >> e) > 1) e++;
    int32_t frac = e ? ((pk << 8 >> e) - 256) : 0;          /* rough log2 mantissa, Q8 */
    int32_t db8 = pk > 0 ? (e * 256 + frac - 15 * 256) * 6 : -48 * 256 * 6;   /* 6 x log2(peak / 32768), Q8 dB */
    int32_t x = 18 * 256 + (db8 + 48 * 256) * 232 / 48;
    if (x < 18 * 256) x = 18 * 256;
    if (x > 250 * 256) x = 250 * 256;
    vxin_meter = x > vxin_meter ? x : vxin_meter - ((vxin_meter - x) >> 3);
    if (pk >= 32000) vxin_clip = 60;
    else if (vxin_clip) vxin_clip--;
    sq_line(r, 18 << 10, 40 << 10, 302 << 10, 40 << 10, 8 << 10, vxin_navy);
    if (vxin_meter > 18 * 256) sq_line(r, 18 << 10, 40 << 10, vxin_meter << 2, 40 << 10, 8 << 10, vxin_green);
    if (vxin_clip) sq_line(r, 250 << 10, 40 << 10, 302 << 10, 40 << 10, 8 << 10, vxin_red);
    sq_line(r, 250 << 10, 34 << 10, 250 << 10, 46 << 10, 2 << 10, vxin_red);
    sq_text(r, 18 << 10, 52 << 10, 1024, "LEVEL", 1024, vxin_grey);
    sq_text(r, (250 << 10) - vxin_width("CLIP", 1024) / 2, 52 << 10, 1024, "CLIP", 1024, vxin_red);
    /* the detected note */
    uint32_t d = vxin_result;
    int valid = vxin_on && vxin_result_epoch == vxin_epoch && (d & 0x10000);
    char name[8], line[32];
    if (valid) {
        st_pitch_name((int)(d & 255), name);
        if (name[0] >= 'a' && name[0] <= 'g') name[0] = (char)(name[0] - 'a' + 'A');
        sq_text(r, (160 << 10) - vxin_width(name, 4096) / 2, 70 << 10, 4096, name, 1600, vxin_green);
        int c = (int8_t)(d >> 8);
        char *o = line;
        *o++ = c < 0 ? '-' : '+'; vxin_num(o, c < 0 ? -c : c);
        while (*o) o++;
        const char *t = " CENTS  ";
        while (*t) *o++ = *t++;
        vxin_num(o, (int32_t)((vxin_hz + 32768) >> 16));
        while (*o) o++;
        *o++ = ' '; *o++ = 'H'; *o++ = 'Z'; *o = 0;
        sq_text(r, (160 << 10) - vxin_width(line, 1229) / 2, 106 << 10, 1229, line, 1024, vxin_white);
    } else {
        sq_text(r, (160 << 10) - vxin_width("--", 4096) / 2, 70 << 10, 4096, "--", 1600, vxin_grey);
        sq_text(r, (160 << 10) - vxin_width("NO PITCH", 1229) / 2, 106 << 10, 1229, "NO PITCH", 1024, vxin_grey);
    }
    char *o = line;
    const char *t = "DELAY ";
    while (*t) *o++ = *t++;
    vxin_num(o, VXIN_DELAY_MS);
    while (*o) o++;
    *o++ = ' '; *o++ = 'M'; *o++ = 'S'; *o = 0;
    sq_text(r, 18 << 10, 128 << 10, 1024, line, 1024, vxin_grey);
#ifdef VXIN_VOICED
    o = line; t = "VOICED ";
    while (*t) *o++ = *t++;
    vxin_num(o, (VXIN_VOICED));
    while (*o) o++;
    *o++ = '%'; *o = 0;
    sq_text(r, (302 << 10) - vxin_width(line, 1024), 128 << 10, 1024, line, 1024, vxin_grey);
#endif
}
static const op1_screen_t vxin_screen = {vxin_init, vxin_update};
#endif
