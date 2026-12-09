/* VOX's block cost on bcore (vox_cost.py, emu --cycles: CYCLES counts packets): the engine as packed (vox.c and
 * vox_pitch.c at pack.py's -O2 / -O3, vox_kernel.S) runs bare metal, as the core runs an input engine on the unit:
 * per 64-frame block, six voices' render (128 samples at 88.2 kHz each, their pitches in OP1_PITCH_INC) and one
 * process() at 44,100 on the input, with decim_out_buf (0xFF801E50) holding the voices' sum. The guest's own work
 * (pitches, the decimation stand-in, the input) is outside the timing. Per band count and WAVE zone (saw, pulse,
 * pulse -> stack, stack -> noise, and WAVE sweeping pulse .. stack at 512 a block: the ramps' second shape and the
 * pulse offset's division), on a voiced and a fricative input, AIR and HOLD on: the slowest block after the
 * first 8 and the average, for the voices and process apart. Prints one "T2 ..." line per case.
 * tier2/exact_guest.c runs input engines' process() alone at 22,050 (VOX passes through there), hence this guest.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
static inline unsigned vx_cyc(void) { unsigned c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c)); return c; }
unsigned vx_prof[8], vx_pt;
#ifdef VX_PROFILE
#define VX_PROF(n) do { unsigned c_ = vx_cyc(); if (n) vx_prof[n] += c_ - vx_pt; vx_pt = c_; } while (0)
#endif
#include "vox.c"
void t2_write(const char *, int);
uint32_t t2_r246_calls[2];
volatile uint8_t op1_eng_page[4];
int op1_input_tuner_active(void) { return 0; }
void *op1_l1_claim_state(int part, void *home, uint32_t sb, uint32_t b, int *fresh) { (void)part; (void)home; (void)sb; (void)b; *fresh = 0; return 0; }
void sq_line(void *r, int32_t a, int32_t b, int32_t c, int32_t d, int32_t w, const uint8_t *k) { (void)r; (void)a; (void)b; (void)c; (void)d; (void)w; (void)k; }
int32_t sq_text(void *r, int32_t x, int32_t y, int32_t s, const char *t, int32_t w, const uint8_t *c) { (void)r; (void)y; (void)s; (void)t; (void)w; (void)c; return x; }
void sq_dot(void *r, int32_t x, int32_t y, int32_t w, const uint8_t *c) { (void)r; (void)x; (void)y; (void)w; (void)c; }
static char txt[200];
static int n;
static void put(const char *p) { while (*p) txt[n++] = *p++; }
static void num(uint32_t v) { char b[11]; int i = 10; b[i] = 0; do b[--i] = (char)('0' + v % 10); while (v /= 10); put(b + i); }
static void kv(const char *k, uint32_t v) { put(" "); put(k); put("="); num(v); }
static inline uint32_t cyc(void) { uint32_t c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c)); return c; }
#define PITCH ((int32_t *)0xFF801950)
#define DECIM ((int16_t *)0xFF801E50)
static const int32_t inc[6] = { 6366016, 8021000, 9536000, 12732032, 16042000, 25464064 };   /* C3 E3 G3 C4 E4 C5 at 88.2 kHz */
static int16_t vout[6][128], in[64], out[64];
static uint32_t rng = 1;
int main(void)
{
    static const int16_t waves[5] = { 0, 12000, 20480, 28000, -1 };   /* -1: WAVE sweeping 8192..24576, 512 a block */
    for (int c = 0; c < VX_COUNTS; c++)
        for (int wz = 0; wz < 5; wz++)
            for (int kind = 0; kind < 2; kind++) {
                int16_t p[8] = { waves[wz] < 0 ? 8192 : waves[wz], 22000, 16384, 32767, OP1_ENGINE_MAGIC, (int16_t)((2 * c + 1) * 32768 / 10), 24576, 0 };
                for (int v = 0; v < 6; v++) { for (int i = 0; i < 128; i++) PITCH[i] = inc[v]; voice_on(OP1_VOICE(v), p); }
                reset(0, 44100);
                uint32_t vmax = 0, pmax = 0, tmax = 0, vsum = 0, psum = 0, nb = 0;
                for (uint32_t r = 0; r < 300; r++) {
                    uint32_t tv = 0, t;
                    if (waves[wz] < 0) { uint32_t q = (r * 512) % 32768; p[0] = (int16_t)(8192 + (q < 16384 ? q : 32767 - q)); }
                    for (int v = 0; v < 6; v++) {
                        for (int i = 0; i < 128; i++) PITCH[i] = inc[v];
                        t = cyc(); voice_render(OP1_VOICE(v), vout[v], p); tv += cyc() - t;
                    }
                    for (int i = 0; i < 64; i++) {
                        int32_t s = 0; for (int v = 0; v < 6; v++) s += vout[v][2 * i];
                        DECIM[i] = (int16_t)(s >> 2);
                        rng = rng * 1664525u + 1013904223u;
                        int32_t x = kind ? (int32_t)rng >> 19 : (int32_t)(((r * 64 + (uint32_t)i) % 294) < 20 ? 9000 : -600) + ((int32_t)rng >> 24);
                        in[i] = (int16_t)x;
                    }
                    t = cyc(); process(in, out, p, 44100); uint32_t tp = cyc() - t;
                    if (r >= 8) {
                        if (tv > vmax) vmax = tv;
                        if (tp > pmax) pmax = tp;
                        if (tv + tp > tmax) tmax = tv + tp;
                        vsum += tv; psum += tp; nb++;
                    }
                }
                n = 0; put("T2");
                kv("bands", vx_count[c]); kv("wave", waves[wz] < 0 ? 99999u : (uint32_t)waves[wz]); kv("fric", (uint32_t)kind);
                kv("voices_max", vmax); kv("process_max", pmax); kv("block_max", tmax);
                kv("voices_avg", vsum / nb); kv("process_avg", psum / nb);
                for (int q = 1; q < 7; q++) { kv("s", vx_prof[q] / nb); vx_prof[q] = 0; }
                put("\n"); t2_write(txt, n);
            }
    return 0;
}
