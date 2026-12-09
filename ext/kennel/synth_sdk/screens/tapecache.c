/*
 * The tape screen's static layer cache (ARCHITECTURE.md "Gfx frames: the tape cache", 2026-11-09).
 *
 * R246's tape page redraws everything every frame, and most of its cost is the anti-aliased span fill of content that
 * does not move (reel rings, tape path, grid, icons). Every pixel R246 draws goes through one of two L1 kernels:
 * agg_sweep_scanlines (0xFFA055B4, five call sites, hooked by the frame skip) and the text sweep (0xFFA0894C, one
 * glyph with an offset, called from Text::draw; hook_gsglyph). Each call is an *op*: it blends the cells of one
 * rasterizer, in one colour, into the display buffer. An op's id hashes what decides its pixels: the kind, the
 * rasterizer, the points it was given since its last sweep (move_to / line_to: tc_point), its cell count and box, the
 * colour, the renderer and the glyph offset.
 *
 * Frames (render frames on the tape screen only, not record frames):
 *   OFF     stock drawing; the ops are logged (the next frame compares with them).
 *   BUILD   stock drawing into the display buffer; an op that was in the last frame too (same id), is not a glyph, has
 *           no new points lately and whose box meets no earlier moving op's box of this frame is also drawn into the
 *           cache (cleared first): the cache layer L, in drawing order.
 *   RESTORE the cache is copied into the display buffer (MDMA, in place of the clear); an op that matches the next L
 *           op is skipped, any other op is drawn. Exact when every L op comes, in order, and no moving op before an L
 *           op touches its box: then each pixel sees the same blends in the same order as a stock frame. Otherwise the
 *           affected boxes (a missing or changed L op, an L op under an earlier moving op) are repaired at the frame's
 *           end: every op of the frame that meets them is drawn again, in order, into the scratch buffer (cleared
 *           there), and those rectangles are copied over. Ops on the main rasterizer lose their cells at the next
 *           path, so they cannot be drawn again: when one meets a repair box the frame is dropped instead (not
 *           presented; the next frame draws again), never shown wrong. A repair or drop builds the cache again.
 * GS_VERIFY builds keep a third buffer: every KN_TC_VERIFY_N-th restore frame also draws every op into it (a stock
 * frame) and compares it with the display buffer byte for byte after the repair (kn_tc_stat.verified / stale).
 *
 * Memory: the cache is one frame (KN_GS_REGION_BYTES, 200 KiB) from R246's heap 0 at boot, next to the frame skip's
 * scratch; GS_VERIFY builds take another for the check. Both are write-back cacheable: the cache's lines are written
 * back after a build (MDMA reads it), and a buffer's lines are flushed and invalidated before MDMA writes it.
 *
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (LICENSE, NOTICE).
 */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "../kn_mem.h"
#include "../kennel/kn_tc.h"

struct kn_tc_stat_t kn_tc_stat;
volatile uint32_t kn_tc_on = 0;                       /* off by default since 3.2.5 beta (2026-11-11): a user saw the tape page ghost (stale reels and counter) on 3.2.4; poke 1 to test */
uint8_t kn_tc_build;                            /* this frame builds the cache (a one-off slow frame: kn_gfx.c's pacing
                                                   does not count it as an overrun) */
volatile uint32_t kn_tc_main = 1;

#define W        200                            /* device columns */
#define H        400                            /* device rows */
#define STRIDE   512                            /* bytes per row */
#define FRAME_BYTES (H * STRIDE)

#ifdef OP1_HOST
void host_tc_sweep(void *ras, void *rend, const uint8_t *color);
void host_tc_glyph(void *ras, void *rend, const uint8_t *color, int dx, int dy);
void host_tc_copy(void *dst, const void *src);          /* a whole frame (MDMA) */
void host_tc_zero(void *dst);                           /* a whole frame (fb_clear_mdma) */
uint32_t host_tc_screen(void);
uint8_t *host_tc_alloc(void);
void gs_buf_invalid(const void *buf);
uint8_t *kn_gs_scratch(void);
#define SWEEP(r, d, c)          host_tc_sweep(r, d, c)
#define GLYPH(r, d, c, x, y)    host_tc_glyph(r, d, c, x, y)
#define MDMA_COPY(d, s)         host_tc_copy(d, s)
#define MDMA_ZERO(d)            host_tc_zero(d)
#define CLEAN(p)                ((void)(p))
#define WRITEBACK(p)            ((void)(p))
#define CUR_SCREEN              host_tc_screen()
#define ENABLED                 1
#define CLOSE_SORT(r)           ((void)(r))
#define RAS_UNBUILD(r)          ((void)(r))
#define CY()                    0u
int host_tc_only_tape(void);
#define ONLY_TAPE()             host_tc_only_tape()
#else
#include "../kennel/kn_gs.h"
/* agg_sweep_scanlines (0xFFA055B4) stores its renderer at [FP + 0x14], in its caller's frame: R246's callers reserve
 * 0x14 bytes of outgoing arguments, GCC's three-argument call only 12 (the caller's locals were overwritten: the first
 * emulator boot crashed). hook.S's tc_sweep_call reserves the 0x14 and calls it. */
void tc_sweep_call(void *ras, void *rend, const uint8_t *color);
#define SWEEP(r, d, c)          tc_sweep_call(r, d, c)
#define GLYPH(r, d, c, x, y)    ((void (*)(void *, void *, const uint8_t *, int, int))0xFFA0894C)(r, d, c, x, y)
#define FB_CLEAR                ((void (*)(void *))0x0193E6F8)            /* fb_clear_mdma(buffer): the frame's area */
/* the sweep's first step (0x01914A9C: close the path, sort the cells, clear the rasterizer's "building" bit 1 of +0x38):
 * a skipped op must leave its rasterizer as a sweep would, or the next move_to does not reset it and the cells pile up */
#define CLOSE_SORT(r)           ((void *(*)(void *))0x01914A9C)(r)
/* the main rasterizer's next op always starts with move_to (raster_line, paths): clearing its "building" bit is all a
 * sweep leaves that matters, so move_to resets the cells (0x019149C4) without sorting the skipped op's cells */
#define RAS_UNBUILD(r)          (*(volatile uint32_t *)((uint8_t *)(r) + 0x38) &= ~2u)
#define CACHE_FLUSH             ((void (*)(uint32_t, uint32_t, int))0x01AA185C)   /* 0 write back, 1 + invalidate */
#define CLEAN(p)                CACHE_FLUSH((uint32_t)(p), (uint32_t)(p) + FRAME_BYTES, 1)
#define WRITEBACK(p)            CACHE_FLUSH((uint32_t)(p), (uint32_t)(p) + FRAME_BYTES, 1)
#define MDMA_ZERO(d)            FB_CLEAR(d)
#define CUR_SCREEN              (*(volatile uint32_t *)0x018B65C8)
#define BUF_BYTES               ((*(volatile uint32_t *)0xFF8017B4) << 9)
#define HEAP0_MALLOC            ((void *(*)(uint32_t))0x01A9F348)
#ifdef GS_ON
#define ENABLED                 1
#else
#define ENABLED                 0
#endif
/* MDMA stream 0 (fb_clear_mdma's): one 2D transfer of the frame's visible part (400 rows of 200 pixels; a row is 512
 * bytes apart), 32-bit words, polled as R246 polls it */
#define MMR16(a) (*(volatile uint16_t *)(a))
#define MMR32(a) (*(volatile uint32_t *)(a))
static void mdma_copy(void *dst, const void *src)
{
    const uint16_t xc = W * 2 / 4, ym = STRIDE - W * 2 + 4;                             /* 100 words, then +116 */
    MMR32(0xFFC00F44) = (uint32_t)src; MMR16(0xFFC00F50) = xc; MMR16(0xFFC00F54) = 4;
    MMR16(0xFFC00F58) = H; MMR16(0xFFC00F5C) = ym; MMR16(0xFFC00F48) = 0x0018;          /* S0: 32-bit, 2D, read */
    MMR32(0xFFC00F04) = (uint32_t)dst; MMR16(0xFFC00F10) = xc; MMR16(0xFFC00F14) = 4;
    MMR16(0xFFC00F18) = H; MMR16(0xFFC00F1C) = ym; MMR16(0xFFC00F08) = 0x009A;          /* D0: 32-bit, 2D, write, DI_EN */
    MMR16(0xFFC00F48) = 0x0019; MMR16(0xFFC00F08) = 0x009B;                             /* go */
    while (!(MMR16(0xFFC00F28) & 1)) {}
    MMR16(0xFFC00F28) = 1;                                                               /* DMA_DONE (W1C) */
}
#define MDMA_COPY(d, s)         mdma_copy(d, s)
static inline uint32_t cy_now(void) { uint32_t c; __asm__ volatile("%0 = CYCLES;" : "=d"(c)); return c; }
#define CY()                    cy_now()
/* the tape screen is the only visible R246 screen (not under the help overlay, which dims the page by its own writes) */
static int only_tape(void)
{
    uint8_t *const *tab = (uint8_t *const *)0x01DF4E54;
    extern void *tm_scr;                                /* kennel/kn_tape.c: R246's tape object (STEFAN's or the SEQ + TAPE
                                                           view's in the slot: not cached) */
    if (!tm_scr || (void *)tab[KN_TC_SCREEN] != tm_scr) return 0;
    int cur = (int)CUR_SCREEN, n = 0;
    for (int i = 0; i < 0x44; i++) {
        uint8_t *o = tab[i];
        if (!o) continue;
        const uint8_t *vt = *(uint8_t *const *)(o + 0xC);
        int (*vis)(void *, int) = *(int (*const *)(void *, int))(vt + 0x14);
        if (vis(o + *(const int16_t *)(vt + 0x10), cur)) { if (i != KN_TC_SCREEN) return 0; n++; }
    }
    return n == 1;
}
#define ONLY_TAPE()             only_tape()
#endif

/* R246's raster (raster_set_target 0x01A23442): +0 buffer, +0x10 its row buffer, +0x28 the renderer (word 0: the row
 * buffer), +0x30 the main rasterizer. A rasterizer: +0xC cell count, +0x30 box (int16 x0, y0, x1, y1). */
typedef struct { void *buf; uint8_t **rows; uint32_t w, h; } rbuf_t;

/* ---- memory ---- */
static uint8_t *cache;                          /* the static layer (heap 0) */
#ifdef GS_VERIFY
static uint8_t *ref;                            /* the stock render of a verify frame */
#endif

#ifdef OP1_HOST
void tc_test_set_ref(uint8_t *r)
{
#ifdef GS_VERIFY
    ref = r;
#else
    (void)r;
#endif
}
#endif
void kn_tc_init(void)
{
#ifdef OP1_HOST
    if (!cache) cache = host_tc_alloc();
#elif defined(GS_ON)
    if (!cache) {
        uint32_t raw = (uint32_t)HEAP0_MALLOC(FRAME_BYTES + 32u);
        if (raw >= KN_HEAP0_LO && raw < KN_HEAP0_HI - FRAME_BYTES - 32u) cache = (uint8_t *)((raw + 31u) & ~31u);
    }
#ifdef GS_VERIFY
    if (cache && !ref) {
        uint32_t raw = (uint32_t)HEAP0_MALLOC(FRAME_BYTES + 32u);
        if (raw >= KN_HEAP0_LO && raw < KN_HEAP0_HI - FRAME_BYTES - 32u) ref = (uint8_t *)((raw + 31u) & ~31u);
    }
#endif
#endif
}

/* ---- rasterizers by their points ---- */
typedef struct { const void *ras; uint32_t hash, gen, last_pt, vol_until; uint8_t swept, nvol; } ras_t;
/* a shape that went missing from the cache is not cached again for KN_TC_VOL_FRAMES << (times it went missing, at
 * most 4): the reels' spokes once they turn, an icon that blinks; a shape that changed once comes back */
#define VOL(e)    ((e)->vol_until && (int32_t)(frame_no - (e)->vol_until) < 0)
static ras_t rtab[KN_TC_RAS] kn_farbss;
static ras_t *rlast;
static uint32_t gen_next = 1, frame_no;
static uint8_t rfull;
#define FNV(h, v) ((h) = ((h) ^ (uint32_t)(v)) * 0x01000193u)
static ras_t *ras_find(const void *ras, int make)
{
    if (rlast && rlast->ras == ras) return rlast;
    uint32_t i = ((uint32_t)(uintptr_t)ras >> 2) * 0x9E3779B1u >> 23;   /* 9 bits: KN_TC_RAS */
    for (int n = 0; n < KN_TC_RAS; n++, i = (i + 1) & (KN_TC_RAS - 1)) {
        ras_t *e = &rtab[i];
        if (e->ras == ras) return rlast = e;
        if (!e->ras) {
            if (!make) return 0;
            if (n > KN_TC_RAS / 2) { rfull = 1; return 0; }
            e->ras = ras; e->hash = 0x811C9DC5u; e->gen = gen_next++; e->swept = 0; e->vol_until = 0; e->nvol = 0;
            return rlast = e;
        }
    }
    rfull = 1;
    return 0;
}
void tc_point(const void *ras, int x, int y)
{
    if (!ENABLED || !kn_tc_on || CUR_SCREEN != KN_TC_SCREEN) return;   /* points are tracked on the tape page only */
    ras_t *e = ras_find(ras, 1);
    if (!e) return;
    if (e->swept) { e->hash = 0x811C9DC5u; e->gen = gen_next++; e->swept = 0; }   /* AGG: a point after a sweep resets */
    FNV(e->hash, x); FNV(e->hash, y);
    e->last_pt = frame_no;
}

/* ---- the frame ---- */
enum { M_OFF, M_BUILD, M_RESTORE };
typedef struct {
    uint32_t id, color, gen;
    int16_t b[4];                               /* device box x0, y0, x1, y1 (inclusive) */
    void *ras, *rend;
    int16_t dx, dy;
    uint8_t kind, flags;
} op_t;
#define F_L       1                             /* in the cache (skipped in a restore) */
#define F_NOREPLAY 2                            /* cannot be drawn again at the frame's end */
#define F_UNDER   4                             /* a moving op's box meets an earlier moving op: never cacheable here */
volatile uint32_t kn_tc_why[6];                 /* drops: main rasterizer, dim / dotted, cells rebuilt, no scratch,
                                                   overflow, foreign */
volatile uint32_t kn_tc_cyc[6];                 /* core cycles: moving ops' kernels in restores, cached ops' first
                                                   kernel in builds, other ops in builds, skipped ops' close-and-sort,
                                                   the restore copy, the frame-end repair */
volatile uint32_t kn_tc_mv[7];                 /* restores: moving ops' kernel cycles by why they are not cached: a
                                                   glyph, the main rasterizer, a shape marked moving, a shape with new
                                                   points, changed since the last frame, under an earlier moving op, other */
volatile uint32_t kn_tc_dbg_other;
volatile uint32_t kn_tc_cdbg[4];                /* cells read, cells outside the op's box, rows going back, runs */             /* ops through another row buffer on the display's rows */
volatile uint32_t kn_tc_dbg[9];                 /* GS_VERIFY: the first stale frame (frame, ops, repairs, L ops, hits,
                                                   screen, misc, first byte); its two pictures stay in cache / ref */
static op_t ops[KN_TC_OPS];
static uint32_t prev_ids[KN_TC_OPS] kn_farbss, set[2048] kn_farbss;
static uint32_t Lid[KN_TC_OPS] kn_farbss;
static int16_t Lbox[KN_TC_OPS][4] kn_farbss;
static uint8_t Lmain[KN_TC_OPS] kn_farbss, Lhit[KN_TC_OPS] kn_farbss;
static void *Lras[KN_TC_OPS] kn_farbss;
static int nops, nprev, Ln, Lp;
/* where this frame's moving ops drew: 8 x 8 px tiles, a word of 25 bits per tile row (50 rows) */
static uint32_t nonl[H / 8];
static int nnonl;
/* .. and their boxes (the tiles are coarser for small draws: an op meets the moving ones only when both say so) */
#define NBOX 64
static int16_t nbox[NBOX][4];
static int nnbox;
static int16_t rep[KN_TC_REPAIR][4];
static int nrep;
static uint8_t mode, active, prev_ok, cache_ok, rebuild, overflow, foreign, misc, verify, rep_run;
static uint32_t last_build, miss_run, miss_cy;
static uint32_t mvol_until[H / 8][W / 8] kn_farbss;              /* main-rasterizer ops not cached in this tile until */
static uint8_t mvol_n[H / 8][W / 8] kn_farbss;
static int mvol(const int16_t *b)                                /* 1: a tile of the box is still marked */
{
    for (int r = b[1] >> 3; r <= b[3] >> 3; r++)
        for (int t = b[0] >> 3; t <= b[2] >> 3; t++)
            if (mvol_until[r][t] && (int32_t)(frame_no - mvol_until[r][t]) < 0) return 1;
    return 0;
}
static void *cur_buf, *main_ras;
static rbuf_t *rbuf;
static uint8_t **rows;                           /* the display buffer's row table (the renderer's) */
static uint8_t *alt_rows[H];                     /* the same rows in another buffer */
static uint32_t vcount;

static int meets(const int16_t *a, const int16_t *b)
{
    return a[0] <= b[2] && b[0] <= a[2] && a[1] <= b[3] && b[1] <= a[3];
}
static void grow(int16_t *a, const int16_t *b)
{
    if (b[0] < a[0]) a[0] = b[0];
    if (b[1] < a[1]) a[1] = b[1];
    if (b[2] > a[2]) a[2] = b[2];
    if (b[3] > a[3]) a[3] = b[3];
}
static uint32_t tile_bits(int x0, int x1)
{
    x0 = x0 < 0 ? 0 : x0 >> 3; x1 = x1 > W - 1 ? (W - 1) >> 3 : x1 >> 3;
    return x1 < x0 ? 0 : (uint32_t)((2u << x1) - (1u << x0));
}
static void nbox_add(const int16_t *b)
{
    if (nnbox < NBOX) { for (int k = 0; k < 4; k++) nbox[nnbox][k] = b[k]; nnbox++; }
    else grow(nbox[NBOX - 1], b);
}
static void nonl_add(const int16_t *b)                           /* a box */
{
    uint32_t m = tile_bits(b[0], b[2]);
    for (int r = b[1] >> 3; r <= b[3] >> 3; r++) nonl[r] |= m;
    nnonl = 1;
}
/* an op just drawn: its cells, as the sweep left them (sorted by row then column: [ras + 0x18] = cell pointers, [ras + 0xC]
 * of them; a cell is int16 x, y, ..), give each row's first and last pixel, a pixel of margin for the AA; tiles from
 * those, so a long diagonal line marks the tiles along it, not its whole box. Host builds and an op without the sorted
 * list use the box. */
static void nonl_cells(const op_t *o)
{
    nbox_add(o->b);
#ifndef OP1_HOST
    /* small draws (glyphs, short lines): their box is close enough */
    if ((uint32_t)(o->b[2] - o->b[0] + 1) * (uint32_t)(o->b[3] - o->b[1] + 1) < 1536u) { nonl_add(o->b); return; }
    const uint8_t *R = (const uint8_t *)o->ras;
    const int16_t *const *c = *(const int16_t *const *const *)(R + 0x18);
    uint32_t n = *(const uint32_t *)(R + 0xC);
    if (c && n && !(*(const uint32_t *)(R + 0x38) & 3)) {            /* closed (bit 0) and sorted (bit 1), 0x01914A9C */
        int y = c[0][1], x0 = c[0][0], x1 = x0;
        const int16_t *bx = (const int16_t *)(R + 0x30);
        for (uint32_t i = 1; i <= n; i++) {
            const int16_t *e = i < n ? c[i] : 0;
            kn_tc_cdbg[0]++;
            if (e && (e[0] < bx[0] || e[0] > bx[2] || e[1] < bx[1] || e[1] > bx[3])) kn_tc_cdbg[1]++;
            if (e && e[1] < y) kn_tc_cdbg[2]++;
            if (e && e[1] == y) { if (e[0] < x0) x0 = e[0]; if (e[0] > x1) x1 = e[0]; continue; }
            int16_t b[4] = { (int16_t)(x0 + o->dx - 1), (int16_t)(y + o->dy - 1), (int16_t)(x1 + o->dx + 1), (int16_t)(y + o->dy + 1) };
            if (b[1] < 0) b[1] = 0;
            if (b[3] > H - 1) b[3] = H - 1;
            if (b[1] <= b[3] && b[3] >= 0 && b[1] <= H - 1) { nonl_add(b); kn_tc_cdbg[3]++; }
            if (!e) break;
            y = e[1]; x0 = x1 = e[0];
        }
        return;
    }
#endif
    nonl_add(o->b);
}
static int nonl_meets(const int16_t *b)
{
    if (!nnonl) return 0;
    uint32_t m = tile_bits(b[0], b[2]);
    int r = b[1] >> 3;
    for (; r <= b[3] >> 3; r++) if (nonl[r] & m) break;
    if (r > b[3] >> 3) return 0;
    for (int i = 0; i < nnbox; i++) if (meets(nbox[i], b)) return 1;
    return 0;
}
static void rep_add(const int16_t *b)
{
    for (int i = 0; i < nrep; i++) if (meets(rep[i], b)) { grow(rep[i], b); return; }
    if (nrep < KN_TC_REPAIR) { for (int k = 0; k < 4; k++) rep[nrep][k] = b[k]; nrep++; }
    else grow(rep[KN_TC_REPAIR - 1], b);
}
static int rep_meets(const int16_t *b)
{
    for (int i = 0; i < nrep; i++) if (meets(rep[i], b)) return 1;
    return 0;
}
static int in_set(uint32_t id)
{
    uint32_t i = (id * 0x9E3779B1u) >> 21;
    for (int n = 0; n < 2048; n++, i = (i + 1) & 2047) {
        if (set[i] == id) return 1;
        if (!set[i]) return 0;
    }
    return 0;
}
static uint16_t set_used[KN_TC_OPS] kn_farbss;                 /* the slots filled last time: cleared one by one */
static int nset;
static void set_build(void)
{
    for (int k = 0; k < nset; k++) set[set_used[k]] = 0;
    nset = 0;
    for (int k = 0; k < nprev; k++) {
        uint32_t id = prev_ids[k], i = (id * 0x9E3779B1u) >> 21;
        while (set[i] && set[i] != id) i = (i + 1) & 2047;
        if (!set[i]) { set[i] = id; set_used[nset++] = (uint16_t)i; }
    }
}
/* the renderer's rows pointed at another buffer for one call */
static void alt_build(const uint8_t *base)
{
    for (int y = 0; y < H; y++) alt_rows[y] = (uint8_t *)base + (rows[y] - (uint8_t *)cur_buf);
}
static void call(const op_t *o, const uint8_t *color)
{
    if (o->kind == KN_TC_GLYPH) GLYPH(o->ras, o->rend, color, o->dx, o->dy);
    else SWEEP(o->ras, o->rend, color);
}
static void call_alt(const op_t *o, const uint8_t *color)
{
    rbuf_t *rb = *(rbuf_t **)o->rend;                     /* the raster's row buffer, or another one on the same rows */
    void *b0 = rb->buf;
    uint8_t **r0 = rb->rows;
    rb->buf = alt_rows[0]; rb->rows = alt_rows;
    call(o, color);
    rb->buf = b0; rb->rows = r0;
}

int tc_frame_start(void *raster, void *buf)
{
    active = 0; kn_tc_build = 0;
    if (!ENABLED) return 0;
    frame_no++;
    uint8_t *r = (uint8_t *)raster;
    rbuf_t *rb = (rbuf_t *)(r + 0x10);
    if (!kn_tc_on || !cache || CUR_SCREEN != KN_TC_SCREEN || *(void **)(r + 0x28) != rb || !ONLY_TAPE()
#ifndef OP1_HOST
        || BUF_BYTES != FRAME_BYTES
#endif
        ) {
        prev_ok = 0; cache_ok = 0;
        return 0;
    }
    uint8_t **rw = rb->rows;
    if (!rw || rw[0] != (uint8_t *)buf || rw[1] - rw[0] != STRIDE || rb->h != H) {
        prev_ok = 0; cache_ok = 0;
        return 0;
    }
    active = 1; cur_buf = buf; rbuf = rb; rows = rw; main_ras = r + 0x30;
    nops = 0; nrep = 0; miss_cy = 0;
    if (nnonl) { for (int r = 0; r < H / 8; r++) nonl[r] = 0; nnonl = 0; }
    nnbox = 0; Lp = 0; overflow = 0; foreign = 0; misc = 0; verify = 0;
    kn_tc_stat.frames++;
    if (rfull) { for (int i = 0; i < KN_TC_RAS; i++) rtab[i].ras = 0; rlast = 0; rfull = 0; prev_ok = 0; cache_ok = 0; }
    if (!prev_ok) mode = M_OFF;
    else if (!cache_ok || (rebuild && frame_no - last_build >= KN_TC_BUILD_GAP) || rebuild > 1) mode = M_BUILD;
    else mode = M_RESTORE;
    if (mode == M_BUILD) {
        set_build();
        CLEAN(cache); MDMA_ZERO(cache);
        alt_build(cache);
        Ln = 0; rebuild = 0; kn_tc_build = 1;
        kn_tc_stat.builds++;
        return 0;
    }
    if (mode == M_OFF) { kn_tc_stat.off++; return 0; }
    set_build();
    for (int k = 0; k < Ln; k++) Lhit[k] = 0;
    kn_tc_stat.restores++;
#ifdef GS_VERIFY
    if (ref && !kn_tc_stat.stale && !(++vcount % KN_TC_VERIFY_N)) {   /* after a stale frame the pair is kept */
        verify = 1;
        CLEAN(ref); MDMA_ZERO(ref);
        alt_build(ref);
    }
#endif
    (void)vcount;
    uint32_t c0 = CY();
    MDMA_COPY(buf, cache);
    kn_tc_cyc[4] += CY() - c0;
    return 1;
}

int tc_draw(int kind, void *ras, void *rend, const uint8_t *color, int dx, int dy)
{
    if (!active) return 0;
    const rbuf_t *rb = *(rbuf_t **)rend;
    if (rb != rbuf) {                                             /* another row buffer: ours when it is the display's rows */
        if (!rb || !rb->rows) return 0;
        if (rb->rows[0] != (uint8_t *)cur_buf) {
            if (rb->rows[0] >= (uint8_t *)cur_buf && rb->rows[0] < (uint8_t *)cur_buf + FRAME_BYTES) foreign = 1;
            return 0;                                             /* an offscreen target */
        }
        if (rb->rows != rows) {
            for (int y = 0; y < H; y += 57) if (rb->rows[y] != rows[y]) { foreign = 1; return 0; }
            if (rb->h != H) { foreign = 1; return 0; }
        }
        kn_tc_dbg_other++;
    }
    const uint8_t *R = (const uint8_t *)ras;
    if (!*(const uint32_t *)(R + 0xC)) return 0;                  /* no cells: draws nothing */
    const int16_t *bx = (const int16_t *)(R + 0x30);
    if (bx[0] > bx[2] || bx[1] > bx[3]) return 0;
    if (nops >= KN_TC_OPS) { overflow = 1; return 0; }
    op_t *o = &ops[nops++];
    int x0 = bx[0] + dx - 1, y0 = bx[1] + dy - 1, x1 = bx[2] + dx + 1, y1 = bx[3] + dy + 1;   /* 1 px for the AA */
    o->b[0] = (int16_t)(x0 < 0 ? 0 : x0); o->b[1] = (int16_t)(y0 < 0 ? 0 : y0);
    o->b[2] = (int16_t)(x1 > W - 1 ? W - 1 : x1); o->b[3] = (int16_t)(y1 > H - 1 ? H - 1 : y1);
    ras_t *e = ras_find(ras, 0);
    uint32_t id = 0x811C9DC5u;
    FNV(id, kind); FNV(id, (uintptr_t)ras); FNV(id, e ? e->hash : 0); FNV(id, *(const uint32_t *)(R + 0xC));
    FNV(id, *(const uint32_t *)(R + 0x30)); FNV(id, *(const uint32_t *)(R + 0x34));
    o->color = (uint32_t)color[0] | (uint32_t)color[1] << 8 | (uint32_t)color[2] << 16 | (uint32_t)color[3] << 24;
    FNV(id, o->color); FNV(id, (uintptr_t)rend); FNV(id, dx); FNV(id, dy);
    if (!id) id = 1;
    o->id = id; o->kind = (uint8_t)kind; o->ras = ras; o->rend = rend; o->dx = (int16_t)dx; o->dy = (int16_t)dy;
    o->gen = e ? e->gen : 0;
    int is_main = ras == main_ras;
    o->flags = is_main ? F_NOREPLAY : 0;
    if (e) e->swept = 1;
    if (mode == M_OFF) return 0;
    if (mode == M_BUILD) {
        int cand = kind == KN_TC_SWEEP && (is_main ? kn_tc_main != 0 && !mvol(o->b) : !(e && (VOL(e) || frame_no - e->last_pt < KN_TC_QUIET)))
                   && in_set(id) && !nonl_meets(o->b);
        uint32_t c0 = CY();
        call(o, color);
        kn_tc_cyc[cand ? 1 : 2] += CY() - c0;
        if (cand) {
            call_alt(o, color);
            Lid[Ln] = id; Lras[Ln] = ras; Lmain[Ln] = (uint8_t)is_main;
            for (int k = 0; k < 4; k++) Lbox[Ln][k] = o->b[k];
            Ln++; o->flags |= F_L; kn_tc_stat.build_l++;
        } else nonl_cells(o);
        return 1;
    }
    /* restore: the next L op, or one a little later (the ones between went missing) */
    int q = -1;
    if (Lp < Ln && Lid[Lp] == id) q = Lp;
    else for (int k = Lp + 1; k < Ln && k < Lp + 64; k++) if (Lid[k] == id) { q = k; break; }
    if (q >= 0) {
        for (int k = Lp; k < q; k++) rep_add(Lbox[k]);
        Lp = q + 1;
        if (nonl_meets(o->b)) rep_add(o->b);                     /* under an earlier moving op: the cache is wrong here */
        o->flags |= F_L; Lhit[q] = 1; kn_tc_stat.hits++;
        if (verify) call_alt(o, color);
        else if (is_main) RAS_UNBUILD(ras);                 /* its cells go at the next path: no sort */
        else { uint32_t c0 = CY(); CLOSE_SORT(ras); kn_tc_cyc[3] += CY() - c0; }
        return 1;
    }
    if (nonl_meets(o->b)) o->flags |= F_UNDER;
    kn_tc_stat.moving++;
    uint32_t c0 = CY();
    call(o, color);
    nonl_cells(o);
    uint32_t dc = CY() - c0;
    kn_tc_cyc[0] += dc;
    int why = kind == KN_TC_GLYPH ? 0 : is_main && !kn_tc_main ? 1 : e && VOL(e) ? 2 : e && !is_main && frame_no - e->last_pt < KN_TC_QUIET ? 3
              : !in_set(id) ? (is_main ? 1 : 4) : (o->flags & F_UNDER) ? 5 : 6;
    kn_tc_mv[why] += dc;
    if (why == 6) miss_cy += dc;
    if (verify) call_alt(o, color);
    return 1;
}
void tc_misc(void)
{
    if (!active) return;
    static const int16_t all[4] = { 0, 0, W - 1, H - 1 };
    misc = 1;
    if (nops >= KN_TC_OPS) { overflow = 1; return; }
    op_t *o = &ops[nops++];
    for (int k = 0; k < 4; k++) o->b[k] = all[k];
    o->id = 0xD1D0u + (uint32_t)nops; o->flags = F_NOREPLAY; o->kind = 0;
    if (mode != M_OFF) { nonl_add(all); nbox_add(all); }
}
void tc_foreign(void) { if (active) foreign = 1; }

static void save_ids(void)
{
    nprev = nops;
    for (int k = 0; k < nops; k++) prev_ids[k] = ops[k].id;
}
/* the repair: every op of this frame that meets a repair box, drawn again in order into the scratch (cleared in the
 * boxes), then the boxes copied into the display buffer. 0 = not possible (an op that cannot be drawn again). */
static int repair(uint8_t *buf)
{
    for (int k = 0; k < nops; k++) {
        const op_t *o = &ops[k];
        if (!rep_meets(o->b)) continue;
        if (o->flags & F_NOREPLAY) { kn_tc_why[o->kind ? 0 : 1]++; return 0; }
        ras_t *e = ras_find(o->ras, 0);
        if ((e ? e->gen : 0) != o->gen) { kn_tc_why[2]++; return 0; }   /* its cells were rebuilt since */
    }
    uint8_t *s = kn_gs_scratch();
    if (!s) { kn_tc_why[3]++; return 0; }
    for (int i = 0; i < nrep; i++)
        for (int y = rep[i][1]; y <= rep[i][3]; y++) {
            uint16_t *p = (uint16_t *)(s + y * STRIDE);
            for (int x = rep[i][0]; x <= rep[i][2]; x++) p[x] = 0;
        }
    alt_build(s);
    for (int k = 0; k < nops; k++) {
        const op_t *o = &ops[k];
        if (!rep_meets(o->b)) continue;
        uint8_t c[4] = { (uint8_t)o->color, (uint8_t)(o->color >> 8), (uint8_t)(o->color >> 16), (uint8_t)(o->color >> 24) };
        call_alt(o, c);
        kn_tc_stat.repair_ops++;
    }
    for (int i = 0; i < nrep; i++)
        for (int y = rep[i][1]; y <= rep[i][3]; y++) {
            uint16_t *d = (uint16_t *)(buf + y * STRIDE);
            const uint16_t *p = (const uint16_t *)(s + y * STRIDE);
            for (int x = rep[i][0]; x <= rep[i][2]; x++) d[x] = p[x];
        }
    return 1;
}
int tc_frame_end(uint32_t buf)
{
    if (!active) return 0;
    active = 0;
    if (mode == M_OFF) { prev_ok = !overflow; save_ids(); return 0; }
    if (mode == M_BUILD) {
        if (overflow || foreign) { cache_ok = 0; prev_ok = 0; kn_tc_stat.aborted++; return 0; }
        WRITEBACK(cache);
        cache_ok = 1; last_build = frame_no; miss_run = 0; rep_run = 0;
        save_ids(); prev_ok = 1;
        return 0;
    }
    uint8_t *b = (uint8_t *)cur_buf;                               /* = buf (the host test's pointers are 64-bit) */
    (void)buf;
    for (int k = Lp; k < Ln; k++) rep_add(Lbox[k]);                /* L ops that never came */
    int drop = 0;
    if (overflow || foreign) { drop = 1; if (overflow) { kn_tc_stat.overflow++; kn_tc_why[4]++; } else { kn_tc_stat.foreign++; kn_tc_why[5]++; } }
    else if (nrep) {
        /* what went missing or got covered: mark its shape's rasterizer as moving (never cached again) */
        for (int k = 0; k < Ln; k++)
            if (!Lmain[k] && !Lhit[k]) {
                ras_t *e = ras_find(Lras[k], 1);
                if (e && !VOL(e)) {
                    e->vol_until = frame_no + (KN_TC_VOL_FRAMES << (e->nvol < 4 ? e->nvol : 4));
                    if (!e->vol_until) e->vol_until = 1;
                    if (e->nvol < 255) e->nvol++;
                    kn_tc_stat.volatile_marks++;
                }
            }
        uint32_t c0 = CY();
        if (repair(b)) kn_tc_stat.repairs++;
        else drop = 1;
        kn_tc_cyc[5] += CY() - c0;
    }
    if (drop) {
        kn_tc_stat.drops++;
        gs_buf_invalid(b);
        cache_ok = 0;
        /* main-rasterizer lines here changed under the cache (a clip growing in REC, lanes starting to scroll): keep
         * them out of it for a while, as missing shapes are */
        if (!overflow && !foreign)
            for (int i = 0; i < nrep; i++)
                for (int r = rep[i][1] >> 3; r <= rep[i][3] >> 3; r++)
                    for (int t = rep[i][0] >> 3; t <= rep[i][2] >> 3; t++) {
                        uint8_t *nt = &mvol_n[r][t];
                        mvol_until[r][t] = frame_no + (KN_TC_VOL_FRAMES << (*nt < 4 ? *nt : 4));
                        if (*nt < 255) (*nt)++;
                    }
    } else if (nrep) {
        if (++rep_run >= 2) rebuild = 2;                         /* a change that stays: build at once */
        else rebuild = 1;
    } else rep_run = 0;
#ifdef GS_VERIFY
    if (verify) {
        if (drop || misc) kn_tc_stat.verify_na++;
        else {
            uint32_t bad = 0, first = 0xFFFFFFFFu;
            for (int y = 0; y < H; y++) {
                const uint32_t *p = (const uint32_t *)(b + y * STRIDE), *q = (const uint32_t *)(ref + y * STRIDE);
                for (int x = 0; x < W / 2; x++) if (p[x] != q[x]) { if (!bad) first = (uint32_t)(y * STRIDE + x * 4); bad++; }
            }
            kn_tc_stat.verified++;
            if (bad) {
                if (!kn_tc_stat.stale) {                         /* keep the first stale pair: display -> cache, ref stays */
                    uint8_t *s = cache;                          /* (the cache is not used again: kn_tc_on = 0 below) */
                    for (uint32_t i = 0; i < FRAME_BYTES / 4; i++) ((uint32_t *)s)[i] = ((const uint32_t *)b)[i];
                    kn_tc_dbg[0] = frame_no; kn_tc_dbg[1] = (uint32_t)nops; kn_tc_dbg[2] = (uint32_t)nrep;
                    kn_tc_dbg[3] = (uint32_t)Ln; kn_tc_dbg[4] = (uint32_t)Lp; kn_tc_dbg[5] = CUR_SCREEN;
                    kn_tc_dbg[6] = misc; kn_tc_dbg[7] = (uint32_t)(uintptr_t)ref; kn_tc_dbg[8] = (uint32_t)(uintptr_t)s;
                    kn_tc_on = 0;                                /* stock drawing from here: nothing writes scratch / ref */
                }
                kn_tc_stat.stale++; kn_tc_stat.stale_bytes += bad; kn_tc_stat.stale_first = first;
            }
        }
    }
#endif
    /* draws that stay the same but are not in the cache (e.g. the reels stopped): build again when they add up */
    uint32_t area = 0;
    for (int k = 0; k < nops; k++) {
        const op_t *o = &ops[k];
        if (!(o->flags & (F_L | F_UNDER)) && o->kind == KN_TC_SWEEP && in_set(o->id) && (kn_tc_main || o->ras != main_ras)) {
            ras_t *e = ras_find(o->ras, 0);
            if (e && (VOL(e) || frame_no - e->last_pt < KN_TC_QUIET) && o->ras != main_ras) continue;
            area += (uint32_t)(o->b[2] - o->b[0] + 1) * (uint32_t)(o->b[3] - o->b[1] + 1);
        }
    }
    if (area >= KN_TC_MISS_AREA || miss_cy >= KN_TC_MISS_CY) { if (++miss_run >= KN_TC_MISS_RUN) { rebuild = 1; miss_run = 0; kn_tc_stat.missed++; } }
    else miss_run = 0;
    save_ids();
    prev_ok = !overflow;
    return drop;
}
