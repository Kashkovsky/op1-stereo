/* ludwig_render: host renders of the plugin's own code for listening (source only: no R246 decimator, FX or mixer).
 *   ludwig_render OUT.raw < SCRIPT     (OUT: int32 mono at 88.2 kHz, the six voices summed)
 * SCRIPT lines (t = seconds): "on t voice midi vel", "off t voice", "knob t word value", "pedal t 0|1", "end t".
 *   cc -O2 -DOP1_HOST -I synth_sdk -I synth_sdk/plugins/ludwig synth_sdk/plugins/ludwig/test/ludwig_render.c -lm
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "ludwig_host.h"
#include <string.h>

typedef struct { double t; char op[8]; int a; double b; int c; } ev_t;
static ev_t ev[20000];

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: ludwig_render OUT.raw < script\n"); return 2; }
    int n = 0; char line[256]; double tend = 0;
    while (fgets(line, sizeof line, stdin) && n < 20000) {
        ev_t e = { 0 }; int c = 0; double b = 0, t = 0; int a = 0; char op[8] = { 0 };
        int got = sscanf(line, "%7s %lf %d %lf %d", op, &t, &a, &b, &c);
        if (got < 2) continue;
        strcpy(e.op, op); e.t = t; e.a = a; e.b = b; e.c = c;
        if (!strcmp(op, "end")) tend = t; else ev[n++] = e;
    }
    int16_t k[8] = { 16384, 16384, 16384, 16384, 0, 0, 0, 0 };
    k[4] = (int16_t)OP1_ENGINE_MAGIC;
    FILE *f = fopen(argv[1], "wb");
    long nb = R246_CALLS(tend); int j = 0; int32_t mix[128];
    for (long b = 0; b < nb; b++) {
        const double t = b / R246_CALL_HZ;
        while (j < n && ev[j].t <= t) {
            ev_t *e = &ev[j++];
            if (!strcmp(e->op, "on")) h_note_on(e->a, e->b, e->c, k);
            else if (!strcmp(e->op, "off")) h_note_off(e->a);
            else if (!strcmp(e->op, "knob")) k[e->a] = (int16_t)e->b;
            else if (!strcmp(e->op, "pedal")) k[7] = (int16_t)((k[7] & ~0x100) | (e->a ? 0x100 : 0));
        }
        h_block(k, mix, 0);
        fwrite(mix, 4, 128, f);
    }
    fclose(f);
#ifdef LD_HOST_STATS
    fprintf(stderr, "table peak %d\n", ld_tabpk);
#endif
    return 0;
}
