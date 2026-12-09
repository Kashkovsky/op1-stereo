/* ludwig_view.c: LUDWIG's engine side of its screen's interface (ludwig_view.h). Kept in its own file, after
 * ludwig.c and the kernels in plugin.json, so the engine's data keeps its layout for the CPU measurements.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_plugin.h"
#define LD_TABLES_EXTERN
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "ludwig_engine.h"
#pragma GCC diagnostic pop
#include "ludwig_view.h"

volatile ludwig_view_t ludwig_view;

static inline void lv_touch(const volatile void *p, uint32_t n)     /* read one word a line first, so the stores hit */
{
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)31, e = (uintptr_t)p + n;
    for (; a < e; a += 32) (void)*(const volatile int32_t *)a;
}
void ld_view_start(int vi, int midi, int vel)
{
    volatile ludwig_view_voice_t *d = &ludwig_view.v[vi];
    lv_touch(d, sizeof *d); lv_touch(&ludwig_view, 16);
    const uint32_t s = ludwig_view.serial + 1;
    ludwig_view.serial = s; ludwig_view.strike_serial = s;
    ludwig_view.strike_midi = (uint8_t)midi; ludwig_view.strike_vel = (uint8_t)vel;
    d->serial = s; d->midi = (uint8_t)midi; d->vel = (uint8_t)vel; d->released = 0; d->active = 1;
}
void ld_view_off(int vi) { ludwig_view.v[vi].released = 1; }
void ld_view_knobs(const int16_t *params)
{
    lv_touch(&ludwig_view, 32);
    for (int j = 0; j < 4; j++) ludwig_view.knobs[j] = params[j];
    for (int j = 0; j < 3; j++) ludwig_view.page2[j] = params[5 + j];
    ludwig_view.pedal = (uint8_t)((params[7] >> 8) & 1);
}
void ludwig_view_sync(void)
{
    int loud = -1; int32_t best = -32768;
    for (int i = 0; i < LUDWIG_VIEW_VOICES; i++) {
        volatile ludwig_view_voice_t *d = &ludwig_view.v[i];
        const ld_slot_t *S = &ld_v[i];
        d->age = S->v.age;
        d->level = (int16_t)(S->live ? S->v.lev : -32768);
        if (!S->live) d->active = 0;
        if (S->live && S->v.lev > best) { best = S->v.lev; loud = i; }
    }
    ludwig_view.loudest = (int8_t)loud;
}
static struct { int16_t X[LD_TLMAX]; int16_t tn[LD_TLMAX + 2]; int16_t amp[LD_KMAX]; ld_voice_t v; } lv_scr __attribute__((aligned(4)));
int ludwig_view_table(int vi, int16_t *out, int n)
{
    if (vi < 0 || vi >= LUDWIG_VIEW_VOICES || !ld_v[vi].live || n <= 0) return 0;
    lv_scr.v = ld_v[vi].v;                                         /* a snapshot: the audio thread moves on */
    ld_voice_t *v = &lv_scr.v;
    if (!v->sk || v->lgTL < 7 || v->lgTL > 8) return 0;
    const ld_tabs_t T = { (const c16 *)(const void *)ld_cs_u, (const c16 *)(const void *)ld_tw_u, ld_e2, ld_lgn, ld_br7 };
    ld_spectrum(v, &T, (c16 *)(void *)lv_scr.X, lv_scr.amp);
    ld_rifft((c16 *)(void *)lv_scr.X, v->lgTL, (c16 *)(void *)lv_scr.tn, T.tw, T.br7);
    const int TL = 1 << v->lgTL, st = TL / n < 1 ? 1 : TL / n;
    for (int i = 0; i < n; i++) out[i] = lv_scr.tn[(i * st) & (TL - 1)];
    return 1;
}
