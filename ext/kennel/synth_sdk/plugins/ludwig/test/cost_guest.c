/* cost_guest.c: LUDWIG on bcore (cost_sweep.py builds it as a tier-2 loader guest: the packed plugin file relocated
 * at T2_LOAD, the L1 pool's stand-ins with T2_L1=1): ld_seq.h's regime t2_cfg.knobs for t2_cfg.renders blocks.
 * Prints "T2 b0= bmax= bat= bsum= bn= hash=": block 0, the slowest later block and its index, the sum and count
 * (CYCLES of the plugin's calls only), and the FNV-1a hash of every output sample (= exact_host.c's).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#define main t2_guest_main_unused
#include "harness/tier2/guest.c"
#undef main

static inline uint32_t cyc(void) { uint32_t c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c)); return c; }
static uint32_t blk, b0, bmax, bat, bsum, bn;
void blk_end(uint32_t r) __attribute__((noinline));
void blk_end(uint32_t r)                              /* the memory model's cold flush point (tier2.memmodel_args) */
{
    if (r == 0) b0 = blk; else if (blk > bmax) { bmax = blk; bat = r; }
    bsum += blk; bn++; blk = 0;
}
#define SQ_PITCH(inc) set_pitch((int32_t)(inc))
#define SQ_VEL(v, vel) (((int16_t *)0xFF801064)[v] = (int16_t)((vel) << 8))
#define SQ_TIMED(x) do { uint32_t t_ = cyc(); x; blk += cyc() - t_; } while (0)
#define SQ_BLK_END(r) blk_end(r)
#include "ld_seq.h"

int main(void)
{
    put("T2");
    setup();
    kn_info in; const char *err = 0;
    if (kn_parse(t2_file, t2_file_size, OP1_PLUGIN_API, &in, &err) ||
        kn_relocate_far(t2_file, &in, (uint8_t *)ARENA_LO, ARENA_LO, KN_ARENA_SIZE, t2_exports, t2_export_count, &err, &t2_used)) {
        put_str("error", err);
    } else {
        sq_run((const op1_engine_env_t *)(ARENA_LO + in.entry_offset), t2_cfg.renders, t2_cfg.knobs, out);
        put_hex("b0", b0); put_hex("bmax", bmax); put_hex("bat", bat); put_hex("bsum", bsum); put_hex("bn", bn);
        put_hex("hash", sq_hash);
        static const char *const pn[8] = { "p0", "p1", "p2", "p3", "p4", "p5", "p6", "p7" };
        for (int i = 0; i < 8; i++) if (((volatile uint32_t *)0xFFB00800)[i]) put_hex(pn[i], ((volatile uint32_t *)0xFFB00800)[i]);
    }
    put("\n"); t2_write(line, n_line);
    return 0;
}
