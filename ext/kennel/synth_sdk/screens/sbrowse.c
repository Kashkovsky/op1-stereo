/* The shared sample browser (docs/46, docs/49): the sampler presets (factory + user), white turn scrolls, white press
 * loads, red press / T1 closes. One copy in the core: sampler+ (T1 white press) uses it through the exports
 * sb_open / sb_close / sb_is_open / sb_turn / sb_pick / sb_page (op1_synth.h); synth engines that play the slot's
 * sample ("uses_sample", e.g. granular) open it with a press set to OP1_PRESS_BROWSE (sb_key / sb_knob / sb_draw
 * from dispatcher.c). Loading runs the stock synth type job (a sampler preset: its audio goes into the slot's buffer
 * and synth_<slot>.raw); for an engine, sb_job puts the engine's patch back and saves it.
 * From pcppcp/op1r-src bf808cf (op1r 41: 20a4506, 19a2f7d), GPL-3.0-or-later with the OP-1 firmware permission.
 * Kennel changes Copyright (C) 2026 Hundekraft, same terms (see LICENSE and NOTICE): the presets through
 * op1_sampler_preset_count / op1_sampler_preset (the builder-relocated table, 1024 rows) instead of a fixed table and
 * a 96-row cap; the owner is (kind, slot, engine) and is checked again at every key, turn, draw, pick, job and
 * refresh; one pending load per slot, a stale one is skipped (no stock job, nothing saved); the engine's patch is
 * saved only when the load made a sampler patch; cancel / failure are told by a toast. Drawing stays on the engine's
 * own screen object (no screen table swap), so the shared-screen lifetime rule (kennel/kn_screens.c) is unchanged.
 * With OP1_HOST the R246 state is the struct sb_host (harness/sbrowse_test.c). */
#include "../op1_synth.h"
#include "../op1_feature.h"

extern const op1_engine_t *op1_engines[];
int kn_sample_engine_in(int slot);              /* dispatcher.c: the slot's custom "uses_sample" engine, else 0 */

#define BR_MAX 2048                             /* table entries scanned (1,263 at cap 1,024) */
#define TS 12
#define Q(v) ((v) << 10)

#ifdef OP1_HOST
#include "sbrowse_host.h"
sb_host_t sb_host;
#define H sb_host
typedef sb_host_patch saved_t;
static int slot_cur(void) { return H.slot & 7; }
static int synth_shown(void) { return H.synth; }
static int preset_n(void) { return H.n_presets < BR_MAX ? H.n_presets : BR_MAX; }
static const char *preset_type(int i) { return i >= 0 && i < H.n_presets ? H.type[i] : 0; }
static const char *preset_name(int i) { return i >= 0 && i < H.n_presets ? H.name[i] : 0; }
static void queue_job(int sel, int slot) { if (H.n_queued < 64) { H.queued[H.n_queued][0] = sel; H.queued[H.n_queued++][1] = slot; } }
static void patch_keep(int slot, saved_t *s) { *s = H.patch[slot]; }
static void patch_put(int slot, saved_t *s) { H.patch[slot] = *s; }
static void patch_drop(saved_t *s) { (void)s; }
static int patch_sampler(int slot) { return H.patch[slot].sampler; }
static void ui_refresh(int slot) { (void)slot; H.ui_refreshes++; }
static void save_slot(int slot) { H.row[slot] = H.patch[slot]; H.saves++; }
static void page_refresh(int slot) { (void)slot; H.page_refreshes++; }
#else
#define SLOT_CUR        (*(volatile int *)0xFF8016D4 & 7)
#define SYNTH_MODE      (*(volatile int *)0x01DE4C40 == 0)                /* keyboard on synth */
#define CUR_MODE_ID     (*(volatile int *)0xFF907D58)                     /* ModeSwitcher: active mode, 0 = synth */
#define SYNTH_PATCHES   0x01DDD7E8                                        /* 8 synth patch objects x 0x38, JSON at +4 */
#define QUEUE_TYPE_JOB  ((void (*)(int, int))0x01940FD0)                /* (selection, slot): synth type job */
#define PATCH_JSON_SET  ((void (*)(void *, const void *))0x019FF5F0)    /* patch obj, JSON (as the type job) */
#define UI_SLOT         ((void (*)(int))0x019C2BB8)
#define UI_SIGNAL       ((void (*)(void))0x019C2F04)
#define SAVE_SLOT       ((void (*)(void *))0x01940574)                  /* job: +4 byte drum, +8 slot (DB row) */
#define JV_CGET   ((const void *(*)(const void *, const char *))0x019BEB70)
#define JV_ASSIGN ((void *(*)(void *, const void *))0x019BDDC0)
#define JV_NULL_C ((void *(*)(void *, int))0x019BFA30)
#define JV_DTOR   ((void (*)(void *, int))0x019BDD18)
#define CUR_CTRL   ((uint32_t *(*)(void))0x019E97FC)                    /* ModeSwitcher: current controller (vtable at +4) */
#define LAST_MODE  ((int (*)(void))0x019E9528)
#define SCREEN_REQ ((void (*)(int, int, int))0x019D7C94)                /* (screen id, slot, mode): the GUI's screen queue */
typedef struct { uint32_t v[4]; } saved_t;                              /* a Json::Value */
static const char *jv_str(const void *json, const char *key)
{
    const void *v = json ? JV_CGET(json, key) : 0;
    return v && ((const uint8_t *)v)[8] == 4 ? *(const char *const *)v : 0;
}
static int slot_cur(void) { return SLOT_CUR; }
static int synth_shown(void) { return SYNTH_MODE && CUR_MODE_ID == 0; }
static int preset_n(void) { int n = op1_sampler_preset_count(); return n < BR_MAX ? n : BR_MAX; }
/* the same rows the stock type job loads: its preset table immediates (0x01940030 / 34) are what
 * op1_sampler_preset reads (sp_core.c), so index i here is job selection -i there */
static const char *preset_type(int i) { return jv_str(op1_sampler_preset(i), "type"); }
static const char *preset_name(int i) { return jv_str(op1_sampler_preset(i), "name"); }
static void queue_job(int sel, int slot) { QUEUE_TYPE_JOB(sel, slot); }
static uint8_t *patch_obj(int slot) { return (uint8_t *)SYNTH_PATCHES + slot * 0x38; }
static void patch_keep(int slot, saved_t *s) { JV_NULL_C(s->v, 0); JV_ASSIGN(s->v, patch_obj(slot) + 4); }
static void patch_put(int slot, saved_t *s) { PATCH_JSON_SET(patch_obj(slot), s->v); }
static void patch_drop(saved_t *s) { JV_DTOR(s->v, 2); }
static int str_eq(const char *a, const char *b);
static int patch_sampler(int slot) { return str_eq(jv_str(patch_obj(slot) + 4, "type"), "sampler"); }
static void ui_refresh(int slot) { UI_SLOT(slot); UI_SIGNAL(); }
static void save_slot(int slot)
{
    struct { uint32_t vt; uint8_t drum, pad[3]; int32_t slot; } save = { 0, 0, { 0, 0, 0 }, slot };
    SAVE_SLOT(&save);                                                   /* DB row: the engine's patch */
}
static void page_refresh(int slot)                                      /* as the randomiser (rn_fw.c page_refresh) */
{
    uint32_t *c = CUR_CTRL();
    const uint32_t *vt = (const uint32_t *)c[1];
    int id = ((int (*)(void *))vt[0x44 / 4])((uint8_t *)c + (int16_t)vt[0x40 / 4]);   /* the page's screen id */
    SCREEN_REQ(id, slot, LAST_MODE());
}
#endif

static const uint8_t c_blue[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, c_green[4] = { 0x00, 0xED, 0x95, 0xFF },
                     c_white[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, c_grey[4] = { 0x6F, 0x71, 0x73, 0xFF },
                     c_red[4] = { 0xFF, 0x3A, 0x5D, 0xFF }, c_sel[4] = { 0x00, 0x59, 0x3A, 0xFF };
static const uint8_t *const col4[4] = { c_blue, c_green, c_white, c_red };

enum { SB_NONE, SB_ENGINE, SB_PLUS };
static volatile uint8_t own_kind, own_engine;   /* who opened it: an engine (its number) or sampler+ */
static volatile int8_t own_slot;                /* and in which synth slot */
static int16_t br_idx[BR_MAX], br_n, br_sel;
static int32_t acc;
/* one pending engine load per slot (KeyHandler sets it, the job thread takes it) */
static struct { volatile uint8_t live, engine; volatile int16_t preset; } req[8];
static volatile int8_t refresh_slot = -1;        /* slot whose page to show again (main loop), -1: none */
enum { NOTE_NONE, NOTE_CANCELLED, NOTE_FAILED, NOTE_BUSY };
static volatile uint8_t note;                    /* told on the main loop (sb_service) */

static int str_eq(const char *a, const char *b) { if (!a) return 0; while (*a && *a == *b) a++, b++; return *a == *b; }
static void br_scan(void)
{
    br_n = 0;
    int n = preset_n();
    for (int i = 0; i < n && br_n < BR_MAX; i++)
        if (str_eq(preset_type(i), "sampler")) br_idx[br_n++] = (int16_t)i;
    if (br_sel < 0 || br_sel >= br_n) br_sel = 0;
}
static const char *br_name(int k)
{
    const char *s = k >= 0 && k < br_n ? preset_name(br_idx[k]) : 0;
    return s ? s : "?";
}
static void open_as(int kind, int engine)
{
    br_scan(); acc = 0;
    own_slot = (int8_t)slot_cur(); own_engine = (uint8_t)engine; own_kind = (uint8_t)kind;
}
static int engine_ok(int n) { return n && own_kind == SB_ENGINE && own_engine == n && own_slot == slot_cur() &&
                                     synth_shown() && kn_sample_engine_in(own_slot) == n; }

void sb_open(int owner) { if (owner == SB_SAMPLERPLUS) open_as(SB_PLUS, 0); }   /* engines open through sb_key */
void sb_close(void) { own_kind = SB_NONE; }
int sb_is_open(int owner)
{
    if (owner == SB_SAMPLERPLUS) return own_kind == SB_PLUS && own_slot == slot_cur();
    return owner > 0 && owner < 0x100 && own_kind == SB_ENGINE && own_engine == owner && own_slot == slot_cur();
}
void sb_turn(int delta)                                              /* white turn: scroll, a step per detent */
{
    if (!br_n) { br_sel = 0; acc = 0; return; }                      /* empty list: nothing to scroll */
    acc += delta;
    int st = acc / 1024; acc -= st * 1024;
    br_sel = (int16_t)(br_sel + st < 0 ? 0 : br_sel + st >= br_n ? br_n - 1 : br_sel + st);
}
int sb_pick(void)                                                    /* white press: the selection's type job id
                                                                        (-preset index, <= 0), then closed; 1: none */
{
    int ok = own_kind && own_slot == slot_cur() && br_n && br_sel >= 0 && br_sel < br_n;
    own_kind = SB_NONE;
    return ok ? -br_idx[br_sel] : 1;
}

static void pick_engine(void)                                        /* KeyHandler: queue the load, the engine stays */
{
    int slot = own_slot, n = own_engine, id = sb_pick();
    if (id > 0 || slot != slot_cur() || kn_sample_engine_in(slot) != n) return;
    if (req[slot].live) { note = NOTE_BUSY; return; }                /* one load per slot at a time */
    req[slot].engine = (uint8_t)n; req[slot].preset = (int16_t)-id;
    req[slot].live = 1;
    queue_job(id, slot);
}
static int browse_press(int n, int k)
{
    return n > 0 && n < 0x100 && op1_engines[n] && op1_engines[n]->press[k] == OP1_PRESS_BROWSE &&
           synth_shown() && kn_sample_engine_in(slot_cur()) == n;
}

/* key on the engine screen of engine n (0: not shown); 1 = handled */
int sb_key(int n, int code, int pressed)
{
    if (own_kind == SB_ENGINE && !engine_ok(n)) own_kind = SB_NONE;   /* left its page, slot or engine */
    if (!n) return 0;
    if (own_kind == SB_PLUS) own_kind = SB_NONE;                       /* sampler+'s (its page is not shown) */
    if (own_kind && code == 0x06) { if (pressed) own_kind = SB_NONE; return 1; }   /* T1 closes */
    if (code < 0x3B || code > 0x3E) return 0;
    int k = code - 0x3B;
    if (!own_kind) {
        if (!browse_press(n, k)) return 0;
        if (pressed) open_as(SB_ENGINE, n);
        return 1;
    }
    if (!pressed) return 1;
    if (k == 2) pick_engine();                                       /* white press: load */
    else if (k == 3) own_kind = SB_NONE;                             /* red press: back */
    return 1;
}

int sb_knob(int n, int knob, int delta)                              /* while open: white scrolls, others ignored */
{
    if (!n || own_kind != SB_ENGINE || own_engine != n || knob < 0 || knob > 3) return 0;
    if (!engine_ok(n)) { own_kind = SB_NONE; return 0; }
    if (knob == 2) sb_turn(delta);
    return 1;
}

/* ---- drawing (GUI thread): instead of the engine's screen while open ---- */
enum { TX_TITLE, TX_LAB, TX_VAL, TX_LOAD, TX_BACK, TX_ROW, TX_N = TX_ROW + 5 };
static uint32_t tx[TX_N][OP1_TEXT_SIZE / 4];
static char shown[TX_N][14];
static uint8_t tx_made;
static void ln(void *r, int x0, int y0, int x1, int y1, int w, const uint8_t *c)
{
    if (x0 == x1 && y0 == y1) return;
    op1_pt a = { x0, y0 }, b = { x1, y1 };
    op1_raster_line(r, &a, &b, w, c);
}
static void txt(void *r, int i, const char *s)
{
    static const int32_t ident[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
    if (!s || !s[0]) return;
    int same = 1;
    for (int j = 0; j < 14; j++) { if (shown[i][j] != s[j]) { same = 0; break; } if (!s[j]) break; }
    if (!same) { op1_text_set(tx[i], s); int j = 0; for (; j < 13 && s[j]; j++) shown[i][j] = s[j]; shown[i][j] = 0; }
    op1_text_draw(tx[i], r, ident);
}
static char *put_n(char *p, int v) { char b[8]; int n = 0; do b[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 7); while (n) *p++ = b[--n]; return p; }

void sb_page(void)                                                   /* the browser page (GUI thread, after the SVG) */
{
    if (!tx_made) {                                                  /* as sp_ui.c's texts */
        op1_text_ctor(tx[TX_TITLE], Q(8), 4, TS, c_white);
        op1_text_ctor(tx[TX_LAB], Q(8 + 78 * 2), 114, TS, c_white);
        op1_text_ctor(tx[TX_VAL], Q(8 + 78 * 2), 127, TS, c_white);
        op1_text_ctor(tx[TX_LOAD], Q(8 + 78 * 2), 94, TS, c_white);
        op1_text_ctor(tx[TX_BACK], Q(8 + 78 * 3), 94, TS, c_red);
        for (int i = 0; i < 5; i++) op1_text_ctor(tx[TX_ROW + i], Q(22), 20 + 15 * i, TS, c_green);
        tx_made = 1;
    }
    void *r = op1_raster();
    int n = br_n, sel = br_sel < n ? br_sel : 0;                     /* one read: the KeyHandler may rescan */
    for (int k = 0; k < 4; k++) ln(r, Q(8 + 78 * k), Q(110), Q(78 + 78 * k), Q(110), 0x800, col4[k]);
    txt(r, TX_TITLE, "samples");
    int first = sel - 2; if (first > n - 5) first = n - 5; if (first < 0) first = 0;
    for (int i = 0; i < 5 && first + i < n; i++) {
        if (first + i == sel) ln(r, Q(18), Q(26 + 15 * i), Q(168), Q(26 + 15 * i), 0x3400, c_sel);   /* 13 px bar */
        txt(r, TX_ROW + i, br_name(first + i));
    }
    if (n > 5) {                                                     /* scroll bar */
        int y0 = 20 + 72 * first / n, y1 = 20 + 72 * (first + 5) / n;
        ln(r, Q(180), Q(20), Q(180), Q(92), 0x400, c_grey);
        ln(r, Q(180), Q(y0), Q(180), Q(y1), 0x800, c_green);
    }
    char v[16], *p = put_n(v, n ? sel + 1 : 0);
    *p++ = '/'; *put_n(p, n) = 0;
    txt(r, TX_LAB, "sample"); txt(r, TX_VAL, v); txt(r, TX_LOAD, "load"); txt(r, TX_BACK, "back");
}
int sb_draw(int n)                                                   /* engine screen: 1 = drawn (the engine's skipped) */
{
    if (!n || own_kind != SB_ENGINE || own_engine != n || own_slot != slot_cur()) return 0;
    sb_page();
    return 1;
}

/* ---- the type job (job thread, sp_core.c sp_type_job): a browser load keeps the engine's patch ----
 * Only the job this browser queued (its slot and selection) is taken; other jobs run as before. If the slot no
 * longer runs the engine that asked, the job is skipped: no stock job, nothing saved. Otherwise the stock job loads
 * the preset (its audio into the buffer and synth_<slot>.raw, its patch over the slot's), then the engine's patch
 * (knobs, ADSR, FX, LFO, "op1r") goes back; saved only if the job made a sampler patch (the load happened). The
 * stock job writes its own DB row first, so the saved row is the sampler patch for that short moment. */
int sb_job(void *job, void (*type_job)(void *))
{
    int slot = *(int32_t *)((uint8_t *)job + 4), sel = *(int32_t *)((uint8_t *)job + 8);
    if ((unsigned)slot >= 8 || !req[slot].live || sel != -req[slot].preset) return 0;
    int n = req[slot].engine;
    req[slot].live = 0;
    if (kn_sample_engine_in(slot) != n) { note = NOTE_CANCELLED; return 1; }   /* stale: the slot changed */
    saved_t saved;
    patch_keep(slot, &saved);                                        /* the engine's patch */
    type_job(job);                                                   /* audio -> buffer + synth_<slot>.raw (patch: sampler) */
    int ok = patch_sampler(slot);
    patch_put(slot, &saved);                                         /* the engine's patch again */
    patch_drop(&saved);
    ui_refresh(slot);
    if (ok) save_slot(slot); else note = NOTE_FAILED;
    refresh_slot = (int8_t)slot;                                     /* the page may show the job's sampler screen */
    return 1;
}

/* main loop (kennel/kn_core.c): the toast for a cancelled / failed load; after a load the current page's screen
 * again (the stock screen request of the page's controller), if the slot is still the one shown */
void sb_service(void)
{
    int t = note;
    if (t) {
        note = NOTE_NONE;
        op1_toast(t == NOTE_CANCELLED ? "sample load cancelled" : t == NOTE_BUSY ? "sample still loading"
                                                                                 : "sample not loaded");
    }
    if (own_kind == SB_ENGINE && (own_slot != slot_cur() || !synth_shown() || kn_sample_engine_in(own_slot) != own_engine))
        own_kind = SB_NONE;                                          /* its slot / engine went away without a key */
    if (own_kind == SB_PLUS && own_slot != slot_cur()) own_kind = SB_NONE;   /* sampler+'s: another slot */
    int slot = refresh_slot;
    if (slot < 0) return;
    refresh_slot = -1;
    if (!synth_shown() || slot != slot_cur()) return;
    page_refresh(slot);
}
