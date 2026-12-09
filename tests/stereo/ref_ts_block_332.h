/* hundekraft 3.3.2 plugins/strip/ts_dsp.h ts_block, unchanged but for its name: the reference for the mono path
 * (tape_width_test.c). Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
static uint8_t old_ts_block(ts_bank *k, const op1_tape_blk *b)
{
    uint8_t busy = 0, turn = 0xFF;
    int started = 0, running = 0;
    for (int c = 0; c < CS_NP; c++) k->lmod[c] = b->mod ? b->mod[c] : 0;
    for (int t = 0; t < OP1_TAPE_NTRK; t++) running += k->st[t].run;
    for (int j = 0; j < OP1_TAPE_NTRK; j++) {              /* from rr: the first steady track whose words moved (or
                                                             * that owes one) gets this block's coefficient turn */
        const int t = (k->rr + j) & 3;
        const uint8_t bit = (uint8_t)(1 << t);
        if (!(b->mask & bit)) continue;
        cs_state *s = &k->st[t];
        uint16_t tgt[CS_NP];
        const int on = b->kw[t][7] & OP1_TAPE_ON;
        ts_tgt(b, t, tgt);
        if (!s->run && (!on || ts_flat(tgt))) { s->valid = 0; continue; }
        if (!b->outs && !b->g[t] && !b->g[4 + t]) { if (s->run | s->valid) cs_reset(s); k->nskip++; continue; }
        if (!s->run) {                                     /* a start: one a block, and at most TS_MAX running */
            if (started || running >= TS_MAX) { busy |= bit; k->nskip++; continue; }
            started = 1; running++;
        }
        int moved = 0;
        if (s->steady) {
            moved = s->pend;
            for (int c = 0; c < CS_NP; c++) moved |= tgt[c] != s->sp[c];
        }
        /* steady, silent and nothing to retarget: skipped. A moved target is not (a silent track whose strip was just
         * switched OFF must run on to glide back to flat and stop, or the core keeps its takeover path) */
        if (s->run && s->steady && on && !moved && ts_silent(s, b->tr[t])) { busy |= bit; k->nskip++; continue; }
        s->hold = 1;
        if (turn == 0xFF && moved) { turn = (uint8_t)t; s->hold = 0; }
        cs_block(s, b->tr[t], tgt, on);
        k->nproc[t]++;
        if (s->run) busy |= bit;
    }
    if (turn != 0xFF) k->rr = (uint8_t)((turn + 1) & 3);
    return busy;
}
