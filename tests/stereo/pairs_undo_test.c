/* Host test: tape undo's own edits (undo/undo.c: bounce, merge, paste) on linked track pairs. A model of the core's
 * tape API stands in for the firmware: four track files, the clip rows, the loop and playhead, and the clipboard as
 * op1_clipboard_slot shows it (op1_feature_tape.h: a pair lift gives each track of its pair its own side). The edits
 * are asked for on undo's keys and run by its main-loop service, as on the unit. Checks are on the tracks' samples:
 * what each track holds over the edit's range, and that nothing outside it changes.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#pragma clang diagnostic ignored "-Wunknown-pragmas"
#include <stdint.h>
void *op1_raster(void);
#include "../../ext/kennel/synth_sdk/undo/undo.c"
#include "../../ext/kennel/synth_sdk/kennel/kn_pairs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the model ---- */
#define NS 0xF28000                                       /* samples per track file */
static int16_t *tape, *shadow;                            /* 4 tracks, NS each; the tape as each step expects it */
static int16_t *trk(int t) { return tape + (size_t)t * NS; }
int op1_tape_read(int t, int32_t at, int32_t len, int16_t *dst)
{
    if (t < 0 || t > 3 || at < 0 || len < 0 || at > NS - len) return -1;
    memcpy(dst, trk(t) + at, (size_t)len * 2);
    return len;
}
int op1_tape_restore(int t, int32_t at, int32_t len, const int16_t *src)
{
    if (t < 0 || t > 3 || at < 0 || len < 0 || at > NS - len) return -1;
    memcpy(trk(t) + at, src, (size_t)len * 2);
    return len;
}
int op1_tape_read_old(void *dst, int32_t at, int32_t len) { (void)dst; (void)at; (void)len; return -1; }

static op1_tape_clip clips[4][CLIPS_MAX];
static int nclips[4];
int op1_tape_clips_get(int t, op1_tape_clip *out, int max)
{
    for (int i = 0; i < nclips[t] && i < max; i++) out[i] = clips[t][i];
    return nclips[t];
}
int op1_tape_clips_set(int t, const op1_tape_clip *c, int n) { for (int i = 0; i < n; i++) clips[t][i] = c[i]; nclips[t] = n; return 0; }

static int loop_on, sel, link_now;
static int32_t loop_in, loop_out, pos;
int op1_tape_loop_get(int *on, int32_t *in, int32_t *out) { if (on) *on = loop_on; if (in) *in = loop_in; if (out) *out = loop_out; return loop_on; }
int op1_tape_loop_set(int on, int32_t in, int32_t out) { loop_on = on; loop_in = in; loop_out = out; return 0; }
int32_t op1_tape_pos_get(void) { return pos; }
int op1_tape_pos_set(int32_t s) { pos = s; return 0; }
int op1_tape_track(void) { return sel; }
int op1_tape_transport(void) { return OP1_TAPE_STOPPED; }
int op1_tape_partner(int t) { return kn_pair_partner((uint8_t)link_now, t); }
const op1_tape_edit_t *op1_tape_edit_now(int32_t arg) { (void)arg; return 0; }

/* the clipboard: a lift of one track (cb_ch), of all four (cb_ch -1), or a pair lift (cb_side: each track of cb_ch's
 * pair its own side, as kennel/kn_tape.c's kn_pair_clip_side gives it) */
#define CB_N 200000
static int cb_kind, cb_ch = -1, cb_pair;
static int32_t cb_len;
static int16_t cb_buf[4][CB_N], *cb_slot[4];
int op1_clipboard_info(int *mask, int32_t *len)
{
    if (mask) *mask = cb_kind ? (cb_ch < 0 ? 0xF : 1 << cb_ch) : 0;
    if (len) *len = cb_kind ? cb_len : 0;
    return cb_kind;
}
int16_t *op1_clipboard_slot(int ch)
{
    if (ch < 0 || ch > 3 || !cb_kind) return 0;
    if (cb_pair && (ch | 1) == (cb_ch | 1)) return cb_buf[ch];
    if (cb_ch >= 0 && cb_ch != ch) return 0;
    return cb_slot[ch];
}
int op1_clipboard_write(int m, int32_t len) { (void)m; (void)len; return -1; }
static int16_t cpat(int t, int32_t k) { return (int16_t)(300 * (t + 1) + (k * 11 + t * 7) % 1999 - 1000); }
static void clipboard(int ch, int pair, int32_t len)       /* ch -1: a lift of all four */
{
    cb_kind = 1; cb_ch = ch; cb_pair = pair; cb_len = len;
    for (int t = 0; t < 4; t++) {
        for (int32_t k = 0; k < len; k++) cb_buf[t][k] = cpat(t, k);
        cb_slot[t] = ch < 0 || t == ch ? cb_buf[t] : 0;
    }
}

/* the rest of the core's API, as far as undo uses it */
static uint8_t area_mem[(UNDO_SLOTS + 2) * CHUNK_BYTES];
void *op1_undo_area(const char *owner, uint32_t *size) { (void)owner; *size = sizeof area_mem; return area_mem; }
int op1_file_open(const char *p, int flags) { (void)p; return (flags & 3) == OP1_FILE_READ ? -1 : 5; }
int op1_file_read(int fd, void *dst, int len) { (void)fd; (void)dst; (void)len; return -1; }
int op1_file_write(int fd, const void *src, int len) { (void)fd; (void)src; return len; }
int32_t op1_file_seek(int fd, int32_t off, int whence) { (void)fd; (void)whence; return off; }
int op1_file_close(int fd) { (void)fd; return 0; }
int op1_file_unlink(const char *p) { (void)p; return 0; }
int op1_file_mkdir(const char *p) { (void)p; return 0; }
int32_t op1_setting_get(const char *f, const char *k, int32_t d) { (void)f; (void)k; return d; }
int op1_storage(op1_storage_t *s) { (void)s; return 0; }
void op1_storage_refresh(void) {}
static int toasts;
void op1_toast(const char *t) { (void)t; toasts++; }
void *op1_raster(void) { return 0; }
void host_raster_line(void *r, const void *a, const void *b, int32_t w, const uint8_t *c) { (void)r; (void)a; (void)b; (void)w; (void)c; }

/* ---- driving undo ---- */
static void keys(int tape_key, int shift)                 /* tape + Shift + drop bounce, Shift + drop merge, tape + drop paste */
{
    ud_key(KEY_TAPE, tape_key, 1); ud_key(KEY_SHIFT, shift, 1);
    ud_key(KEY_DROP, 1, 1); ud_key(KEY_DROP, 0, 1);
    ud_key(KEY_TAPE, 0, 1); ud_key(KEY_SHIFT, 0, 1);
}
static void run(void) { for (int i = 0; i < 100000 && (H->req || H->ej); i++) ud_service(); }

static int16_t tpat(int t, int32_t i, int amp) { return (int16_t)((i * 7 + t * 1013) % (2 * amp + 1) - amp); }
static void reset(int amp)
{
    for (int t = 0; t < 4; t++) for (int32_t i = 0; i < 0x80000; i++) trk(t)[i] = tpat(t, i, amp);
    memcpy(shadow, tape, (size_t)NS * 8);
    memset(nclips, 0, sizeof nclips); cb_kind = 0; toasts = 0; loop_on = 0; pos = 0;
    take_base();
}
static int same_outside(int t, int32_t a, int32_t b)      /* track t equals the shadow outside [a, b) */
{
    return !memcmp(trk(t), shadow + (size_t)t * NS, (size_t)a * 2) &&
           !memcmp(trk(t) + b, shadow + (size_t)t * NS + b, (size_t)(NS - b) * 2);
}
static int untouched(int t) { return !memcmp(trk(t), shadow + (size_t)t * NS, (size_t)NS * 2); }
static int16_t old(int t, int32_t i) { return shadow[(size_t)t * NS + i]; }
static int holds(int t, int32_t at, int32_t n, int c)    /* track t [at, at + n) holds clipboard track c's audio (c 4:
                                                          * all four summed) */
{
    for (int32_t k = 0; k < n; k++) {
        const int32_t v = c < 4 ? cpat(c, k) : cpat(0, k) + cpat(1, k) + cpat(2, k) + cpat(3, k);
        if (trk(t)[at + k] != v) return 0;
    }
    return 1;
}

int main(void)
{
    tape = calloc((size_t)NS * 4, 2); shadow = calloc((size_t)NS * 4, 2);
    ud_event(OP1_EV_BOOT_DONE, 0);
    const int32_t LI = 40000, LO = 110000;                /* a loop over three chunks, on no chunk boundary */

    /* 1. bounce on a linked pair: both tracks get the four tracks summed as they were (not track 2 summing the
     * already-bounced track 1), the rest of the tape stays */
    reset(2000); link_now = 1; sel = 0; loop_on = 1; loop_in = LI; loop_out = LO;
    keys(1, 1); run();
    {   int ok0 = 1, ok1 = 1;
        for (int32_t i = LI; i < LO; i++) {
            const int32_t v = old(0, i) + old(1, i) + old(2, i) + old(3, i);
            ok0 &= trk(0)[i] == v; ok1 &= trk(1)[i] == v;
        }
        CHECK(ok0 && ok1, "pair bounce: the sum of the four on both tracks");
        CHECK(same_outside(0, LI, LO) && same_outside(1, LI, LO) && untouched(2) && untouched(3), "pair bounce: nothing else");
        CHECK(nclips[0] == 1 && nclips[1] == 1 && clips[1][0].start == LI && clips[1][0].stop == LO, "pair bounce: a clip on both"); }

    /* 2. the same past full scale: the limiter runs once, track 2 holds what track 1 does */
    reset(12000); link_now = 1; sel = 0; loop_on = 1; loop_in = LI; loop_out = LO;
    keys(1, 1); run();
    {   int ok0 = 1, ok1 = 1;
        for (int32_t i = LI; i < LO; i++) {
            const int32_t v = soft(old(0, i) + old(1, i) + old(2, i) + old(3, i));
            ok0 &= trk(0)[i] == v; ok1 &= trk(1)[i] == v;
        }
        CHECK(ok0 && ok1, "pair bounce over full scale: one soft limit, the same on both"); }

    /* 3. unlinked: the selected track only, as before */
    reset(2000); link_now = 0; sel = 0; loop_on = 1; loop_in = LI; loop_out = LO;
    keys(1, 1); run();
    CHECK(trk(0)[LI] == old(0, LI) + old(1, LI) + old(2, LI) + old(3, LI) && untouched(1) && untouched(2) && untouched(3),
          "unlinked bounce: track 1 only");

    /* 4. merge (Shift + drop) of a lift of all four onto a linked pair: the four summed on both tracks (centred), not
     * each track its own slot */
    const int32_t P = 300000, N = 50000;
    reset(2000); link_now = 1; sel = 0; pos = P; clipboard(-1, 0, N);
    keys(0, 1); run();
    CHECK(holds(0, P, N, 4) && holds(1, P, N, 4), "merge of all four onto a pair: the sum on both");
    CHECK(same_outside(0, P, P + N) && same_outside(1, P, P + N) && untouched(2) && untouched(3), "merge of all four: nothing else");

    /* 5. a pair lift of 1 + 2 merged and pasted onto the other pair: left on track 3, right on track 4 */
    reset(2000); link_now = 3; sel = 2; pos = P; clipboard(0, 1, N);
    keys(0, 1); run();
    CHECK(holds(2, P, N, 0) && holds(3, P, N, 1), "pair lift merged onto 3 + 4: left on 3, right on 4");
    CHECK(untouched(0) && untouched(1) && same_outside(2, P, P + N) && same_outside(3, P, P + N), "pair merge: nothing else");
    reset(2000); link_now = 3; sel = 2; loop_on = 1; loop_in = LI; loop_out = LO; clipboard(0, 1, N);
    keys(1, 0); run();
    CHECK(holds(2, LO, N, 0) && holds(3, LO, N, 1), "pair lift pasted onto 3 + 4: left on 3, right on 4");
    CHECK(untouched(0) && untouched(1) && same_outside(2, LO, LO + N) && same_outside(3, LO, LO + N), "pair paste: nothing else");
    reset(2000); link_now = 1; sel = 0; loop_on = 1; loop_in = LI; loop_out = LO; clipboard(1, 1, N);
    keys(1, 0); run();
    CHECK(holds(0, LO, N, 0) && holds(1, LO, N, 1), "pair lift (from track 2) pasted onto its own pair: its sides");

    /* 6. one side of a linked pair (lifted alone, 45 s or more) stays on the selected track, as the drop; a lift of a
     * track that is not linked goes onto both (centred) */
    reset(2000); link_now = 1; sel = 0; loop_on = 1; loop_in = LI; loop_out = LO; clipboard(0, 0, N);
    keys(1, 0); run();
    CHECK(holds(0, LO, N, 0) && untouched(1), "one side of a pair pasted: track 2 untouched");
    reset(2000); link_now = 1; sel = 0; pos = P; clipboard(0, 0, N);
    keys(0, 1); run();
    CHECK(holds(0, P, N, 0) && untouched(1), "one side of a pair merged: track 2 untouched");
    reset(2000); link_now = 1; sel = 0; loop_on = 1; loop_in = LI; loop_out = LO; clipboard(2, 0, N);
    keys(1, 0); run();
    CHECK(holds(0, LO, N, 2) && holds(1, LO, N, 2) && untouched(2) && untouched(3), "a mono lift pasted onto a pair: both");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    free(tape); free(shadow);
    return fails != 0;
}
