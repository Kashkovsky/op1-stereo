/* Settings page (clock / card + T3), 3.3 (owner 2026-11-13, concept A:
 * run/settings2-2026-11-13 in the full project). The title and page dots on top, a thin rule, then four rows, one per
 * encoder: a square in the encoder's colour, the label in white, the value right-aligned in the encoder's colour.
 * The rows come from kennel/kn_setpage.c: core page 1 is blue COUNT-IN (4 / 8 / 16 beats, tape/countin.c, key
 * 'countin'), green MIDI SEQ (the first op1_switch), white STEFAN (screens/tfscreen.c), red CLICK (TONE / TICK /
 * WOOD, key 'click'; red push: through the master FX, key 'clickfx', drawn as FX after the sound); then one page per
 * plugin with plugin.json "settings", sorted by name; after DEMO, the OPUS PLUGINS list (every bridged file's rows, a
 * smaller font, blue selects, red/orange turns, red push resets; sl_draw below). Turn: on / off right on, left off; a choice or number one step
 * per detent, clamped. Push: on / off flips, CLICK's FX flips, a choice or number goes back to its default.
 * Shift held: the rows dim, the title is blue between arrows and the dots grow (no page names at the bottom);
 * Shift + turn blue moves one page per detent (no wrap). The page shown is kept for the session. The count-in and
 * click values are saved and loaded by the core (screens/settings_store.c), so they apply when this page is not there. This page is a feature (plugins/settings, FEATURE_settings on clock T3). */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os,no-tree-loop-distribute-patterns")   /* not hot; the core image is at its limit (kn_mem.h); no strlen / memcpy (the core has none) */
#endif
#include "../op1_synth.h"
#include "../op1_feature.h"
#include "../kennel/kn_setpage.h"
#define SF_SHARED                                           /* sf_text: kennel/kn_text.c's copy in the firmware (exported) */
#include "stroke_font.h"
#include "../seq/seq_text.h"                                /* sq_text / sq_vbar / sq_line: the OPUS PLUGINS list, on the panel's pixel grid */
#ifdef OP1_HOST
extern uint8_t host_shift;
#define ST_SHIFT host_shift
#else
#define ST_SHIFT (*(volatile uint8_t *)0x01DD7F78)
#endif

extern uint8_t ci_beats;                                    /* core: tape/countin.c */
extern void countin_save(int idx);                          /* core: screens/settings_store.c (loads it at boot) */
extern uint8_t ci_click;                                    /* core: metronome sound 0 TONE, 1 TICK, 2 WOOD */
extern void click_save(int v);
extern uint8_t ci_click_fx;                                 /* core: 1 = the click goes through the master FX */
extern void clickfx_save(int v);
extern volatile uint8_t usb_tracks_live;                    /* core: screens/usbtrack.c, 0 master only, 1 + tracks pre, 2 + tracks post */
extern uint8_t kn_pick_idx;                                 /* core: screens/settings_store.c, PICKER STEP: 0 / 1 / 2 = 1 / 2 / 4 detents a row */
extern void pick_save(int v);
extern void usbout_save(int v);                             /* core: screens/settings_store.c (key 'usbtracks'; loaded at USB start) */

/* ---- core page 1's own rows: COUNT-IN (blue) and CLICK (red) ---- */
static const uint8_t ci_vals[3] = { 4, 8, 16 };
static int32_t ci_get(void) { return ci_beats >= 16 ? 2 : ci_beats >= 8 ? 1 : 0; }
static void ci_set(int32_t v) { if (v >= 0 && v <= 2) { ci_beats = ci_vals[v]; countin_save((int)v); } }
static int32_t ck_get(void) { return ci_click > 2 ? 0 : ci_click; }
static void ck_set(int32_t v) { if (v >= 0 && v <= 2) { ci_click = (uint8_t)v; click_save((int)v); } }
static int32_t cf_get(void) { return ci_click_fx != 0; }
static void cf_set(int32_t v) { ci_click_fx = (uint8_t)(v != 0); clickfx_save(ci_click_fx); }
/* USB AUDIO (blue, slot 4) and TRACKS FROM (green, slot 5) over the one stored word usb_tracks_live / key 'usbtracks'
 * (0 master only, 1 + tracks pre, 2 + tracks post). While OFF the pre / post choice is kept in "usbout.post" (0 / 1). */
static int8_t uo_post = -1;                                 /* the remembered choice, -1 not read yet */
static int uo_choice(void) { if (uo_post < 0) uo_post = op1_setting_get("usbout", "post", 0) != 0; return uo_post; }
static void uo_remember(int post) { if (post != uo_choice()) { uo_post = (int8_t)post; op1_setting_set("usbout", "post", post); } }
static int32_t ut_get(void) { return usb_tracks_live == 1 || usb_tracks_live == 2; }
static void ut_set(int32_t v)                               /* at once */
{
    const int w = v ? 1 + uo_choice() : 0;
    if (w != (ut_get() ? usb_tracks_live : 0)) { usb_tracks_live = (uint8_t)w; usbout_save(w); }
}
static int32_t uf_get(void) { return usb_tracks_live == 2 || (usb_tracks_live != 1 && uo_choice()); }
static void uf_set(int32_t v)
{
    uo_remember(v != 0);
    if (ut_get() && usb_tracks_live != 1 + (v != 0)) { usb_tracks_live = (uint8_t)(1 + (v != 0)); usbout_save(usb_tracks_live); }
}
static int uf_inactive(void) { return !ut_get(); }
static const char *const ut_txt[2] = { "MASTER ONLY", "MASTER+TRACKS" }, *const uf_txt[2] = { "PRE FADER", "POST FADER" };
static const char *const ci_txt[3] = { "4", "8", "16" }, *const ck_txt[3] = { "TONE", "TICK", "WOOD" };
/* PICKER STEP (page 2 white, slot 6): detents a row in R246's engine / FX / LFO / sequencer pickers (dispatcher.c knob_event_hook) */
static int32_t pk_get(void) { return kn_pick_idx > 2 ? 2 : kn_pick_idx; }
static void pk_set(int32_t v) { if (v >= 0 && v <= 2 && v != kn_pick_idx) { kn_pick_idx = (uint8_t)v; pick_save((int)v); } }
static const char *const pk_txt[3] = { "1", "2", "4" };
static const kn_setting_core_t row_pick = { .label = "PICKER STEP", .type = KN_SET_CHOICE, .n = 3, .choices = pk_txt,
                                            .max = 2, .step = 1, .def = 2, .get = pk_get, .set = pk_set };
static const kn_setting_core_t row_countin = { .label = "COUNT-IN", .type = KN_SET_CHOICE, .n = 3, .choices = ci_txt,
                                               .max = 2, .step = 1, .get = ci_get, .set = ci_set };
static const kn_setting_core_t row_click = { .label = "CLICK", .type = KN_SET_CHOICE, .n = 3, .choices = ck_txt,
                                             .max = 2, .step = 1, .get = ck_get, .set = ck_set,
                                             .push_tag = "FX", .push_get = cf_get, .push_set = cf_set };
static const kn_setting_core_t row_usbtracks = { .label = "USB AUDIO", .type = KN_SET_CHOICE, .n = 2, .choices = ut_txt,
                                                 .max = 1, .step = 1, .get = ut_get, .set = ut_set };
static const kn_setting_core_t row_usbfrom = { .label = "TRACKS FROM", .type = KN_SET_CHOICE, .n = 2, .choices = uf_txt,
                                               .max = 1, .step = 1, .get = uf_get, .set = uf_set, .inactive = uf_inactive };
static void st_register(void)
{
    kn_setting_core("core", 0, &row_countin); kn_setting_core("core", 3, &row_click);
    kn_setting_core("core", KN_SET_SLOT_USBOUT, &row_usbtracks);   /* page 2, blue and green (slot 1 is MIDI SEQ's) */
    kn_setting_core("core", KN_SET_SLOT_USBFROM, &row_usbfrom);
    kn_setting_core("core", KN_SET_SLOT_PICK, &row_pick);
}

/* ---- the DEMO page (core: screens/soon.c, the T2 page's text): the last page, drawn by soon.c below the rule ---- */
void kn_demo_draw(void *r, int shift) __attribute__((weak));
void kn_demo_turn(int knob, int st) __attribute__((weak));
void kn_demo_push(int knob) __attribute__((weak));
/* ---- the OPUS PLUGINS list (kn_sl_*: every bridged file's rows): the very last page, when there are rows ---- */
static int n_pages(void) { return kn_sp_pages() + (kn_demo_draw != 0) + (kn_sl_count() > 0); }
static int is_demo(int page) { return kn_demo_draw != 0 && page == kn_sp_pages(); }
static int is_list(int page) { return kn_sl_count() > 0 && page == kn_sp_pages() + (kn_demo_draw != 0); }
#define SL_VIS 6                                            /* rows on screen */
static int sl_sel, sl_top;                                  /* the selected row, the first row shown (kept for the session) */
static void sl_clamp(void)
{
    const int n = kn_sl_count();
    if (sl_sel >= n) sl_sel = n - 1;
    if (sl_sel < 0) sl_sel = 0;
    if (sl_top > sl_sel) sl_top = sl_sel;
    if (sl_top < sl_sel - SL_VIS + 1) sl_top = sl_sel - SL_VIS + 1;
    if (sl_top > n - SL_VIS) sl_top = n - SL_VIS;
    if (sl_top < 0) sl_top = 0;
}
static void sl_turn(int knob, int st)                       /* blue: the row; orange (red): its value */
{
    if (knob == 0) { sl_sel += st > 0 ? 1 : -1; sl_clamp(); }
    else if (knob == 3) { sl_clamp(); kn_sl_turn(sl_sel, st); }
}

/* ---- input ---- */
static int st_page;                                         /* the page shown (kept for the session) */
static int32_t acc[4];
static int clamp_page(void)
{
    int n = n_pages();
    if (st_page >= n) st_page = n - 1;
    if (st_page < 0) st_page = 0;
    return st_page;
}
static void settings_push(int knob)                         /* -1: the page shows */
{
    if (knob < 0) { st_register(); acc[0] = acc[1] = acc[2] = acc[3] = 0; return; }
    if (knob > 3 || ST_SHIFT) return;
    if (is_demo(clamp_page())) { kn_demo_push(knob); return; }
    if (is_list(clamp_page())) { if (knob == 3) { sl_clamp(); kn_sl_reset(sl_sel); } return; }   /* orange: the default */
    kn_sp_push(clamp_page(), knob);
}
void settings_turn(int knob, int delta)
{
    if (knob < 0 || knob > 3) return;
    if ((acc[knob] > 0 && delta < 0) || (acc[knob] < 0 && delta > 0)) acc[knob] = 0;
    acc[knob] += delta;
    int st = acc[knob] / 1024; if (!st) return;
    acc[knob] = 0;
    if (ST_SHIFT) {                                         /* Shift + blue: one page per detent, clamped */
        if (knob) return;
        int p = clamp_page() + (st > 0 ? 1 : -1);
        if (p < 0 || p >= n_pages()) return;
        st_page = p; acc[1] = acc[2] = acc[3] = 0;
        return;
    }
    if (is_demo(clamp_page())) { kn_demo_turn(knob, st); return; }
    if (is_list(clamp_page())) { sl_turn(knob, st); return; }
    kn_sp_turn(clamp_page(), knob, st);
}

/* ---- drawing (320 x 160 units) ---- */
static const uint8_t c_blue[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, c_green[4] = { 0x00, 0xED, 0x95, 0xFF },
                     c_white[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, c_red[4] = { 0xFF, 0x4E, 0x3F, 0xFF },
                     c_grey[4] = { 0x8C, 0x8C, 0x8C, 0xFF }, c_dim[4] = { 0x4A, 0x4A, 0x4A, 0xFF };
static const uint8_t *const st_enc[4] = { c_blue, c_green, c_white, c_red };
#define ST_W  0x600                                         /* text stroke, display px Q10 (1.5 px) */
#define U(v)  OP1_Q10(v)
static int32_t tw(const char *t, int32_t s)                 /* ink width in units (Q10) */
{
    int32_t x = 0, last = 0;
    for (; *t; t++) { last = (*t == '1' || *t == '.') ? 4 * s : 6 * s; x += last; }
    return x ? x - last + 4 * s : 0;
}
static void ln(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    op1_pt a = { x0, y0 }, b = { x1, y1 };
    op1_raster_line(r, &a, &b, w, c);
}
static void tri(void *r, int32_t x, int32_t y, int right, const uint8_t *c)   /* a solid triangle 10 units tall */
{
    for (int32_t k = 0; k <= U(5); k += U(0.5)) ln(r, x + (right ? k : -k), y + k, x + (right ? k : -k), y + U(10) - k, U(1), c);
}
static void dots(void *r, int n, int cur, int big)          /* right-aligned at x 308, y 14 */
{
    int32_t sp = big ? U(10) : U(8), d = big ? U(4) : U(3), x0 = U(308) - sp * (n - 1) - d;
    for (int i = 0; i < n; i++) {
        int32_t x = x0 + i * sp;
        if (i == cur) ln(r, x, U(14), x + d, U(14), d * 5 / 4, big ? c_blue : c_white);
        else ln(r, x + d / 2 - U(1), U(14), x + d / 2 + U(1), U(14), U(2.5), c_grey);
    }
}
/* the list (units): rows 17 apart from y 35, text s 1.5; the plugin's name grey at x 12, the label white after the
 * widest name (12 units on), the value right-aligned at x 304; the selected row on a dark bar, its name and label blue (the blue encoder moves it), its value orange (red encoder);
 * a scroll bar at x 311 when there are more rows than SL_VIS. A label is cut (whole characters, no trailing space)
 * where it would meet the row's widest value (kn_sp_view.vmax), so the cut stays put while the value turns. */
#define SL_S   1536                                         /* text scale (Q10): 1.5 units a grid step, 9 units a character */
#define SL_W   0x600                                        /* text stroke, display px Q10 (made whole: 2 px) */
static const uint8_t c_bar[4] = { 0x26, 0x26, 0x26, 0xFF };
static int32_t sl_tw(const char *t, int n)                  /* ink width of n characters at SL_S (Q10 units) */
{
    int32_t x = 0, last = 0;
    for (int i = 0; i < n && t[i]; i++) { last = (t[i] == '1' || t[i] == '.') ? 4 * SL_S : 6 * SL_S; x += last; }
    return x ? x - last + 4 * SL_S : 0;
}
static int sl_len(const char *t) { int n = 0; while (t[n]) n++; return n; }
static void sl_draw(void *r, int shift)
{
    sl_clamp();
    const int n = kn_sl_count();
    int32_t namew = 0;
    for (int i = 0; i < n; i++) {                           /* the name column: the widest name, at most 9 characters */
        kn_sp_view v;
        if (kn_sl_row(i, &v)) { int32_t w = sl_tw(v.owner, 9); if (w > namew) namew = w; }
    }
    const int32_t lx = U(12) + namew + U(12), vr = U(304);
    for (int k = 0; k < SL_VIS && sl_top + k < n; k++) {
        const int i = sl_top + k;
        kn_sp_view v;
        if (!kn_sl_row(i, &v)) continue;
        const int32_t y = U(35 + 17 * k);
        const int sel = i == sl_sel && !shift;
        if (sel) sq_vbar(r, U(8), y - U(4), U(308), y + U(13), c_bar);
        char nm[10]; int j = 0;
        for (; j < 9 && v.owner[j]; j++) nm[j] = v.owner[j];
        nm[j] = 0;
        sq_text(r, U(12), y, SL_S, nm, SL_W, shift ? c_dim : sel ? c_blue : c_grey);   /* the selected row in blue: blue moves it  */
        const int32_t vw = sl_tw(v.value, 24), room = vr - (v.vmax ? (6 * v.vmax - 2) * SL_S : vw) - U(8) - lx;
        char lb[KN_SL_LABEL + 1]; int m = sl_len(v.label);
        if (m > KN_SL_LABEL) m = KN_SL_LABEL;
        while (m > 0 && sl_tw(v.label, m) > room) m--;
        while (m > 0 && v.label[m - 1] == ' ') m--;
        for (j = 0; j < m; j++) lb[j] = v.label[j];
        lb[m] = 0;
        sq_text(r, lx, y, SL_S, lb, SL_W, shift ? c_dim : sel ? c_blue : c_white);
        sq_text(r, vr - vw, y, SL_S, v.value, SL_W, shift ? c_dim : sel ? c_red : c_white);
    }
    if (n > SL_VIS) {                                       /* where the shown rows are */
        const int32_t t = U(31), h = U(17 * SL_VIS), a = t + h * sl_top / n, b = t + h * (sl_top + SL_VIS) / n;
        sq_line(r, U(311), t, U(311), t + h, 0x400, c_dim);
        sq_line(r, U(311), a, U(311), b, 0x400, shift ? c_dim : c_grey);
    }
}
static void st_init(void *scr) { (void)scr; st_register(); }
static void st_update(void *scr, int dt)
{
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
    const int shift = ST_SHIFT != 0, page = clamp_page(), n = n_pages(), demo = is_demo(page);
    const int list = is_list(page);
    const char *title = demo ? "DEMO" : list ? "OPUS PLUGINS" : kn_sp_title(page);
    if (shift) {
        tri(r, U(12), U(9), 0, c_blue);
        sf_text(r, U(18), U(8), U(2), title, ST_W, c_blue);
        tri(r, U(18) + tw(title, U(2)) + U(6), U(9), 1, c_blue);
    } else sf_text(r, U(12), U(8), U(2), title, ST_W, c_white);
    if (n <= 12) dots(r, n, page, shift);
    else {                                                  /* more pages than dots: "5/17" */
        char t[8]; int k = 0, a = page + 1;
        if (a >= 10) t[k++] = (char)('0' + a / 10);
        t[k++] = (char)('0' + a % 10); t[k++] = '/';
        if (n >= 10) t[k++] = (char)('0' + n / 10);
        t[k++] = (char)('0' + n % 10); t[k] = 0;
        sf_text(r, U(308) - tw(t, U(1.5)), U(10), U(1.5), t, ST_W, shift ? c_blue : c_white);
    }
    ln(r, U(12), U(28), U(308), U(28), U(1), c_dim);
    if (demo) { kn_demo_draw(r, shift); return; }
    if (list) { sl_draw(r, shift); return; }
    for (int i = 0; i < 4; i++) {
        kn_sp_view v;
        if (!kn_sp_row(page, i, &v)) continue;
        const int32_t y = U(38 + 24 * i);
        const uint8_t *c = shift ? c_dim : st_enc[i], *cv = shift || v.dim ? c_dim : st_enc[i];
        ln(r, U(13), y + U(6), U(18), y + U(6), U(6), c);
        sf_text(r, U(26), y, U(2), v.label, ST_W, shift ? c_dim : c_white);
        sf_text(r, U(308) - tw(v.value, U(2)), y, U(2), v.value, ST_W, cv);
    }
}
const op1_screen_t SCREEN_settings = { st_init, st_update };

static void st_event(int id, int32_t arg) { (void)arg; if (id == OP1_EV_REGISTER) st_register(); }
/* the feature: clock page T3 */
static const op1_page_t st_page_def = { 3, "usbout.svg", &SCREEN_settings, settings_push, settings_turn };   /* empty svg: drawn in code */
static const char *const st_claims[] = { "page:t3", 0 };
const op1_feature_t FEATURE_settings = { .api = OP1_FEATURE_API, .priority = 1000, .name = "settings", .page = &st_page_def,
                                         .event = st_event, .claims = st_claims };
