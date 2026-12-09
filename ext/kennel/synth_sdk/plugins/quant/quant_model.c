/* QUANT model (quant_model.h): recording passes, placing notes on the grid, the loop player, the saved numbers.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "quant_model.h"

static const uint8_t grid_ticks[QT_GRIDS] = { 48, 24, 12, 32, 16, 0 };
int qt_grid_ticks(int grid) { return (unsigned)grid < QT_GRIDS ? grid_ticks[grid] : 0; }
int qt_len(const qt_loop *lp) { return QT_BAR << (lp->bars & 3); }
int qt_vel(const qt_loop *lp, int i) { return lp->velfix ? QT_VEL_FIXED : lp->note[i].vel; }

/* the nearest grid point (every second one later by swing % of a step), then strength % of the way there; wraps at
 * the loop's end (a note played just before bar 1 lands on tick 0) */
int qt_place(int raw, int len, int grid, int strength, int swing)
{
    int g = qt_grid_ticks(grid), eff = raw;
    if (g) {
        int q = (raw + g / 2) / g, target = q * g;
        if (q & 1) target += g * swing / 100;
        eff = raw + (target - raw) * strength / 100;
    }
    while (eff >= len) eff -= len;
    while (eff < 0) eff += len;
    return eff;
}
void qt_recompute(qt_loop *lp)
{
    int L = qt_len(lp);
    for (int i = 0; i < lp->n; i++) lp->eff[i] = (uint16_t)qt_place(lp->note[i].start, L, lp->grid, lp->strength, lp->swing);
}

void qt_init(qt_state *s)
{
    uint8_t *p = (uint8_t *)s;
    for (unsigned i = 0; i < sizeof *s; i++) p[i] = 0;
    s->lp.bars = 1; s->lp.grid = QT_GRID_16; s->lp.strength = 100;   /* 2 bars, 1/16, on the grid */
}
int qt_pass_notes(const qt_state *s) { return s->rec != QT_IDLE ? s->base : s->lp.n; }

static void off_slot(qt_state *s, int k)
{
    qt_note_off(s->act[k].id);
    for (int j = k; j + 1 < s->n_act; j++) s->act[j] = s->act[j + 1];
    s->n_act--;
}
void qt_release(qt_state *s) { while (s->n_act) off_slot(s, s->n_act - 1); }

static void start_note(qt_state *s, int mode, int i)
{
    const qt_note *e = &s->lp.note[i];
    for (int k = 0; k < s->n_act; k++) if (s->act[k].pitch == e->pitch) { off_slot(s, k); break; }   /* one voice a pitch */
    if (s->n_act == QT_ACTIVE) off_slot(s, 0);
    int id = qt_note_on(mode, e->pitch, qt_vel(&s->lp, i));
    if (id < 0) return;
    s->act[s->n_act].id = id; s->act[s->n_act].pitch = e->pitch; s->act[s->n_act].left = e->len; s->n_act++;
}

/* ---- recording ---- */
static int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
static void close_open(qt_state *s, int k, uint32_t at)
{
    int L = qt_len(&s->lp);
    s->lp.note[s->open[k].idx].len = (uint16_t)clampi((int)(at - s->open[k].at), 1, L);
    for (int j = k; j + 1 < s->n_open; j++) s->open[j] = s->open[j + 1];
    s->n_open--;
}
static void start_count(qt_state *s, int take)
{
    s->rec = QT_COUNT; s->take = (uint8_t)take; s->count = 0; s->dub = 0;
    s->base = s->lp.n; s->n_open = 0;
    s->pass_at = s->clock + QT_BAR;
    s->clicks = (uint8_t)(qt_click_start() != 0);
}
static void begin_pass(qt_state *s)
{
    if (s->take) {                                    /* a new take replaces the loop: its notes move down */
        int b = s->base, n = s->lp.n;
        for (int i = b; i < n; i++) s->lp.note[i - b] = s->lp.note[i];
        for (int k = 0; k < s->n_open; k++) s->open[k].idx = (uint16_t)(s->open[k].idx - b);
        s->lp.n = (uint16_t)(n - b); s->base = 0; s->lp.passes = 0; s->take = 0;
        s->changed = 1;                               /* the old loop is gone, even if nothing is played */
        qt_recompute(&s->lp);
    }
    s->rec = QT_REC;
    if (!s->playing) { s->playing = 1; s->pos = 0; }
}
static void end_pass(qt_state *s)
{
    if (s->clicks) { qt_click_cancel(); s->clicks = 0; }
    while (s->n_open) close_open(s, s->n_open - 1, s->clock);
    s->rec = QT_IDLE;
    if (s->lp.n == s->base) return;                   /* nothing played: no pass */
    if (s->lp.passes == QT_PASSES) {                  /* the oldest two passes become one */
        for (int k = 0; k + 1 < QT_PASSES; k++) s->lp.pass_end[k] = s->lp.pass_end[k + 1];
        s->lp.passes--;
    }
    s->lp.pass_end[s->lp.passes++] = s->lp.n;
    s->changed = 1;
}
static void take_event(qt_state *s, const qt_event *e)
{
    if (s->rec == QT_IDLE) return;
    int L = qt_len(&s->lp);
    if (!e->on) {
        for (int k = s->n_open - 1; k >= 0; k--) if (s->open[k].pitch == e->pitch) { close_open(s, k, e->at); return; }
        return;
    }
    int p = (int)(e->at - s->pass_at);
    if (p < -QT_PRE || p >= L) return;
    if (s->lp.n >= QT_MAX) { s->full = 1; return; }
    if (s->n_open == QT_OPEN) close_open(s, 0, e->at);
    int i = s->lp.n;
    qt_note *n = &s->lp.note[i];
    n->start = (uint16_t)(p < 0 ? p + L : p); n->len = 1; n->pitch = e->pitch;
    n->vel = (uint8_t)clampi(e->vel, 1, 127); n->pad = 0;
    s->lp.eff[i] = (uint16_t)qt_place(n->start, L, s->lp.grid, s->lp.strength, s->lp.swing);
    s->lp.n = (uint16_t)(i + 1);
    s->open[s->n_open].pitch = e->pitch; s->open[s->n_open].idx = (uint16_t)i; s->open[s->n_open].at = e->at; s->n_open++;
}
void qt_capture(qt_state *s, int on, int pitch, int vel)
{
    if (s->rw - s->rr >= QT_RING) return;
    qt_event *e = &s->ring[s->rw % QT_RING];
    e->on = (uint8_t)(on != 0); e->vel = (uint8_t)clampi(vel, 0, 127); e->pitch = (int16_t)pitch; e->at = s->clock;
    s->rw++;
}

/* ---- the tick ---- */
void qt_tick(qt_state *s, int mode)
{
    while (s->rr != s->rw) { take_event(s, &s->ring[s->rr % QT_RING]); s->rr++; }
    int L = qt_len(&s->lp);
    if (s->pos >= L) s->pos = 0;
    if (s->rec == QT_COUNT && s->count >= QT_BAR) begin_pass(s);
    if (s->rec == QT_IDLE && s->dub && s->playing && s->pos == L - QT_BAR) start_count(s, 0);
    if (s->rec == QT_REC && s->playing && s->pos == 0 && s->clock != s->pass_at) end_pass(s);
    /* the click through the pass (2026-11-24, a user: with the tape stopped the count-in clicked, then the pass was
     * silent): the count-in provider again for each bar, started on its first tick and cancelled after its 4th click as
     * the count's is, so it never presses PLAY. It starts only with the tape stopped (tape/countin.c ci_start_ext);
     * with the tape running the stock metronome clicks as before. The pass starts at loop tick 0, so pos is its tick. */
    if (s->rec == QT_REC && s->playing) {
        int b = s->pos % QT_BAR;
        if (b == 0 && !s->clicks) s->clicks = (uint8_t)(qt_click_start() != 0);
        else if (b == QT_CLICK_END && s->clicks) { qt_click_cancel(); s->clicks = 0; }
    }
    if (s->playing) {
        for (int k = s->n_act - 1; k >= 0; k--) if (!s->act[k].left || !--s->act[k].left) off_slot(s, k);
        int lim = qt_pass_notes(s);
        for (int i = 0; i < lim; i++)
            if (s->lp.eff[i] == s->pos && s->lp.note[i].start < L) start_note(s, mode, i);
        if (++s->pos >= L) s->pos = 0;
    }
    if (s->rec == QT_COUNT) {
        s->count++;
        if (s->count == QT_CLICK_END && s->clicks) { qt_click_cancel(); s->clicks = 0; }
    }
    s->clock++;
}

/* ---- controls ---- */
void qt_cancel(qt_state *s)
{
    if (s->clicks) { qt_click_cancel(); s->clicks = 0; }
    if (s->rec != QT_IDLE) s->lp.n = s->base;
    s->rec = QT_IDLE; s->take = 0; s->dub = 0; s->n_open = 0;
}
void qt_play(qt_state *s, int on)
{
    if (on) { qt_restart(s); return; }
    if (s->rec == QT_REC) end_pass(s);                /* stopped while recording: the pass so far is kept */
    qt_cancel(s);
    s->playing = 0;
    qt_release(s);
}
void qt_restart(qt_state *s)
{
    if (s->rec == QT_REC) end_pass(s);
    qt_cancel(s);
    qt_release(s);
    s->playing = 1; s->pos = 0;
}
void qt_take(qt_state *s)
{
    qt_play(s, 0);
    start_count(s, 1);
}
void qt_overdub(qt_state *s)
{
    if (s->rec != QT_IDLE || s->dub) return;
    if (!s->lp.n) { qt_take(s); return; }
    if (s->playing) s->dub = 1;                       /* counts in over the loop's last bar */
    else start_count(s, 0);                           /* from stop: count, then the loop plays with the pass */
}
int qt_undo(qt_state *s)
{
    if (s->rec != QT_IDLE || s->dub) { qt_cancel(s); return 1; }
    if (!s->lp.passes) return 0;
    s->lp.passes--;
    s->lp.n = s->lp.passes ? s->lp.pass_end[s->lp.passes - 1] : 0;
    s->changed = 1;
    return 1;
}
void qt_clear(qt_state *s)
{
    qt_cancel(s);
    s->playing = 0;
    qt_release(s);
    s->lp.n = 0; s->lp.passes = 0; s->changed = 1;
}
void qt_set_bars(qt_state *s, int bars)
{
    if (s->rec != QT_IDLE || s->dub) return;
    s->lp.bars = (uint8_t)clampi(bars, 0, 3);
    qt_recompute(&s->lp);
    if (s->pos >= qt_len(&s->lp)) s->pos = 0;
    s->changed = 1;
}

/* ---- saved numbers: version, bars, grid, strength, swing, velfix, n, passes, pass_end x 16,
 * then per note start, len, pitch + 128, vel (all 0..9999 for sq_join) ---- */
int qt_serialize(const qt_loop *lp, int *v, int cap)
{
    int c = 0, n = lp->n;
    if (cap < 8 + QT_PASSES) return 0;
    if (n > (cap - 8 - QT_PASSES) / 4) n = (cap - 8 - QT_PASSES) / 4;
    v[c++] = 1; v[c++] = lp->bars; v[c++] = lp->grid; v[c++] = lp->strength; v[c++] = lp->swing; v[c++] = lp->velfix;
    v[c++] = n; v[c++] = lp->passes;
    for (int k = 0; k < QT_PASSES; k++) v[c++] = lp->pass_end[k] > n ? n : lp->pass_end[k];
    for (int i = 0; i < n; i++) {
        const qt_note *e = &lp->note[i];
        v[c++] = e->start; v[c++] = e->len; v[c++] = e->pitch + 128; v[c++] = e->vel;
    }
    return c;
}
int qt_parse(qt_loop *lp, const int *v, int n)
{
    lp->n = 0; lp->passes = 0;
    if (n < 8 + QT_PASSES || v[0] != 1) return 0;
    int notes = v[6];
    if (notes < 0 || notes > QT_MAX || n != 8 + QT_PASSES + 4 * notes || v[7] > QT_PASSES) return 0;
    lp->bars = (uint8_t)clampi(v[1], 0, 3); lp->grid = (uint8_t)clampi(v[2], 0, QT_GRIDS - 1);
    lp->strength = (uint8_t)clampi(v[3], 0, 100); lp->swing = (uint8_t)clampi(v[4], 0, 75); lp->velfix = (uint8_t)(v[5] != 0);
    int prev = 0;
    for (int k = 0; k < QT_PASSES; k++) {
        int e = clampi(v[8 + k], 0, notes);
        if (k < v[7]) { if (e < prev) return 0; prev = e; }
        lp->pass_end[k] = (uint16_t)e;
    }
    const int *w = v + 8 + QT_PASSES;
    for (int i = 0; i < notes; i++, w += 4) {
        if (w[0] >= QT_BAR * 8 || w[1] < 1 || w[1] > QT_BAR * 8 || w[2] < 128 - 64 || w[2] > 128 + 191 || w[3] < 1 || w[3] > 127) return 0;
        qt_note *e = &lp->note[i];
        e->start = (uint16_t)w[0]; e->len = (uint16_t)w[1]; e->pitch = (int16_t)(w[2] - 128); e->vel = (uint8_t)w[3]; e->pad = 0;
    }
    lp->n = (uint16_t)notes; lp->passes = (uint8_t)v[7];
    if (lp->passes && lp->pass_end[lp->passes - 1] != notes) lp->pass_end[lp->passes - 1] = (uint16_t)notes;
    if (!lp->passes && notes) { lp->passes = 1; lp->pass_end[0] = (uint16_t)notes; }
    qt_recompute(lp);
    return 1;
}
