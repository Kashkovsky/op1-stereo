/* Host test: linked track pairs in the tape mix and their keys (kennel/kn_pairs.c, screens/usbtrack.c).
 * Linked pair p (tracks a = 2p, b = 2p + 1) plays as one stereo track: L gets track a x a's L gain, R gets track b x
 * a's R gain, and nothing else of the pair; unlinked tracks mix as before. The expected sums are built here from that
 * rule with the 3.3.2 C mix (ref_mix), not from the core's helpers. Copyright (C) 2026 the op1-stereo authors.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../ext/kennel/synth_sdk/screens/usbtrack.c"
#include "../../ext/kennel/synth_sdk/kennel/kn_pairs.c"
#include <stdio.h>
#include <string.h>

int16_t host_sine[8192], host_voice_vel[6];
uint8_t host_voice_mem[6 * 0x24];
uint32_t kd_host_now;
static int16_t coef[16 * 64];
const int16_t *tr_host_coef = coef;
int16_t tr_host_gain = 32767;
volatile uint8_t sc_blk, tr_at;
int fr_tracks_needed(void) { return 0; }

/* the core services kn_pairs.c uses */
uint8_t host_shift;
static int cur_tape, sel_track, stefan, dispatched[16], ndisp, toasts;
static int32_t saved[4] = { -1, -1, -1, -1 };
static char last_toast[64];
int op1_tape_current(void) { return cur_tape; }
int op1_tape_track(void) { return sel_track; }
int op1_tape_stefan(void) { return stefan; }
int32_t op1_tape_pos_get(void) { return 0; }
static int transport;
int op1_tape_transport(void) { return transport; }
int32_t kn_clip_len_at(int track, int32_t pos) { (void)track; (void)pos; return 0; }
void host_dispatch_key(int code, int pressed) { if (ndisp < 16) dispatched[ndisp++] = code | pressed << 8; if (pressed && code >= 6 && code <= 9) sel_track = code - 6; }
void op1_toast(const char *t) { toasts++; snprintf(last_toast, sizeof last_toast, "%s", t); }
int32_t op1_setting_get(const char *f, const char *k, int32_t def)
{
    if (strcmp(f, "pairs") || strncmp(k, "link", 4) || k[4] < '1' || k[4] > '4' || k[5]) return def;
    return saved[k[4] - '1'] < 0 ? def : saved[k[4] - '1'];
}
void op1_setting_set(const char *f, const char *k, int32_t v) { if (!strcmp(f, "pairs") && !strncmp(k, "link", 4)) saved[k[4] - '1'] = v; }
static int hook_on = -1, hook_fail;                       /* kennel/kn_rec.c: the record hook a link asks for */
int kn_rec_hook(int o, int on) { (void)o; hook_on = on; return hook_fail; }

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the 3.3.2 C mix on explicit sources and gains ---- */
static inline int16_t ref_rmul(int16_t g, int16_t h)
{
    if (g == -32768 && h == -32768) return 32767;
    const int32_t p = 2 * (int32_t)g * h, q = p >> 16, r = p & 0xFFFF;
    return (int16_t)(r > 0x8000 || (r == 0x8000 && (q & 1)) ? q + 1 : q);
}
static int16_t ref_sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
static void ref_mix(int16_t *L, int16_t *R, const int16_t *g, int16_t (*src_l)[64], int16_t (*src_r)[64])
{
    for (int n = 0; n < 64; n++) {
        int32_t l = 0, r = 0;
        for (int t = 0; t < 4; t++) {
            l = ref_sat16(l + ref_rmul(g[t], src_l[t][n]));
            r = ref_sat16(r + ref_rmul(g[4 + t], src_r[t][n]));
        }
        L[n] = (int16_t)l; R[n] = (int16_t)r;
    }
}
/* the requirement: per linked pair, a's L gain on a into L, a's R gain on b into R; the pair adds nothing else */
static void pair_ref(int16_t *L, int16_t *R, const int16_t *g0, uint8_t link, int16_t (*tl)[64])
{
    int16_t g[8], src_r[4][64];
    memcpy(g, g0, sizeof g);
    memcpy(src_r, tl, sizeof src_r);
    for (int p = 0; p < 2; p++) {
        if (!(link >> p & 1)) continue;
        const int a = 2 * p, b = a + 1;
        g[b] = 0;                                       /* b: not on the left */
        g[4 + a] = g0[4 + a];                           /* the right side's gain is a's .. */
        memcpy(src_r[a], tl[b], sizeof src_r[a]);       /* .. on b's samples, in a's place in the sum */
        g[4 + b] = 0;
    }
    ref_mix(L, R, g, tl, src_r);
}

static uint32_t rng = 777;
static int16_t rnd16(void) { rng = rng * 1664525u + 1013904223u; return (int16_t)(rng >> 16); }
static int16_t want_l[4][64], want_r[4][64];
static uint8_t ins_stereo;
static uint8_t test_insert(const op1_tape_blk *b)
{
    for (int t = 0; t < 4; t++) {
        memcpy(b->tr[t], want_l[t], sizeof want_l[t]);
        if (ins_stereo >> t & 1) { memcpy(b->tr_r[t], want_r[t], sizeof want_r[t]); *b->stereo |= (uint8_t)(1 << t); }
    }
    return 0;
}
static void fill(int kind)
{
    for (int t = 0; t < 4; t++)
        for (int n = 0; n < 64; n++) {
            int16_t a = rnd16(), c = rnd16();
            if (kind == 1) { a = (n & 1) ? 32767 : -32768; c = (n & 2) ? -32768 : 32767; }
            if (kind == 2) { a >>= 4; c >>= 4; }
            want_l[t][n] = a; want_r[t][n] = c;
        }
}
static void gains(int kind)
{
    static const int16_t edge[] = { 0, 1, -1, 32767, -32768, 16384, 0x5A82, -0x5A82 };
    for (int i = 0; i < 8; i++) tm_g[i] = kind ? edge[(rnd16() & 0x7FFF) % 8] : rnd16();
}
static void gcopy(int16_t *g) { for (int i = 0; i < 8; i++) g[i] = tm_g[i]; }

int main(void)
{
    int16_t L[64], R[64], g[8];

    /* 1. nothing linked, no strip: R246's own path, untouched */
    kn_pair_link = 0; tp_decide();
    CHECK(!tp_on && !tp_fast && !tp_link, "unlinked, no strip: R246's mix (tp_on %d tp_fast %d)", tp_on, tp_fast);

    /* 2. a linked pair alone takes the fast path; no insert registered */
    kn_pair_link = 1; tp_decide();
    CHECK(tp_on && tp_fast && tp_link == 1, "linked: kennel's mix");
    kn_tape_mask = 0;
    for (int it = 0; it < 3000; it++) {
        const uint8_t link = (uint8_t)(1 + it % 3);
        kn_pair_link = link; tp_decide();
        fill(it % 3); gains(it & 1); gcopy(g);
        for (int t = 0; t < 4; t++) memcpy(tr_out[t], want_l[t], sizeof tr_out[t]);
        tp_mix(tp_host_out[0], tp_host_out[1], 0, tp_link);
        pair_ref(L, R, g, link, want_l);
        CHECK(!memcmp(L, tp_host_out[0], sizeof L), "link %d block %d: L", link, it);
        CHECK(!memcmp(R, tp_host_out[1], sizeof R), "link %d block %d: R", link, it);
        if (fails > 20) break;
    }

    /* 3. the even track's own volume, pan and mute do nothing; the odd track's mute (gains 0) silences the pair */
    kn_pair_link = 1; tp_decide();
    fill(0); gains(0);
    for (int t = 0; t < 4; t++) memcpy(tr_out[t], want_l[t], sizeof tr_out[t]);
    tp_mix(L, R, 0, tp_link);
    tm_g[1] = 1234; tm_g[5] = -32768;
    for (int t = 0; t < 4; t++) memcpy(tr_out[t], want_l[t], sizeof tr_out[t]);
    tp_mix(tp_host_out[0], tp_host_out[1], 0, tp_link);
    CHECK(!memcmp(L, tp_host_out[0], sizeof L) && !memcmp(R, tp_host_out[1], sizeof R), "even track's gains ignored");
    tm_g[0] = tm_g[4] = 0; tm_g[2] = tm_g[3] = tm_g[6] = tm_g[7] = 0;
    for (int t = 0; t < 4; t++) memcpy(tr_out[t], want_l[t], sizeof tr_out[t]);
    tp_mix(tp_host_out[0], tp_host_out[1], 0, tp_link);
    { int nz = 0; for (int n = 0; n < 64; n++) nz |= tp_host_out[0][n] | tp_host_out[1][n]; CHECK(!nz, "odd track muted: the pair is silent"); }

    /* 4. through the core's block (tp_resample, gather and insert): with a strip insert, a linked track the insert made
     * stereo is folded to (L + R) / 2 before the pair mix; unlinked stereo tracks stay stereo */
    kn_tape_kw[0][7] = OP1_TAPE_ON; kn_tape_kw[0][OP1_BUS_HPF] = 100;
    CHECK(op1_tape_insert(test_insert) == 0, "insert registers");
    op1_tape_changed();
    for (int it = 0; it < 2000; it++) {
        const uint8_t link = (uint8_t)(it % 4);
        kn_pair_link = link; tp_decide(); kn_tape_mask = 15;
        fill(it % 3); gains(it & 1); gcopy(g); ins_stereo = (uint8_t)(rnd16() & 15);
        tp_resample(0, 64, 0);
        int16_t tl[4][64], tr[4][64];
        const uint8_t lt = (uint8_t)((link & 1 ? 3 : 0) | (link & 2 ? 12 : 0));
        for (int t = 0; t < 4; t++)
            for (int n = 0; n < 64; n++) {
                const int st = ins_stereo >> t & 1;
                tl[t][n] = st && (lt >> t & 1) ? (int16_t)((want_l[t][n] + want_r[t][n]) >> 1) : want_l[t][n];
                tr[t][n] = st && !(lt >> t & 1) ? want_r[t][n] : tl[t][n];
            }
        {                                                /* each pair: a's L gain on a into L, a's R gain on b into R;
                                                          * unlinked tracks: their own gains, stereo ones R from tr */
            int16_t gl[8]; memcpy(gl, g, sizeof gl);
            for (int p = 0; p < 2; p++) if (link >> p & 1) { gl[2 * p + 1] = 0; gl[4 + 2 * p] = 0; gl[4 + 2 * p + 1] = g[4 + 2 * p]; }
            ref_mix(L, R, gl, tl, tr);
        }
        CHECK(!memcmp(L, tp_host_out[0], sizeof L), "insert, link %d stereo %x block %d: L", link, ins_stereo, it);
        CHECK(!memcmp(R, tp_host_out[1], sizeof R), "insert, link %d stereo %x block %d: R", link, ins_stereo, it);
        if (fails > 20) break;
    }
    op1_tape_insert(0);

    /* 5. partners */
    CHECK(kn_pair_partner(1, 0) == 1 && kn_pair_partner(1, 1) == 0 && kn_pair_partner(1, 2) == -1, "pair 1 partners");
    CHECK(kn_pair_partner(2, 3) == 2 && kn_pair_partner(2, 0) == -1 && kn_pair_partner(3, 4) == -1, "pair 2 partners");

    /* 6. keys: hold T1 for 400 ms, press T2 links 1 + 2 (saved for tape 1, a toast); the presses and releases are
     * consumed as expected; T2 alone then acts as T1; T1 + T2 again unlinks. A quicker overlap is R246's */
    const uint64_t HOLD = 160u * 1000 * 1000;           /* 400 ms of core cycles */
    kn_pair_link = 0; cur_tape = 0; sel_track = 0; ndisp = 0; kn_pairs_host_now = 1000;
    CHECK(kn_pair_key(0x06, 1, 1) == 0, "T1 press goes to R246");
    kn_pairs_host_now += HOLD - 1;
    CHECK(kn_pair_key(0x07, 1, 1) == 0 && kn_pair_link == 0 && toasts == 0 && saved[0] == -1,
          "T2 with T1 held under 400 ms: R246's, nothing linked");
    CHECK(kn_pair_key(0x07, 0, 1) == 0 && kn_pair_key(0x06, 0, 1) == 0, "both releases R246's");
    sel_track = 0;
    CHECK(kn_pair_key(0x06, 1, 1) == 0, "T1 press goes to R246");
    kn_pairs_host_now += HOLD;
    CHECK(kn_pair_key(0x07, 1, 1) == 1, "T2 with T1 held 400 ms: taken");
    CHECK(kn_pair_link == 1 && saved[0] == 1 && toasts == 1, "linked and saved (link %d saved %d)", kn_pair_link, saved[0]);
    CHECK(hook_on == 1, "the link asked for the record hook");
    CHECK(kn_pair_key(0x07, 0, 1) == 1 && kn_pair_key(0x06, 0, 1) == 0, "T2 release taken, T1 release to R246");
    CHECK(ndisp == 0, "nothing injected");
    sel_track = 0;
    CHECK(kn_pair_key(0x07, 1, 1) == 1 && ndisp == 1 && dispatched[0] == (0x06 | 1 << 8), "T2 on a linked pair presses T1");
    CHECK(kn_pair_key(0x07, 0, 1) == 1 && ndisp == 2 && dispatched[1] == 0x06, "and releases T1");
    host_shift = 1; ndisp = 0;
    CHECK(kn_pair_key(0x07, 1, 1) == 1 && dispatched[0] == (0x06 | 1 << 8), "Shift + T2: Shift + T1 (mute the pair)");
    kn_pair_key(0x07, 0, 1); host_shift = 0;
    CHECK(kn_pair_key(0x09, 1, 1) == 0 && kn_pair_key(0x09, 0, 1) == 0, "T4 unlinked: R246's");
    ndisp = 0;                                          /* T2 first (sent as T1), then T1: the chord, unlinked */
    kn_pair_key(0x07, 1, 1);
    kn_pairs_host_now += HOLD;
    CHECK(kn_pair_key(0x06, 1, 1) == 1 && kn_pair_link == 0 && saved[0] == 0, "T2 then T1: unlinked");
    CHECK(hook_on == 0, "nothing linked: the record hook goes out of L1");
    CHECK(kn_pair_key(0x07, 0, 1) == 1 && dispatched[ndisp - 1] == 0x06, "the sent T1 is released");
    CHECK(kn_pair_key(0x06, 0, 1) == 1, "the chord's T1 release is taken");
    host_shift = 1;                                     /* Shift held: no chord (mutes) */
    kn_pair_key(0x06, 1, 1);
    kn_pairs_host_now += HOLD;
    CHECK(kn_pair_key(0x07, 1, 1) == 0 && kn_pair_link == 0, "Shift + T1 + T2: no link");
    kn_pair_key(0x07, 0, 1); kn_pair_key(0x06, 0, 1); host_shift = 0;
    CHECK(kn_pair_key(0x08, 1, 0) == 0, "off the tape screen: nothing");
    kn_pair_key(0x08, 0, 0);
    /* linking while the even track is selected moves the selection to the odd one */
    sel_track = 3; ndisp = 0;
    kn_pair_key(0x09, 1, 1);
    kn_pairs_host_now += HOLD;
    CHECK(kn_pair_key(0x08, 1, 1) == 1 && kn_pair_link == 2 && sel_track == 2, "T4 then T3: linked, track 3 selected (%d)", sel_track);
    kn_pair_key(0x09, 0, 1); kn_pair_key(0x08, 0, 1);
    /* a record hook that cannot go into L1: the link still holds, so playback is stereo, and the toast says the
     * takes will not be. Unlinking asks for nothing, so it never complains. */
    hook_fail = KN_REC_EWRITE; toasts = 0; sel_track = 2;
    kn_pair_key(0x09, 1, 1);
    kn_pairs_host_now += HOLD;
    kn_pair_key(0x08, 1, 1);
    CHECK(kn_pair_link == 0 && toasts == 1 && !strcmp(last_toast, "tracks 3+4 unlinked"),
          "unlinking never complains about the hook (%s)", last_toast);
    kn_pair_key(0x09, 0, 1); kn_pair_key(0x08, 0, 1);
    toasts = 0; sel_track = 2;
    kn_pair_key(0x09, 1, 1);
    kn_pairs_host_now += HOLD;
    kn_pair_key(0x08, 1, 1);
    CHECK(kn_pair_link == 2 && toasts == 1 && !strcmp(last_toast, "stereo takes off: no L1 hook"),
          "a link the hook refused: linked, and said so (%s)", last_toast);
    kn_pair_key(0x09, 0, 1); kn_pair_key(0x08, 0, 1);
    hook_fail = 0; kn_pair_link = 0;
    /* STEFAN's screen: the chord links, T4 keeps its own key */
    stefan = 1; ndisp = 0;
    CHECK(kn_pair_key(0x09, 1, 1) == 0 && ndisp == 0, "STEFAN: T4 selects track 4");
    kn_pair_key(0x09, 0, 1); stefan = 0;
    /* while the tape or the album records the chord changes nothing: taken (both keys stay off R246), a toast */
    for (int rec = 0; rec < 3; rec++) {
        transport = rec == 0 ? OP1_TAPE_RECORDING : OP1_TAPE_STOPPED; kn_pairs_host_album = rec == 1 ? 6 : rec == 2 ? 7 : 0;
        const uint8_t before = kn_pair_link; const int32_t saved0 = saved[1]; ndisp = 0; toasts = 0;
        kn_pair_key(0x08, 1, 1);
        kn_pairs_host_now += HOLD;
        CHECK(kn_pair_key(0x09, 1, 1) == 1 && kn_pair_link == before && saved[1] == saved0 && ndisp == 0,
              "recording (%d): the chord leaves the link as it is (link %d)", rec, kn_pair_link);
        CHECK(toasts == 1 && !strcmp(last_toast, "stop recording first"), "recording (%d): the toast", rec);
        CHECK(kn_pair_key(0x09, 0, 1) == 1, "recording (%d): its release taken too", rec);
        kn_pair_key(0x08, 0, 1);
    }
    transport = OP1_TAPE_STOPPED; kn_pairs_host_album = 0;

    /* 7. per tape: tape 2 has its own link, tape 1's comes back */
    saved[1] = -1;
    cur_tape = 1; kn_pair_load();
    CHECK(kn_pair_link == 0, "tape 2: nothing linked");
    cur_tape = 0; kn_pair_load();
    CHECK(kn_pair_link == 2, "tape 1: 3 + 4 linked again (%d)", kn_pair_link);

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
