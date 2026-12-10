/* Host test: tape edits on linked track pairs (kennel/kn_tape.c hooks, kennel/kn_clips.c kn_clips_cut).
 * A small model of R246 stands in for the firmware: the tape file (four tracks), the clip pool, the clipboard and its
 * queue, and the clipboard service's lift (command 2) and drop (command 0) as the disassembly shows them (header and
 * slots set, kn_clip_lift with the slot table, the clip row removed by id; the dropped clip's row added through
 * kn_clip_drop_add, then the slot's audio written over the track). Checks are on what a user of the tape sees: each
 * track's samples and clip rows, the edit events undo records, and that no byte outside the edit's ranges changes.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#pragma clang diagnostic ignored "-Wunknown-pragmas"
#include "../../ext/kennel/synth_sdk/kennel/kn_tape.c"
#undef CLIPS_ADD
#undef CLIP_CONS
#undef CLIP_PROD
#include "../../ext/kennel/synth_sdk/kennel/kn_clips.c"
#include "../../ext/kennel/synth_sdk/kennel/kn_pairs.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the model ---- */
#define NS 0xF28000                                       /* samples per track file */
static int16_t *file;                                     /* 4 tracks, NS each */
int32_t host_track_base[4] = { 0, NS * 2, NS * 4, NS * 6 }, host_run, host_tape_fd = 3, host_track, host_pos_q6;
static int32_t fpos;
int32_t host_lseek(int fd, int32_t off, int whence) { (void)fd; fpos = whence ? fpos + off : off; return fpos; }
int host_read(int fd, void *dst, int len) { (void)fd; memcpy(dst, (uint8_t *)file + fpos, (size_t)len); fpos += len; return len; }
static int write_fails;                                  /* the next tape file write is refused */
int host_write(int fd, const void *src, int len)
{
    (void)fd;
    if (write_fails) { write_fails = 0; return -1; }
    memcpy((uint8_t *)file + fpos, src, (size_t)len); fpos += len; return len;
}
static int16_t *trk(int t) { return file + (size_t)t * NS; }

static uint8_t pool[0x1A04];
int32_t host_min_clip = 0xDC8, host_clip_cons2, host_clip_prod2;
#define P_REC(id) ((int32_t *)(pool + (id) * 12))
#define P_HAS(id) (pool[0x1800 + (id)])
#define P_FREE (*(int32_t *)(pool + 0x1A00))
void *host_clips_instance(void) { return pool; }
int host_clips_add2(void *p, const int32_t *c)
{
    (void)p;
    for (int id = 0; id < 512; id++) if (!P_HAS(id)) { memcpy(P_REC(id), c, 12); P_HAS(id) = 1; P_FREE--; return id; }
    return -1;
}
int host_clips_add(void *inst, void *clip) { return host_clips_add2(inst, (const int32_t *)clip); }
void host_clips_remove_id(void *p, int id) { (void)p; if (P_HAS(id)) { P_HAS(id) = 0; P_FREE++; } }
void host_clips_remove_channel(void *p, int ch) { for (int id = 0; id < 512; id++) if (P_HAS(id) && P_REC(id)[0] == ch) host_clips_remove_id(p, id); }
static int find_clip(int t, int32_t pos)                  /* the clip holding pos */
{
    for (int id = 0; id < 512; id++) if (P_HAS(id) && P_REC(id)[0] == t && P_REC(id)[1] <= pos && pos < P_REC(id)[2]) return id;
    return -1;
}
int host_clips_split(int t, int32_t pos, int flag)
{
    (void)flag;
    const int id = find_clip(t, pos);
    if (id < 0 || pos - P_REC(id)[1] < host_min_clip || P_REC(id)[2] - pos < host_min_clip) return 0;
    const int32_t c[3] = { t, pos, P_REC(id)[2] };
    P_REC(id)[2] = pos;
    host_clips_add2(pool, c);
    return 1;
}
int host_clips_join(int t, int32_t pos)
{
    int a = -1, b = -1;
    for (int id = 0; id < 512; id++) if (P_HAS(id) && P_REC(id)[0] == t) { if (P_REC(id)[2] == pos) a = id; if (P_REC(id)[1] == pos) b = id; }
    if (a < 0 || b < 0) return 0;
    P_REC(a)[2] = P_REC(b)[2];
    host_clips_remove_id(pool, b);
    return 1;
}
static int clips_of(int t, int32_t (*out)[2])             /* by start */
{
    int n = 0;
    for (int id = 0; id < 512; id++) if (P_HAS(id) && P_REC(id)[0] == t) { out[n][0] = P_REC(id)[1]; out[n][1] = P_REC(id)[2]; n++; }
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && out[j - 1][0] > out[j][0]; j--) { int32_t x0 = out[j][0], x1 = out[j][1]; out[j][0] = out[j - 1][0]; out[j][1] = out[j - 1][1]; out[j - 1][0] = x0; out[j - 1][1] = x1; }
    return n;
}

#define CB_SAMPLES 0x3C8FE8                               /* R246's clipboard buffer; then a guard the test fills */
int16_t *host_cb_slots[4], host_cb_buf[CB_SAMPLES + 64];
int32_t host_cb_channel = -1, host_cb_kind, host_clipq[16 * 8], host_clip_cons, host_clip_prod, host_clip_len;
int host_clip_lift(int ch, int32_t start, int32_t stop, int16_t **slots)   /* R246's lift: audio out, zeros in, the
                                                          * sample at stop too (0x01A548CA: R5 = stop + 1) */
{
    memcpy(slots[ch], trk(ch) + start, (size_t)(stop - start + 1) * 2);
    memset(trk(ch) + start, 0, (size_t)(stop - start + 1) * 2);
    return 0;
}
static int guard_kept(void) { for (int i = CB_SAMPLES; i < CB_SAMPLES + 64; i++) if (host_cb_buf[i] != 0x5A5A) return 0; return 1; }
int host_clip_lift_all(int32_t a, int32_t b, void *h) { (void)a; (void)b; (void)h; return 0; }
int host_clip_service(void)                               /* R246's audio_clipboard_service, commands 0 and 2 */
{
    while (host_clip_cons != host_clip_prod) {
        int32_t *e = &host_clipq[(host_clip_cons & 15) * 8];
        if (e[0] == 2) {
            const int ch = e[1]; const int32_t a = e[2], b = e[3], id = e[6];
            host_clip_cons = (host_clip_cons + 1) & 15;   /* popped */
            for (int t = 0; t < 4; t++) host_cb_slots[t] = 0;
            host_cb_slots[ch] = host_cb_buf; host_cb_channel = ch; host_clip_len = b - a; host_cb_kind = 1;
            kn_clip_lift(ch, a, b, host_cb_slots);
            if (id >= 0) host_clips_remove_id(pool, id);
        } else if (e[0] == 0) {
            const int dst = e[1]; const int32_t at = e[2];
            int32_t clip[3] = { host_track, at, at + host_clip_len };
            if (clip[2] - clip[1] < host_min_clip) {      /* the clip constructor 0x0195C078: a short clip gets the
                                                          * minimum length, and one past the tape end moves back */
                clip[2] = clip[1] + host_min_clip;
                if (clip[2] > 0xF23FA0) { clip[1] -= clip[2] - 0xF23FA0; clip[2] = 0xF23FA0; }
            }
            kn_clip_drop_add(pool, clip);
            memcpy(trk(dst) + at, host_cb_slots[host_cb_channel], (size_t)host_clip_len * 2);
            host_clip_cons = (host_clip_cons + 1) & 15;
        } else host_clip_cons = (host_clip_cons + 1) & 15;
    }
    return 0;
}
static void put(int cmd, int ch, int32_t a, int32_t b, int32_t id, int32_t slide)
{
    int32_t *e = &host_clipq[(host_clip_prod & 15) * 8];
    memset(e, 0, 32); e[0] = cmd; e[1] = ch; e[2] = a; e[3] = b; e[6] = id; e[7] = slide;
    host_clip_prod = (host_clip_prod + 1) & 15;
}
static void queue(int cmd, int ch, int32_t a, int32_t b, int32_t id) { put(cmd, ch, a, b, id, 0); kn_clip_service(); }
static void lift(int ch, int32_t pos) { const int id = find_clip(ch, pos); queue(2, ch, P_REC(id)[1], P_REC(id)[2], id); }
static void drop(int ch, int32_t at) { host_track = ch; queue(0, ch, at, 0, -1); }
static void slide(int ch, int32_t pos, int32_t to)        /* R246's clip slide: a queued lift (0x01A57E80), then a drop
                                                          * flagged as a slide (0x019ACFDE); the lift key never sees it */
{
    const int id = find_clip(ch, pos);
    host_track = ch;
    put(2, ch, P_REC(id)[1], P_REC(id)[2], id, 0);
    put(0, ch, to, 0, -1, 1);
    kn_clip_service();
}

/* events undo would see */
static struct { int op, track, before; int32_t start, stop; } ev[64];
static int nev;
void kn_event(int id, int32_t arg)
{
    if (id != OP1_EV_TAPE_EDIT || nev >= 64) return;
    const op1_tape_edit_t *e = op1_tape_edit_now(arg);
    ev[nev].op = OP1_TAPE_EDIT_OP(arg); ev[nev].track = OP1_TAPE_EDIT_TRACK(arg); ev[nev].before = OP1_TAPE_EDIT_BEFORE(arg);
    ev[nev].start = e->start; ev[nev].stop = e->stop; nev++;
}
static int has_ev(int op, int track, int before, int32_t a, int32_t b)
{
    for (int i = 0; i < nev; i++) if (ev[i].op == op && ev[i].track == track && ev[i].before == before && ev[i].start == a && ev[i].stop == b) return 1;
    return 0;
}
static int ev_on(int track) { int n = 0; for (int i = 0; i < nev; i++) n += ev[i].track == track; return n; }
static int one_step(void)                                 /* no before after an after: undo's step can't close between
                                                          * (OP1_EV_TAPE_DRAINED follows an after event) */
{
    int after = 0;
    for (int i = 0; i < nev; i++) { if (ev[i].before && after) return 0; after |= !ev[i].before; }
    return 1;
}

/* the rest of the core's host stand-ins */
uint8_t *host_cache_head, *host_rec_node; volatile uint8_t host_disk_active;
void host_metro_render(void) {}
int host_tape_service(int a) { (void)a; return 0; }
void host_tape_draw(void *s, int d) { (void)s; (void)d; }
void host_stock_erase(void) {}
void host_tape_pre(void *s) { (void)s; }
void *host_lookup_orig(int32_t p, int32_t *d) { (void)p; (void)d; return 0; }
void host_key_down(const op1_note *n, int p) { (void)n; (void)p; }
void host_key_up(const op1_note *n) { (void)n; }
void host_extent_reset(void) {}
int host_disk_toggle(int a) { (void)a; return 0; }
void host_delay_ms(int ms) { (void)ms; }
void host_invalidate(uint32_t a, uint32_t b) { (void)a; (void)b; }
void du_service(void) {}
int kn_feature_count(void) { return 0; }
const op1_feature_t *kn_feature_at(int i) { (void)i; return 0; }
uint8_t host_shift;
static int toasts;
static const char *last_toast = "";
void host_dispatch_key(int c, int p) { (void)c; (void)p; }
void op1_toast(const char *t) { last_toast = t; toasts++; }
int32_t op1_setting_get(const char *f, const char *k, int32_t d) { (void)f; (void)k; return d; }
void op1_setting_set(const char *f, const char *k, int32_t v) { (void)f; (void)k; (void)v; }
int op1_tape_current(void) { return 0; }
static int stefan;
int op1_tape_stefan(void) { return stefan; }
int op1_tape_transport(void) { return OP1_TAPE_STOPPED; }
volatile uint8_t kn_rec_lanes;                           /* the lanes the take's writer wrote */
int kn_rec_hook(int o, int on) { (void)o; (void)on; return 0; }   /* kennel/kn_rec.c (pairs_mix_test.c checks it) */
int op1_tape_track(void) { return host_track; }
int32_t op1_tape_pos_get(void) { return host_pos_q6 >> 6; }

/* ---- scenarios ---- */
static int16_t *shadow;                                   /* the file as each step expects it */
static void sync_shadow(void) { memcpy(shadow, file, (size_t)NS * 8); }
static int same_outside(int t, int32_t a, int32_t b)      /* track t equals the shadow outside [a, b) */
{
    return !memcmp(trk(t), shadow + (size_t)t * NS, (size_t)a * 2) &&
           !memcmp(trk(t) + b, shadow + (size_t)t * NS + b, (size_t)(NS - b) * 2);
}
static int16_t pat(int t, int32_t i) { return (int16_t)(1000 * (t + 1) + (i * 7 + t * 13) % 997); }
static void record(int t, int32_t a, int32_t b)           /* a take: audio and its clip */
{
    for (int32_t i = a; i < b; i++) trk(t)[i] = pat(t, i);
    const int32_t c[3] = { t, a, b };
    host_clips_add2(pool, c);
}
static int is(int t, int32_t a, int32_t n, int st, int32_t from)   /* track t [a, a + n) holds st's pattern from `from` */
{
    for (int32_t i = 0; i < n; i++) if (trk(t)[a + i] != (st < 0 ? 0 : pat(st, from + i))) return 0;
    return 1;
}
static void reset(void)
{
    memset(file, 0, (size_t)NS * 8); memset(pool, 0, sizeof pool); P_FREE = 512;
    host_cb_kind = 0; host_cb_channel = -1; host_clip_len = 0; nev = 0; toasts = 0;
    for (int i = CB_SAMPLES; i < CB_SAMPLES + 64; i++) host_cb_buf[i] = 0x5A5A;
    kn_pair_clip_forget(); kn_pair_link = 0;
}

int main(void)
{
    file = calloc((size_t)NS * 4, 2); shadow = calloc((size_t)NS * 4, 2);
    const int32_t A = 100000, B = 160000, AT = 400000, L = B - A;
    int32_t cl[8][2];

    /* 1. unlinked: a lift and a drop on track 1 leave track 2 alone, byte for byte, and say nothing about it */
    reset(); record(0, A, B); record(1, A, B); sync_shadow();
    lift(0, A + 10);
    CHECK(is(0, A, L, -1, 0) && same_outside(0, A, B), "unlinked lift: track 1 range zeroed, rest kept");
    CHECK(!memcmp(trk(1), shadow + NS, (size_t)NS * 2), "unlinked lift: track 2 untouched");
    CHECK(clips_of(1, cl) == 1 && ev_on(1) == 0, "unlinked lift: track 2's clip and no event");
    drop(0, AT);
    CHECK(is(0, AT, L, 0, A) && !memcmp(trk(1), shadow + NS, (size_t)NS * 2), "unlinked drop: track 1 only");

    /* 2. linked 1 + 2: lift on track 1 lifts track 2 the same range, with its own before / after events */
    reset(); record(0, A, B); record(1, A, B); record(2, A, B); sync_shadow();
    kn_pair_link = 1;
    lift(0, A + 10);
    CHECK(is(0, A, L, -1, 0) && is(1, A, L, -1, 0), "pair lift: both ranges zeroed");
    CHECK(same_outside(0, A, B) && same_outside(1, A, B), "pair lift: nothing outside the range");
    CHECK(!memcmp(trk(2), shadow + 2 * (size_t)NS, (size_t)NS * 2) && clips_of(2, cl) == 1, "pair lift: track 3 untouched");
    CHECK(clips_of(0, cl) == 0 && clips_of(1, cl) == 0, "pair lift: both clips gone");
    CHECK(has_ev(OP1_TAPE_LIFT, 1, 1, A, B) && has_ev(OP1_TAPE_LIFT, 1, 0, A, B), "pair lift: track 2's events");
    {   int i0 = -1, i1 = -1; for (int i = 0; i < nev; i++) { if (ev[i].track == 0 && ev[i].before && i0 < 0) i0 = i; if (ev[i].track == 1 && ev[i].before && i1 < 0) i1 = i; }
        CHECK(i0 >= 0 && i1 > i0, "track 1's before first, then track 2's (one undo step)"); }
    sync_shadow();
    drop(0, AT);
    CHECK(is(0, AT, L, 0, A) && is(1, AT, L, 1, A), "pair drop: L on track 1, R on track 2");
    CHECK(same_outside(0, AT, AT + L) && same_outside(1, AT, AT + L), "pair drop: nothing outside the range");
    CHECK(clips_of(0, cl) == 1 && cl[0][0] == AT && cl[0][1] == AT + L && clips_of(1, cl) == 1 && cl[0][0] == AT && cl[0][1] == AT + L,
          "pair drop: a clip on both");
    CHECK(has_ev(OP1_TAPE_DROP, 1, 1, AT, AT + L) && has_ev(OP1_TAPE_DROP, 1, 0, AT, AT + L), "pair drop: track 2's events");
    /* the same pair lift dropped again, from the even side (STEFAN can select it): left stays left */
    sync_shadow();
    drop(1, AT + 2 * L);
    CHECK(is(0, AT + 2 * L, L, 0, A) && is(1, AT + 2 * L, L, 1, A), "drop on the even side: still L on 1, R on 2");
    drop(0, AT + 3 * L);                                  /* and back on the odd side: the swap is remembered */
    CHECK(is(0, AT + 3 * L, L, 0, A) && is(1, AT + 3 * L, L, 1, A), "drop on the odd side again: L on 1, R on 2");

    /* 3. a mono lift (track 3, unlinked) dropped on the linked pair: the same audio on both (centred) */
    lift(2, A + 10);
    sync_shadow();
    drop(0, AT + 4 * L);
    CHECK(is(0, AT + 4 * L, L, 2, A) && is(1, AT + 4 * L, L, 2, A), "mono drop on a pair: both tracks");
    CHECK(same_outside(1, AT + 4 * L, AT + 5 * L), "mono drop on a pair: track 2 only in range");

    /* 3b. a pair lift shorter than the minimum clip dropped at the tape end: R246's row moves back to fit, its audio
     *     stays at the drop position. The partner's audio lands where the selected track's does, its row as R246's */
    {   const int32_t S = 2000, END = 0xF23FA0, AT2 = END - 1000;
        reset(); record(0, A, A + S); record(1, A, A + S); kn_pair_link = 1;
        lift(0, A + 10);
        sync_shadow(); nev = 0;
        drop(0, AT2);
        CHECK(is(0, AT2, S, 0, A) && is(1, AT2, S, 1, A), "short drop at the end: both sides at the drop position");
        CHECK(same_outside(1, AT2, AT2 + S), "short drop at the end: track 2 nothing outside");
        CHECK(clips_of(1, cl) == 1 && cl[0][0] == END - host_min_clip && cl[0][1] == END && clips_of(0, cl) == 1 &&
              cl[0][0] == END - host_min_clip, "short drop at the end: both rows as R246 built them");
        CHECK(has_ev(OP1_TAPE_DROP, 1, 1, AT2, AT2 + S) && has_ev(OP1_TAPE_DROP, 0, 1, AT2, AT2 + S), "short drop at the end: events alike"); }

    /* 4. the partner's clips are cut to the range: parts outside kept, short parts dropped */
    reset(); record(0, A, B); record(1, A - 20000, B + 100); sync_shadow();
    kn_pair_link = 1;
    lift(0, A + 10);
    CHECK(clips_of(1, cl) == 1 && cl[0][0] == A - 20000 && cl[0][1] == A, "partner cut: the part before kept, the short part after dropped");
    CHECK(is(1, A - 20000, 20000, 1, A - 20000) && is(1, B + 1, 99, 1, B + 1) && trk(1)[B] == 0,
          "partner cut: audio outside the range kept (R246's lift zeros the sample at stop too)");

    /* 4b. a partner clip the cut has to leave (no free row for its two parts), or a cut refused (recording): the
     *     audio is lifted, the row stays over it, and a toast says so */
    reset(); record(0, A, B); record(1, A - 20000, B + 20000); kn_pair_link = 1;
    for (int id = 0; id < 512; id++) if (!P_HAS(id)) { P_HAS(id) = 1; P_REC(id)[0] = 3; P_REC(id)[1] = 0; P_REC(id)[2] = 0; P_FREE--; }
    lift(0, A + 10);
    CHECK(is(1, A, L, -1, 0) && clips_of(1, cl) == 1 && cl[0][0] == A - 20000 && cl[0][1] == B + 20000, "no row for the parts: the clip kept");
    CHECK(toasts == 1 && !strcmp(last_toast, "linked lift: track 2 clips kept"), "no row for the parts: said so (%d)", toasts);
    reset(); record(2, A, B); record(3, A, B); kn_pair_link = 2; host_run = 1;
    lift(2, A + 10);
    CHECK(clips_of(3, cl) == 1 && toasts == 1 && !strcmp(last_toast, "linked lift: track 4 clips kept"), "the cut refused: said so");
    host_run = 0;
    reset(); record(0, A, B); record(1, A - 20000, B + 20000); kn_pair_link = 1;
    lift(0, A + 10);
    CHECK(clips_of(1, cl) == 2 && toasts == 0, "rows free: both parts, no toast");

    /* 5. split and join (scissors / Shift + scissors) on a pair; the loop splits (flag 1) are not repeated */
    reset(); record(0, A, B); record(1, A, B); kn_pair_link = 1;
    kn_tape_split(0, A + 20000, 0);
    CHECK(clips_of(0, cl) == 2 && clips_of(1, cl) == 2 && cl[1][0] == A + 20000, "split on both");
    CHECK(ev_on(0) == 2 && ev_on(1) == 2 && one_step(), "split on both: one undo step");
    nev = 0;
    kn_tape_join(0, A + 20000);
    CHECK(clips_of(0, cl) == 1 && clips_of(1, cl) == 1, "join on both");
    CHECK(ev_on(0) == 2 && ev_on(1) == 2 && one_step(), "join on both: one undo step");
    nev = 0;
    kn_tape_split(0, A + 30000, 1);
    CHECK(clips_of(0, cl) == 2 && clips_of(1, cl) == 1 && ev_on(1) == 0, "a loop split (flag 1) is the caller's, per track");
    kn_pair_link = 0;
    kn_tape_split(1, A + 30000, 0);
    CHECK(clips_of(1, cl) == 2 && clips_of(0, cl) == 2, "unlinked split: one track");

    /* 6. a pair lift over 45 s lifts the selected track only, and says so; the lift key refuses it first */
    reset(); record(0, 0, 0x1E47F4 + 10); record(1, 0, 0x1E47F4 + 10); sync_shadow(); kn_pair_link = 1;
    lift(0, 10);
    CHECK(toasts == 1 && !memcmp(trk(1), shadow + NS, (size_t)NS * 2) && clips_of(1, cl) == 1, "over 45 s: track 2 kept");
    reset(); record(0, 0, 0x1E47F4 + 10); record(1, 0, 0x1E47F4 + 10); kn_pair_link = 1; host_track = 0; host_pos_q6 = 50 << 6;
    CHECK(kn_pair_key(0x0A, 1, 1) == 1 && toasts == 1 && kn_pair_key(0x0A, 0, 1) == 1, "lift key refused over 45 s");
    record(0, 0x200000, 0x210000); host_pos_q6 = 0x200100 << 6;
    CHECK(kn_pair_key(0x0A, 1, 1) == 0 && kn_pair_key(0x0A, 0, 1) == 0, "lift key passes a short clip");

    /* 6b. exactly 45 s: R246's lift takes one sample more than the clip, so a side does not fit. One side only, and
     * nothing past the clipboard; a sample shorter is a pair lift whose sides are whole */
    {   const int32_t H = 0x1E47F4;
        reset(); record(0, 0, H); record(1, 0, H); sync_shadow(); kn_pair_link = 1;
        lift(0, 10);
        CHECK(toasts == 1 && !memcmp(trk(1), shadow + NS, (size_t)NS * 2) && clips_of(1, cl) == 1, "45 s: track 2 kept");
        CHECK(guard_kept() && !kn_pair_clip_side(1), "45 s: nothing written past the clipboard");
        reset(); record(0, 0, H); record(1, 0, H); kn_pair_link = 1; host_track = 0; host_pos_q6 = 50 << 6;
        CHECK(kn_pair_key(0x0A, 1, 1) == 1 && toasts == 1 && kn_pair_key(0x0A, 0, 1) == 1, "lift key refused at 45 s");
        reset(); record(0, 0, H - 1); record(1, 0, H - 1); kn_pair_link = 1;
        lift(0, 10);
        CHECK(toasts == 0 && kn_pair_clip_side(1) && is(1, 0, H - 1, -1, 0), "a sample under 45 s: a pair lift");
        CHECK(guard_kept() && kn_pair_clip_side(1)[0] == pat(1, 0) && kn_pair_clip_side(1)[H - 2] == pat(1, H - 2) &&
              kn_pair_clip_side(0)[H - 2] == pat(0, H - 2), "a sample under 45 s: both sides whole, nothing past"); }

    /* 6c. R246's clip slide on a pair. Under 45 s both tracks move. 45 s or more only the selected track's lift fits:
     * its drop leaves track 2 byte for byte (not track 1's audio over track 2's), on this pair and the other */
    reset(); record(0, A, B); record(1, A, B); sync_shadow(); kn_pair_link = 1;
    slide(0, A + 10, AT);
    CHECK(is(0, AT, L, 0, A) && is(1, AT, L, 1, A) && is(0, A, L, -1, 0) && is(1, A, L, -1, 0), "slide on a pair: both move");
    CHECK(same_outside(0, A, AT + L) && same_outside(1, A, AT + L), "slide on a pair: nothing outside the ranges");
    {   const int32_t N = 0x1E47F4 + 5 * 44100, SL = 4410;
        reset(); record(0, 0, N); record(1, 0, N); record(2, A, B); sync_shadow(); kn_pair_link = 1;
        slide(0, 10, SL);
        CHECK(toasts == 1 && is(0, SL, N, 0, 0), "50 s slide on a pair: track 1 moves, said so");
        CHECK(!memcmp(trk(1), shadow + NS, (size_t)NS * 2) && clips_of(1, cl) == 1 && cl[0][0] == 0 && cl[0][1] == N,
              "50 s slide on a pair: track 2 untouched, its clip too");
        kn_pair_link = 3; sync_shadow();
        drop(2, AT + 0x400000);
        CHECK(is(2, AT + 0x400000, N, 0, 0) && !memcmp(trk(3), shadow + 3 * (size_t)NS, (size_t)NS * 2) && clips_of(3, cl) == 0,
              "one side of a pair dropped on the other pair: track 3 only"); }

    /* 6d. the partner's half of a drop fails (no free clip row, or the file write refused): never silently */
    reset(); record(0, A, B); record(1, A, B); kn_pair_link = 1;
    lift(0, A + 10);
    for (int id = 0; id < 511; id++) if (!P_HAS(id)) { P_HAS(id) = 1; P_REC(id)[0] = 3; P_REC(id)[1] = 0; P_REC(id)[2] = 0; P_FREE--; }
    toasts = 0;
    drop(0, AT);
    CHECK(toasts == 1 && !strcmp(last_toast, "linked drop failed on track 2") && is(1, AT, L, -1, 0),
          "no row for the partner: track 2 not written, said so");
    reset(); record(0, A, B); record(1, A, B); kn_pair_link = 1;
    lift(0, A + 10);
    toasts = 0; write_fails = 1;
    drop(1, AT);                                          /* the even side: the partner is track 1 */
    CHECK(toasts == 1 && !strcmp(last_toast, "linked drop failed on track 1"), "the partner's audio refused: said so");

    /* 7. a clipboard written by another feature (copy loop) is no pair lift any more */
    reset(); record(0, A, B); record(1, A, B); kn_pair_link = 1;
    lift(0, A + 10);
    host_cb_channel = -1;                                 /* (op1_clipboard_write: all four) */
    CHECK(!pair_clip() && !kn_pair_clip_side(1), "the pair lift is forgotten when the clipboard changes");

    /* 8. each track of a held pair lift reads its own side (op1_clipboard_slot: undo's paste / merge), after a swap too */
    reset(); record(0, A, B); record(1, A, B); kn_pair_link = 1;
    lift(0, A + 10);
    CHECK(kn_pair_clip_side(0) && kn_pair_clip_side(0)[5] == pat(0, A + 5) && kn_pair_clip_side(1)[5] == pat(1, A + 5),
          "the sides of a pair lift");
    drop(1, AT);
    CHECK(kn_pair_clip_side(0)[5] == pat(0, A + 5) && kn_pair_clip_side(1)[5] == pat(1, A + 5), "the sides after a swap");
    CHECK(!kn_pair_clip_side(2) && op1_tape_partner(0) == 1 && op1_tape_partner(2) == -1, "other tracks: none");

    /* 9. recording with STEFAN off: kennel/kn_rec.c records both tracks of a linked pair. The take still closes onto
     *    the odd track, so REC with the even one selected records the pair from the odd track, and both tracks get a
     *    before event in one undo step. */
    reset(); kn_pair_link = 1; host_track = 1; host_pos_q6 = A << 6; kn_rec_lanes = 3;
    kn_rec_start();
    CHECK(host_track == 0 && has_ev(OP1_TAPE_REC, 0, 1, A, A) && has_ev(OP1_TAPE_REC, 1, 1, A, A),
          "REC on track 2 of a pair records the pair from track 1");
    CHECK(!toasts && !kn_rec_lanes && one_step(), "STEFAN off on a pair: no toast, one undo step");
    kn_pair_link = 0; host_track = 1; nev = 0; toasts = 0;
    kn_rec_start();
    CHECK(host_track == 1 && has_ev(OP1_TAPE_REC, 1, 1, A, A) && ev_on(0) == 0 && !toasts,
          "unlinked: the selected track alone");
    {   const int32_t c[3] = { 0, A, B }; nev = 0; kn_pair_link = 1;
        kn_rec_lanes = 3;                                 /* both lanes: kennel/kn_rec.c wrote the pair */
        kn_rec_clip_add(pool, c);
        CHECK(clips_of(0, cl) == 1 && clips_of(1, cl) == 1 && has_ev(OP1_TAPE_REC, 1, 0, A, B),
              "the take's clip on both tracks"); }

    /* 10. STEFAN on: the same bookkeeping, with STEFAN's own writer (tape/tm.c). STEFAN keeps the selected track. */
    reset(); stefan = 1; kn_pair_link = 1; host_track = 1; host_pos_q6 = A << 6; kn_rec_lanes = 3;
    kn_rec_start();
    CHECK(host_track == 1 && has_ev(OP1_TAPE_REC, 1, 1, A, A) && has_ev(OP1_TAPE_REC, 0, 1, A, A) && !toasts && !kn_rec_lanes,
          "STEFAN, track 2 of a pair: its own selection, both tracks' before events");
    {   const int32_t c[3] = { 1, A, B };
        kn_rec_lanes = 3;                                 /* (STEFAN's writer) */
        kn_rec_clip_add(pool, c);
        CHECK(clips_of(0, cl) == 1 && cl[0][0] == A && cl[0][1] == B && clips_of(1, cl) == 1 && cl[0][0] == A && cl[0][1] == B &&
              has_ev(OP1_TAPE_REC, 0, 0, A, B) && has_ev(OP1_TAPE_REC, 1, 0, A, B) && one_step(), "both tracks get the take's clip"); }
    reset(); stefan = 1; kn_pair_link = 1; host_track = 0;
    kn_rec_start();
    {   const int32_t c[3] = { 0, A, B };
        kn_rec_lanes = 1;                                 /* the writer wrote one lane */
        kn_rec_clip_add(pool, c);
        CHECK(clips_of(0, cl) == 1 && clips_of(1, cl) == 0 && !has_ev(OP1_TAPE_REC, 1, 0, A, B), "a take that wrote one track: its clip only"); }
    reset(); stefan = 1; kn_pair_link = 0; host_track = 0;
    kn_rec_start();
    {   const int32_t c[3] = { 0, A, B };
        kn_rec_lanes = 1;                                 /* (STEFAN's writer: an unlinked take writes its track) */
        kn_rec_clip_add(pool, c);
        CHECK(ev_on(1) == 0 && clips_of(1, cl) == 0, "unlinked: one track"); }
    /* the clip rows follow what the take wrote, not the link at its end: a pair take whose link reads differently
     * when it closes still gets both rows, and a one-track take on a pair one */
    reset(); stefan = 1; kn_pair_link = 1; host_track = 1;
    kn_rec_start();
    {   const int32_t c[3] = { 1, A, B };
        kn_rec_lanes = 3; kn_pair_link = 0;
        kn_rec_clip_add(pool, c);
        CHECK(clips_of(0, cl) == 1 && cl[0][0] == A && cl[0][1] == B && clips_of(1, cl) == 1 && has_ev(OP1_TAPE_REC, 0, 0, A, B),
              "a pair take, the link read 0 at its end: both tracks' rows"); }
    reset(); stefan = 1; kn_pair_link = 0; host_track = 2;
    kn_rec_start();
    {   const int32_t c[3] = { 2, A, B };
        kn_rec_lanes = 4; kn_pair_link = 2;
        kn_rec_clip_add(pool, c);
        CHECK(clips_of(2, cl) == 1 && clips_of(3, cl) == 0 && ev_on(3) == 0, "a one-track take, linked at its end: one row"); }
    stefan = 0;

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    free(file); free(shadow);
    return fails != 0;
}
