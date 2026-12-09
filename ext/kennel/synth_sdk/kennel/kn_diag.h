/* Diagnostic counters (kennel/kn_diag.c, ARCHITECTURE.md "Diagnostic counters"): hardware event counters split like
 * the resource monitor's page 5, CPLB replacements, the worst and the average audio block (monitor page 7).
 * The ISR side is integers only, no libc: a few MMR / L1 loads at the split points that already read CYCLES.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef KN_DIAG_H
#define KN_DIAG_H
#include <stdint.h>

/* ---- performance monitor (Blackfin core MMRs 0xFFE08000 PFCTL, 0xFFE08100 PFCNTR0, 0xFFE08104 PFCNTR1) ----
 * counter 0: event 0x82 "code fill" (I-cache line fills / stalls), counter 1: event 0x9A "data cache fills, bank A"
 * (L1 data A is the only data cache on the OP-1). PFCNTx = 1 counts occurrences (misses), 0 counts the cycles the event
 * is active (stall cycles). Event table: Linux arch/blackfin/kernel/perf_event.c (ADI), bit layout bfin_pfmon.h. */
#define KD_PFCTL     0xFFE08000u
#define KD_PFCNTR0   0xFFE08100u
#define KD_PFCNTR1   0xFFE08104u
#define KD_EV_ICODE  0x82u
#define KD_EV_DFILL  0x9Au
/* page 7's green: what the two counters count. stall / count: the fill events above as stall cycles or occurrences;
 * diag-iso adds (event legend of Linux perf_event.c; 's' events counted as cycles, 'o' as occurrences):
 * mem  0x90 "processor to memory stalls" (s) / 0x98 "data stalls" (s)
 * dma  0x80 "code memory fetches stalled due to DMA" (o) / 0x97 "data collision stalls" (s)
 * wbuf 0x92 "data store buffer full stalls" (s) / 0x93 "data memory write buffer full stalls" (s) */
enum { KD_MODE_STALL, KD_MODE_COUNT, KD_MODE_MEM, KD_MODE_DMA, KD_MODE_WBUF, KD_MODES };
extern const uint8_t kd_mode_ev[KD_MODES][2], kd_mode_cnt[KD_MODES][2];   /* event, 1 = occurrences, per counter */

/* ---- CPLB manager's round-robin pointers (R246 L1 data, docs/firmware/clocks-memory.md 4.2): {first, victim, end},
 * each the address of a DCPLB_ADDRn / ICPLB_ADDRn register; the victim moves 4 bytes per replacement ---- */
#define KD_CPLB_D    0xFF802D74u
#define KD_CPLB_I    0xFF802D80u

/* metrics of a class / block: cycles, counter 0, counter 1, D-CPLB and I-CPLB replacements */
enum { KD_CY, KD_P0, KD_P1, KD_CD, KD_CI, KD_M };
enum { KD_INST, KD_FX, KD_REST, KD_ALL, KD_C };  /* plugin/iter synth render + note_on, synth/drum/master FX, the rest */

typedef struct { uint32_t p0, p1, cd, ci, n; } kd_snap;   /* n: audio blocks ended (kd_blocks); KD_SNAP_OFF: not taken */
extern volatile uint32_t kd_blocks;
/* The counters work only while page 7 shows: kd_live() (thread level, sysmon.c: every frame on page 7, its open, a push,
 * turning to it) keeps them on for KD_LIVE_BLOCKS more blocks (about 6 s at 689 blocks a second on the unit; the GUI
 * draws about 30 frames a second). kd_act: on for the block running now (set at kd_block_begin). Off, every tap below
 * is a load and a branch; the first block on again starts the worst block afresh and the average from that block. */
#define KD_LIVE_BLOCKS 4096u
#define KD_SNAP_OFF    0xFFFFFFFFu
extern volatile uint32_t kd_act;
void kd_live(void);

#ifdef OP1_HOST
extern uint32_t kd_host_pf[2], kd_host_cplbtab[2][3];   /* the test's counters and CPLB pointers {first, victim, end} */
extern uint16_t kd_host_amgctl;                  /* stands in for EBIU_AMGCTL */
extern uint32_t kd_host_fill[4];          /* K1b: the cycles a host "fill" takes per bank (+ 30 when dirty) */
extern uint32_t kd_host_imem, kd_host_icplb_addr[16], kd_host_icplb_data[16], kd_host_icplb_tab[48];   /* KD_SW_IC */
extern uint32_t kd_host_ic_writes, kd_host_ic_bad, kd_host_ic_pulses;   /* slot writes, writes with ENICPLB on, LRUPRIORST pulses */
extern uint32_t kd_host_dmem, kd_host_dcplb_addr[16], kd_host_dcplb_data[16], kd_host_dcplb_tab[48];   /* KD_SW_WA */
extern uint32_t kd_host_wa_writes, kd_host_wa_bad;                      /* slot writes, writes with ENDCPLB on */
static inline void kd_snap_take(kd_snap *s)
{ s->p0 = kd_host_pf[0]; s->p1 = kd_host_pf[1]; s->cd = kd_host_cplbtab[0][1]; s->ci = kd_host_cplbtab[1][1]; s->n = kd_blocks; }
#else
extern volatile uint32_t kd_pf_live;            /* set by kd_init on the OP-1 (not on bcore: harness/tier2/boot.c) */
static inline void kd_snap_take(kd_snap *s)
{
    if (kd_pf_live) { s->p0 = *(volatile uint32_t *)KD_PFCNTR0; s->p1 = *(volatile uint32_t *)KD_PFCNTR1; }
    else s->p0 = s->p1 = 0;
    s->cd = ((volatile uint32_t *)KD_CPLB_D)[1]; s->ci = ((volatile uint32_t *)KD_CPLB_I)[1];
    s->n = kd_blocks;
}
#endif
/* the dispatcher's taps: a snapshot only while counting (kd_act), else just the mark that none was taken */
static inline void kd_snap_now(kd_snap *s) { if (kd_act) kd_snap_take(s); else s->n = KD_SNAP_OFF; }

/* ISR side (dispatcher.c, screens/sysmon_core.c) */
void kd_charge(int cls, const kd_snap *s0, uint32_t cycles);   /* a timed call of class cls ended */
void kd_voice(int engine, uint32_t cycles);      /* one voice render (engine order, 0 = stock iter) */
void kd_note_on(int voice, int engine, uint32_t cycles);
void kd_block_begin(void);
/* cycles: the whole callback (sysmon_core.c d), cb: R246's callback inside it; the named sources (kn_src.h) were
 * charged inside cb: R246 = cb - the named ones (+ stock calls wrappers charged), KN += cycles - cb */
void kd_block_end(uint32_t cycles, uint32_t nominal, uint32_t fx_calls, uint32_t cb);

/* ---- page 7's switches: white selects one, orange flips it (right on, left off). None is persisted: every boot
 * starts with the default in brackets.
 *   KD_SW_L1   the core L1 pool for every plugin (kennel/kn_l1.c)                                     [on]
 *   KD_SW_STK  R246's audio callback on its own L1 stack (kennel/kn_astack.c)                         [off]
 *   KD_SW_CDP  EBIU_AMGCTL bit 8 CDPRIO: 1 = DMA wins external-bus conflicts against the core, 0 = the core wins
 *              (ADI BF52x HRM / Linux Kconfig C_CDPRIO "DMA has priority over core for ext. accesses")  [0: kn_boot.c clears it at boot since 2026-11-07; R246 sets 1]
 *   KD_SW_K1B  the per-bank SDRAM fill-latency probe at each block's start (below)                      [off]
 *   KD_SW_IC   I-cache LRU priority for plugin code: CPLB_LRUPRIO on the code arena's instruction CPLB (below) [off]
 *   KD_SW_WA   write-allocate on R246's write-back SDRAM data pages 0x01000000..0x01FFFFFF (below)            [off] ---- */
enum { KD_SW_L1, KD_SW_STK, KD_SW_CDP, KD_SW_K1B, KD_SW_IC, KD_SW_WA, KD_SWS };
#define KD_AMGCTL    0xFFC00A00u                 /* 16-bit MMR */
#define KD_CDPRIO    0x0100u
#define KD_HW_VARIANT 0xFF906A54u                /* R246's hardware_variant byte (audio_codec_probe 0x0191AF28) */
/* 1: kn_boot.c may clear CDPRIO at boot on this board. Only hardware_variant 1 (CS42L52 board: GPIO-bus or SSD1963
 * panels): the TE ISR restarts DMA0 for every frame at the panel's RAM window, so a late sample costs one frame at
 * most. Variant 0 (the first OP-1 board, SPI/RGB panel, display_rgb_dma_start 0x01A2FFEC) streams one self-linking
 * DMA0 descriptor into the PPI against free-running timer syncs and never resyncs: a PPI underrun moves the picture
 * for the rest of the session. This was the cause of the shifted, wrapped screen two rev1 testers saw on the 3.2.4 beta:
 * the build that keeps CDPRIO 1 on variant 0 fixed it on a tester's unit (2026-11-10). Why the shift seemed to grow from
 * one power cycle to the next is not explained.
 * Any other value (not probed yet, unknown) keeps R246's CDPRIO 1. */
static inline int kd_cdprio_clear_ok(uint8_t hw_variant) { return hw_variant == 1; }

/* ---- KD_SW_IC: plugin code first in the instruction cache (ARCHITECTURE.md "Diagnostic counters", switch ic).
 * The I-cache (16 KB, 4 ways x 128 sets, 32-byte lines) keeps one priority bit per line, stored from the line's
 * ICPLB_DATAx CPLB_LRUPRIO at the fill. Replacement (ADSP-BF533 HRM rev 3.4 p. 6-21, the BF52x core is the same): a
 * high line replaces an invalid way, then the least recent low, then the least recent high; a low replaces only
 * invalid ways or lows; if all four ways of the set are high, a low is fetched but NOT cached. IMEM_CONTROL bit 13
 * LRUPRIORST = 1 turns every cached high into a low (it must be 0 again for new fills to store the bit, HRM p. 6-9).
 * On: R246's instruction CPLB table entry for the code arena's 4 MB page (kn_boot.c kn_arena_lo: a heap-0 page
 * 0x00000000 / 0x00400000 / 0x00800000 / 0x00C00000, or 0x02800000 for the fixed KN_ARENA_LO..HI; refused when the
 * arena spans two pages; in R246's table at 0xFF802CCC, docs/firmware/clocks-memory.md 4.2) and the live ICPLB slot
 * holding that page get LRUPRIO: 0x00031005 -> 0x00031105 (every SDRAM page has 0x00031005 in R246's table).
 * Instruction fetches from a heap-0 page are plugin code only (heap 0 holds data and, since 2026-10-31, the arena). Every plugin's code (render, note_on, screens) then fills as high: R246's code
 * (page 0x01800000) and kennel's core (0x01C00000) can no longer evict it. The live slot is written the way R246's
 * own CPLB manager writes it (0xFFA09648..0xFFA096AA): ENICPLB off, SSYNC, ICPLB_DATAx, ENICPLB on, SSYNC; plus
 * interrupts masked and an 8-byte aligned store to IMEM_CONTROL behind an SSYNC (Linux lock.S). If R246's CPLB
 * manager ever reloads that slot it reloads the patched table entry. Off: both back to 0x00031005, then an
 * LRUPRIORST pulse (1, then 0) so no stale high is left. Refused ("ic -") when the table entry or the live slot is not
 * exactly the expected value. Off at every boot (R246 loads its table from the LDR), never persisted, nothing written
 * at boot, nothing in the audio path. Worst case: sets whose four ways hold plugin lines fetch R246's code that maps
 * there uncached (a low is never cached in a full-high set): REST and stock engines get slower; switching ic off
 * (or a reboot) undoes it. ---- */
#define KD_IMEM_CONTROL 0xFFE01004u
#define KD_ICPLB_ADDR0  0xFFE01100u
#define KD_ICPLB_DATA0  0xFFE01200u
#define KD_ICPLB_N      16
#define KD_ICPLB_TAB    0xFF802CCCu              /* R246's instruction CPLB table: {addr, data} pairs, 0xFFFFFFFF ends it */
#define KD_ICPLB_TAB_N  24                       /* entries looked at, at most (R246 has 18 + the end) */
#define KD_IC_PAGE      0x02800000u              /* the 4 MB page of the fixed code arena (kn_mem.h KN_ARENA_LO) */
#define KD_IC_STOCK     0x00031005u              /* CPLB_VALID | CPLB_USER_RD | CPLB_L1_CHBL | PAGE_SIZE_4MB */
#define KD_LRUPRIO      0x00000100u              /* ICPLB_DATAx CPLB_LRUPRIO (Linux def_LPBlackfin.h) */
#define KD_LRUPRIORST   0x00002000u              /* IMEM_CONTROL bit 13 */
#define KD_ENICPLB      0x00000002u              /* IMEM_CONTROL bit 1 */
enum { KD_IC_OFF, KD_IC_ON, KD_IC_NONE };       /* none: refused, the CPLBs were not as expected */

/* ---- KD_SW_WA: write-allocate on R246's write-back data pages (OP1-Emulator docs/idle-cpu-analysis-2026-11-07.md,
 * proposal 4). R246's data CPLB table (L1 data A 0xFF802C34, docs/firmware/clocks-memory.md 4.2) maps 0x01000000,
 * 0x01400000, 0x01800000 and 0x01C00000 (entries 5..8: R246's image, data and BSS, kennel's core and BSS) as 4 MB
 * cacheable write-back pages without CPLB_L1_AOW (0x8000: 0 = allocate cache lines on reads only, 1 = on reads and
 * writes). The model (op1emu memmodel, noalloc variants) assumes a store that misses there goes to SDRAM through the
 * write buffer and stalls when it is full: 300+ write misses per idle block. Doubt: ADI's DCPLB_DATA description and
 * Linux (cplb.h, cplbmgr.c) pair AOW only with CPLB_WT ("valid only if write-through cacheable"), so on a write-back
 * page the bit may do nothing, and the hardware may already allocate there. This switch is the unit test of exactly
 * that: no change in page 7's wbuf / mem counters with wa on means the bit is ignored on write-back pages.
 * On: AOW set in those four table entries and in every live DCPLB slot (DCPLB_ADDR0..15 0xFFE00100..) that holds one
 * of the pages, the slot written with the data CPLBs off (DMEM_CONTROL ENDCPLB, bit 1), interrupts masked, SSYNC
 * around, as R246's CPLB manager writes a slot. Only bit 15 changes: DIRTY (0x80, which R246's manager may set on a
 * page's first write) is kept. Off: AOW cleared the same way. Refused ("wa -" until reboot, nothing written) unless
 * every entry and slot holds R246's value 0x0003101D, DIRTY aside. Not persisted, nothing written at boot, nothing in
 * the audio path. Risk: a buffer in those pages that R246 writes and DMA then reads (USB, NAND, SPORT) relied on a
 * missed store reaching SDRAM at once; with AOW it stays dirty in the cache until evicted. R246 has to flush such
 * buffers already (a store that hits a cached line stays in the cache today too), but nothing proves it does: on the
 * unit try it without writing to flash, and watch USB audio / MIDI. ---- */
#define KD_DMEM_CONTROL 0xFFE00004u
#define KD_DCPLB_ADDR0  0xFFE00100u
#define KD_DCPLB_DATA0  0xFFE00200u
#define KD_DCPLB_N      16
#define KD_DCPLB_TAB    0xFF802C34u              /* R246's data CPLB table: {addr, data} pairs, 0xFFFFFFFF ends it */
#define KD_DCPLB_TAB_N  24
#define KD_WA_STOCK     0x0003101Du              /* VALID | USER_RD | USER_WR | SUPV_WR | L1_CHBL | PAGE_SIZE_4MB */
#define KD_WA_DIRTY     0x00000080u
#define KD_AOW          0x00008000u              /* DCPLB_DATAx CPLB_L1_AOW */
#define KD_ENDCPLB      0x00000002u              /* DMEM_CONTROL bit 1 */
#define KD_WA_PAGES     4
extern const uint32_t kd_wa_page[KD_WA_PAGES];   /* 0x01000000, 0x01400000, 0x01800000, 0x01C00000 */
enum { KD_WA_OFF, KD_WA_ON, KD_WA_NONE };

/* ---- K1b: what one SDRAM line fill costs, per SDRAM internal bank (address bits 25:24 with the OP-1's 64 MB,
 * 10-bit-column SDBCTL; OP1-Emulator run/l1-opt-2026-10-30/systemic/report.md section 7). At kd_block_begin, with
 * interrupts masked, one kind and one bank per block (eight blocks for the set), KD_K1B_LINES lines each:
 *   clean: FLUSHINV the line F and two other lines of its cache set (C1 = F + 256 KB, C2 = F + 512 KB, other SDRAM
 *          rows of the same bank), load C1 and C2 (the set now holds two clean lines), then time a dependent load of
 *          F (minus the same load again, now a hit): a fill with a clean victim, after a row change in that bank.
 *   dirty: the same with kennel's own line V (core BSS, bank 1, same cache set) loaded and stored first, so V is the
 *          set's least recent line and dirty: F's fill evicts it (the victim goes back to bank 1).
 * F, C1, C2 are only read (FLUSHINV writes a dirty line back before dropping it, so nothing is lost); the only store
 * is to V. Lines 16 KB apart (same set whatever the set mapping) in 4 MB CPLB pages R246 keeps hot. ---- */
#define KD_K1B_LINES 8
#define KD_BANKS     4
enum { KD_K1B_CLEAN, KD_K1B_DIRTY, KD_K1B_KINDS };
extern const uint32_t kd_k1b_base[KD_BANKS];

void kd_init(void);                              /* kn_boot_hook: counters on, CPLB pointer ranges */

/* page 7's named breakdown (kn_src.h): per source of the worst block and the average, cycles; the source's tag and
 * name resolved at kd_view (thread level). Index 0 KN, 1 R246, 2 other, then the sources in the order they first ran
 * since the page opened or a push (one that did not run in the block of the push is dropped then). */
#define KD_SRC_MAX   24
#define KD_NAME_LEN  9                            /* 8 characters and the end */
typedef struct { uint16_t id; char tag[5]; char name[KD_NAME_LEN]; uint32_t worst, avg; } kd_src_view;

/* page 7 (screens/sysmon.c, exported in kennel/kn_exports.c) */
typedef struct {
    uint32_t v[KD_C][KD_M];                       /* per class: cycles, counters, CPLB replacements */
    uint32_t nominal, notes, fx_calls;
} kd_block;
typedef struct {
    kd_block worst, avg;                          /* avg: values x 1 (from a x256 running sum) */
    uint32_t voice_max, voice_engine, on_max, on_engine;   /* since the reset */
    uint32_t blocks, cplb_d, cplb_i;              /* since the reset */
    uint32_t mode;
    uint32_t mode_cnt[2];                         /* the mode's counters: 1 = occurrences, 0 = cycles */
    uint32_t l1_on, l1_ready;                     /* the L1 pool (kn_l1.c): switched on, taken over at boot */
    uint32_t sw[KD_SWS];                          /* the switches' positions (KD_SW_STK: kn_astack_state() == KN_AS_ON) */
    uint32_t stk_state, stk_used;                 /* kn_astack.h KN_AS_*, deepest use since the last fill (bytes) */
    uint32_t k1b_avg[KD_K1B_KINDS][KD_BANKS], k1b_max[KD_K1B_KINDS][KD_BANKS], k1b_n[KD_K1B_KINDS][KD_BANKS];
    uint32_t ic_state;                            /* KD_IC_* */
    uint32_t wa_state;                            /* KD_WA_* */
    uint32_t src_n;                               /* named breakdown (above) */
    kd_src_view src[KD_SRC_MAX];
} kd_view_t;
void kd_view(kd_view_t *v);
void kd_reset(void);                             /* page 7 push: worst block and maxima start again */
void kd_set_mode(int mode);
void kd_set_l1(int on);                          /* the L1 pool on / off (= kd_set_switch(KD_SW_L1, on)) */
void kd_set_switch(int sw, int on);              /* page 7 orange on the switch white selected */
const char *kd_engine_name(int order);

/* ---- heap 0's low-water mark (test build; ARCHITECTURE.md "Heap 0 low-water mark") ----
 * hook_h0malloc puts kd_h0_malloc in front of R246's heap_malloc(heap, size) 0x01AA0318, which every heap-0 user
 * reaches: malloc 0x01A9F348, calloc / realloc, VDK's thread, stack and object allocations from L1. After each heap-0
 * call (and once a frame from kn_screens_update, for realloc's in-place growth 0x01AA04E8) it counts the heap's used
 * bytes as the monitor's RAM row does and keeps the high-water mark, the caller sites and any failure. Free low-water
 * = kd_h0.size - kd_h0.used_hwm. kd_h0.used_phase is the same mark from 0 again whenever a debugger pokes it to 0. */
#define KD_H0_SITES 64
typedef struct { uint32_t ret, ret2, n, max, sum; } kd_h0_site_t;   /* heap_malloc's caller, its caller's (when linked) */
typedef struct {
    uint32_t size;                                /* heap 0's size (descriptor word 1) */
    uint32_t used, used_hwm, used_phase;          /* in use now / most since boot / most since the debugger's 0 */
    uint32_t bump_hwm;                            /* the bump pointer's furthest (heap base + this: never handed out) */
    uint32_t hwm_size, hwm_ret, hwm_ret2;         /* the call that set used_hwm (0: a frame sample) */
    uint32_t calls, fails, fail_size, fail_ret;   /* heap-0 calls; those that returned 0, the last one's size and site */
    uint32_t walk_max, samples;                   /* the longest free-list walk; frame samples taken */
    uint32_t nsites, dropped;                     /* site table entries used; calls with no room left in it */
} kd_h0_t;
extern volatile kd_h0_t kd_h0;
extern kd_h0_site_t kd_h0_sites[KD_H0_SITES];
void kd_h0_sample(void);                         /* Gfx, every frame (kn_screens_update) */
void kd_h0_view(uint32_t out[3]);                /* monitor: free now, free low-water since boot, failed calls */

#endif
