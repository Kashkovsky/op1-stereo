/* STEFAN on / off (tape/tm.c): heap 0 for its cache and its L1 block, both taken only while it is on.
 *
 * kn_stefan_set(1), main loop or UI thread (never the audio ISR):
 *   1. R246's bytes are checked first, nothing written yet: the 840-byte game-mode range 0xFFA01D60..0xFFA020A8 must
 *      hash to R246's (FNV-1a, so no TE bytes here; kn_dec.c does the same) and the three CALL sites must hold R246's
 *      instructions (the 4 bytes each, as make_firmware.py's L1 tables keep them). Else KN_STEFAN_EL1.
 *   2. The cache from heap 0: 2 MiB (32 chunks) when heap 0 has that plus TM_RESERVE free, else 1 MiB (16), else
 *      KN_STEFAN_ENOMEM. kn_heap0_free is the total, not the largest piece, so malloc decides; its result must lie
 *      inside heap 0 (as guiskip.c checks), else it is given back and the next size tried.
 *   3. tape/tm_l1.S's block is written over the range by DTEST (kennel/kn_l1rt.c kn_l1rt_write, read back), R246's
 *      bytes kept in rs_orig. The range only runs in game mode (R4 == 2), which kennel never enters, and the block
 *      starts with a jump over itself, so writing it while audio runs is safe.
 *   4. The gather-head poke (CALL pcrel24 into the block): 0xFFA06E04 -> tm_l1_tpskip. It lies inside one 8-byte
 *      DTEST block, written with interrupts off: the audio ISR sees the old or the new instruction, never half of
 *      one, and it falls back to R246's own path while tm_live is 0. The two record call sites belong to
 *      kennel/kn_rec.c, which STEFAN asks for here: its dispatcher sends the block to tm_rec_entry while tm_live.
 *   5. tm_on = 1; tm_block makes STEFAN live from the next block (tape/tm.c).
 *   A failed write puts back what was written (pokes, block) and gives the memory back: KN_STEFAN_EWRITE.
 * kn_stefan_set(0): tm_on = 0, then wait until tm_block has run a block with it (tm_live 0: R246's gather runs again)
 * and the main loop's tm_service is out (tm_svc_busy); the poke and the block are restored from R246's bytes, the
 * record hook is given back and the cache freed. Off is complete: no L1 change, no heap, nothing per block (fxroute.c / kn_tape.c test two bytes).
 * The tracks' settings (speed, loops, mute, stop) stay for the next on; a tape switch resets them (tm_tape_switch).
 *
 * A toggle is refused while the tape or the album records (KN_STEFAN_EREC): see kn_stefan_set.
 * kn_stefan[6]: [0] 1 on, [1] the last kn_stefan_set result, [2] cache slots, [3] heap 0 free at the last on,
 * [4] the range's hash read at the last on, [5] the cache address.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include "../kn_mem.h"
#include "../kennel/kn_l1rt.h"
#include "../kennel/kn_rec.h"
#include "../op1_feature_tape.h"                       /* op1_tape_transport: the switch's guard */
#include "tm.h"

#define TM_L1_ADDR   0xFFA01D60u                     /* R246's game-mode branch of core_block_process .. */
#define TM_L1_ROOM   0x348u                          /* .. to 0xFFA020A8 */
#define TM_L1_FNV    0xE962E011u                     /* FNV-1a of R246's 840 bytes there */
#define TM_RESERVE   0x40000u                        /* heap 0 left to R246 at least (256 KiB) */
#define CHUNK_BYTES  0x10000u

volatile uint32_t kn_stefan[6];
volatile uint8_t kn_stefan_req;
volatile int32_t kn_stefan_res;
uint32_t kn_stefan_expect = TM_L1_FNV;               /* (the host test sets its own) */

#ifndef OP1_HOST
extern const uint8_t tm_l1_start[], tm_l1_end[], tm_l1_tpskip[], tm_hloop[];   /* tape/tm_l1.S */
#endif
#define L1_OF(off) (TM_L1_ADDR + (off))                 /* an offset in the block -> where it runs */

/* the CALL site: R246's instruction there (the gather loop's head reload, R0 = [SP + 0x68]) */
static const struct { uint32_t addr; uint8_t orig[4]; } site[1] = {
    { 0xFFA06E04, { 0x30, 0xE4, 0x1A, 0x00 } },
};
#define NSITE ((int)(sizeof site / sizeof site[0]))

#ifdef OP1_HOST
extern void *(*tm_host_malloc)(uint32_t);
extern void (*tm_host_free)(void *);
extern uint32_t tm_host_heap_free;
extern void tm_host_delay(void);                     /* stands in for a sleep: the test runs a block or the service */
extern uint32_t tm_host_album;                       /* the album state the switch's guard reads */
/* tape/tm_l1.S's block, which the host build has no assembler for: the test gives it as bytes and offsets */
extern const uint8_t *tm_host_l1;
extern uint32_t tm_host_l1_len, tm_host_l1_tpskip, tm_host_l1_hloop;
#define L1_SRC       tm_host_l1
#define L1_LEN       tm_host_l1_len
#define L1_TPSKIP    tm_host_l1_tpskip
#define L1_HLOOP     tm_host_l1_hloop
#define MALLOC(n)    tm_host_malloc(n)
#define FREE(p)      tm_host_free(p)
#define HEAP_FREE()  tm_host_heap_free
#define IN_HEAP0(p)  1
#define DELAY()      tm_host_delay()
#define CLI(m)       ((void)(m))
#define STI(m)       ((void)(m))
#define ALBUM_STATE  tm_host_album
#else
uint32_t kn_heap0_free(void);                        /* kennel/kn_boot.c */
#define MALLOC(n)    ((void *(*)(uint32_t))0x01A9F348)(n)
#define FREE(p)      ((void (*)(void *))0x01AA0040)(p)
#define HEAP_FREE()  kn_heap0_free()
#define IN_HEAP0(p)  ((uint32_t)(p) >= KN_HEAP0_LO && (uint32_t)(p) + 0x200000u <= KN_HEAP0_HI)
#define DELAY()      ((void (*)(int))0x0193E5C0)(2)  /* 2 ms (VDK_Sleep) */
#define CLI(m)       __asm__ volatile ("cli %0;" : "=d"(m) : : "memory")
#define STI(m)       __asm__ volatile ("sti %0;" : : "d"(m) : "memory")
#define ALBUM_STATE  (*(volatile int32_t  *)0xFF9002B4)   /* 6 / 7 while the album records (kennel/kn_tapes.c) */
#define L1_SRC       tm_l1_start
#define L1_LEN       ((uint32_t)(tm_l1_end - tm_l1_start))
#define L1_TPSKIP    ((uint32_t)(tm_l1_tpskip - tm_l1_start))
#define L1_HLOOP     ((uint32_t)(tm_hloop - tm_l1_start))
#endif

static uint8_t rs_orig[TM_L1_ROOM];                  /* R246's range while the block is in */
static void *cache;

static uint32_t fnv(const uint8_t *p, uint32_t n)
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static void *take_heap(int *nslots)
{
    const uint32_t fr = HEAP_FREE();
    kn_stefan[3] = fr;
    for (int n = TM_SLOTS_MAX; n >= TM_SLOTS_MAX / 2; n /= 2) {
        const uint32_t need = (uint32_t)n * CHUNK_BYTES;
        if (fr < need + TM_RESERVE) continue;
        void *m = MALLOC(need);
        if (!m) continue;
        if (!IN_HEAP0(m)) { FREE(m); continue; }
        *nslots = n;
        return m;
    }
    return 0;
}

static int poke(int i, int on)                       /* 1: written and read back */
{
    uint8_t b[4];
    if (on) {
        const kn_l1rt_poke_t p = { site[i].addr, L1_OF(L1_TPSKIP), 4, KN_L1RT_PCCALL, { 0 } };
        if (!kn_l1rt_encode(&p, b)) return 0;
    } else for (int k = 0; k < 4; k++) b[k] = site[i].orig[k];
    return kn_l1rt_write(site[i].addr, b, 4);
}

static void put_back(int npokes, int block)          /* undo an install: pokes first, then the range */
{
    for (int i = npokes - 1; i >= 0; i--) poke(i, 0);
    if (block) kn_l1rt_write(TM_L1_ADDR, rs_orig, TM_L1_ROOM);
    tm_hloop_l1 = tm_hloop_c;
}

static int stefan_on(void)
{
    const uint32_t len = L1_LEN;
    if (len > TM_L1_ROOM) return KN_STEFAN_EL1;      /* (make_firmware.py checks it too) */
    kn_l1rt_read(TM_L1_ADDR, rs_orig, TM_L1_ROOM);
    kn_stefan[4] = fnv(rs_orig, TM_L1_ROOM);
    if (kn_stefan[4] != kn_stefan_expect) return KN_STEFAN_EL1;
    for (int i = 0; i < NSITE; i++) {
        uint8_t b[4];
        kn_l1rt_read(site[i].addr, b, 4);
        for (int k = 0; k < 4; k++) if (b[k] != site[i].orig[k]) return KN_STEFAN_EL1;
    }
    int n = 0;
    void *m = take_heap(&n);
    if (!m) return KN_STEFAN_ENOMEM;
    if (!kn_l1rt_write(TM_L1_ADDR, L1_SRC, len)) { put_back(0, 1); FREE(m); return KN_STEFAN_EWRITE; }
#ifndef OP1_HOST
    tm_hloop_l1 = (tm_hloop_fn)L1_OF(L1_HLOOP);
#endif
    tm_attach((int16_t *)m, n);
    for (int i = 0; i < NSITE; i++)
        if (!poke(i, 1)) { put_back(i + 1, 1); tm_detach(); FREE(m); return KN_STEFAN_EWRITE; }
    if (kn_rec_hook(KN_REC_STEFAN, 1)) {                         /* the wish goes back too, or nothing undoes it */
        kn_rec_hook(KN_REC_STEFAN, 0); put_back(NSITE, 1); tm_detach(); FREE(m); return KN_STEFAN_EWRITE;
    }
    cache = m;
    kn_stefan[2] = (uint32_t)n; kn_stefan[5] = (uint32_t)(uintptr_t)m;
    tm_on = 1;
    kn_stefan[0] = 1;
    return 0;
}

static void stefan_off(void)
{
    tm_on = 0;
    for (int i = 0; i < 100 && tm_live; i++) DELAY();   /* tm_block runs one more block and clears it */
    if (tm_live) { uint32_t m; CLI(m); tm_live = 0; STI(m); }   /* no audio blocks (nothing reads it) */
    while (tm_svc_busy) DELAY();                     /* the main loop's tm_service is out of the cache */
    put_back(NSITE, 1);
    kn_rec_hook(KN_REC_STEFAN, 0);                   /* the record hook stays in while a pair is linked */
    tm_xoff = 0;
    tm_detach();
    FREE(cache);
    cache = 0;
    kn_stefan[0] = 0; kn_stefan[2] = 0; kn_stefan[5] = 0;
}

/* A toggle hands the record call over between STEFAN's writer and kennel/kn_rec.c's, and changes which owners want
 * the hook in L1 at all. A take latches its lanes at its first block, so a toggle inside one would leave the rest
 * of that take with the other writer - at best one track of a pair, at worst a take the undo step does not cover.
 * So it is refused while the tape or the album records, the same guard the link chord has (kennel/kn_pairs.c), and
 * through the same accessor: op1_tape_transport also calls the punch-quantize fade-out window recording (tape state
 * 4 or 5 while the run state already says 2), which a bare read of the run state would let a toggle through. */
int kn_stefan_set(int on)
{
    int r = 0;
    if (!on != !kn_stefan[0] && (op1_tape_transport() == OP1_TAPE_RECORDING || ALBUM_STATE == 6 || ALBUM_STATE == 7))
        r = KN_STEFAN_EREC;
    else if (on && !kn_stefan[0]) r = stefan_on();
    else if (!on && kn_stefan[0]) stefan_off();
    kn_stefan[1] = (uint32_t)r;
    return r;
}

void kn_stefan_service(void)                         /* main loop: the test poke (kn_stefan_req 1 on, 2 off) */
{
    const uint8_t q = kn_stefan_req;
    if (!q) return;
    kn_stefan_req = 0;
    kn_stefan_res = kn_stefan_set(q == 1);
}
