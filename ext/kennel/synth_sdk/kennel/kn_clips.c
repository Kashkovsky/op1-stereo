/*
 * Clip rows per track, for tape undo (op1_feature_tape.h op1_tape_clips_get / op1_tape_clips_set): a snapshot of a
 * track's clips and a replace-all, through R246's own clip pool calls so the pool and tape.db stay in step.
 *
 * R246 (docs/firmware/tape.md "Clip pool", Clips.cpp): the pool (tape_clips_instance 0x0195BBB4, 0x01AA8D70) holds 512
 * records of {channel, start, stop} (12 bytes), then has_clip u8[512] at +0x1800 and the free count at +0x1A00.
 * tape_clips_remove_channel 0x0195D688 (pool, channel) deletes a track's rows (pool flags, DELETE FROM clips queued
 * for the background file job); tape_clips_add 0x0195CCEC (pool, &{channel, start, stop}) takes the lowest free id and
 * queues INSERT INTO clips. tape_clips_add panics on a range it does not accept (start < 0, stop <= start, shorter
 * than the minimum clip length at 0x01AA7360, start > 0xF23F9F, stop > 0xF23FA0), so every range is checked here first.
 * Main loop only; refused while recording or while R246's clipboard queue has commands.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#pragma GCC optimize("no-tree-loop-distribute-patterns")          /* the firmware has no memcpy / memset */
#include "../op1_feature_tape.h"

#define POOL_MAX 512
#ifdef OP1_HOST                                         /* harness/clips_test.c */
void *host_clips_instance(void);
void host_clips_remove_channel(void *pool, int ch);
int host_clips_add2(void *pool, const int32_t *clip);
void host_clips_remove_id(void *pool, int id);
extern int32_t host_min_clip, host_run, host_clip_cons2, host_clip_prod2;
#define CLIPS_INSTANCE   host_clips_instance
#define CLIPS_REMOVE_CH  host_clips_remove_channel
#define CLIPS_ADD        host_clips_add2
#define CLIPS_REMOVE_ID  host_clips_remove_id
#define MIN_CLIP         host_min_clip
#define TAPE_RUN         host_run
#define CLIP_CONS        host_clip_cons2
#define CLIP_PROD        host_clip_prod2
#else
#define CLIPS_INSTANCE   ((void *(*)(void))0x0195BBB4)
#define CLIPS_REMOVE_CH  ((void (*)(void *, int))0x0195D688)
#define CLIPS_ADD        ((int (*)(void *, const int32_t *))0x0195CCEC)
#define CLIPS_REMOVE_ID  ((void (*)(void *, int))0x0195D5F8)          /* (pool, id): the lift command's row removal */
#define MIN_CLIP         (*(volatile int32_t *)0x01AA7360)
#define TAPE_RUN         (*(volatile int32_t *)0xFF802960)
#define CLIP_CONS        (*(volatile int32_t *)0x01AA7330)
#define CLIP_PROD        (*(volatile int32_t *)0x01AA7334)
#endif
#define REC(pool, id)    ((const int32_t *)((const uint8_t *)(pool) + (id) * 12))
#define HAS(pool, id)    (((const uint8_t *)(pool))[0x1800 + (id)])
#define FREE_N(pool)     (*(const int32_t *)((const uint8_t *)(pool) + 0x1A00))

int op1_tape_clips_get(int track, op1_tape_clip *out, int max)
{
    if (track < 0 || track > 3) return -1;
    const void *pool = CLIPS_INSTANCE();
    int n = 0;
    for (int id = 0; id < POOL_MAX; id++) {
        if (!HAS(pool, id) || REC(pool, id)[0] != track) continue;
        op1_tape_clip c = { REC(pool, id)[1], REC(pool, id)[2] };
        if (n < max && out) {                           /* insertion by start */
            int k = n;
            while (k > 0 && out[k - 1].start > c.start) { out[k] = out[k - 1]; k--; }
            out[k] = c;
        } else if (out && max > 0 && c.start < out[max - 1].start) {
            int k = max - 1;                            /* full: keep the first `max` by start */
            while (k > 0 && out[k - 1].start > c.start) { out[k] = out[k - 1]; k--; }
            out[k] = c;
        }
        n++;
    }
    return n;
}

int op1_tape_clips_set(int track, const op1_tape_clip *clips, int n)
{
    if (track < 0 || track > 3 || n < 0 || (n && !clips) || TAPE_RUN == 1 || CLIP_CONS != CLIP_PROD) return -1;
    int32_t min = MIN_CLIP;
    for (int i = 0; i < n; i++) {                       /* what tape_clips_add accepts without a panic */
        int32_t a = clips[i].start, b = clips[i].stop;
        if (a < 0 || b <= a || b - a < min || a > 0xF23F9F || b > 0xF23FA0) return -1;
    }
    void *pool = CLIPS_INSTANCE();
    int mine = op1_tape_clips_get(track, 0, 0);
    if (FREE_N(pool) + mine < n) return -1;             /* not enough rows once the track's own are gone */
    CLIPS_REMOVE_CH(pool, track);
    for (int i = 0; i < n; i++) {
        int32_t c[3] = { track, clips[i].start, clips[i].stop };
        if (CLIPS_ADD(pool, c) < 0) return -1;
    }
    return 0;
}

/* Linked pairs (kennel/kn_tape.c pair_lift, inside R246's lift command): the track's clips without [start, stop), as a
 * lift of that range leaves them. A clip inside goes (R246's row removal by id, as the lift command does), one across
 * an end keeps its part outside when that part is at least the minimum clip length. No queue check: it runs inside the
 * clipboard command. Returns 0 when every clip is cut, 1 when one is left as it is (no free row for its two parts), -1
 * while recording (nothing cut). */
int kn_clips_cut(int track, int32_t start, int32_t stop)
{
    if (track < 0 || track > 3 || stop <= start || TAPE_RUN == 1) return -1;
    void *pool = CLIPS_INSTANCE();
    const int32_t min = MIN_CLIP;
    int left = 0;
    for (int id = 0; id < POOL_MAX; id++) {
        if (!HAS(pool, id) || REC(pool, id)[0] != track) continue;
        const int32_t a = REC(pool, id)[1], b = REC(pool, id)[2];
        if (b <= start || a >= stop) continue;
        const int keep_l = start - a >= min, keep_r = b - stop >= min;
        if (keep_l + keep_r > FREE_N(pool) + 1) { left = 1; continue; }   /* no row for the parts: left as it is */
        CLIPS_REMOVE_ID(pool, id);
        if (keep_l) { const int32_t c[3] = { track, a, start }; CLIPS_ADD(pool, c); }
        if (keep_r) { const int32_t c[3] = { track, stop, b }; CLIPS_ADD(pool, c); }
        id = -1;                                        /* the rows moved: from the start (parts never match again) */
    }
    return left;
}
/* the longest clip of the track that holds pos (start <= pos <= stop), 0 none (kennel/kn_pairs.c: the lift key) */
int32_t kn_clip_len_at(int track, int32_t pos)
{
    if (track < 0 || track > 3) return 0;
    const void *pool = CLIPS_INSTANCE();
    int32_t len = 0;
    for (int id = 0; id < POOL_MAX; id++)
        if (HAS(pool, id) && REC(pool, id)[0] == track && REC(pool, id)[1] <= pos && pos <= REC(pool, id)[2] &&
            REC(pool, id)[2] - REC(pool, id)[1] > len) len = REC(pool, id)[2] - REC(pool, id)[1];
    return len;
}
