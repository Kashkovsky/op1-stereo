/* A model of R246's tape record routine, tape_record_block at L1 0xFFA06334, written from the disassembly of an L1
 * dump taken from a running unit (docs/stereo/r246-record-storage.md section 1, "The per-block write").
 *
 * Not TE code and not bit-exact with the unit: the 16-tap interpolation kernel here is our own, because R246's
 * coefficient table is TE data, and the gain and level arithmetic is written in C rather than in the routine's
 * fractional multiplies. What the model is faithful to is the routine's *state*: the five stages in the order the
 * routine runs them, and every word and byte it keeps between calls. That is what the test needs, because it
 * compares a pair run of kennel/kn_rec.c against two mono runs of this same model: a word kn_rec.c forgets to put
 * back changes the model's output, whatever the kernel is.
 *
 *   m_run         0xFF802960  1 while recording
 *   m_sel         0xFF802964  the track the routine writes (kn_rec.c's one per-lane input)
 *   m_rate        0xFF802968  the signed transport rate, negated when both m_neg bytes are set
 *   m_head        0xFF802974  the head, 1/64 sample
 *   m_written     0xFF80298C  the position already written, 1/64 sample
 *   m_lvl[2]      0xFF8029DC  the tape level, previous then current (the transport's own pair)
 *   m_gain[2]     0xFF8029E0  the record gain target, current then previous (this routine's pair)
 *   m_ext[2]      0xFF8029E4  the take's extent, min and max
 *   m_win[82]     0xFF8029F4  18 samples of filter history then the block's 64 gain-ramped samples
 *   m_started     0x018C17D8  take started
 *   m_phase       0x018C17DC  the resampler's phase accumulator
 *   m_dir         0x018C17E0  the direction latch, +0x800 or -0x800
 *   m_node        0x018C17EC  the cache node under the record head (here its index + 1; 0 is none,
 *                             as R246's null pointer is)
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef MODEL_R246_REC_H
#define MODEL_R246_REC_H
#include <stdint.h>
#include <string.h>

#define M_CHUNK   0x8000                        /* samples per lane per chunk */
#define M_NODES   8
#define M_LANES   4
#define M_WIN     82                            /* int16 at 0xFF8029F4 (18 history + 64 block) */
#define M_TAIL    18                            /* the ones at 0xFF802A74 that the next block starts from */
#define M_OUT_MAX 600                           /* R246's tape_write_linear_buffer */

/* a cache node: the header fields the routine touches, and four lanes of audio */
typedef struct { uint8_t loaded, flush; uint16_t dirty; int32_t chunk, first; int16_t *d; } m_node;

typedef struct {
    m_node n[M_NODES];
    int16_t audio[M_NODES][M_LANES * M_CHUNK];
} m_tape;

/* --- the routine's own state --- */
typedef struct {
    uint32_t run, sel;
    int32_t rate, head, written;
    uint8_t neg[2];
    int16_t lvl[2], gain[2];
    int32_t ext[2];
    int16_t win[M_WIN];
    uint8_t started;
    int32_t phase, dir;
    uint32_t node;                              /* index + 1 into tape->n; 0: look one up */
    uint8_t loop_on;
    int32_t loop_in, loop_out;
    m_tape *tape;
    uint16_t seam;                              /* the seam-rebuild mask 0x018C17F2 */
    int32_t lookups, panics;                    /* lookups: 0x01A54D5C calls; panics: the resampler's assert */
} m_rec;

extern m_rec m_r;

static inline int16_t m_sat(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static inline void m_ext_add(int32_t p)         /* 0x01A54BB4: widen a min and a max */
{
    if (p < 0) p = 0;
    if (p < m_r.ext[0]) m_r.ext[0] = p;
    if (p > m_r.ext[1]) m_r.ext[1] = p;
}
static inline void m_ext_reset(void) { m_r.ext[0] = 0x7FFFFFFF; m_r.ext[1] = (int32_t)0x80000000; }

static inline uint32_t m_lookup(int32_t pos)    /* 0x01A54D5C: the chunk's node, or none */
{
    m_r.lookups++;
    const int32_t c = pos >> 15;
    for (int i = 0; i < M_NODES; i++) if (m_r.tape->n[i].chunk == c) return (uint32_t)i + 1;
    return 0;
}
static inline m_node *m_cur_node(void) { return m_r.node ? &m_r.tape->n[m_r.node - 1] : 0; }

/* Our own 16-tap, 64-phase kernel, Q14: a bell whose taps sum to 1 << 14, shifted by one tap as the phase runs
 * 0 to 64. R246's own table is TE data and is not here. Taps 1..7 reach back into the history, so a block's output
 * depends on the previous block's tail, as the routine's does. */
static inline int32_t m_coef(int tap, int phase)
{
    static const int32_t w[17] = { 0, 16, 64, 160, 384, 896, 1792, 2816, 4128, 2816, 1792, 896, 384, 160, 64, 16, 0 };
    return (w[tap] * (64 - phase) + w[tap + 1] * phase) >> 6;
}
static inline int32_t m_win_at(int32_t k)       /* the FIR's base is 0xFF8029E4, eight samples below the window */
{
    const int32_t i = k - 8;
    return i >= 0 && i < M_WIN ? m_r.win[i] : 0;
}

/* R246's tape_record_block. bus: 64 int16. */
static inline void m_rec_block(void *busp)
{
    const int16_t *bus = (const int16_t *)busp;
    const int16_t gain_from = m_r.gain[0];
    m_r.gain[1] = gain_from;                                        /* entry: W[0xFF8029E2] = W[0xFF8029E0] */
    const int st_in = m_r.started != 0;
    int st = st_in;
    if (m_r.run == 1) {
        if (!st_in) {                                               /* a take's first block */
            m_ext_reset();
            m_ext_add(m_r.written >> 6);
            m_r.gain[0] = 0x7FFF;
            m_r.node = 0;
            m_r.started = 1;
            st = 1;
        }
    } else if (st_in) {                                             /* the stop block: one more, fading out */
        m_r.gain[0] = 0;
        m_r.started = 0;
        st = 0;
    } else {                                                        /* idle: only the written position follows */
        int32_t w = m_r.head - m_r.dir;
        m_r.written = w < 0 ? 0 : w;
        return;
    }

    int32_t rate = m_r.rate;
    if (m_r.neg[1] && m_r.neg[0]) rate = -rate;
    int32_t latch = m_r.dir;
    if (rate <= 0) {
        if (latch != -0x800) { latch = -0x800; m_r.dir = latch; int32_t w = m_r.head + 0x800; m_r.written = w < 0 ? 0 : w; }
    } else {
        if (latch != 0x800) { latch = 0x800; m_r.dir = latch; int32_t w = m_r.head - 0x800; m_r.written = w < 0 ? 0 : w; }
    }
    int32_t e = m_r.head - latch;
    if (e < 0) e = 0;
    const int32_t end = e >> 6, start = m_r.written >> 6;
    const int32_t count = end - start;
    if (st && m_r.node) m_cur_node()->flush = 1;
    if (!count) return;

    /* the filter window: the previous block's tail becomes the history, then the gain-ramped bus */
    memmove(m_r.win, m_r.win + (M_WIN - M_TAIL), M_TAIL * sizeof m_r.win[0]);
    int32_t g = ((int32_t)m_r.lvl[0] * gain_from) >> 15;
    const int32_t gend = ((int32_t)m_r.lvl[1] * m_r.gain[0]) >> 15;
    const int32_t inc = (gend - g) >> 6;
    for (int i = 0; i < 64; i++) { m_r.win[M_TAIL + i] = m_sat((bus[i] * g) >> 15); g += inc; }

    /* resample count samples out of the window, scaled by the tape level */
    const int32_t n = count < 0 ? -count : count;
    if (n < 0 || n > M_OUT_MAX) { m_r.panics++; return; }           /* R246 freezes on the crash screen here */
    static int16_t out[M_OUT_MAX];
    int32_t ph = m_r.phase - 0x1000;
    const int32_t step = (0x1280 - ph) / n;
    for (int32_t j = 0; j < n; j++) {
        ph += step;
        const int32_t idx = ph >> 6, frac = ph & 63;
        int64_t acc = 0;
        for (int tap = 0; tap < 16; tap++) acc += (int64_t)m_coef(tap, frac) * m_win_at(idx + tap);
        out[j] = m_sat((int32_t)(((acc >> 14) * m_r.lvl[1]) >> 15));
    }
    m_r.phase = ph;

    /* the lane write: each sample into lane m_sel of the chunk's node, overdubbed and saturated */
    const int32_t len = m_r.loop_out - m_r.loop_in;
    int32_t cur = count < 0 ? end : start;
    int32_t si = count < 0 ? n - 1 : 0;
    const int32_t sd = count < 0 ? -1 : 1;
    if (m_r.loop_on && len > 0) { if (cur < m_r.loop_in) cur += len; else if (cur >= m_r.loop_out) cur -= len; }
    for (int32_t j = 0; j < n; ) {
        if (!m_r.node) m_r.node = m_lookup(cur);
        m_node *e = m_cur_node();
        if (e) {
            const int32_t off = cur - e->first;
            if (off < 0 || off >= M_CHUNK) {                        /* left the chunk: flush it and look up again */
                e->flush = 1; m_r.node = 0;
                continue;                                           /* the same sample, into the next node */
            }
            if (!e->loaded) {                                       /* R246 drops the rest of the block */
                cur = end;
                const int32_t o = end - e->first;
                if (o < 0 || o >= M_CHUNK) m_r.node = 0;
                break;
            }
            m_ext_add(cur);
            int16_t *d = e->d + (int32_t)(m_r.sel & 3) * M_CHUNK + off;
            *d = m_sat(*d + out[si]);
            e->dirty |= (uint16_t)(1u << (m_r.sel & 3));
        }
        si += sd;
        cur++;
        j++;
        if (m_r.loop_on && len > 0 && cur >= m_r.loop_out) cur -= len;
    }
    m_ext_add(cur);
    m_r.seam |= (uint16_t)(1u << (m_r.sel & 3));                    /* 0x01A53F7C: a mask, no audio */
    m_r.written = end << 6;
}

/* --- the tape --- */
static inline void m_tape_init(m_tape *t, int32_t first_chunk, int unloaded)
{
    memset(t, 0, sizeof *t);
    for (int i = 0; i < M_NODES; i++) {
        t->n[i].chunk = first_chunk + i;
        t->n[i].first = (first_chunk + i) * M_CHUNK;
        t->n[i].loaded = i != unloaded;
        t->n[i].d = t->audio[i];
    }
}
static inline int16_t *m_lane(m_tape *t, int node, int lane) { return t->audio[node] + lane * M_CHUNK; }
static inline int m_lane_eq(m_tape *a, int la, m_tape *b, int lb)
{
    for (int i = 0; i < M_NODES; i++)
        if (memcmp(m_lane(a, i, la), m_lane(b, i, lb), M_CHUNK * sizeof(int16_t))) return 0;
    return 1;
}
static inline int m_lane_silent(m_tape *t, int lane)
{
    for (int i = 0; i < M_NODES; i++)
        for (int32_t k = 0; k < M_CHUNK; k++) if (m_lane(t, i, lane)[k]) return 0;
    return 1;
}
#endif
