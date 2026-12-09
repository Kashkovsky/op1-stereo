/* Resource monitor page (docs/18): clock screen (Shift+help) + T1. Shows CPU (total), AUDIO (audio callback),
 * RAM (both heaps), DISK (yaffs) and MIDI ring fill. Geometry/colours: sysmon_geom.h (display/gen_monitor_svg.py).
 *
 * Data sources (filled by hooks in dispatcher.c / hook.S):
 *   sm_audio_cb      wraps the audio DMA callback 0xFFA04804 (ISR): busy cycles per block
 *   sm_idle_run      wraps kTE_Idle::run: remembers the idle thread object -> VDK run-cycle stats
 * Everything else is read in the GUI thread, a few times per second (frame counter, no clock needed: all loads
 * are ratios of CYCLES).
 * Page 7 (the diagnostic counters and switches) exists only in the test build (KN_DIAG=1, ARCHITECTURE.md "Release and
 * test builds"); a release build has pages 1..6 and imports nothing from kn_diag.c.
 */
#include "../op1_synth.h"
#include "sysmon_geom.h"
#include "../op1_feature.h"
#if KN_DIAG
#include "../kennel/kn_diag.h"
#include "../kennel/kn_astack.h"
#endif
#include "../kennel/kn_heapwalk.h"
#include "../op1_keyvel.h"

#ifdef OP1_HOST
extern uint32_t sm_host_cycles, sm_host_idle_lo;            /* harness: fake counters / sources */
extern int sm_host_heap(int i, uint32_t *size, uint32_t *used);
extern int sm_host_disk(uint32_t *total, uint32_t *free_);
extern uint32_t sm_host_midi_fill[2];
#define READ_CYCLES()            (sm_host_cycles)
#define IDLE_TOTAL_LO(stats)     (sm_host_idle_lo)
#define AUDIO_CB(a, b, c)        ((void)0)
#else
static inline uint32_t READ_CYCLES(void) { uint32_t c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c)); return c; }
#define IDLE_TOTAL_LO(stats)     (((volatile uint32_t *)(stats))[0x20 / 4])   /* VDK stats: total run cycles (lo) */
#define AUDIO_CB(a, b, c)        (((void (*)(void *, void *, void *))0xFFA04804)((a), (b), (c)))
#define HEAP_LOOKUP(i)           (((uint32_t *(*)(int))0x01A9F2E2)(i))
#define LOCK_SCHED()             (((void (*)(void))0x01A9F76C)())
#define UNLOCK_SCHED()           (((void (*)(void))0x01A9F78E)())
#define YAFFS_FREE(p)            (((int32_t (*)(const char *))0x01A9B1C0)(p))
#define YAFFS_TOTAL(p)           (((int32_t (*)(const char *))0x01A9B284)(p))
#define MIDI_RX_WR               (*(volatile uint32_t *)0x01AB1510)
#define MIDI_RX_RD               (*(volatile uint32_t *)0x01AB1514)
#define MIDI_TX_WR               (*(volatile uint32_t *)0x01AB2B44)
#define MIDI_TX_RD               (*(volatile uint32_t *)0x01AB1B3C)
#endif

/* ---------------- sources ---------------- */
/* the measuring hooks stay in the core (screens/sysmon_core.c: patched into R246 by make_firmware.py); this page
 * reads what they gather. The optional profile counters are core pointers, 0 when absent. */
extern volatile uint32_t sm_aud_busy, sm_aud_max, sm_aud_last_t0, sm_aud_max_period;   /* ISR side, reset by the GUI */
extern volatile uint32_t sm_wb_fxn;                          /* synth / drum FX renders in the slowest block */
extern volatile uint32_t sm_wb[SMC_N + 2], sm_wb_reset, sm_gap_min;   /* the slowest block's split, the shortest
                                                                       * interval (sysmon_core.c), since reset */
extern void *volatile sm_idle_obj;                          /* kTE_Idle thread object (VDK thread) */
extern volatile uint32_t *const sm_ps_prof;                 /* paulstretch phase cycles [7] (shelved/paulstretch) */
extern volatile uint32_t *const sm_dp_prof;                 /* drum+ voice render cycles [2] (drumplus/dp_fw.c) */
extern volatile int32_t *const sm_db_err;                   /* last DB write error (op1_db_write) */
static void *idle_stats(void)                                /* VDK stats block (heap pointer at thread+0x34) */
{
#ifdef OP1_HOST
    return (void *)1;
#else
    uint32_t s = sm_idle_obj ? ((volatile uint32_t *)sm_idle_obj)[0x34 / 4] : 0;
    return (s >= 0x100 && s < 0x04000000 && !(s & 3)) ? (void *)s : 0;   /* SDRAM heap pointer, else unknown */
#endif
}

/* optional profile line: paulstretch phase cycles (shelved/paulstretch/paulstretch_dsp.c), weak: absent = no line */

static uint32_t prof_last[7];
static int32_t prof_pct[7];
/* audio split (op1_synth.h SMC_*): cycles counted around the hooked calls, as % of the time (averages) */
extern volatile uint32_t sm_cy[SMC_N];
static uint32_t cy_last[SMC_N];
static int32_t cy_pct[SMC_N];
/* the bottom line: helper metrics, BLUE turn steps through them (sm_turn) */
#if KN_DIAG
/* PG_DIAG (7): the worst and average block with the named sources; PG_DIAGC (8): the counters (page 7 before
 * 2026-11-11). Both run the counters and take green / white / orange. */
enum { PG_AUDIO, PG_VOICES, PG_PLUGINS, PG_SYSTEM, PG_PEAK, PG_GAP, PG_DIAG, PG_DIAGC, PG_BOOT, PG_BOOTK, PG_BOOTD, PG_BOOTS, PG_KEYVEL, PG_N };
#define DIAG_PAGE(p) ((p) == PG_DIAG || (p) == PG_DIAGC)
#else
enum { PG_AUDIO, PG_VOICES, PG_PLUGINS, PG_SYSTEM, PG_PEAK, PG_GAP, PG_BOOT, PG_BOOTK, PG_BOOTD, PG_BOOTS, PG_KEYVEL, PG_N };   /* release: no diag page */
#endif
static int sm_page;
static int32_t sm_acc;
#if KN_DIAG
extern void kd_live(void) __attribute__((weak));
static void diag_live(void);                        /* page 7 shows: its counters on (kennel/kn_diag.h kd_live) */
#else
static void diag_live(void) { }
#endif
void sm_turn(int delta)
{
    sm_acc += delta;
    int st = sm_acc / 1024;
    if (!st) return;
    sm_acc -= st * 1024;
    sm_page = ((sm_page + st) % PG_N + PG_N) % PG_N;
    diag_live();
}
extern volatile uint32_t kn_loaded,kn_failed,kn_skipped,kn_shed_voices;

/* ---------------- state ---------------- */
#define PEAK_DECAY 2                                        /* peak falls by 2 % per sample (~4 samples/s) */
static int32_t v_pct[SM_ROWS], pk_pct[SM_ROWS], midi_pct[2], midi_pk[2];
static uint32_t ram_used, ram_size, disk_used, disk_size;
static uint32_t last_wall, last_idle, frame;
static int have_cpu;

static int32_t pct(uint32_t a, uint32_t b)                   /* 100 * a / b without overflow / division by 0 */
{
    if (!b) return 0;
    while (a > 0x7FFFFFFFu / 100) { a >>= 1; b >>= 1; }
    if (!b) return 100;
    int32_t r = (int32_t)(a * 100 / b);
    return r > 100 ? 100 : r;
}
static int32_t pct_raw(uint32_t a, uint32_t b)              /* the same without the 100 cap (999 at most): a block */
{                                                            /* past its deadline reads past 100 */
    if (!b) return 0;
    while (a > 0x7FFFFFFFu / 100) { a >>= 1; b >>= 1; }
    if (!b) return 999;
    uint32_t r = a * 100 / b;
    return r > 999 ? 999 : (int32_t)r;
}
static void peak(int32_t *pk, int32_t v) { *pk = v > *pk - PEAK_DECAY ? v : *pk - PEAK_DECAY; }

static void sample_fast(void)                                /* CPU, AUDIO, MIDI: every few frames */
{
    uint32_t now = READ_CYCLES(), wall = now - last_wall;
    void *st = idle_stats();
    if (st) {
        uint32_t idle = IDLE_TOTAL_LO(st), di = idle - last_idle;
        if (have_cpu) { v_pct[SM_CPU] = 100 - pct(di, wall); peak(&pk_pct[SM_CPU], v_pct[SM_CPU]); }
        last_idle = idle; have_cpu = 1;
    }
    if (sm_ps_prof)                                             /* gather fft mags synth bitrev ifft out */
        for (int i = 0; i < 7; i++) { uint32_t c = sm_ps_prof[i]; prof_pct[i] = pct(c - prof_last[i], wall); prof_last[i] = c; }
    for (int i = 0; i < SMC_N; i++) { uint32_t c = sm_cy[i]; cy_pct[i] = pct(c - cy_last[i], wall); cy_last[i] = c; }
    uint32_t busy = sm_aud_busy, mx = sm_aud_max, mp = sm_aud_max_period;
    sm_aud_busy = 0; sm_aud_max = 0;
    v_pct[SM_DSP] = pct(busy, wall);
    peak(&pk_pct[SM_DSP], mp ? pct(mx, mp) : v_pct[SM_DSP]);
    last_wall = now;
#ifdef OP1_HOST
    uint32_t fill[2] = { sm_host_midi_fill[0], sm_host_midi_fill[1] };
#else
    uint32_t fill[2] = { (MIDI_RX_WR - MIDI_RX_RD) & 0x3FF, (MIDI_TX_WR - MIDI_TX_RD) & 0x3FF };   /* 1024 entries */
#endif
    for (int i = 0; i < 2; i++) { midi_pct[i] = pct(fill[i], 1024); peak(&midi_pk[i], midi_pct[i]); }
}

static void sample_ram(void)
{
    ram_used = ram_size = 0;
    for (int i = 0; i < 2; i++) {
#ifdef OP1_HOST
        uint32_t sz, used;
        if (!sm_host_heap(i, &sz, &used)) continue;
#else
        LOCK_SCHED();                                        /* the lock malloc/free use */
        uint32_t *h = HEAP_LOOKUP(i);
        if (!h) { UNLOCK_SCHED(); continue; }
        uint32_t sz = h[1], used = h[3] - h[0], fr = 0;      /* desc: base, size, ?, bump; free list at +0x18 */
        fr = kn_heap_free_list(h, 0);                        /* checked walk (kennel/kn_heapwalk.h) */
        UNLOCK_SCHED();
        used = used > fr ? used - fr : 0;
#endif
        ram_size += sz; ram_used += used;
    }
    v_pct[SM_RAM] = pct(ram_used, ram_size);
}

static void sample_disk(void)
{
#ifdef OP1_HOST
    uint32_t total, fr;
    if (!sm_host_disk(&total, &fr)) return;
#else
    /* shortcut: no check for USB disk mode (flag not found yet); upgrade if the page ever runs during disk mode */
    int32_t t = YAFFS_TOTAL("/yaffs2"), f = YAFFS_FREE("/yaffs2");
    if (t <= 0 || f < 0) return;
    uint32_t total = (uint32_t)t, fr = (uint32_t)f;
#endif
    disk_size = total; disk_used = total > fr ? total - fr : 0;
    v_pct[SM_DISK] = pct(disk_used, disk_size);
}

/* ---------------- text ---------------- */
static char *put_u(char *p, uint32_t v)                     /* decimal, no libc */
{
    char t[10]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    return p;
}
static char *put_s(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
/* the last hang's record (kennel/kn_wdog.c, kn_wdog.h): word 0 "HANG" after a hang detector restart, 1 RETN, 4 RETS */
extern volatile uint32_t kn_hang[] __attribute__((weak));
static char *put_x(char *p, uint32_t v) { for (int i = 28; i >= 0; i -= 4) *p++ = "0123456789abcdef"[v >> i & 15]; return p; }
static char *put_sec(char *p, uint32_t ms)                    /* "9.1": seconds with one decimal */
{ ms = (ms + 50) / 100; p = put_u(p, ms / 10); *p++ = '.'; *p++ = (char)('0' + ms % 10); return p; }
extern volatile uint32_t kn_bt_split[8], kn_bt_kennel[2];      /* boot stage ms (kennel/kn_boottime.c) */
extern volatile uint32_t kn_lz_on;                             /* lazy stock screens this boot (kennel/kn_lzscr.c) */
static int lz_next = -1;                                       /* the setting for the next boot (-1: read it; not each frame) */
static char *put_mb(char *p, uint32_t bytes, int dec)       /* firmware font: no uppercase glyphs (they render as symbols); "13.1" (dec) or "171" MB, 1 MB = 2^20 */
{
    uint32_t t = (bytes >> 10) * 10 / 1024;                  /* tenths of MB */
    p = put_u(p, t / 10);
    if (dec) { *p++ = '.'; *p++ = (char)('0' + t % 10); }
    return p;
}
static void value_text(int row, char *o)
{
    char *p = o;
    switch (row) {
    case SM_CPU:  if (have_cpu) { p = put_u(p, (uint32_t)v_pct[row]); *p++ = '%'; } else p = put_s(p, "--"); break;
    case SM_DSP:  p = put_u(p, (uint32_t)v_pct[row]); *p++ = '%'; break;
    case SM_RAM:  p = put_mb(p, ram_used, 1); *p++ = '/'; p = put_mb(p, ram_size, 0); *p++ = 'm'; *p++ = 'b'; break;
    case SM_DISK: p = put_mb(p, disk_used, 0); *p++ = '/'; p = put_mb(p, disk_size, 0); *p++ = 'm'; *p++ = 'b'; break;
    case SM_MIDI: p = put_u(p, (uint32_t)midi_pk[0]); *p++ = '/'; p = put_u(p, (uint32_t)midi_pk[1]); *p++ = '%'; break;
    }
    *p = 0;
}

/* ---------------- screen ---------------- */
#define LABEL_X   8
#define VALUE_X   (SM_BX1 + 6)
#define TEXT_SIZE 12
static uint32_t txt_mem[2 * SM_ROWS + 3][OP1_TEXT_SIZE / 4];    /* label + value per row, "in" / "out", profile */
#if KN_DIAG
#define DG_Y0     14                                        /* page 7 lines: y of the first, the pitch */
#define DG_DY     17
#define DG_LINES 7                                          /* page 7 (diagnostic core): its own lines, no bars */
static uint32_t dg_mem[DG_LINES][OP1_TEXT_SIZE / 4];
static char dg_last[DG_LINES][48];
/* page 7 has its block lines at 0 and 4 (page 8 at 0, 3 and 6): lines 3, 4 and 6 in the other colour there */
static const int8_t dg_alt_of[DG_LINES] = { -1, -1, -1, 0, 1, -1, 2 };
static uint32_t dg_alt[3][OP1_TEXT_SIZE / 4];
static char dg_alt_last[3][48];
#endif
static int txt_ok;
static const int32_t ident[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
static const uint8_t c_label[4] = { 0xAE, 0xB1, 0xDC, 0xFF }, c_value[4] = { 0xFF, 0xFF, 0xFF, 0xFF },
                     c_dim[4] = { 0x6F, 0x71, 0x73, 0xFF }, c_red[4] = { 0xFF, 0x3A, 0x5D, 0xFF },
                     c_white[4] = { 0xFF, 0xFF, 0xFF, 0xFF };

/* ---------------- the key velocity page (last page; plugins/keyvel, op1_keyvel.h), release and test builds ----------
 * What the accelerometer saw at the last key-down, for photos on the unit: whether it runs (chip id, rate), the last
 * key's velocity, strike estimate and gain ("x0.83"), where the largest sample used was against the key-down, the
 * largest after it, the noise at rest, the share of samples the tilt copy was held, reads / errors / samples at full
 * scale, which tilt users are on (element LFO: they share the samples), then the last press's trace (12 samples
 * before the key-down, red line, 12 after; height scaled to the largest, given on the bottom line) and per key the
 * range of its estimates this session (smallest to largest, scaled to the largest of all keys; the last key white),
 * which shows how the key's place on the case changes what the sensor feels. Amounts in steps of the chip (1 step =
 * 3.9 mg = 64 counts). Calibration: orange right starts a run (each key once at medium force; the first line counts
 * the keys: "calibrate  each key once  7/24"), orange left stops a run, or with none going returns to the default gains.
 * Text: lines 3 and 4 are fields at fixed x, so a number changing width moves nothing after it, and the fields are
 * rebuilt at most every KV_TXT_EVERY page frames (a press at once): counters that changed every frame showed as
 * doubled, shifted text in photos of the unit. */
extern op1_key_velocity_t op1_key_velocity __attribute__((weak));
#define KV_LINES 9                                           /* line 1, line 2, line 3: 3 fields, line 4: 3 fields */
#define KV_TXT_EVERY 8                                       /* about 4 per second */
#define KV_TY0   80                                          /* trace: y 80..100 (the text ends at about 71) */
#define KV_TY1   100
#define KV_KY0   106                                         /* per-key peak ranges: y 106..124 */
#define KV_KY1   124
#define KV_X0    40                                          /* 24 columns, 10 apart: x 40..270 */
static uint32_t kv_mem[KV_LINES][OP1_TEXT_SIZE / 4];
static char kv_last[KV_LINES][48];
static void *sm_frame;
static void kv_page_init(void *scr)
{
    static const uint8_t line[KV_LINES] = { 0, 1, 2, 2, 2, 3, 3, 3, 3 };
    /* lines 3 and 4: x for the widest values with about 10 px between fields and the last ending by x 315 (the
     * stock font draws about 1.19 x these units on panel b, 376 px; 3.3 rc9 on the unit: "+3noise", "299kerr")
     * "after 1536.0 at +12" "noise 150.3" "held 100%" / "reads 10000k" "err 99" "clip 9999" "tilt s+d" */
    static const uint16_t x[KV_LINES] = { LABEL_X, LABEL_X, LABEL_X, 162, 246, LABEL_X, 115, 173, 250 };
    for (int i = 0; i < KV_LINES; i++) {
        op1_text_ctor(kv_mem[i], OP1_Q10(x[i]), 14 + 17 * line[i], TEXT_SIZE, i ? c_label : c_value);
        kv_last[i][0] = 0;
    }
    sm_frame = op1_find_node(scr, "frame");
}
static char *put_st(char *p, int32_t counts)                /* counts as chip steps with one decimal: "5.3" */
{
    if (counts < 0) { *p++ = '-'; counts = -counts; }
    uint32_t t = ((uint32_t)counts * 10 + 32) / 64;
    p = put_u(p, t / 10); *p++ = '.'; *p++ = (char)('0' + t % 10);
    return p;
}
static char *put_kc(char *p, uint32_t v)                    /* a count, from 10,000 on in thousands: "101k" */
{
    if (v < 10000) return put_u(p, v);
    p = put_u(p, v / 1000); *p++ = 'k'; return p;
}
static char *put_at(char *p, int v) { if (v >= 0) *p++ = '+'; else { *p++ = '-'; v = -v; } return put_u(p, (uint32_t)v); }
static char *put_hex2(char *p, uint32_t v) { const char *h = "0123456789abcdef"; *p++ = h[v >> 4 & 15]; *p++ = h[v & 15]; return p; }
static int kv_tilt_users(void)                               /* element LFO in the current synth / drum slot */
{
#ifdef OP1_HOST
    return 0;
#else
    const int ss = *(volatile int *)0xFF8016D4 & 7, ds = *(volatile int *)0xFF8016D8 & 7;
    return (((volatile int *)0xFF801384)[ss] == 3) | (((volatile int *)0xFF8013A4)[ds] == 3) << 1;
#endif
}
static void kv_page_draw(void *r, char *bottom)
{
    const op1_keyvel_diag *d = &op1_key_velocity ? (const op1_keyvel_diag *)op1_key_velocity.diag : 0;
    if (d && d->magic != OP1_KV_MAGIC) d = 0;
    char l[KV_LINES][48], *q;
    for (int i = 0; i < KV_LINES; i++) l[i][0] = 0;
    const int tu = kv_tilt_users();
    static uint32_t kv_frames, kv_presses;
    if (!d) {
        q = put_s(l[0], "key velocity not installed"); *q = 0;
    } else if (d->cal == 1) {
        q = put_s(l[0], "calibrate  each key once  "); q = put_u(q, d->cal_n); q = put_s(q, "/24"); *q = 0;
    } else {
        q = put_s(l[0], "velocity "); q = put_s(q, d->on ? "on" : "off");
        if (d->on) {
            q = put_s(q, "  id "); q = d->devid ? put_hex2(q, d->devid) : put_s(q, "--");
            q = put_s(q, d->rate == 0x0D ? "  800 hz" : "  100 hz");
        }
        q = put_s(q, d->cal == 2 ? "  cal on" : "  cal off");
        *q = 0;
    }
    if (d) {
        q = put_u(put_s(l[1], "key "), d->key); q = put_u(put_s(q, "  vel "), d->vel);
        q = put_st(put_s(q, "  est "), d->peak); q = put_at(put_s(q, " at "), d->peak_at);
        {   const uint32_t g = ((uint32_t)d->gain * 100 + 128) >> 8;           /* Q8 -> "x0.83" */
            q = put_u(put_s(q, "  x"), g / 100); *q++ = '.'; *q++ = (char)('0' + g / 10 % 10); *q++ = (char)('0' + g % 10); }
        *q = 0;
        q = put_st(put_s(l[2], "after "), d->peak_after); q = put_at(put_s(q, " at "), d->after_at); *q = 0;
        q = put_st(put_s(l[3], "noise "), d->noise); *q = 0;
        q = put_s(l[4], "held "); q = put_u(q, d->samples ? (uint32_t)pct(d->held, d->samples) : 0); *q++ = '%'; *q = 0;
        q = put_kc(put_s(l[5], "reads "), d->samples); *q = 0;
        q = put_kc(put_s(l[6], "err "), d->errors); *q = 0;
        q = put_kc(put_s(l[7], "clip "), d->clips); *q = 0;
    }
    q = put_s(d ? l[8] : l[1], "tilt ");                                /* tilt users (or line 2 when not installed) */
    q = put_s(q, tu == 0 ? "-" : tu == 1 ? "syn" : tu == 2 ? "drm" : "s+d"); *q = 0;
    const int now = !(kv_frames++ % KV_TXT_EVERY) || (d && d->presses != kv_presses) || !kv_last[0][0];
    if (d) kv_presses = d->presses;
    for (int i = 0; i < KV_LINES; i++) {
        int k = 0;
        while (l[i][k] && l[i][k] == kv_last[i][k]) k++;
        if (l[i][k] != kv_last[i][k] && now) { op1_text_set(kv_mem[i], l[i]); for (k = 0; (kv_last[i][k] = l[i][k]) != 0; k++) ; }
        if (kv_last[i][0]) op1_text_draw(kv_mem[i], r, ident);
    }
    q = bottom;
    if (!d) { *q = 0; return; }
    static const char *const cv[3] = { "soft", "lin", "hard" };       /* "linear" ran the line off panel b */
    q = put_u(put_s(q, "sens "), d->sens); q = put_s(put_s(q, "  "), cv[d->curve < 3 ? d->curve : 1]);   /* two spaces */
    q = put_u(put_s(q, "  min "), d->floor_v);                              /* between the fields, as on the lines */
    /* the trace: bars from the base line, scaled to the largest (at least 4 steps) */
    int32_t mx = 256;
    for (int i = 0; i < d->trace_n && i < OP1_KV_TRACE; i++) if (d->trace[i] > mx) mx = d->trace[i];
    q = put_st(put_s(q, "  top "), mx); *q = 0;
    const uint8_t c_blue[4] = { 0x4D, 0x9E, 0xFF, 0xFF }, c_green[4] = { 0x00, 0xED, 0x95, 0xFF };
    op1_pt a = { OP1_Q10(KV_X0 - 6), OP1_Q10(KV_TY1) }, b = { OP1_Q10(KV_X0 + 10 * (OP1_KV_TRACE - 1) + 6), OP1_Q10(KV_TY1) };
    op1_raster_line(r, &a, &b, OP1_Q10(1), c_dim);
    for (int i = 0; i < d->trace_n && i < OP1_KV_TRACE; i++) {
        const int32_t h = d->trace[i] * (KV_TY1 - KV_TY0) / mx;
        if (h < 1) continue;
        op1_pt p0 = { OP1_Q10(KV_X0 + 10 * i), OP1_Q10(KV_TY1) }, p1 = { p0.x, OP1_Q10(KV_TY1 - h) };
        op1_raster_line(r, &p0, &p1, OP1_Q10(5), i < OP1_KV_PRE ? c_white : c_blue);
    }
    a.x = b.x = OP1_Q10(KV_X0 + 10 * OP1_KV_PRE - 5); a.y = OP1_Q10(KV_TY0 - 2); b.y = OP1_Q10(KV_TY1 + 2);
    op1_raster_line(r, &a, &b, OP1_Q10(1.5), c_red);            /* the key-down */
    /* per key: its peaks this session, smallest to largest, over the largest of all keys; the last key in white */
    int32_t kt = 1;
    for (int k = 0; k < 24; k++) if (d->kmax[k] > kt) kt = d->kmax[k];
    for (int k = 0; k < 24; k++) {
        if (d->kmin[k] > d->kmax[k] || !d->kvmax[k]) continue;          /* not pressed (kmin 0xFFFF) */
        const int32_t lo = d->kmin[k], hi = d->kmax[k];
        op1_pt p0 = { OP1_Q10(KV_X0 + 10 * k), OP1_Q10(KV_KY1 - lo * (KV_KY1 - KV_KY0) / kt) },
               p1 = { p0.x, OP1_Q10(KV_KY1 - hi * (KV_KY1 - KV_KY0) / kt) - OP1_Q10(2) };
        op1_raster_line(r, &p0, &p1, OP1_Q10(5), k == d->key ? c_white : c_green);
    }
}

static void sm_init(void *scr)
{
    (void)scr;
    for (int r = 0; r < SM_ROWS; r++) {
        op1_text_ctor(txt_mem[2 * r], OP1_Q10(LABEL_X), sm_row_y[r], TEXT_SIZE, c_label);
        op1_text_set(txt_mem[2 * r], sm_row_label[r]);
        op1_text_ctor(txt_mem[2 * r + 1], OP1_Q10(VALUE_X), sm_row_y[r], TEXT_SIZE, c_value);
    }
    op1_text_ctor(txt_mem[2 * SM_ROWS], OP1_Q10(SM_BX0 + 2), sm_row_y[SM_MIDI] + 14, TEXT_SIZE, c_dim);
    op1_text_set(txt_mem[2 * SM_ROWS], "in");
    op1_text_ctor(txt_mem[2 * SM_ROWS + 1], OP1_Q10(SM_MID + 6), sm_row_y[SM_MIDI] + 14, TEXT_SIZE, c_dim);
    op1_text_set(txt_mem[2 * SM_ROWS + 1], "out");
    op1_text_ctor(txt_mem[2 * SM_ROWS + 2], OP1_Q10(LABEL_X), 136, TEXT_SIZE, c_dim);
#if KN_DIAG
    for (int i = 0; i < DG_LINES; i++) {
        op1_text_ctor(dg_mem[i], OP1_Q10(LABEL_X), DG_Y0 + DG_DY * i, TEXT_SIZE, (i == 0 || i == 3 || i == 6) ? c_value : c_label);
        dg_last[i][0] = 0;
        if (dg_alt_of[i] >= 0) {
            op1_text_ctor(dg_alt[dg_alt_of[i]], OP1_Q10(LABEL_X), DG_Y0 + DG_DY * i, TEXT_SIZE, i == 4 ? c_value : c_label);
            dg_alt_last[dg_alt_of[i]][0] = 0;
        }
    }
#endif
    kv_page_init(scr);
    txt_ok = 1;
    sample_ram(); sample_disk();
}

static void bar(void *r, int x0, int x1, int y, int32_t v, int32_t pk, const uint8_t *rgb, int show_pk)
{
    uint8_t c[4] = { rgb[0], rgb[1], rgb[2], 0xFF };
    int32_t w = (x1 - x0 - 2) * v / 100;                    /* one thick line per bar */
    if (w >= 1) {
        op1_pt a = { OP1_Q10(x0 + 1), OP1_Q10(y) + OP1_Q10(SM_BH) / 2 }, b = { OP1_Q10(x0 + 1 + w), a.y };
        op1_raster_line(r, &a, &b, OP1_Q10(SM_BH - 2), c);
    }
    if (show_pk) {                                           /* peak marker: white, red at the top */
        int32_t px = OP1_Q10(x0 + 1) + OP1_Q10(x1 - x0 - 2) * pk / 100;
        op1_pt a = { px, OP1_Q10(y - 2) }, b = { px, OP1_Q10(y + SM_BH + 2) };
        op1_raster_line(r, &a, &b, OP1_Q10(1.5), pk >= 98 ? c_red : c_white);
    }
}

/* audio row: one bar split into instruments (custom synths + sampler + drum voices, green), synth envelopes (blue),
 * custom FX (white), the rest of the audio callback (stock engines / FX, mixer, tape: grey); the peak as before */
static void audio_bar(void *r, int y)
{
    static const uint8_t seg_rgb[4][3] = { { 0x00, 0xED, 0x95 }, { 0x4D, 0x9E, 0xFF }, { 0xFF, 0xFF, 0xFF }, { 0x6F, 0x71, 0x73 } };
    int32_t inst = cy_pct[SMC_SYNTH] + cy_pct[SMC_SAMPLER] + cy_pct[SMC_DRUM], env = cy_pct[SMC_ENV], fx = cy_pct[SMC_FX];
    int32_t tot = v_pct[SM_DSP], rest = tot - inst - env - fx, seg[4] = { inst, env, fx, rest < 0 ? 0 : rest };
    int32_t span = SM_BX1 - SM_BX0 - 2, x = SM_BX0 + 1, acc = 0;
    for (int i = 0; i < 4; i++) {
        int32_t x1 = SM_BX0 + 1 + span * (acc + seg[i]) / 100;    /* cumulative: no rounding gaps */
        if (x1 > SM_BX1 - 1) x1 = SM_BX1 - 1;
        acc += seg[i];
        if (x1 > x) {
            uint8_t c[4] = { seg_rgb[i][0], seg_rgb[i][1], seg_rgb[i][2], 0xFF };
            op1_pt a = { OP1_Q10(x), OP1_Q10(y) + OP1_Q10(SM_BH) / 2 }, b = { OP1_Q10(x1), a.y };
            op1_raster_line(r, &a, &b, OP1_Q10(SM_BH - 2), c);
        }
        x = x1;
    }
    bar(r, SM_BX0, SM_BX1, y, 0, pk_pct[SM_DSP], sm_row_rgb[SM_DSP], 1);   /* peak marker only */
}

static void bottom_text(void *r, const char *t)            /* the shared bottom line: rebuilt only on change */
{
    static char last[64];
    int k = 0;
    while (k < 63 && t[k] && t[k] == last[k]) k++;          /* bounded (after op1r-src 25d495f) */
    if (t[k] != last[k]) { op1_text_set(txt_mem[2 * SM_ROWS + 2], t); for (k = 0; k < 63 && (last[k] = t[k]) != 0; k++) ; last[63] = 0; }
    op1_text_draw(txt_mem[2 * SM_ROWS + 2], r, ident);
}

#if KN_DIAG
/* ---------------- page 7: the diagnostic counters and switches (kennel/kn_diag.c), test build only ----------------
 * the worst block since a push and the running average, each as the cycle split (% of the nominal block; the worst
 * block's FX calls after "x"), the code-fill and data-fill counters per class (stall cycles as % of the block, or
 * miss counts) and CPLB replacements; the L1 audio stack's use; the slowest single voice render (with its engine) and
 * note_on since the push. Green steps through the counter modes stall / count / mem / dma / wbuf (kn_diag.h). White
 * selects a switch (">" on the bottom line), orange flips it: right on, left off (kn_diag.h KD_SW_*). With K1b on,
 * the average block's first two lines give way to its fill cycles per bank (average, then the worst). */
extern void kd_view(kd_view_t *v) __attribute__((weak));
extern void kd_reset(void) __attribute__((weak));
extern void kd_set_mode(int mode) __attribute__((weak));
extern void kd_set_switch(int sw, int on) __attribute__((weak));
static const char *const DG_TAG[KD_MODES][2] = { { "i-stall", "d-stall" }, { "i-miss", "d-miss" }, { "mem", "dstall" },
                                                 { "i-dma", "dcoll" }, { "sbuf", "wbuf" } };
static const char *const DG_SW[KD_SWS] = { "l1", "stk", "cdp", "k1b", "ic", "wa" };
static int dg_sel;                                           /* the switch white selected (KD_SW_*) */
extern const char *kd_engine_name(int order) __attribute__((weak));
static char *put_k(char *p, uint32_t v)                     /* 412, 5.6k, 41k, 1.2m */
{
    if (v < 10000) return put_u(p, v);
    if (v < 100000) { p = put_u(p, v / 1000); if (v / 100 % 10) { *p++ = '.'; *p++ = (char)('0' + v / 100 % 10); } *p++ = 'k'; return p; }
    if (v < 10000000) { p = put_u(p, v / 1000); *p++ = 'k'; return p; }
    p = put_u(p, v / 1000000); *p++ = '.'; *p++ = (char)('0' + v / 100000 % 10); *p++ = 'm'; return p;
}
static char *put_p1(char *p, uint32_t a, uint32_t b)       /* a as % of b, one decimal: "7.7" */
{
    if (!b) return put_s(p, "--");
    while (a > 0x7FFFFFFFu / 1000) { a >>= 1; b >>= 1; }
    if (!b) return put_s(p, "--");
    uint32_t t = a * 1000 / b;
    p = put_u(p, t / 10); *p++ = '.'; return put_u(p, t % 10);
}
static char *put_cls(char *p, const kd_block *b, int m, int count)   /* "inst fx rest" of metric m; count: occurrences */
{
    for (int c = KD_INST; c <= KD_REST; c++) {
        if (c != KD_INST) *p++ = ' ';
        p = count ? put_k(p, b->v[c][m]) : put_u(p, (uint32_t)pct_raw(b->v[c][m], b->nominal));
    }
    return p;
}
/* ---- page 7's named sources (kennel/kn_src.h, kn_diag.h kd_src_view) ----
 * Three rows for the worst block, two for the average: "syn kastle 29 fx khorus 9 lfo matrix 13" / "mfx plate 7
 * drm him 9 kn 1 r246 19": % of the nominal block, floored like the class line above (so a part never reads more
 * than its class), ".N" tenths under 1 %; the heaviest first, kn and r246 always last; sources under 0.5 % are left
 * out, and what does not fit is summed as "etc N". DG_ROW characters a row at most: the unit's panel shows about 37
 * of this font's average width (OP1-Emulator photos IMG_2083..2093: page 7's 38-character line lost its last one). */
#define DG_ROW 34
static uint32_t pm_of(uint32_t a, uint32_t b)                /* 1000 * a / b floored (tenths of a %), 9999 at most */
{
    if (!b) return 0;
    while (a > 0x7FFFFFFFu / 1000) { a >>= 1; b >>= 1; }
    if (!b) return 9999;
    uint32_t r = a * 1000 / b;
    return r > 9999 ? 9999 : r;
}
static char *put_pm(char *q, uint32_t pm)                    /* "13", ".7" */
{
    if (pm >= 10 || !pm) return put_u(q, pm / 10);
    *q++ = '.'; *q++ = (char)('0' + pm); return q;
}
static int src_entry(char *o, const char *tag, const char *name, uint32_t pm)   /* "syn kastle 29", its length */
{
    char *q = put_s(o, tag);
    if (name && name[0]) { *q++ = ' '; q = put_s(q, name); }
    *q++ = ' '; q = put_pm(q, pm); *q = 0;
    return (int)(q - o);
}
static void src_rows(const kd_view_t *v, int avg, uint32_t nominal, char (*row)[48], int nr)
{
    uint8_t ord[KD_SRC_MAX]; uint32_t pm[KD_SRC_MAX]; int n = 0;
    const int nsrc = (int)(v->src_n < KD_SRC_MAX ? v->src_n : KD_SRC_MAX);
    for (int k = 0; k < nsrc; k++) {
        const uint32_t c = avg ? v->src[k].avg : v->src[k].worst;
        pm[k] = pm_of(c, nominal);
        if (k >= 2 && pm[k] >= 5) {                          /* named (and "oth"), heaviest first: insertion */
            int j = n++;
            while (j > 0 && (avg ? v->src[ord[j - 1]].avg : v->src[ord[j - 1]].worst) < c) { ord[j] = ord[j - 1]; j--; }
            ord[j] = (uint8_t)k;
        }
    }
    char tail[24], e[40];
    int tl = 0;
    if (nsrc >= 2) {                                         /* "kn 1 r246 19" */
        tl = src_entry(tail, v->src[0].tag, 0, pm[0]);
        tail[tl++] = ' ';
        tl += src_entry(tail + tl, v->src[1].tag, 0, pm[1]);
    } else tail[0] = 0;
    int len[3] = { 0, 0, 0 }, i = 0, last = 0;
    for (int r = 0; r < nr; r++) row[r][0] = 0;
    for (int line = 0; line < nr && i < n; line++) {
        for (; i < n; i++) {
            const int el = src_entry(e, v->src[ord[i]].tag, v->src[ord[i]].name, pm[ord[i]]);
            /* the last row keeps room for the tail, and for "etc 99" when this is not the last entry */
            const int room = DG_ROW - (line == nr - 1 ? tl + 1 + (i + 1 < n ? 7 : 0) : 0);
            if (len[line] + (len[line] ? 1 : 0) + el > room) break;   /* the rest: next row, or "etc" */
            if (len[line]) row[line][len[line]++] = ' ';
            for (int k = 0; k <= el; k++) row[line][len[line] + k] = e[k];
            len[line] += el; last = line;
        }
    }
    uint32_t etc = 0;
    for (int k = i; k < n; k++) etc += pm[ord[k]];
    int el = 0;                                              /* "etc 4 kn 1 r246 19" after the last entry */
    if (etc) { char *q = put_pm(put_s(e, "etc "), etc); *q++ = ' '; *q = 0; el = (int)(q - e); }
    for (int k = 0; k <= tl; k++) e[el + k] = tail[k];
    el += tl;
    if (len[last] && len[last] + 1 + el > DG_ROW && last + 1 < nr) last++;
    char *q = row[last] + len[last];
    if (len[last] && el) *q++ = ' ';
    for (int k = 0; k <= el; k++) q[k] = e[k];
}
static kd_view_t dg_v;                                       /* ~0.8 KB: off the GUI thread's stack */
static void diag_text(char out[DG_LINES][48], char *bottom_, int names)
{
    for (int i = 0; i < DG_LINES; i++) out[i][0] = 0;
    char *q = bottom_;
    if (!kd_view) { put_s(out[0], "diag core missing")[0] = 0; put_s(q, "diag")[0] = 0; return; }
    kd_view_t *const vp = &dg_v;
    kd_view(vp);
    const uint32_t md = vp->mode < KD_MODES ? vp->mode : 0;
    const kd_block *bl[2] = { &vp->worst, &vp->avg };
    for (int k = 0; k < 2; k++) {
        const kd_block *b = bl[k];
        char *p = out[3 * k];
        p = put_s(p, k ? "avg " : "worst ");
        p = put_u(p, (uint32_t)pct_raw(b->v[KD_ALL][KD_CY], b->nominal)); *p++ = '%';
        p = put_u(put_s(p, " inst "), (uint32_t)pct_raw(b->v[KD_INST][KD_CY], b->nominal));
        p = put_u(put_s(p, " fx "), (uint32_t)pct_raw(b->v[KD_FX][KD_CY], b->nominal));
        if (!k) p = put_u(put_s(p, " x"), b->fx_calls);       /* FX render calls in the worst block */
        p = put_u(put_s(p, " rest "), (uint32_t)pct_raw(b->v[KD_REST][KD_CY], b->nominal));
        if (!k && !names) p = put_u(put_s(p, " on "), b->notes);   /* page 7: the line fits the unit's panel */
        *p = 0;
        if (names) continue;                                 /* page 7: the named sources below */
        p = out[3 * k + 1];
        *p++ = ' '; p = put_s(p, DG_TAG[md][0]); *p++ = ' '; p = put_cls(p, b, KD_P0, (int)vp->mode_cnt[0]);
        *p++ = ' '; *p++ = ' '; p = put_s(p, DG_TAG[md][1]); *p++ = ' '; p = put_cls(p, b, KD_P1, (int)vp->mode_cnt[1]);
        *p = 0;
        p = out[3 * k + 2];
        if (!k) {
            p = put_s(p, " cplb d ");
            for (int c = KD_INST; c <= KD_REST; c++) { if (c) *p++ = ' '; p = put_u(p, b->v[c][KD_CD]); }
            p = put_s(p, "  i ");
            for (int c = KD_INST; c <= KD_REST; c++) { if (c) *p++ = ' '; p = put_u(p, b->v[c][KD_CI]); }
        } else {             /* the L1 audio stack (kennel/kn_astack.c): state, deepest use since the fill, room */
            static const char *const st[4] = { "off", "on", "trip guard hit", "-" };
            p = put_s(put_s(p, " stk "), st[vp->stk_state < 4 ? vp->stk_state : 3]);
            if (vp->stk_state <= KN_AS_TRIP) { p = put_u(put_s(p, " used "), vp->stk_used); p = put_u(put_s(p, " of "), KN_ASTACK_USABLE); }
        }
        *p = 0;
    }
    if (names) {                  /* page 7: worst line, its three rows, average line, its two rows (no voice line) */
        char avgline[48];
        for (int i = 0; i < 48; i++) avgline[i] = out[3][i];
        src_rows(vp, 0, vp->worst.nominal ? vp->worst.nominal : 580499u, &out[1], 3);
        for (int i = 0; i < 48; i++) out[4][i] = avgline[i];
        src_rows(vp, 1, vp->worst.nominal ? vp->worst.nominal : 580499u, &out[5], 2);
    }
    if (vp->sw[KD_SW_K1B] && !names)                           /* K1b: cycles per fill per bank, average then worst */
        for (int i = 0; i < KD_K1B_KINDS; i++) {
            char *p = put_s(out[3 + i], i ? "dirty" : "clean");
            for (int b = 0; b < KD_BANKS; b++) { *p++ = ' '; p = vp->k1b_n[i][b] ? put_k(p, vp->k1b_avg[i][b]) : put_s(p, "-"); }
            p = put_s(p, " max");
            for (int b = 0; b < KD_BANKS; b++) { *p++ = ' '; p = vp->k1b_n[i][b] ? put_k(p, vp->k1b_max[i][b]) : put_s(p, "-"); }
            *p = 0;
        }
    if (!names) {                                            /* page 8: the voice line (page 7 has avg rows there) */
        uint32_t nom = vp->worst.nominal ? vp->worst.nominal : 580499u;
        char *p = out[6];
        if (!vp->voice_max) p = put_s(p, "voice --");             /* stock engines render inside R246: not timed */
        else {
            p = put_p1(put_s(p, "voice "), vp->voice_max, nom); *p++ = '%'; *p++ = ' ';
            p = put_s(p, kd_engine_name ? kd_engine_name((int)vp->voice_engine) : "?");
        }
        p = put_p1(put_s(p, "  on "), vp->on_max, nom); *p++ = '%';      /* note_on */
        *p = 0;
    }
    /* the switches: ">l1 1 stk 0 cdp 1 k1b 0 ic 0 wa 0" (1 on, 0 off, - refused or not ready; since wa the values are
     * digits so the line fits the screen; the counter mode is not named here: the second line's tags say it,
     * i-stall / i-miss / mem / i-dma / sbuf) */
    for (int i = 0; i < KD_SWS; i++) {
        if (i) *q++ = ' ';
        if (i == dg_sel) *q++ = '>';
        q = put_s(put_s(q, DG_SW[i]), " ");
        *q++ = (i == KD_SW_L1 && !vp->l1_ready) || (i == KD_SW_IC && vp->ic_state == KD_IC_NONE) ||
               (i == KD_SW_WA && vp->wa_state == KD_WA_NONE) ? '-' : vp->sw[i] ? '1' : '0';
    }
    *q = 0;
}

static void diag_live(void) { if (DIAG_PAGE(sm_page) && kd_live) kd_live(); }
extern void kd_h0_view(uint32_t out[3]) __attribute__((weak));
static char *put_m2(char *p, uint32_t v)                    /* bytes as decimal MB, two decimals: "6.21m" */
{
    uint32_t c = (v + 5000u) / 10000u;
    p = put_u(p, c / 100); *p++ = '.'; *p++ = (char)('0' + c / 10 % 10); *p++ = (char)('0' + c % 10); *p++ = 'm';
    return p;
}
#endif
/* Frames count time, not updates: the frame governor (kennel/kn_gfx.c) can leave frames out, and R246's Gfx loop runs
 * faster while frames only record (screens/guiskip.c). One frame here is SM_FRAME_BLOCKS audio blocks (33.4 ms,
 * R246's 30 fps); the samples come every 8 / 32 / 256 such frames as before. */
#define SM_FRAME_BLOCKS 23u
#ifdef OP1_HOST
static uint32_t sm_host_fc;
#define SM_BLOCKS() (sm_host_fc += SM_FRAME_BLOCKS)                /* the harness: one frame per update, as before */
#else
#define SM_BLOCKS() (*(volatile uint32_t *)0xFF8016E0)            /* frame_counter: one per audio block */
#endif
static uint32_t sm_fc, sm_fc_acc;
static uint8_t sm_fc_ok;
static void sm_update(void *scr, int dt)
{
    diag_live();
    uint32_t fc = SM_BLOCKS(), steps = 1;
    if (sm_fc_ok) {
        sm_fc_acc += fc - sm_fc; steps = 0;
        while (sm_fc_acc >= SM_FRAME_BLOCKS) { sm_fc_acc -= SM_FRAME_BLOCKS; steps++; }
        if (steps > 256) steps = 256;                         /* every sample boundary once */
    }
    sm_fc = fc; sm_fc_ok = 1;
    int fast = 0, ram = 0, disk = 0;
    for (; steps; steps--, frame++) {
        if ((frame & 7) == 0) fast = 1;
        if ((frame & 31) == 16) ram = 1;
        if ((frame & 255) == 128) disk = 1;
    }
    if (fast) sample_fast();
    if (ram) sample_ram();
    if (disk) sample_disk();
    if (sm_frame) op1_node_set_visible(sm_frame, sm_page != PG_KEYVEL);   /* the key velocity page has no bars */
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
#if KN_DIAG
    if (DIAG_PAGE(sm_page) && !sm_ps_prof) {               /* pages 7 and 8: text only */
        if (!txt_ok) return;
        char lines[DG_LINES][48], b[48], t[56];
        diag_text(lines, b, sm_page == PG_DIAG);
        for (int i = 0; i < DG_LINES; i++) {
            const int alt = sm_page == PG_DIAG ? dg_alt_of[i] : -1;
            void *const o = alt >= 0 ? (void *)dg_alt[alt] : (void *)dg_mem[i];
            char *const last = alt >= 0 ? dg_alt_last[alt] : dg_last[i];
            int k = 0;
            while (lines[i][k] && lines[i][k] == last[k]) k++;
            if (lines[i][k] != last[k]) { op1_text_set(o, lines[i]); for (k = 0; (last[k] = lines[i][k]) != 0; k++) ; }
            op1_text_draw(o, r, ident);
        }
        char *q = t;
        q = put_u(q, (uint32_t)sm_page + 1); *q++ = '/'; q = put_u(q, PG_N); *q++ = ' ';
        q = put_s(q, b); *q = 0;
        bottom_text(r, t);
        return;
    }
#endif
    for (int row = 0; row < SM_ROWS && sm_page != PG_KEYVEL; row++) {
        int y = sm_row_y[row];
        if (row == SM_MIDI) {
            bar(r, SM_BX0, SM_MID - 4, y, midi_pct[0], midi_pk[0], sm_row_rgb[row], 1);
            bar(r, SM_MID + 4, SM_BX1, y, midi_pct[1], midi_pk[1], sm_row_rgb[row], 1);
        } else if (row == SM_DSP)
            audio_bar(r, y);
        else
            bar(r, SM_BX0, SM_BX1, y, v_pct[row], pk_pct[row], sm_row_rgb[row], row <= SM_DSP);
    }
    if (!txt_ok) return;
    static char last[SM_ROWS][24];
    for (int row = 0; row < SM_ROWS && sm_page != PG_KEYVEL; row++) {
        char s[24]; int k = 0;
        value_text(row, s);
        while (s[k] && s[k] == last[row][k]) k++;
        if (s[k] != last[row][k]) {                          /* text_set rebuilds the glyph lists: only on change */
            op1_text_set(txt_mem[2 * row + 1], s);
            for (k = 0; (last[row][k] = s[k]) != 0; k++) ;
        }
        op1_text_draw(txt_mem[2 * row], r, ident);
        op1_text_draw(txt_mem[2 * row + 1], r, ident);
    }
    if (sm_page != PG_KEYVEL) {
        op1_text_draw(txt_mem[2 * SM_ROWS], r, ident);
        op1_text_draw(txt_mem[2 * SM_ROWS + 1], r, ident);
    }
    extern int32_t op1_db_last_err __attribute__((weak));
    char t[96], *q = t;                                      /* the longest line is about 47; the peak values are
                                                              * uncapped (op1r-src 25d495f: its 48 overflowed) */
    q = put_u(q, (uint32_t)sm_page + 1); *q++ = '/'; q = put_u(q, PG_N); *q++ = ' ';
    if (sm_page == PG_KEYVEL && !sm_ps_prof) {               /* "11/11 sens 8  lin  min 16  top 4.0" */
        char kb[48]; kv_page_draw(r, kb); q = put_s(q, kb);
    } else if (sm_ps_prof) {                                           /* "paul 41 f12 m5 s9 b1 i12 o2" (% of the audio time) */
        static const char tag[7] = { 'g', 'f', 'm', 's', 'b', 'i', 'o' };
        int32_t sum = 0;
        for (int i = 0; i < 7; i++) sum += prof_pct[i];
        q = put_u(put_s(t, "paul "), (uint32_t)sum);
        for (int i = 0; i < 7; i++) { *q++ = ' '; *q++ = tag[i]; q = put_u(q, (uint32_t)prof_pct[i]); }
    } else if (sm_page == PG_AUDIO) {                        /* "1/6 inst 12 env 3 fx 20 rest 8" (% of the time) */
        int32_t inst = cy_pct[SMC_SYNTH] + cy_pct[SMC_SAMPLER] + cy_pct[SMC_DRUM];
        int32_t rest = v_pct[SM_DSP] - inst - cy_pct[SMC_ENV] - cy_pct[SMC_FX];
        q = put_u(put_s(q, "inst "), (uint32_t)inst); q = put_u(put_s(q, " env "), (uint32_t)cy_pct[SMC_ENV]);
        q = put_u(put_s(q, " fx "), (uint32_t)cy_pct[SMC_FX]); q = put_u(put_s(q, " rest "), (uint32_t)(rest < 0 ? 0 : rest));
    } else if (sm_page == PG_VOICES) {                       /* "2/6 synth 5 sampler 9 drum 3" */
        q = put_u(put_s(q, "synth "), (uint32_t)cy_pct[SMC_SYNTH]); q = put_u(put_s(q, " sampler "), (uint32_t)cy_pct[SMC_SAMPLER]);
        q = put_u(put_s(q, " drum "), (uint32_t)cy_pct[SMC_DRUM]);
        if (kn_shed_voices) q = put_u(put_s(q, " shed "), kn_shed_voices);   /* soft overload (kennel/kn_shed.c) */
    } else if (sm_page == PG_PLUGINS) {                      /* "3/6 plugins 17 refused 0" (+ skipped, last error) */
        q = put_u(put_s(q, "plugins "), (uint32_t)kn_loaded); q = put_u(put_s(q, " refused "), (uint32_t)kn_failed);
        if (kn_skipped) q = put_u(put_s(q, " skip "), (uint32_t)kn_skipped);
    } else if (sm_page == PG_PEAK) {                         /* "5/6 pk 61 inst 25 env 2 fx 19 rest 15": the slowest */
        uint32_t w[SMC_N + 2];                               /* block since the page opened (or a push), % of the block, */
        for (int i = 0; i < SMC_N + 2; i++) w[i] = sm_wb[i];  /* not capped at 100; rest from the raw cycles */
        uint32_t b = w[SMC_N + 1], ins = w[SMC_SYNTH] + w[SMC_SAMPLER] + w[SMC_DRUM], cl = ins + w[SMC_ENV] + w[SMC_FX];
        int32_t tot = pct_raw(w[SMC_N], b), inst = pct_raw(ins, b), env = pct_raw(w[SMC_ENV], b);
        int32_t fx = pct_raw(w[SMC_FX], b), rest = pct_raw(w[SMC_N] > cl ? w[SMC_N] - cl : 0, b);
        q = put_u(put_s(q, "pk "), (uint32_t)tot); q = put_u(put_s(q, " inst "), (uint32_t)inst);
        q = put_u(put_s(q, " env "), (uint32_t)env);
        if (sm_wb_fxn) q = put_u(put_s(q, " fx "), (uint32_t)fx); else q = put_s(q, " fx -");   /* no FX ran */
        q = put_u(put_s(q, " rest "), (uint32_t)rest);
    } else if (sm_page == PG_BOOT || sm_page == PG_BOOTK) {
        /* boot (after op1r-src b220d08): R246's own stage timers (OP_Main 0x019EFEEC: 25 x ms at 0x01AB3030; +0x10
         * mount + display, +0x18 db (open, clips with kennel's loader, FAT), +0x28 sounds, +0x50 screens with kennel's
         * screen work): "7/10 boot 9.1 mnt 4.2 db 1.2 snd 2.0"; then the screens and kennel's share:
         * "8/10 scr 1.5 kn plg 1.1 scr 0.4" (kennel/kn_boottime.c) */
        static const uint8_t slot[4] = { 0x10, 0x18, 0x28, 0x50 };
        static const char *const tag[3] = { " mnt ", " db ", " snd " };
#ifdef OP1_HOST
        static const int32_t bt[25];
#else
        const volatile int32_t *bt = (const volatile int32_t *)0x01AB3030;
#endif
        if (sm_page == PG_BOOT) {
            uint32_t tot = 0;
            for (int i = 0; i < 25; i++) tot += bt[i] > 0 ? (uint32_t)bt[i] : 0u;
            q = put_sec(put_s(q, "boot "), tot);
            for (int i = 0; i < 3; i++) q = put_sec(put_s(q, tag[i]), (uint32_t)(bt[slot[i] / 4] > 0 ? bt[slot[i] / 4] : 0));
        } else {
            /* lazy stock screens (kennel/kn_lzscr.c), off by default: an owner test that can crash the OP-1. Orange
             * sets it for the next boot; while it is on (now or next) the line says so instead of the timers */
            if (lz_next < 0) lz_next = op1_setting_get("boot", "lazy_screens", 0) != 0;   /* once a page opening */
            const int next = lz_next;
            if (kn_lz_on || next) {
                q = put_s(q, "lazy test ");
                q = put_s(q, kn_lz_on ? "on" : "off");
                if (next != (int)kn_lz_on) q = put_s(q, next ? ">on" : ">off");
                q = put_s(q, " can crash");
            } else {
                q = put_sec(put_s(q, "scr "), (uint32_t)(bt[slot[3] / 4] > 0 ? bt[slot[3] / 4] : 0));
                q = put_sec(put_s(q, " kn "), kn_bt_kennel[0]);
                q = put_sec(put_s(q, "/"), kn_bt_kennel[1]);
            }
        }
    } else if (sm_page == PG_BOOTD) {                        /* "9/10 open 0.4 clips 0.5 fat 0.1" */
        q = put_sec(put_s(q, "open "), kn_bt_split[0]); q = put_sec(put_s(q, " clips "), kn_bt_split[1]);
        q = put_sec(put_s(q, " fat "), kn_bt_split[2]);
    } else if (sm_page == PG_BOOTS) {                        /* "10/10 pre 1.2 0.6 slot 0.4 0.3 smp 0.1" (synth / drum) */
        q = put_sec(put_s(q, "pre "), kn_bt_split[3]); q = put_sec(put_s(q, " "), kn_bt_split[4]);
        q = put_sec(put_s(q, " slot "), kn_bt_split[5]); q = put_sec(put_s(q, " "), kn_bt_split[6]);
        q = put_sec(put_s(q, " smp "), kn_bt_split[7]);
    } else if (sm_page == PG_GAP) {                          /* "6/6 min gap 63%": the shortest start-to-start interval */
        uint32_t g = sm_gap_min, b = sm_wb[SMC_N + 1];       /* since then, % of the block (100: no late starts) */
        q = put_s(q, "min gap ");
        if (g != 0xFFFFFFFFu && b) { q = put_u(q, (uint32_t)pct(g, b)); *q++ = '%'; } else q = put_s(q, "--");
    } else {                                                 /* "4/6 db ok" / "db err 7" */
        q = put_s(q, "db ");
        if (sm_db_err && *sm_db_err) q = put_u(put_s(q, "err "), (uint32_t)*sm_db_err); else q = put_s(q, "ok");
        if (kn_hang && kn_hang[0] == 0x48414E47u) {          /* "4/10 db ok hang 01a3c0de 01e2f7ea": where the core was
                                                              * (RETN) and its return (RETS); tools/kennel/op1crash.py */
            q = put_x(put_s(q, " hang "), kn_hang[1]); q = put_x(put_s(q, " "), kn_hang[4]);
        }
#if KN_DIAG
        if (kd_h0_view) {                                    /* test build: "4/12 db ok h0 6.21m low 5.98m" (+ " fail 1"): */
            uint32_t h[3];                                   /* heap 0 free now and its low-water mark since boot, in */
            kd_h0_view(h);                                   /* decimal MB (kennel/kn_diag.c kd_h0) */
            q = put_m2(put_s(q, " h0 "), h[0]); q = put_m2(put_s(q, " low "), h[1]);
            if (h[2]) q = put_u(put_s(q, " fail "), h[2]);
        }
#endif
    }
    if (q - t > 60) q = t + 60;                              /* the display shows less */
    *q = 0;
    bottom_text(r, t);
}

const op1_screen_t SCREEN_sysmon = { sm_init, sm_update };

#if KN_DIAG
static int32_t dg_acc[4];
#endif
static int32_t lz_acc;
static void monitor_turn(int knob,int delta)
{
    if(knob==0){sm_turn(delta);return;}
    if(knob==3&&sm_page==PG_BOOTK){                          /* orange on the boot page: lazy stock screens next boot */
        lz_acc+=delta; int st=lz_acc/1024; if(!st)return; lz_acc-=st*1024;
        op1_setting_set("boot","lazy_screens",st>0);lz_next=st>0;return;
    }
    if(knob==3&&sm_page==PG_KEYVEL){                         /* orange on the key velocity page: calibration */
        static int32_t kv_acc; kv_acc+=delta; int st=kv_acc/1024; if(!st)return; kv_acc-=st*1024;
        op1_keyvel_diag *d=&op1_key_velocity?(op1_keyvel_diag *)op1_key_velocity.diag:0;
        if(d&&d->magic==OP1_KV_MAGIC)d->cmd=st>0?OP1_KV_CMD_CAL:OP1_KV_CMD_RESET;   /* keyvel acts on its main-loop pass */
        return;
    }
#if KN_DIAG
    if(!DIAG_PAGE(sm_page)||knob<1||knob>3)return;
    dg_acc[knob]+=delta;
    int st=dg_acc[knob]/1024;
    if(!st)return;
    dg_acc[knob]-=st*1024;
    if(!kd_view)return;
    kd_view(&dg_v); const kd_view_t *const vp=&dg_v;
    if(knob==3){if(kd_set_switch)kd_set_switch(dg_sel,st>0);return;}               /* orange: the selected switch on (right) / off (left) */
    if(knob==2){dg_sel=(dg_sel+KD_SWS+(st>0?1:-1))%KD_SWS;return;}                 /* white: which switch */
    if(kd_set_mode)kd_set_mode((int)((vp->mode+KD_MODES+(st>0?1:-1))%KD_MODES));     /* green: stall / count / mem / dma / wbuf */
#endif
}
static void monitor_push(int knob)   /* opened (-1) or any push: the worst block starts again */
{
    (void)knob;
    sm_wb_reset=1;
    lz_next=-1;                                              /* the boot page reads the setting again */
#if KN_DIAG
    if(kd_reset)kd_reset();
#endif
    diag_live();
}
static const op1_page_t monitor_page={1,"sysmon.svg",&SCREEN_sysmon,monitor_push,monitor_turn};
static const char *const monitor_claims[]={"page:t1",0};
const op1_feature_t FEATURE_sysmon={.api=OP1_FEATURE_API,.priority=1000,.name="sysmon",.page=&monitor_page,.claims=monitor_claims};
