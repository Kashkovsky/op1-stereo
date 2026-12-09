/* ludwig_host.h: the host stubs LUDWIG's host programs share (ludwig_test.c, ludwig_render.c): R246's per-voice words
 * and the voice loop's order (finished asked before render, as R246's envelope runs first).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ENGINE_HOST_TEST
#define ENGINE_HOST_TEST
#endif
#include "ludwig.c"
#include "ludwig_view.c"
#include "harness/r246_rate.h"
#include <string.h>

int16_t host_sine[8192]; int32_t host_pitch_inc[128]; uint8_t host_voice_mem[6 * 0x24]; int16_t host_voice_vel[6];
int16_t host_voice_env[128];
int16_t host_knobs[8][8]; int host_slot; const uint8_t *host_sample_buffer[8];
int16_t host_fx_knobs[3][8]; int16_t host_fx_meter[3]; void *host_fx_scratch[3];
volatile uint8_t op1_fx_page[3][4]; volatile uint8_t op1_eng_page[4]; uint8_t host_shift;
void *host_raster(void) { return 0; }
void host_raster_line(void *r, const void *a, const void *b, int32_t w, const uint8_t *c) { (void)r; (void)a; (void)b; (void)w; (void)c; }
void host_screen_draw(void *s, int dt) { (void)s; (void)dt; }
void *host_find_node(void *scr, const char *id) { (void)scr; (void)id; return 0; }
void host_node_set_transform(void *n, const int32_t *m) { (void)n; (void)m; }
void host_node_set_visible(void *n, int on) { (void)n; (void)on; }
/* the engine entry points at the T2 guide page (ludwig_screen.c, not linked here) */
const op1_screen_t SCREEN_ludwig_t2 = { 0, 0 };
void *read_fx_param_safe(int slot, int pos) { (void)slot; (void)pos; return 0; }

/* a tiny R246: six voices with a pitch each; on[v] while allocated (until finished) */
typedef struct { int on; double hz; } hv_t;
static hv_t hv[6];
static void h_note_on(int v, double midi, int vel, const int16_t *k)
{
    hv[v].on = 1; hv[v].hz = r246_midi_hz(midi); host_voice_vel[v] = (int16_t)(vel << 8);
    ENGINE_ludwig.voice.note_on(OP1_VOICE(v), k);
}
static void h_note_off(int v) { ENGINE_ludwig.voice.note_off(OP1_VOICE(v)); }
/* one block: every allocated voice (finished first), summed into mix (int32, 128 samples at 88.2 kHz) */
static void h_block(const int16_t *k, int32_t *mix, int16_t vout[6][128])
{
    for (int i = 0; i < 128; i++) mix[i] = 0;
    for (int v = 0; v < 6; v++) {
        if (!hv[v].on) continue;
        if (ENGINE_ludwig.finished(OP1_VOICE(v))) { hv[v].on = 0; continue; }
        int16_t out[128];
        r246_set_pitch(hv[v].hz);
        ENGINE_ludwig.voice.render(OP1_VOICE(v), out, k);
        for (int i = 0; i < 128; i++) mix[i] += out[i];
        if (vout) for (int i = 0; i < 128; i++) vout[v][i] = out[i];
    }
}
