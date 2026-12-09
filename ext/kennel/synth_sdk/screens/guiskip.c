/* Exact GUI frame skip (docs/74) and static / dynamic screen regions (docs/75), imported from op1r-src (pcppcp/op1r-src
 * main: 19108de, e7067f6, 61b7607 "op1r 59", 8dd28bb (fade hook), 5f810de (panel geometry), author xoza; GPL-3.0-or-later with the OP-1 firmware permission, see
 * LICENSE and NOTICE; PROVENANCE.md). Kennel changes are marked "kennel:" (ARCHITECTURE.md "Gfx frames").
 *
 * Every frame runs the screens' update() as usual (animations keep their timing). In a *record* frame nothing is
 * rasterised: points on the main rasterizer, sweeps, text draws, dims and dotted lines only feed a frame hash; the
 * raster points at a static scratch buffer as a safety net (not malloc: the GUI thread raced the main thread's heap) (a drawing path we do not hook lands there, not on the display).
 * Decision per GUI tick (two display buffers handed out in turn, [0x01D08520]):
 *   - record when both buffers hold the latest frame (hash_buf[A] == hash_buf[B] == last);
 *   - a record frame whose hash differs from `last` = a change: the next two ticks render (one per buffer); the shown
 *     buffer keeps the old frame for that one tick (16 ms latency after an idle period, no flicker);
 *   - otherwise render (animated pages render every tick, as stock).
 * The hash covers: main-rasterizer points (draw_line / paths), every sweep (rasterizer object, cell count, box, colour:
 * SVG shapes keep their cells between frames), text draws (object, position / colour words, string, matrix), dims,
 * dotted lines, fades (with their amount; op1r-src 8dd28bb).
 *
 * kennel: gs_frame is called by kennel/kn_gfx.c's frame hook (0x01A3BBE0, kennel's hook_gfxframe, which also runs the
 * update loop and the frame governor) instead of op1r's own hook_gsframe; frames the governor skips never reach it.
 * Code that writes raster pixels itself (kennel/kn_artcache.c's static-art restore) feeds the hash with
 * op1_screen_hash and asks kn_gs_recording(); op1_screen_redraw renders the next two frames. The scratch buffer is one
 * malloc from R246's heap 0 at boot (kn_gs_init, kennel/kn_boot.c, before the Gfx thread draws: op1r's static would
 * not fit the core's .farbss in the all-plugins test builds); without it no frame records. The region cache comes from
 * the arena at boot only when a loaded file imports op1_screen_regions. Both are in write-back cacheable pages: their
 * lines are flushed and invalidated before an MDMA clear writes under them. The debug log (gs_log) is in GS_VERIFY
 * builds only. */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#include "../op1_synth.h"
#include "../kn_mem.h"
#include "../kennel/kn_gs.h"
#include "../kennel/kn_tc.h"

static uint8_t recording;                       /* this frame is a record frame */
static uint8_t no_hash;                         /* inside a region screen's static parts: not hashed (docs/75) */
#ifdef GS_VERIFY
uint32_t gs_log[2][1024], gs_logn[2];          /* debug: the hashed values of the last render / record frame */
static uint32_t logn;
#define GS_LOG(v) do { if (logn < 1024) gs_log[recording][logn++] = (v); } while (0)
#else
#define GS_LOG(v) ((void)0)
#endif
#define FNV(h, v) do { uint32_t v_ = (uint32_t)(v); if (no_hash) break; GS_LOG(v_); (h) = ((h) ^ v_) * 0x01000193u; } while (0)
static uint32_t fh = 0x811C9DC5u;               /* the frame being drawn */

static uint32_t hash_buf[2], last;              /* what each display buffer shows; the newest frame */
static uint32_t *cur_buf, *prev_buf, *buf_id[2];
static uint8_t prev_rec;
static volatile uint8_t force;
volatile uint8_t gs_off;             /* 1: never record (A/B in one build: poke it) */
static uint8_t *scratch;                        /* kennel: KN_GS_SCRATCH_BYTES of heap 0 (kn_gs_init), raster target of record frames */
struct gs_stat_t gs_stat;
/* self-check (GS_VERIFY builds): every 16th record tick renders in full into the scratch buffer instead; if its hash
 * says unchanged, the scratch must equal the buffer on display byte for byte (else counted as stale) */
#ifdef GS_VERIFY
static uint8_t verifying, vcount;
static uint32_t *vbuf;
#endif

#ifndef OP1_HOST
#define RASTER        (*(uint8_t *volatile *)0x01DF4E34)
#define TICK_BUF      (*(uint32_t *volatile *)0x01D08520)
#define RASTER_CLEAR  ((void (*)(void *))0x01A23466)
#define RASTER_TARGET ((void (*)(void *, void *))0x01A23442)
/* the panel as the raster object describes it (op1r-src 5f810de, as kennel/kn_artcache.c reads it): [1] visible
 * columns (198 on rev 1), [2] bytes per row (512), [3] rows (400 rev 1, 376 rev 2, 320 FE); taken each frame in
 * gs_frame. Pixel work needs 512-byte rows and at most 400 rows (the buffers' size), else the frame renders normally
 * and region mode stays off (g_ok 0). */
static uint32_t g_rows = 400, g_cols = 198, g_ok;
#define BUF_ROWS      ((int)g_rows)
#define BUF_COLS      ((int)g_cols)
#define BUF_BYTES     (g_rows << 9)
#define CACHE_FLUSH   ((void (*)(uint32_t, uint32_t, int))0x01AA185C)   /* kennel: 1 = flush + invalidate */

/* kennel: a raster target in write-back memory, about to be cleared by MDMA: no cache line may survive over it */
static void clean(const uint8_t *p, uint32_t n) { CACHE_FLUSH((uint32_t)p, (uint32_t)p + n, 1); }

static int main_ras(const void *ras) { return ras == RASTER + 0x30; }

/* move_to / line_to entries: 1 = skip the body (record frame, main rasterizer) */
uint32_t gs_caller;                             /* the stub stores the caller's return address here */
int gs_point(void *ras, int x, int y)
{
    if (gs_caller >= 0x01914A9C && gs_caller < 0x01914B80) return 0;   /* the sweep closing its path (FUN_01914a9c): not a new point */
    tc_point(ras, x, y);                        /* kennel: the tape cache's op ids (screens/tapecache.c) */
    if (main_ras(ras)) { FNV(fh, x); FNV(fh, y); if (recording) { gs_stat.skipped_pts++; return 1; } }
    return 0;                                   /* other rasterizers: SVG shapes rebuilding their kept cells */
}
int gs_sweep(const uint8_t *ras, const uint8_t *bgra, void *rend)   /* the 5 sweep sites: 1 = skip (or done) */
{
    if (main_ras(ras)) FNV(fh, 0x5EE9);          /* its points are hashed already; no cells in record frames */
    else {                                       /* SVG shape: cells kept from an earlier frame */
        const int16_t *bx = (const int16_t *)(ras + 0x30);
        if (bx[0] > bx[2] || bx[1] > bx[3]) return recording;   /* no cells: draws nothing */
        FNV(fh, (uintptr_t)ras); FNV(fh, *(const uint32_t *)(ras + 0xC));
        FNV(fh, *(const uint32_t *)(ras + 0x30)); FNV(fh, *(const uint32_t *)(ras + 0x34));
    }
    FNV(fh, bgra[0] | bgra[1] << 8 | bgra[2] << 16 | (uint32_t)bgra[3] << 24);
    if (recording) { gs_stat.skipped_sweeps++; return 1; }
    return tc_draw(KN_TC_SWEEP, (void *)ras, rend, bgra, 0, 0);   /* kennel: the tape cache draws, skips or passes */
}
/* kennel: Text::draw's glyph sweep (0x01A6272E CALL 0xFFA0894C, hook_gsglyph): text is hashed whole (gs_text) and never
 * reaches here in a record frame; the tape cache logs it (screens/tapecache.c) */
void gs_glyph(void *ras, void *rend, const uint8_t *color, int dx, int dy)
{
    if (!tc_draw(KN_TC_GLYPH, ras, rend, color, dx, dy))
        ((void (*)(void *, void *, const uint8_t *, int, int))0xFFA0894C)(ras, rend, color, dx, dy);
}
int gs_text(const uint8_t *t, void *r, const int32_t *m)  /* Text::draw entry: 1 = skip */
{
    (void)r;
    FNV(fh, (uintptr_t)t);
    for (int o = 0x58; o < 0x74; o += 4) FNV(fh, *(const uint32_t *)(t + o));   /* position, size, align, colour */
    const char *s = *(const char *const *)(t + 0x74), *e = *(const char *const *)(t + 0x78);
    for (; s < e; s++) FNV(fh, *s);
    if (m) for (int i = 0; i < 9; i++) FNV(fh, m[i]);
    if (recording) gs_stat.skipped_text++;
    return recording;
}
int gs_misc(int id, const int32_t *a)          /* dim_all (id 1) / dotted_hline (id 2, a = {x0, x1, y}) */
{
    FNV(fh, 0xD1D0 + id);
    if (a) { FNV(fh, a[0]); FNV(fh, a[1]); FNV(fh, a[2]); }
    if (recording) gs_stat.skipped_misc++;
    else tc_misc();                             /* kennel: written straight into the raster (tape cache) */
    return recording;
}

int gs_misc_dim(void *raster) { (void)raster; return gs_misc(1, 0); }
/* Raster::fade(raster, amount) 0x01A22F3C (op1r-src 8dd28bb): the help screen's animated fade of everything under it
 * (its update 0x019B3A0C, the only caller); the amount changes per frame, so it must be in the hash (else the fade froze) */
int gs_misc_fade(void *raster, int32_t amount) { (void)raster; FNV(fh, amount); return gs_misc(3, 0); }
/* kennel: R246's DNA engine page (screen_id_draw 0x019B502C) writes pixels itself: after its SVG it copies raster
 * pixels at random (its LCG) for the noise shimmer, none of it through a hooked call, so a still DNA page recorded and
 * froze (GS_VERIFY stale on the emulator). Its CALL of the raster getter (0x019B5A1E -> 0x019B2614) comes here
 * (hook_gsdna): the frame's hash changes every time, so that page renders every frame, as stock. */
static uint32_t dna_frames;
void *gs_dna_raster(void)
{
    FNV(fh, 0xD7A0000u + ++dna_frames);
    tc_foreign();
    return *(void *volatile *)0x01DCE8CC;            /* what 0x019B2614 returns */
}
int gs_misc_dot(int id, const int32_t *a, const uint8_t *c) { (void)id; int r = gs_misc(2, a); FNV(fh, c[0] | c[1] << 8 | c[2] << 16); return r; }

/* kennel: pixels written without the hooked calls, the record state, and a forced render (op1_plugin.h) */
void op1_screen_hash(void *scr, uint32_t value) { (void)scr; FNV(fh, value); tc_foreign(); }
int kn_gs_recording(void) { return recording; }
int kn_gs_nohash(int on) { int was = no_hash; no_hash = (uint8_t)(on != 0); return was; }
void op1_screen_redraw(void) { force = 2; }

static int slot_of(const uint32_t *b);

/* ---- static / dynamic screen regions (docs/75) ----
 * Region mode for a frame: a render frame (not record / check), the registered screen is the current one and the only
 * visible screen. Static parts are drawn once into `cache` (op1_screen_static = 1 in that frame); each display buffer
 * gets one full copy of it (buf_gen); afterwards only the declared areas are restored from the cache each frame. */
#define SCREEN_TABLE   ((uint8_t *const *)0x01DF4E54)
#define CUR_SCREEN     (*(volatile int *)0x018B65C8)
#define XFORM_PT       ((void (*)(int32_t *, const void *, const int32_t *))0x01A231B0)   /* (out, matrix, in) q10 */
static uint8_t *cache;                           /* kennel: KN_GS_REGION_BYTES from the arena, or 0 (regions ignored) */
static void *rg_scr;                             /* the screen that declared regions */
static op1_rect_t rg_scr_rect[OP1_REGIONS_MAX];  /* its areas (screen units) */
static int16_t rg_dev[OP1_REGIONS_MAX][4];       /* the same in device pixels (x0, y0, x1, y1), set per region frame */
static int rg_n;
static uint32_t gen = 1, cache_gen, buf_gen[2];
static uint8_t rg_active, rg_static, rg_prev_active;  /* this frame in region mode; static parts wanted this frame */
static void *rg_raster;
struct gs_rg_stat_t gs_rg_stat;

/* kennel: boot (kennel/kn_boot.c, after the plugins load, before the Gfx thread draws): the scratch buffer from heap 0
 * (frame-skip builds), the region cache from the arena when a loaded file imports op1_screen_regions */
#define HEAP0_MALLOC ((void *(*)(uint32_t))0x01A9F348)   /* R246's malloc, heap 0 (kn_boot.c MALLOC) */
void kn_gs_init(int region_users)
{
#ifdef GS_ON
    if (!scratch) {
        uint32_t raw = (uint32_t)HEAP0_MALLOC(KN_GS_SCRATCH_BYTES + 32u);
        if (raw >= KN_HEAP0_LO && raw < KN_HEAP0_HI - KN_GS_SCRATCH_BYTES - 32u) scratch = (uint8_t *)((raw + 31u) & ~31u);
    }
    void *kn_alloc(uint32_t);
    extern volatile uint32_t kn_next, kn_arena_hi;
    kn_tc_init();                               /* the tape cache (screens/tapecache.c): one frame from heap 0 */
    if (!scratch || !region_users || cache || kn_next > kn_arena_hi - KN_GS_REGION_BYTES) return;
    cache = kn_alloc(KN_GS_REGION_BYTES);
#else
    (void)region_users;
#endif
}

void op1_screen_regions(void *scr, const op1_rect_t *r, int n)
{
#ifdef GS_NOREG
    (void)scr; (void)r; (void)n; return;          /* measurement builds: regions ignored */
#endif
    if (!cache) return;                           /* kennel: no region cache (no user at boot, or no room) */
    if (n > OP1_REGIONS_MAX) n = OP1_REGIONS_MAX;
    if (rg_scr != scr) { rg_scr = scr; gen++; }
    for (int i = 0; i < n; i++) rg_scr_rect[i] = r[i];
    rg_n = n;
}
int op1_screen_static(void *scr)
{
    if (!cache) return 1;                         /* kennel: without region support the screen draws everything */
    int r = !recording && (!rg_active || (scr == rg_scr && rg_static));
    if (r && scr == rg_scr) no_hash = 1;         /* the hash covers the moving parts only, in every kind of frame */
    return r;
}
void op1_screen_static_dirty(void *scr) { if (scr == rg_scr) { gen++; force = 2; } }
static void copy_rows(uint8_t *dst, const uint8_t *src, int y0, int y1, int x0, int x1)   /* device px, inclusive */
{
    for (int y = y0; y <= y1; y++) {
        uint32_t *d = (uint32_t *)(dst + y * 512 + (x0 & ~1) * 2);
        const uint32_t *q = (const uint32_t *)(src + y * 512 + (x0 & ~1) * 2);
        for (int n = ((x1 | 1) - (x0 & ~1) + 1) / 2; n > 0; n--) *d++ = *q++;
    }
}
void op1_screen_static_done(void *scr)
{
    if (scr == rg_scr) no_hash = 0;
    if (!rg_active || scr != rg_scr || !rg_static) return;
    rg_static = 0;
    copy_rows((uint8_t *)cur_buf, cache, 0, BUF_ROWS - 1, 0, BUF_COLS - 1);   /* the new static picture into the shown buffer */
    cache_gen = gen; buf_gen[slot_of(cur_buf)] = gen;
    gs_rg_stat.full_copies++;
    RASTER_TARGET(rg_raster, cur_buf);           /* the moving parts go to the display buffer */
}
static int visible_screens(void **only)
{
    int n = 0, cur = CUR_SCREEN;
    for (int i = 0; i < 0x44; i++) {
        uint8_t *o = SCREEN_TABLE[i];
        if (!o) continue;
        const uint8_t *vt = *(uint8_t *const *)(o + 0xC);
        int (*vis)(void *, int) = *(int (*const *)(void *, int))(vt + 0x14);
        if (vis(o + *(const int16_t *)(vt + 0x10), cur)) { n++; *only = o; }
    }
    return n;
}
static int16_t clamp_dev(int32_t v, int32_t hi) { return (int16_t)(v < 0 ? 0 : v > hi ? hi : v); }
static void rect_to_dev(const op1_rect_t *r, int16_t *d)
{
    int32_t in[4][2] = { { r->x0, r->y0 }, { r->x1 + 1, r->y0 }, { r->x0, r->y1 + 1 }, { r->x1 + 1, r->y1 + 1 } };
    int32_t x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
    for (int k = 0; k < 4; k++) {
        int32_t p[2] = { in[k][0] << 10, in[k][1] << 10 }, o[2];
        XFORM_PT(o, (const void *)0x01DE5E68, p);
        if (o[0] < x0) x0 = o[0];
        if (o[0] > x1) x1 = o[0];
        if (o[1] < y0) y0 = o[1];
        if (o[1] > y1) y1 = o[1];
    }
    x0 = (x0 >> 10) - 2; y0 = (y0 >> 10) - 2; x1 = (x1 >> 10) + 2; y1 = (y1 >> 10) + 2;   /* antialiasing margin */
    d[0] = clamp_dev(x0, BUF_COLS - 1); d[1] = clamp_dev(y0, (int)BUF_ROWS - 1);   /* both ends: a rect off screen */
    d[2] = clamp_dev(x1, BUF_COLS - 1); d[3] = clamp_dev(y1, (int)BUF_ROWS - 1);   /* must not wrap in the int16 */
}
/* a render frame on the display buffer: region mode or the normal clear */
static void render_start(void *raster)
{
    void *only = 0;
    rg_active = 0;
    if (cache && g_ok && rg_scr && rg_n && (void *)SCREEN_TABLE[CUR_SCREEN] == rg_scr && visible_screens(&only) == 1 && only == rg_scr
        && slot_of(cur_buf) >= 0) {
        if (!rg_prev_active) gen++;               /* the buffers / cache hold another picture */
        rg_active = 1; rg_raster = raster; gs_rg_stat.frames++;
        int sl = slot_of(cur_buf);
        if (cache_gen != gen) {                   /* static parts into the cache, then copied (static_done) */
            rg_static = 1; gs_rg_stat.statics++;
            clean(cache, KN_GS_REGION_BYTES);     /* kennel: the MDMA clear below writes under the cache's lines */
            RASTER_TARGET(raster, cache); RASTER_CLEAR(raster);
        } else if (buf_gen[sl] != gen) {          /* this buffer still holds an older picture */
            rg_static = 0; copy_rows((uint8_t *)cur_buf, cache, 0, BUF_ROWS - 1, 0, BUF_COLS - 1); buf_gen[sl] = gen; gs_rg_stat.full_copies++;
        } else {                                  /* restore the moving areas */
            rg_static = 0;
            for (int i = 0; i < rg_n; i++) {
                rect_to_dev(&rg_scr_rect[i], rg_dev[i]);
                copy_rows((uint8_t *)cur_buf, cache, rg_dev[i][1], rg_dev[i][3], rg_dev[i][0], rg_dev[i][2]);
            }
            gs_rg_stat.restores++;
        }
    } else if (!tc_frame_start(raster, cur_buf)) RASTER_CLEAR(raster);   /* kennel: the tape cache's restore */
    rg_prev_active = rg_active;
}

static int slot_of(const uint32_t *b) { if (buf_id[0] == b) return 0; if (buf_id[1] == b) return 1; return -1; }
/* kennel: a drawn buffer that was not presented (the tape cache dropped it): it holds no frame's hash */
void gs_buf_invalid(const void *buf) { int s = slot_of((const uint32_t *)buf); if (s >= 0) hash_buf[s] = 0; force = 2; }
uint8_t *kn_gs_scratch(void) { return scratch; }
void gs_frame(void *raster)                    /* kennel: kn_gfx_frame, in place of CALL Raster::clear (0x01A3BBE0) */
{
    {   const uint32_t *r = raster;              /* op1r-src 5f810de: the panel's geometry (see g_rows) */
        g_ok = r[2] == 512 && r[3] >= 64 && r[3] <= 400 && r[1] >= 32 && r[1] <= 256;
        if (g_ok) { g_rows = r[3]; g_cols = r[1]; } }
    /* the frame just drawn */
    uint32_t h = fh; fh = 0x811C9DC5u; no_hash = 0;
#ifdef GS_VERIFY
    if (verifying) {                            /* the check render: compare with the shown buffer */
        verifying = 0; prev_buf = 0;            /* not a display frame */
        if (h == last) {
            const uint8_t *x = scratch, *y = (const uint8_t *)vbuf;
            uint32_t n = BUF_BYTES, bad = 0, first = 0xFFFFFFFF;
            for (uint32_t i = 0; i < n; i++)    /* visible pixels only: device x 0..g_cols-1 of each 256-pixel row */
                if ((i & 511) < g_cols * 2 && x[i] != y[i]) { if (!bad) first = i; bad++; }
            gs_stat.verified++;
            if (bad) { gs_stat.stale++; gs_stat.stale_bytes += bad; gs_stat.stale_first = first; }
        }
    }
    gs_logn[recording] = logn; logn = 0;
#endif
    if (prev_buf) {
        int ps = slot_of(prev_buf);
        if (prev_rec) { if (h != last) { last = h; force = 2; gs_stat.changes++; } }
        else { if (ps >= 0) hash_buf[ps] = h; last = h; }
    }
    /* this tick's buffer */
    cur_buf = TICK_BUF;
    if (slot_of(cur_buf) < 0) {                 /* learn the two buffers */
        if (!buf_id[0]) buf_id[0] = cur_buf; else if (!buf_id[1]) buf_id[1] = cur_buf;
    }
    gs_stat.ticks++;
    int rec = !force && buf_id[1] && hash_buf[0] == last && hash_buf[1] == last && slot_of(cur_buf) >= 0
              && scratch && g_ok;
    if (force) force--;
    if (gs_off) rec = 0;
    recording = (uint8_t)rec; prev_rec = (uint8_t)rec; prev_buf = cur_buf;
#ifdef GS_VERIFY
    if (rec && !(++vcount & 15)) {              /* render this frame in full into scratch, then compare */
        verifying = 1; vbuf = cur_buf; recording = 0; prev_rec = 0; rg_active = 0;
        clean(scratch, BUF_BYTES);              /* kennel: the MDMA clear writes under scratch's cache lines */
        RASTER_TARGET(raster, scratch); RASTER_CLEAR(raster);
        return;
    }
#endif
    if (rec) { gs_stat.records++; rg_active = 0; RASTER_TARGET(raster, scratch); }
    else { gs_stat.renders++; render_start(raster); }
}
#endif
