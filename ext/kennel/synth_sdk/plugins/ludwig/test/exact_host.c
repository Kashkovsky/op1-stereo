/* exact_host: the host build's hashes of ld_seq.h's regimes (the Blackfin's come from cost_guest.c on bcore;
 * exact_check.py compares them). Prints "REG <hex> renders <n> hash=<hex>" per regime.
 *   cc -O2 -DOP1_HOST -I synth_sdk -I synth_sdk/plugins/ludwig synth_sdk/plugins/ludwig/test/exact_host.c -lm
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "ludwig_host.h"
#define SQ_PITCH(inc) do { for (int i_ = 0; i_ < 128; i_++) host_pitch_inc[i_] = (int32_t)(inc); } while (0)
#define SQ_VEL(v, vel) (host_voice_vel[v] = (int16_t)((vel) << 8))
#define SQ_TIMED(x) x
#define SQ_BLK_END(r) ((void)(r))
#include "ld_seq.h"

int main(int argc, char **argv)
{
    static int16_t out[128];
    for (int a = 1; a + 1 < argc; a += 2) {
        const uint32_t reg = (uint32_t)strtoul(argv[a], 0, 0), n = (uint32_t)strtoul(argv[a + 1], 0, 0);
        memset(ld_v, 0, sizeof ld_v); memset((void *)ld_seen, 0, sizeof ld_seen); memset((void *)ld_req, 0, sizeof ld_req);
        memset(&ld_home, 0, sizeof ld_home); ld_home_ok = 0; ld_last = 127;
        sq_hash = 2166136261u;
        sq_run((const op1_engine_env_t *)&ENGINE_ludwig, n, reg, out);
        printf("REG %#x renders %u hash=%08x\n", reg, n, sq_hash);
    }
    return 0;
}
