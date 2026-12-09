/* ld_seq.h: LUDWIG's fixed play sequences, shared by the Blackfin guest (cost_guest.c, on bcore) and the host
 * (exact_host.c), so a hash of every output sample proves the Blackfin build bit-exact with the host build, and the
 * guest's per-block cycles give the CPU table. The includer defines SQ_PITCH(inc), SQ_VEL(v, vel),
 * SQ_TIMED(x) and SQ_BLK_END(r) first.
 * Regimes (low byte): 0 a chord of six struck at block 0 and every 128 blocks (released at +100);
 *   1 six held, one restarted every 16 blocks round robin; 2 six held, every knob word changing every block;
 *   3 one voice restarted every 2 blocks round robin (fast playing); 4 a random sequence (starts, releases, the
 *   pedal (word 7 bit 8), knob changes every 41 blocks, page-2 words, pitches over the whole range; exactness).
 * Flags: 0x800 ATTACK's upper half (no excerpt: the synth from block 0); 0x100 velocity 127 (else 64, between the kept layers 7 and 10); keys (0x600): 0x000 the unsampled bass keys
 *   A#0 B0 C#1 D1 E1 F1 (the worst: 256-point tables, the most partials), 0x200 two octaves up, 0x400 C5..F5,
 *   0x600 one per register (A#0, E2, C#3, F#4, A#5, D#7).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef LD_SEQ_H
#define LD_SEQ_H
static uint32_t sq_rng;
static uint32_t sq_rnd(void) { sq_rng = sq_rng * 1664525u + 1013904223u; return sq_rng >> 8; }
/* 88.2 kHz increments of MIDI 0..127: round(2^32 x 440 x 2^((m - 69) / 12) / 88200) */
static const uint32_t sq_incs[128] = {
    398127u, 421801u, 446882u, 473455u, 501608u, 531436u, 563036u, 596516u,
    631987u, 669567u, 709381u, 751563u, 796254u, 843601u, 893765u, 946911u,
    1003217u, 1062871u, 1126073u, 1193033u, 1263974u, 1339134u, 1418763u, 1503127u,
    1592507u, 1687203u, 1787529u, 1893821u, 2006434u, 2125742u, 2252146u, 2386065u,
    2527948u, 2678268u, 2837526u, 3006254u, 3185015u, 3374406u, 3575058u, 3787642u,
    4012867u, 4251485u, 4504291u, 4772130u, 5055896u, 5356535u, 5675051u, 6012507u,
    6370030u, 6748811u, 7150117u, 7575285u, 8025735u, 8502970u, 9008582u, 9544261u,
    10111792u, 10713070u, 11350103u, 12025015u, 12740059u, 13497623u, 14300233u, 15150569u,
    16051469u, 17005939u, 18017165u, 19088521u, 20223584u, 21426141u, 22700205u, 24050030u,
    25480119u, 26995246u, 28600467u, 30301139u, 32102938u, 34011878u, 36034330u, 38177043u,
    40447168u, 42852281u, 45400411u, 48100060u, 50960238u, 53990491u, 57200933u, 60602278u,
    64205876u, 68023757u, 72068660u, 76354085u, 80894335u, 85704563u, 90800821u, 96200119u,
    101920476u, 107980983u, 114401866u, 121204555u, 128411753u, 136047513u, 144137319u, 152708170u,
    161788671u, 171409126u, 181601643u, 192400238u, 203840952u, 215961966u, 228803732u, 242409110u,
    256823506u, 272095026u, 288274639u, 305416341u, 323577341u, 342818251u, 363203285u, 384800477u,
    407681904u, 431923931u, 457607465u, 484818220u, 513647012u, 544190053u, 576549277u, 610832681u };
static uint32_t sq_inc(int m) { return sq_incs[m < 0 ? 0 : m > 127 ? 127 : m]; }
typedef struct { const op1_engine_env_t *e; int16_t params[8]; int on[6]; uint32_t inc[6]; } sq_t;
static void sq_start(sq_t *q, int v, int m, int vel)
{
    q->inc[v] = sq_inc(m); SQ_PITCH(q->inc[v]); SQ_VEL(v, vel);
    SQ_TIMED(q->e->voice.note_on(OP1_VOICE(v), q->params)); q->on[v] = 1;
}
static uint32_t sq_hash = 2166136261u;
static void sq_mix(const int16_t *b) { uint32_t h = sq_hash; for (int i = 0; i < 128; i++) h = (h ^ (uint16_t)b[i]) * 16777619u; sq_hash = h; }
static void sq_run(const op1_engine_env_t *e, uint32_t renders, uint32_t reg, int16_t *out)
{
    static const int keys[4][6] = { { 22, 23, 25, 26, 28, 29 }, { 46, 47, 49, 50, 52, 53 }, { 72, 73, 74, 76, 77, 78 },
                                    { 22, 40, 49, 66, 81, 99 } };
    static sq_t q;
    q.e = e; for (int i = 0; i < 8; i++) q.params[i] = i < 4 ? 16384 : 0;
    q.params[4] = (int16_t)OP1_ENGINE_MAGIC;
    for (int v = 0; v < 6; v++) q.on[v] = 0;
    const int sc = (int)(reg & 0xff), vel = (reg & 0x100) ? 127 : 64; const int *K = keys[(reg >> 9) & 3];
    if (reg & 0x800) q.params[6] = 32767;
    sq_rng = 0x9E3779B9u * (reg + 1);;
    for (uint32_t r = 0; r < renders; r++) {
        for (int v = 0; v < 6; v++) {
            int start = sc == 0 ? r % 128 == 0 : sc == 1 ? (r == 0 || (r % 16 == 0 && (int)(r / 16) % 6 == v)) :
                        sc == 2 ? r == 0 : sc == 3 ? (r == 0 || (r % 2 == 0 && (int)(r / 2) % 6 == v)) : 0;
            if (start) sq_start(&q, v, K[v] + (sc == 3 ? (int)((r / 12) % 3) : 0), vel);
            if (sc == 0 && r % 128 == 100) SQ_TIMED(e->voice.note_off(OP1_VOICE(v)));
        }
        if (sc == 2 && r) for (int i = 0; i < 8; i++) if (i != 4) q.params[i] = (int16_t)(sq_rnd() & 0x7fff);
        if (sc == 4) {
            const uint32_t x = sq_rnd();
            if (x % 5 == 0) { const int v = (int)((x >> 3) % 6); sq_start(&q, v, 12 + (int)((x >> 6) % 104), 1 + (int)((x >> 13) % 127)); }
            else if (x % 7 == 1) { const int v = (int)((x >> 3) % 6); SQ_TIMED(e->voice.note_off(OP1_VOICE(v))); }
            if (r % 41 == 0) for (int i = 0; i < 8; i++) if (i != 4) q.params[i] = (int16_t)(sq_rnd() & 0x7fff);
            if (r % 97 == 50) q.params[7] = (int16_t)((q.params[7] & ~0x100) | (int)((sq_rnd() & 1) << 8));   /* PEDAL: word 7 bit 8 */
        }
        for (int v = 0; v < 6; v++) {
            if (!q.on[v]) continue;
            int fin; SQ_TIMED(fin = e->finished(OP1_VOICE(v)));
            if (fin) { q.on[v] = 0; continue; }
            SQ_PITCH(q.inc[v]);
            SQ_TIMED(e->voice.render(OP1_VOICE(v), out, q.params));
            sq_mix(out);
        }
        SQ_BLK_END(r);
    }
}
#endif
