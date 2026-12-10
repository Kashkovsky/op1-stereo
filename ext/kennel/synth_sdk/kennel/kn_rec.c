/* The tape record call hook: stereo takes on a linked pair with R246's own recorder
 * (kn_rec.h, docs/stereo/stereo-pairs.md, docs/stereo/r246-record-storage.md section 1).
 *
 * R246 calls tape_record_block 0xFFA06334 once per audio block, from two places in core_block_process
 * (0xFFA0217A on the render tail, 0xFFA02DCA on the no-render early-out), with the mono bus 0xFF800BB4. The routine
 * writes one track: the selected track W[0xFF802964] is its only per-track input. Everything else it does - the
 * write range under varispeed, reverse and loop wraps, the fade in and out, the 16-tap resampler, the overdub
 * saturation, the node's dirty lane bit and flush request, the take's extent - is the same whatever track it is.
 *
 * So a take on a linked pair runs that routine twice, once per lane, and puts back in between the six words and
 * 36 bytes it keeps across calls. Nothing of R246's recorder is reimplemented, so nothing of it can drift. The two
 * lanes are two lanes of the same cache nodes, so the second call finds every chunk the first touched at the head
 * of the cache's list and evicts nothing.
 *
 * Who the hook is installed for: STEFAN while it is on (its own writer takes over from here) and the pair link
 * while any pair is linked. With neither, the pokes are not in L1 and R246's own CALL stands, so a take is stock
 * byte for byte. The pokes are two 4-byte CALLs, each inside one 8-byte DTEST block, written with interrupts off:
 * the audio interrupt sees the old or the new instruction, never half of one (as kennel/kn_l1rt.c and
 * tape/tm_on.c). The link chord does nothing while the tape or the album records, so the hook is never installed or
 * taken out during a take.
 *
 * A lane's bus is the mono bus plus that side's difference, saturated: a stereo FX in the synth or drum slot
 * (kennel/kn_side.h) and, for the line, radio or USB input, half the difference of the input's two channels, which
 * is what R246's own saturating fold of them leaves out of the bus. A centred source has no difference, so both
 * lanes get R246's own bus pointer and the odd lane's take is a stock take byte for byte. Each lane is saturated
 * on its own, so a source already at full scale clips on the side that the difference pushes out, as it does on
 * STEFAN's writer and on the stereo bus.
 *
 * The input frames come from core_block_process's own local (hook.S _kn_rec_site reads [SP + 0x34]), so the value
 * is only ever one of the three buffers R246 fills: the two codec RX halves and the USB input. frames_ok checks
 * that before the pointer is read, and kn_rec_badptr counts anything else, which would mean R246 keeps that local
 * differently in the firmware the hook landed in. Then there is no input split and the slot FX's side still works.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include "kn_rec.h"
#include "kn_pairs.h"
#include "kn_side.h"
#include "../kn_mem.h"
#include "kn_l1rt.h"                                           /* the two pokes go in through DTEST */

#ifndef OP1_HOST
#include "../tape/tm.h"
#define REC_STOCK(b)  ((void (*)(void *))0xFFA06334)(b)
#define TAPE_RUN      (*(volatile uint32_t *)0xFF802960)       /* 1 while recording */
#define SEL_TRACK     (*(volatile uint32_t *)0xFF802964)       /* the track the routine writes */
#define POS_WRITTEN   (*(volatile int32_t  *)0xFF80298C)       /* the position already written, 1/64 sample */
#define GAIN_TO       (*(volatile int16_t  *)0xFF8029E0)       /* the gain ramp's end */
#define REC_STARTED   (*(volatile uint8_t  *)0x018C17D8)       /* take started */
#define REC_PHASE     (*(volatile int32_t  *)0x018C17DC)       /* the resampler's phase accumulator */
#define REC_DIR       (*(volatile int32_t  *)0x018C17E0)       /* the direction latch, +/- 0x800 */
#define REC_NODE      (*(volatile uint32_t *)0x018C17EC)       /* the cache node under the record head */
#define WIN_TAIL      ((volatile int16_t *)0xFF802A74)         /* the next block's filter window starts from these */
#define INPUT_MODE    (*(volatile uint32_t *)0xFF8010B0)       /* 1: Ear, the master overwrites the bus */
#define INPUT_SOURCE  (*(volatile uint32_t *)0xFF8010B4)       /* 0 mic, 1 line, 2 radio, 3 USB */
#define STEFAN_LIVE   tm_live
#define STEFAN_REC(b) tm_rec_entry(b)
#define CYCLES_NOW(v) __asm__ volatile ("%0 = CYCLES;" : "=d"(v))
#define CLI(m)        __asm__ volatile ("cli %0;" : "=d"(m) : : "memory")
#define STI(m)        __asm__ volatile ("sti %0;" : : "d"(m) : "memory")
#endif
#ifndef CLI
#define CLI(m)        ((void)((m) = 0))
#define STI(m)        ((void)(m))
#endif
#ifndef CYCLES_NOW
#define CYCLES_NOW(v) ((void)((v) = 0))
#endif

#define WIN_TAIL_N 18                                          /* int16: the 36 bytes at 0xFF802A74 */
#define BLOCK      64

volatile uint8_t kn_rec_lanes;
volatile uint32_t kn_rec_cyc, kn_rec_blocks;
#ifdef OP1_HOST
volatile uint8_t kn_rec_skip;                                  /* test poke: state words to leave out of the restore */
#define SKIP(b) (kn_rec_skip >> (b) & 1)
#else
#define SKIP(b) 0
#endif

/* ---- the state R246's recorder keeps between calls (docs/stereo/r246-record-storage.md section 1) ---- */
typedef struct {
    int32_t written, phase, dir;
    uint32_t node;
    int16_t gain_to;
    uint8_t started;
} rec_state;

/* W[0xFF8029E2] is not here: the routine writes it from W[0xFF8029E0] at its entry, before it looks at anything
 * else (0xFFA06380..0xFFA0638C), so putting the gain target back puts the ramp's start back too. */
static void state_save(rec_state *s)
{
    s->written = POS_WRITTEN; s->phase = REC_PHASE; s->dir = REC_DIR; s->node = REC_NODE;
    s->gain_to = GAIN_TO; s->started = REC_STARTED;
}
/* SKIP leaves one word out, so pairs_rec_test.c can show what each of them is for */
static void state_load(const rec_state *s)
{
    if (!SKIP(0)) POS_WRITTEN = s->written;
    if (!SKIP(1)) REC_PHASE = s->phase;
    if (!SKIP(2)) REC_DIR = s->dir;
    if (!SKIP(3)) REC_NODE = s->node;
    if (!SKIP(4)) GAIN_TO = s->gain_to;
    if (!SKIP(5)) REC_STARTED = s->started;
}

/* ---- the pair writer ---- */
static uint8_t take_lanes;                                     /* the lanes of the take in progress; 0: stock, one lane */
static int16_t tail[2][WIN_TAIL_N] kn_hot;                     /* each lane's own filter history */
static int16_t lane_bus[2][BLOCK] kn_hot;

/* R246 folds the input's two codec channels with a saturating sum and adds half of it to the bus, so the bus holds
 * the input's mid (L + R) / 2. Half their difference, added to the odd lane and taken off the even one, gives L and
 * R back; a centred input gives zero, so a mono source still records the same signal on both tracks. The mic is one
 * codec channel and R246 adds it whole on its usual path, so the mic is never split: its take stays centred.
 *
 * The frames pointer is core_block_process's own local, so it is only ever one of the three buffers R246 fills with
 * 64 frames of two int32 words: the codec RX ping-pong's two halves and the USB input (r246-record-storage.md
 * section 3). Anything else is not that local, is not read, and is counted in kn_rec_badptr. */
volatile uint32_t kn_rec_badptr;
#ifndef KN_REC_FRAMES_OK                                       /* (the host test points it at its own buffers) */
#define KN_REC_FRAMES_OK(a) ((a) == KN_REC_RX_A || (a) == KN_REC_RX_B || (a) == KN_REC_RX_USB)
#endif
static int frames_ok(const int32_t *frames)
{
    if (!frames || INPUT_MODE != 0 || INPUT_SOURCE == 0) return 0;
    if (KN_REC_FRAMES_OK((uint32_t)(uintptr_t)frames)) return 1;
    kn_rec_badptr++;
    return 0;
}

/* a take starts this block: the pair it records, and both lanes' filter history from R246's own window */
static uint8_t start_lanes(void)
{
    const int t = (int)(SEL_TRACK & 3);
    if (kn_pair_partner(kn_pair_link, t) < 0) return 0;
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < WIN_TAIL_N; i++) tail[k][i] = WIN_TAIL[i];
    return (uint8_t)(3u << (t & ~1));
}

static void pair_write(const int16_t *bus, const int32_t *frames, uint8_t lanes)
{
    const int odd = lanes & 1 ? 0 : 2;
    const int fx = INPUT_MODE != 1 && kn_side_take(&kn_side);
    const int in = frames_ok(frames);
    const int16_t *src[2] = { bus, bus };
    rec_state s;
    if (fx || in) {
        for (int i = 0; i < BLOCK; i++) {                      /* the odd lane gets L, the even lane R */
            const int32_t x = bus[i];
            const int32_t d = in ? ((frames[2 * i] >> 16) - (frames[2 * i + 1] >> 16)) >> 1 : 0;
            const int32_t dl = (fx ? kn_side.dl[i] : 0) + d, dr = (fx ? kn_side.dr[i] : 0) - d;
            lane_bus[0][i] = kn_side_sat(x + dl); lane_bus[1][i] = kn_side_sat(x + dr);
        }
        src[0] = lane_bus[0]; src[1] = lane_bus[1];
    }
    state_save(&s);
    for (int k = 0; k < 2; k++) {
        if (k) state_load(&s);
        if (!SKIP(6)) for (int i = 0; i < WIN_TAIL_N; i++) WIN_TAIL[i] = tail[k][i];
        SEL_TRACK = (uint32_t)(odd + k);
        REC_STOCK((void *)src[k]);
        for (int i = 0; i < WIN_TAIL_N; i++) tail[k][i] = WIN_TAIL[i];
    }
    SEL_TRACK = (uint32_t)odd;                                 /* R246 closes the take onto its selected track */
    kn_rec_lanes |= lanes;                                     /* both lanes ran the same path: both wrote or neither */
}

/* The audio ISR, in place of CALL tape_record_block (hook.S _l1_tramp_rec -> _kn_rec_site). frames is
 * core_block_process's input-frames local: 64 frames of two int32 words, left then right, or 0 with no input.
 * The take's lanes are latched at its start, as R246 latches its own take-started byte, so a take keeps the pair it
 * began with and its last (fade-out) block writes the same two lanes. */
void kn_rec_block(void *bus, const int32_t *frames)
{
    if (STEFAN_LIVE) { take_lanes = 0; STEFAN_REC(bus); return; }   /* STEFAN's own writer (tape/tm.c tm_record) */
    const int recording = TAPE_RUN == 1, started = REC_STARTED != 0;
    if (recording && !started) take_lanes = start_lanes();
    const uint8_t lanes = take_lanes;
    if (!recording) take_lanes = 0;
    if (!lanes) { REC_STOCK(bus); return; }
    uint32_t c0, c1;
    CYCLES_NOW(c0);
    pair_write((const int16_t *)bus, frames, lanes);
    CYCLES_NOW(c1);
    kn_rec_cyc += c1 - c0;
    kn_rec_blocks++;
}

/* ---- the counters, for devupd's STATS command (devupd/du.h DU_STATS, group 0) ---- */
extern volatile uint32_t tm_cyc, tm_blocks, tm_loads;            /* tape/tm.h: STEFAN's own block counters */
extern volatile uint32_t tm_rec_written, tm_rec_missed;          /* tape/tm.c: samples a STEFAN take wrote / dropped */
extern volatile uint8_t tm_on;                                   /* tape/tm.h */
/* Read-only, so a host asking for them can never change what the unit is doing. Word 6 packs the three small
 * states the counters need context from: the lanes the take in progress wrote, the link mask, and STEFAN. */
int kn_rec_stats(uint32_t *out, int cap)                         /* main loop; the word count, or -1 if it won't fit */
{
    if (cap < KN_REC_STATS_N) return -1;
    out[0] = (uint32_t)kn_rec_state[0]; out[1] = (uint32_t)kn_rec_state[1]; out[2] = (uint32_t)kn_rec_state[2];
    out[3] = kn_rec_cyc; out[4] = kn_rec_blocks; out[5] = kn_rec_badptr;
    out[6] = kn_rec_lanes | (uint32_t)kn_pair_link << 8 | (uint32_t)(tm_on != 0) << 16;
    out[7] = tm_cyc; out[8] = tm_blocks; out[9] = tm_loads;
    out[10] = tm_rec_written; out[11] = tm_rec_missed;
    return KN_REC_STATS_N;
}

/* ---- the two L1 pokes ---- */
volatile int32_t kn_rec_state[3];
#ifndef OP1_HOST
extern char l1_tramp_rec[];                                    /* hook.S, in .l1tramp at 0xFFA0BFB4 */
#define TRAMP_ADDR ((uint32_t)(uintptr_t)l1_tramp_rec)
#else
uint32_t kn_rec_host_tramp = 0xFFA0BFDC;                       /* the host tests' stand-in for it */
#define TRAMP_ADDR kn_rec_host_tramp
#endif
/* R246's instruction at each site: CALL 0xFFA06334, the same bytes make_firmware.py's tables keep */
static const struct { uint32_t addr; uint8_t orig[4]; } site[2] = {
    { 0xFFA0217A, { 0x00, 0xE3, 0xDD, 0x20 } },
    { 0xFFA02DCA, { 0x00, 0xE3, 0xB5, 0x1A } },
};
static int poke(int i, int on)                                 /* 1: written and read back */
{
    uint8_t b[4];
    if (on) {
        const kn_l1rt_poke_t p = { site[i].addr, TRAMP_ADDR, 4, KN_L1RT_PCCALL, { 0 } };
        if (!kn_l1rt_encode(&p, b)) return 0;
    } else for (int k = 0; k < 4; k++) b[k] = site[i].orig[k];
    return kn_l1rt_write(site[i].addr, b, 4);
}
static int install(int on)
{
    if (on)
        for (int i = 0; i < 2; i++) {                          /* R246's bytes first, nothing written yet */
            uint8_t b[4];
            kn_l1rt_read(site[i].addr, b, 4);
            for (int k = 0; k < 4; k++) if (b[k] != site[i].orig[k]) return KN_REC_EL1;
        }
    for (int i = 0; i < 2; i++)
        if (!poke(i, on)) {
            for (int k = i; k >= 0; k--) poke(k, !on);         /* the failed site too: its bytes may be half written */
            return KN_REC_EWRITE;
        }
    return 0;
}

static uint8_t want[KN_REC_OWNERS];

/* The two owners ask from different threads: the pair link from the KeyHandler (kennel/kn_pairs.c kn_pair_key) and
 * STEFAN from the main loop (tape/tm_on.c kn_stefan_set). Read-modify-write of want[] and the install that follows
 * it must be one step, or a key that arrives inside the main loop's call leaves the pokes and kn_rec_state[1]
 * disagreeing - the hook in L1 with nobody owning it, or out of L1 with an owner that thinks it is in.
 *
 * Interrupts off for the whole of it, rather than deferring the link's install to the main loop: the section is
 * eight DTEST accesses - a read of each site's 8-byte block, then for each site the read, write and read-back
 * kn_l1rt_write does - and kennel/kn_l1rt.c already runs every one of them with interrupts off for its own csync'd
 * pair of MMR writes. So this joins eight short windows into one - a few microseconds against the block's 1.45 ms.
 * Taking the hook out skips the first loop, so it is six. Deferring would need a request byte, a second toast path
 * for a refused install, and would leave a window where the pair plays stereo but a take that started in it is
 * still mono. */
int kn_rec_hook(int owner, int on)
{
    if (owner < 0 || owner >= KN_REC_OWNERS) return 0;
    uint32_t m;
    CLI(m);
    want[owner] = (uint8_t)(on != 0);
    int bits = 0;
    for (int i = 0; i < KN_REC_OWNERS; i++) bits |= want[i] << i;
    kn_rec_state[0] = bits;
    const int32_t r = (!!bits == !!kn_rec_state[1]) ? 0 : install(!!bits);
    if (!r) kn_rec_state[1] = !!bits;
    kn_rec_state[2] = r;
    STI(m);
    return (int)r;
}
