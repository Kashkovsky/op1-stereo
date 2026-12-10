/* STEFAN's tm_record as shipped in 3.3.2 (tape/tm.c at edaf462), renamed: the reference stefan_rec_test.c holds an
 * unlinked take to, bit for bit. Included after tape/tm.c, whose statics it uses. Not built into the firmware.
 * Copyright (C) 2026 Hundekraft, xoza. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
static void ref_tm_record_332(const volatile int16_t *bus)
{
    const int t = tm_sel & 3;
    for (int k = 0; k < pend_n; k++) *pend_d[k] = pend_v[k];    /* last block's samples into our copy (after this block's playback) */
    pend_n = 0;
    if (MODE != 1) { rec_on = 0; return; }
    SEL_TRACK = t;                                               /* R246 closes the take onto this track */
    if (!rec_on) { rec_on = 1; rec_end = 0; rec_fade = 0; RANGE_RST(); }
    const int64_t step = rec_step[t], lo = rec_lo[t], hi = rec_hi[t];
    if (!step || rec_end) return;
    const int full = hi - lo >= (int64_t)(TM_CHUNKS * CHUNK) << 32;   /* no own loop */
    const int32_t lvl = REC_LEVEL < 0 ? 0 : REC_LEVEL;
    int32_t in[65];
    for (int i = 0; i < 64; i++) {                               /* level, fade-in over the first block */
        int32_t s = bus[i] * lvl >> 15;
        if (rec_fade < 0x7FFF) { s = s * rec_fade >> 15; rec_fade = (int16_t)(rec_fade + 512 > 0x7FFF ? 0x7FFF : rec_fade + 512); }
        in[i] = s;
    }
    in[64] = in[63];
    const int64_t ast = step < 0 ? -step : step;
    const uint32_t inv = (uint32_t)((((uint64_t)1 << 47) / (uint64_t)ast));   /* 2^15 / |step| in samples, Q32 -> frac Q15 */
    int64_t h = rec_h0[t];
    int32_t first = -1, last = -1;
    static int32_t box_sum; static int box_n;
    static int16_t recip[33];                                    /* 2^15 / k */
    if (!recip[1]) for (int k = 1; k <= 32; k++) recip[k] = (int16_t)(k == 1 ? 32767 : 32768 / k);
    const uint8_t *e = 0; int32_t ec = -1; int16_t *slot_d = 0;
    for (int i = 0; i < 64; i++) {
        const int64_t h1 = h + step;
        int32_t n = step > 0 ? (int32_t)((h + 0xFFFFFFFFLL) >> 32) : (int32_t)(h >> 32);
        int crossed = 0;
        for (int g = 0; g < 8; g++) {                            /* the integer positions crossed (at most 8: up to 4x + slack) */
            const int64_t nq = (int64_t)n * ((int64_t)1 << 32);   /* (n < 0 at 0:00 in reverse: no negative shift) */
            if (step > 0 ? nq >= h1 : nq <= h1) break;
            int32_t pn = n;
            crossed = 1;
            int64_t q = (int64_t)pn * ((int64_t)1 << 32);
            if (q >= hi || q < lo) {
                if (full) { rec_end = 1; break; }                /* the tape end */
                if (q >= hi) pn -= (int32_t)((hi - lo) >> 32); else pn += (int32_t)((hi - lo) >> 32);
            }
            int32_t v;
            if (ast < ((int64_t)1 << 32)) {                      /* slower than 1x: the mean of the input since the last
                                                                  * position (box filter: no aliasing from the compression) */
                v = box_n ? (box_sum + in[i]) * recip[box_n + 1 > 32 ? 32 : box_n + 1] >> 15 : in[i];
                box_sum = 0; box_n = 0;
            } else {
                const uint32_t fr = (uint32_t)(((uint64_t)(step > 0 ? nq - h : h - nq) >> 17) * inv >> 15) & 0x7FFF;
                v = in[i] + ((in[i + 1] - in[i]) * (int32_t)fr >> 15);
            }
            const int32_t c = pn >> 15;
            if (c != ec) {                                       /* R246's clip cache entry of this chunk, our slot */
                ec = c; e = CLIP_IDX && c >= 0 && c < TM_CHUNKS ? CLIP_IDX[c] : 0;   /* (a loop out from before the clamp) */
                if (!(e && e[0] && *(const int16_t *)(e + 6) == c)) { e = 0; if (c >= 0 && c < TM_CHUNKS) QUEUE_CLIP(c); }
                const int s = c >= 0 && c < TM_CHUNKS ? map[t][c] - 1 : -1;
                slot_d = s >= 0 && slot[s].state == 2 ? slot[s].data : 0;
            }
            if (e) {
                int16_t *d = (int16_t *)(*(uint8_t *const *)(e + 0x10) + t * 0x10000) + (pn & (CHUNK - 1));
                int32_t o = *d + v; o = o > 32767 ? 32767 : o < -32768 ? -32768 : o;
                *d = (int16_t)o;
                if (slot_d && pend_n < PEND_MAX) { pend_d[pend_n] = &slot_d[pn & (CHUNK - 1)]; pend_v[pend_n++] = (int16_t)o; }
                ((volatile uint8_t *)e)[2] = 1; *(volatile uint16_t *)(e + 4) |= (uint16_t)(1u << t);
                if (first < 0) first = pn;
                last = pn;
                tm_rec_written++;
            } else tm_rec_missed++;
            n += step > 0 ? 1 : -1;
        }
        if (rec_end) break;
        if (!crossed && ast < ((int64_t)1 << 32)) { box_sum += in[i]; if (box_n < 31) box_n++; }   /* waits for the next position */
        h = h1;
        if ((h >= hi || h < lo) && full) { rec_end = 1; break; }
        if (h >= hi) h -= hi - lo; else if (h < lo) h += hi - lo;
    }
    if (first >= 0) { RANGE_ADD(first); RANGE_ADD(last); }
    for (int k = 0; k < 2 && !rec_end; k++) {                    /* ahead (not past the tape ends) */
        const int32_t c = ((int32_t)(h >> 32) >> 15) + (k ? (step < 0 ? -1 : 1) : 0);
        if (c >= 0 && c < TM_CHUNKS) QUEUE_CLIP(c);
    }
}
