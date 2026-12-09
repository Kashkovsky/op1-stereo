/* Strum: a strummed acoustic guitar from Jeff Learman's CC0 Martin HD28 samples (plan: OP1-Emulator
 * docs/native-guitar-plan-2026-11-03.md).
 *
 * One guitar for the whole engine: six strings (strum_player.h) that every OP-1 voice shares, as one guitarist would.
 * The newest held key picks the chord (strum_chords.h: its degree in the Key and Mode; the register from its octave);
 * the pattern (strum_patterns.h) plays it on a 16th grid that follows the OP-1 beat clock, or the tempo alone while
 * the clock stands still. The first key strums at once and starts the pattern in step with the clock's beats; a new
 * key while others are held strums its chord at once too (the pattern's first hits) and the pattern runs on in time,
 * skipping a grid step that would come within half a 16th of that strum; releasing the newest key hands the chord to
 * the newest one still held at the next step, with no strum of its own; releasing the last key stops the pattern and
 * lets the strings ring out (the strum under way finishes; the envelope's release sets how long). Only the
 * voice of the newest key renders the guitar (the others return silence), so its envelope and level apply, and CPU
 * stays at one guitar however many keys are held.
 *
 * Rate: R246's voice block is 128 samples at 88.2 kHz (decimated to 64 output frames), and OP1_PITCH_INC counts
 * 88.2 kHz steps. The guitar plays at 44.1 kHz, STRUM_N samples per call, and the block is its 2x upsample (the
 * midpoint filter (-1, 9, 9, -1) / 16, as juni). All times here (grid, spread, damping, the samples) are 44.1 kHz.
 *
 * Screen (the owner's concept B, OP1-Emulator docs/design/strum-v2/b.html; all drawn in code, strum.svg is empty):
 * the neck with the chord's fingering and the strings ringing, and four tabbed panels, one per encoder: the chord's
 * name, its degree in the key, the bar as down / up strokes, and the fret the shape sits at. Page 2 renames a tab.
 *
 * Knobs: blue Key, green Harmony (strum_chords.h), white Pattern (strum_patterns.h), orange Neck. Press for page 2
 * (preset words 5..7, 0 = the default): blue Swing, green Human, white Spread (time between strings). Turning Key,
 * Harmony or Neck while a key is held changes the chord at the next step.
 *
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#include "op1_plugin.h"
#if defined(OP1_HOST) && !defined(STRUM_BANK)       /* the screen harness links no bank: silent strings */
static const uint8_t strum_host_bank[240000];
#define STRUM_BANK strum_host_bank
#endif
#include "strum_player.h"
#include "strum_chords.h"
#include "strum_patterns.h"
#include "../../seq/seq_text.h"

#ifndef STRUM_TRACE                             /* host tests: see every pluck (string, note, sample in block) */
#define STRUM_TRACE(string, note, t) ((void)0)
#endif
#ifndef STRUM_DROP                              /* host tests: a pluck lost to a full event queue */
#define STRUM_DROP() ((void)0)
#endif

#define STRUM_N       (OP1_BLOCK / 2)           /* 44.1 kHz samples per call (1.45 ms) */
#define STRUM_DAMP    29635                     /* Q15 level kept per call while damped: -60 dB in ~0.1 s */
#define STRUM_LEVEL   20000                     /* Q15 level of an accented string */
#define STRUM_EVENTS  64                        /* a rasgueado is 24 plucks, plus those still pending */
#define STRUM_CLOCK0  (22050 << 14)             /* 120 BPM beat in 1/16384 samples, while no clock is known */
#define STRUM_BLOCKQ  (STRUM_N << 14)

typedef struct { int8_t midi, held; uint32_t stamp, inc, cur, tgt; } strum_key_t;   /* pitches: 44.1 kHz steps */
typedef struct { int16_t t; int8_t string, note; int16_t gain; } strum_event_t;

typedef struct {
    strum_strings_t s;
    int8_t notes[6];                            /* the voicing being played (-1: string not played) */
    int8_t want[6];                             /* the voicing of the newest key */
    uint8_t change;                             /* want differs from notes: switch at the next step */
    uint8_t damp[6];                            /* string damped (chord change without a re-pluck, or release) */
    uint8_t running, skip, start;               /* pattern on; skip the next grid step (played at the press); start */
    int32_t ph;                                 /* 1/16384 samples to the next 16th of the grid */
    int32_t up[3];                              /* the upsampler's last three 44.1 kHz samples */
    uint32_t count;                             /* pattern step of the next 16th */
    uint32_t bend;                              /* Q16 */
    uint32_t rng;
    strum_chord_t want_c, chord;                /* the newest key's chord, and the chord playing (screen) */
    int8_t last_midi;                           /* the newest key (screen: re-voiced with the knobs while none is held) */
    uint32_t knobs;                             /* Key, Harmony and Neck steps the voicing was made with */
    int nev;
    strum_event_t ev[STRUM_EVENTS];
} strum_guitar_t;

static strum_key_t keys[OP1_VOICES];
static strum_guitar_t G;
static uint32_t stamp_clock, calls_since_lead;
static int lead = -1;
static uint8_t strum_ready;

/* ---- pitch helpers ---- */
static inline uint32_t strum_inc_now(void) { return (uint32_t)OP1_PITCH_INC[0] << 1; }   /* 88.2 -> 44.1 kHz step */

/* R246's own pitch per voice (OP1-Emulator docs/firmware/audio-graph.md, "Per-voice arrays"), 88.2 kHz steps: the
 * target (the key, tuned) and the current, gliding one; OP1_PITCH_INC is cur + cur x pitch bend. The chord comes from
 * the target and the bend from inc / cur, so a portamento glide never reaches the strings (2026-11-06: the slot's
 * default glide starts some 21 semitones low and settles within a few blocks; reading the increment instead picked a
 * wrong chord for the first strum and froze a bend of -44 .. +11 cents). Host builds set them in strum_host_pitch. */
#ifdef OP1_HOST
static int32_t strum_host_pitch[12];            /* cur[6], target[6]; zero: the increment alone (screen harness) */
#define STRUM_VOICE_CUR(v)    strum_host_pitch[v]
#define STRUM_VOICE_TARGET(v) strum_host_pitch[6 + (v)]
#else
#define STRUM_VOICE_CUR(v)    (((const volatile int32_t *)0xFF8012BC)[v])
#define STRUM_VOICE_TARGET(v) (((const volatile int32_t *)0xFF8012D4)[v])
#endif

static uint32_t strum_inc_of(int midi)          /* the pitch increment (2^32 = one cycle per sample) of a MIDI note */
{
    int k = midi - 69, oct = 0;
    while (k < -12) { k += 12; oct--; }
    while (k > 12) { k -= 12; oct++; }
    uint64_t v = ((uint64_t)42852282u * strum_semis_q16[k + 24]) >> 16;    /* 440 Hz: 42852281.6 */
    return (uint32_t)(oct >= 0 ? v << oct : v >> -oct);
}

static int strum_midi_of(uint32_t inc)          /* the nearest MIDI note */
{
    int m = 0;
    for (int b = 64; b; b >>= 1)
        if (m + b < 128 && strum_inc_of(m + b) <= inc + (inc >> 5)) m += b;
    return m;
}

static uint32_t strum_bend_of(uint32_t inc, int midi)    /* Q16 ratio of inc to the note's exact pitch */
{
    uint32_t e = strum_inc_of(midi);
    return e ? (uint32_t)(((uint64_t)inc << 16) / e) : 65536;
}

/* ---- knobs ---- */
static inline int knob_steps(int16_t w, int n) { int s = ((w < 0 ? 0 : w) * n) >> 15; return s >= n ? n - 1 : s; }

static inline uint32_t strum_knobs(const int16_t *p)
{
    return (uint32_t)knob_steps(p[0], 12) | (uint32_t)knob_steps(p[1], STRUM_HARMONIES) << 4
           | (uint32_t)knob_steps(p[3], STRUM_NECKS) << 8;
}

static inline int strum_reg(int midi) { return midi < 60 ? STRUM_LOW : midi < 72 ? STRUM_MID : STRUM_HIGH; }

static void strum_want(int midi, const int16_t *params)
{
    strum_chord_t c = strum_chord_of(midi, knob_steps(params[0], 12), knob_steps(params[1], STRUM_HARMONIES));
    strum_voice_chord(c, strum_reg(midi), knob_steps(params[3], STRUM_NECKS), G.want);
    G.want_c = c;
    G.last_midi = (int8_t)midi;
    G.knobs = strum_knobs(params);
    G.change = 0;
    for (int i = 0; i < 6; i++) if (G.want[i] != G.notes[i]) G.change = 1;
}

static inline uint32_t strum_rand(void) { G.rng = G.rng * 1664525u + 1013904223u; return G.rng >> 16; }

/* ---- strokes -> pluck events ---- */
static void strum_event(int t, int string, int note, int32_t gain)
{
    if (G.nev >= STRUM_EVENTS) { STRUM_DROP(); return; }
    strum_event_t *e = &G.ev[G.nev++];
    e->t = (int16_t)(t > 32000 ? 32000 : t);
    e->string = (int8_t)string;
    e->note = (int8_t)note;
    e->gain = (int16_t)gain;
}

/* one pass across `order` from t (human: the per-string level and spacing jitter) */
static void strum_sweep(int t, const int *order, int n, int32_t g, int spread, int human)
{
    for (int i = 0; i < n; i++) {
        int32_t gi = g;
        if (human) gi -= (gi * (int32_t)((strum_rand() * (uint32_t)human) >> 17)) >> 16;   /* up to -25 % */
        strum_event(t, order[i], G.notes[order[i]], gi);
        int d = spread;
        if (human) d += (int)(((int32_t)(strum_rand() & 0x7FFF) - 16384) * (spread >> 2) / 16384 * human >> 15);
        t += d;
    }
}

/* q: a 16th in 1/16384 samples (the rasgueado's flicks) */
static void strum_stroke(int t0, int stroke, int level, const int16_t *params, int32_t vel, int spread16, int32_t q)
{
    static const int16_t lvl[4] = { 11500, 18000, 24500, 32767 };      /* ghost .. accent */
    int played[6], np = 0;
    for (int i = 0; i < 6; i++) if (G.notes[i] >= 0) played[np++] = i;
    if (!np) return;
    int human = params[6] < 0 ? 0 : params[6];
    int spread = (441 + ((params[7] > 0 ? params[7] : 0) * 1544 >> 15)) * spread16 >> 4;   /* 10 .. 45 ms, x pattern */
    t0 += (int)((strum_rand() * (uint32_t)human) >> 22) * 37 >> 5;       /* late by up to ~12 ms at full Human */
    int32_t g = lvl[level & 3];
    g = (g * vel) >> 15;
    g = (g * STRUM_LEVEL) >> 15;
    int order[6], n = 0;
    switch (stroke) {
    case ST_DOWN: for (int i = 0; i < np; i++) order[n++] = played[i]; break;
    case ST_UP: for (int i = np - 1; i >= 0 && n < 4; i--) order[n++] = played[i]; spread = spread * 11 >> 4; break;
    case ST_TOPD: for (int i = np > 4 ? np - 4 : 0; i < np; i++) order[n++] = played[i]; spread = spread * 11 >> 4; break;
    case ST_BASS: order[n++] = played[0]; break;
    case ST_ALT: order[n++] = played[np > 1 ? 1 : 0]; break;
    case ST_LOW2: order[n++] = played[np > 2 ? 2 : np - 1]; break;
    case ST_PINCH: order[n++] = played[0]; if (np > 1) order[n++] = played[np - 1]; spread = 0; break;
    case ST_TOP3: for (int i = np > 3 ? np - 3 : 0; i < np; i++) order[n++] = played[i]; spread >>= 3; break;
    case ST_PICK0: case ST_PICK1: case ST_PICK2: case ST_PICK3:
        { int k = stroke - ST_PICK0; order[n++] = played[np - 1 - (k < np ? k : np - 1)]; } break;
    case ST_RASG: {                             /* four flicks a quarter of a 16th apart (at most 40 ms), the last loudest */
        for (int i = 0; i < np; i++) order[n++] = played[i];
        int gap = (q >> 14) >> 2;
        if (gap > 1764) gap = 1764;
        for (int f = 0; f < 4; f++) strum_sweep(t0 + f * gap, order, n, (g * (24 + 2 * f)) >> 5, spread >> 2, human);
        return;
    }
    default: {                                  /* ROLL + k: up and down the voicing, reflected at the ends */
        int k = stroke - ST_ROLL, per = 2 * (np - 1);
        if (k < 0 || k >= 16) return;
        if (per) while (k >= per) k -= per;
        order[n++] = played[k < np ? k : per - k];
    } break;
    }
    strum_sweep(t0, order, n, g, spread, human);
}

/* Swing (word 5) delays the off-beat 8ths (steps 2, 6, 10, 14) by up to 2/3 of a 16th (the triplet feel at full)
 * and the odd 16ths by half that; q: a 16th in 1/16384 samples -> samples */
static inline int strum_swing(uint32_t s, int32_t q, const int16_t *params)
{
    int32_t sw = params[5] > 0 ? params[5] : 0;
    if (!sw || !(s & 1 || (s & 3) == 2)) return 0;
    int32_t d = (int32_t)(((int64_t)q * sw) >> 29) * 21845 >> 15;     /* q x sw x 2/3, in samples */
    return (s & 3) == 2 ? d : d >> 1;
}

/* plays the hits of pattern step `step` at sample t of this block; returns how many */
static int strum_step_hits(int t, uint32_t step, const int16_t *params, int32_t vel, int32_t q)
{
    const strum_pattern_t *p = &strum_patterns[knob_steps(params[2], STRUM_PATTERNS)];
    uint32_t s = p->steps ? step % p->steps : step;
    t += strum_swing(s, q, params);
    int n = 0;
    for (int i = 0; i < p->n; i++)
        if (p->hits[i].step == s) { strum_stroke(t, p->hits[i].stroke, p->hits[i].level, params, vel, p->spread, q); n++; }
    return n;
}

/* the newest key's chord becomes the voicing; strings it doesn't re-pluck at once are damped */
static void strum_switch(void)
{
    for (int i = 0; i < 6; i++) {
        if (G.want[i] != G.notes[i]) G.damp[i] = 1;
        G.notes[i] = G.want[i];
    }
    G.chord = G.want_c;
    G.change = 0;
}

/* ---- the clock: 16ths of the OP-1 beat, free-running while the clock stands still ---- */
static int32_t strum_q(const op1_beat_t *b)
{
    return (b->len > 0 ? b->len : STRUM_CLOCK0) >> 2;
}

static void strum_sync(const op1_beat_t *b, int32_t q)
{
    if (b->len <= 0 || b->step == 0) return;    /* no clock, or the tape stands still: run free */
    int32_t s = b->next;
    while (s >= q) s -= q;                      /* the clock's next 16th, from this block's first sample */
    int32_t d = s - G.ph;
    if (d > -(q >> 1) && d < (q >> 1)) G.ph = s;   /* near a step boundary the two can disagree by a step: keep ours */
}

/* ---- engine callbacks ---- */
static void strum_on(void *self, const int16_t *params)
{
    int v = op1_voice_index(self);
    if (!strum_ready) { strum_tables(); strum_ready = 1; G.rng = 0x2545F491u; for (int i = 0; i < 6; i++) G.notes[i] = -1; }
    else if (!G.last_midi) G.last_midi = 48;
    /* OP1_PITCH_INC here is another voice's (R246 calls note_on before it writes this voice's pitch): the key's
     * chord and bend come from its own pitch in the first render, before anything plucks */
    keys[v].held = 1;
    keys[v].stamp = ++stamp_clock;
    keys[v].tgt = 0;
    lead = v;
    calls_since_lead = 0;
    G.start = 1;                                /* strum at once, in the first render (the chord from its pitch) */
}

static void strum_off(void *self)
{
    int v = op1_voice_index(self);
    keys[v].held = 0;
    if (v != lead) return;
    int next = -1;
    for (int i = 0; i < OP1_VOICES; i++)
        if (keys[i].held && (next < 0 || keys[i].stamp > keys[next].stamp)) next = i;
    if (next >= 0) {
        lead = next;
        calls_since_lead = 0;
        G.change = 1;                           /* its chord comes at the next step (strum_want in render) */
        keys[next].tgt = 0;                     /* render recomputes the chord and bend from its pitch */
    } else {
        G.running = 0;                          /* the last key: the pattern stops; the strum being played finishes
                                                 * and the strings ring out under the envelope's release  */
    }
}

static void strum_render_voice(void *self, int16_t *out, const int16_t *params)
{
    int v = op1_voice_index(self);
    calls_since_lead++;
    if (v != lead) {
        /* the lead isn't rendering any more (its envelope ended under a held key): a held voice takes over */
        if (!(keys[v].held && calls_since_lead > 2 * OP1_VOICES)) {
            for (int i = 0; i < OP1_BLOCK; i++) out[i] = 0;
            return;
        }
        lead = v;
        keys[v].tgt = 0;
    }
    calls_since_lead = 0;
    if (!strum_ready) { for (int i = 0; i < OP1_BLOCK; i++) out[i] = 0; return; }

    /* the key's pitch, read every call: a new target without note_on (mono / legato play, or the lead just moved) is a
     * new chord; any change re-bends every ringing string (one division per change, none while the pitch stands) */
    uint32_t inc = strum_inc_now(), cur = (uint32_t)STRUM_VOICE_CUR(v) << 1, tgt = (uint32_t)STRUM_VOICE_TARGET(v) << 1;
    if (!cur || !tgt) cur = tgt = inc;
    if ((keys[v].held || !keys[v].tgt) && (tgt != keys[v].tgt || cur != keys[v].cur || inc != keys[v].inc)) {
        int midi = strum_midi_of(tgt);
        if (midi != keys[v].midi || !keys[v].tgt) { keys[v].midi = (int8_t)midi; strum_want(midi, params); }
        keys[v].tgt = tgt; keys[v].cur = cur; keys[v].inc = inc;
        uint32_t b = strum_bend_of(tgt, midi);                          /* the key's tuning against equal temperament */
        if (inc != cur) b = (uint32_t)(((uint64_t)b * inc) / cur);       /* times the pitch bend; the glide is left out */
        if (b != G.bend) { G.bend = b; strum_bend_all(&G.s, b); }
    }
    if (keys[v].held && keys[v].tgt && strum_knobs(params) != G.knobs) strum_want(keys[v].midi, params);   /* a knob */
    int32_t vel = op1_voice_vel_gain(self);

    op1_beat_t b;
    op1_beat_clock(&b);
    int32_t q = strum_q(&b);
    if (G.running) strum_sync(&b, q);

    if (G.start) {                              /* a key pressed: strum now */
        G.start = 0;
        strum_switch();                         /* damps the strings whose note changes; a pluck undamps its string */
        if (G.running) {
            /* a new key while others are held: the pattern runs on (no restart of count or ph); its first hits play
             * now, or its first step with hits if step 0 has none (skank), and a grid step due within half a 16th is
             * skipped so the chord isn't struck twice. Strokes not played yet are dropped: a strum still being
             * played is cut short by the new chord's, so fast presses can't pile up plucks */
            G.nev = 0;
            const strum_pattern_t *p = &strum_patterns[knob_steps(params[2], STRUM_PATTERNS)];
            if (!strum_step_hits(0, 0, params, vel, q) && p->n) {
                const strum_hit_t *h = &p->hits[0];
                strum_stroke(0, h->stroke, h->level, params, vel, p->spread, q);
            }
            if (p->steps && G.ph < (q >> 1)) G.skip = 1;
        } else {
            /* the pattern's beats are the clock's: the beat the press falls in is its first, and the grid steps go on
             * from where the clock is in that beat (a press within half a 16th of the next step counts as that step);
             * without a moving clock the press is step 0 and the grid starts one 16th later */
            G.running = 1;
            if (b.len > 0 && b.step != 0) {
                int32_t ph = b.next, m = 0;
                while (ph >= q) { ph -= q; m++; }   /* m: 16ths from the next step to the beat */
                G.ph = ph;
                G.count = (uint32_t)((4 - m) & 3);
                G.skip = ph < (q >> 1);
            } else {
                G.ph = q;
                G.count = 1;
                G.skip = 0;
            }
            strum_step_hits(0, 0, params, vel, q);
        }
    }

    /* grid steps in this block */
    if (G.running) {
        while (G.ph < STRUM_BLOCKQ) {
            int t = G.ph >> 14;
            uint32_t s = G.count++;
            if (G.skip) G.skip = 0;
            else if (strum_patterns[knob_steps(params[2], STRUM_PATTERNS)].steps) {
                if (G.change) strum_switch();
                strum_step_hits(t, s, params, vel, q);
            }
            G.ph += q;
        }
        G.ph -= STRUM_BLOCKQ;
    }

    /* damping and the pattern's palm mute, once per call */
    const strum_pattern_t *pm = &strum_patterns[knob_steps(params[2], STRUM_PATTERNS)];
    int32_t mute = pm->mute ? pm->mute : 32767;
    for (int i = 0; i < 6; i++) {
        int32_t g = strum_string_gain(&G.s, i);
        if (g <= 0) continue;
        int32_t k = G.damp[i] ? STRUM_DAMP : mute;
        if (k < 32767) strum_string_target(&G.s, i, g < 64 ? 0 : (g * k) >> 15);
    }

    /* render, splitting the block at each pluck */
    int32_t acc[STRUM_N];
    for (int i = 0; i < STRUM_N; i++) acc[i] = 0;
    int pos = 0;
    for (;;) {
        int best = -1;
        for (int i = 0; i < G.nev; i++)
            if (G.ev[i].t < STRUM_N && (best < 0 || G.ev[i].t < G.ev[best].t)) best = i;
        int t = best < 0 ? STRUM_N : G.ev[best].t;
        if (t > pos) { strum_render(&G.s, acc + pos, t - pos); pos = t; }
        if (best < 0) break;
        strum_event_t e = G.ev[best];
        G.ev[best] = G.ev[--G.nev];
        if (e.note >= 0) {
            STRUM_TRACE(e.string, e.note, pos);
            strum_pluck(&G.s, e.string, e.note, e.gain, G.bend);
            G.damp[(int)e.string] = 0;
        }
    }
    for (int i = 0; i < G.nev; i++) G.ev[i].t -= STRUM_N;

    /* up to 88.2 kHz: the samples, and the midpoints between them (one 44.1 kHz sample late) */
    int32_t h3 = G.up[0], h2 = G.up[1], h1 = G.up[2];
    for (int i = 0; i < STRUM_N; i++) {
        int32_t y = acc[i] >> 1;
        out[2 * i] = op1_sat16(h2);
        out[2 * i + 1] = op1_sat16((9 * (h2 + h1) - h3 - y) >> 4);
        h3 = h2; h2 = h1; h1 = y;
    }
    G.up[0] = h3; G.up[1] = h2; G.up[2] = h1;
}


/* ======================= screen (GUI thread: reads the guitar's state, never writes it) ======================= */
/* Concept B (OP1-Emulator docs/design/strum-v2/b.html), all drawn here (strum.svg is empty):
 *   neck   frets 1..12 (the window moves up for shapes past the 12th), the chord's dots (roots blue, the rest green), a
 *          green barre, X / O at the nut, the strings ringing with their levels (left out: plum), and an orange bar
 *          over the frets the hand spans (Neck)
 *   blue   the chord's name; tab KEY, page 2 SWING
 *   green  the chord's degree in the key; tab the harmony, page 2 HUMAN
 *   white  the bar as down / up strokes (single strings as dots by string, TOP3 three dots, a rasgueado three thin
 *          downs under one arrowhead), thicker for accents, the playing step
 *          white with a tick under it; swing moves the off-beats, Human nudges, Spread leans; tab the pattern, page 2
 *          SPREAD
 *   orange the fret the shape sits at in seven segments (00: open), the Neck step under it
 * While no key is held the newest key's chord is re-voiced with the knobs as they are, so turning them shows what
 * the next key will play. Text: kennel's stroke font (seq_text.h) plus the lowercase letters chord names need. */
#define Q(v) OP1_Q10(v)
static uint32_t sc_phase[6];
static const uint8_t SC_BLUE[4] = { 0x69, 0x8E, 0xFF, 0xFF }, SC_GREEN[4] = { 0x00, 0xED, 0x95, 0xFF },
                     SC_WHITE[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, SC_RED[4] = { 0xFF, 0x3A, 0x5D, 0xFF },
                     SC_LAV[4] = { 0xDE, 0xD7, 0xFF, 0xFF }, SC_NAVY[4] = { 0x38, 0x35, 0x72, 0xFF },
                     SC_PLUM[4] = { 0x51, 0x49, 0x59, 0xFF }, SC_GREY[4] = { 0x65, 0x65, 0x79, 0xFF },
                     SC_FRET[4] = { 0x8D, 0x8A, 0xA8, 0xFF }, SC_DEEP[4] = { 0x1D, 0x20, 0x40, 0xFF },
                     SC_BLACK[4] = { 0x00, 0x00, 0x00, 0xFF };
static const uint8_t *const SC_ENC[4] = { SC_BLUE, SC_GREEN, SC_WHITE, SC_RED };

static const char *const sc_roots[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
static const char *const sc_degrees[12] = { "I", "bII", "II", "bIII", "III", "IV", "bV", "V", "bVI", "VI", "bVII", "VII" };
static const char *const sc_quality[STRUM_QUALITIES] = { "", "m", "dim", "maj7", "m7", "7", "m7b5", "sus2", "sus4", "5" };
static const char *const sc_harmony[STRUM_HARMONIES] = { "MAJOR", "MAJOR 7", "MINOR", "MINOR 7", "DORIAN", "MIXOLYDIAN",
                                                          "HARM MINOR", "SUS", "POWER", "BLUES" };
static const char *const sc_neck[STRUM_NECKS] = { "AUTO", "OPEN", "III", "V", "VII", "IX", "XII" };

/* lowercase letters on the stroke font's 4 x 6 grid (x-height rows 2..6), segments as (x << 4 | y) pairs */
static const char sc_lc[] = "majsudib";
static const uint8_t sc_lo[] = { 0, 4, 9, 12, 17, 20, 24, 26 }, sc_ln[] = { 4, 5, 3, 5, 3, 4, 2, 4 };
static const uint8_t sc_lseg[] = {
    0x02, 0x06, 0x02, 0x42, 0x22, 0x26, 0x42, 0x46,                     /* m */
    0x02, 0x42, 0x42, 0x46, 0x46, 0x06, 0x06, 0x04, 0x04, 0x44,         /* a */
    0x32, 0x36, 0x36, 0x16, 0x30, 0x31,                                 /* j */
    0x42, 0x02, 0x02, 0x04, 0x04, 0x44, 0x44, 0x46, 0x46, 0x06,         /* s */
    0x02, 0x06, 0x06, 0x46, 0x46, 0x42,                                 /* u */
    0x40, 0x46, 0x46, 0x06, 0x06, 0x02, 0x02, 0x42,                     /* d */
    0x22, 0x26, 0x20, 0x21,                                             /* i */
    0x00, 0x06, 0x06, 0x46, 0x46, 0x42, 0x42, 0x02 };                   /* b */

static void sc_line(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)   /* Q10 */
{
    sq_line(r, x0, y0, x1, y1, w, c);                   /* on the panel's pixel grid, at least 2 px (seq_text.h) */
}

static inline int32_t sc_sin(uint32_t a) { return OP1_SINE_TABLE[a & 8191]; }      /* 8192 = one turn, Q15 */

/* text at (x, y) top-left, s = px per grid unit (all Q10); returns the x after it */
static int32_t sc_text(void *r, int32_t x, int32_t y, int32_t s, const char *t, const uint8_t *c)
{
    int32_t w = s * 3 / 4 < Q(0.8) ? Q(0.8) : s * 3 / 4;
    for (; *t; t++) {
        int k = -1;
        for (int j = 0; sc_lc[j]; j++) if (sc_lc[j] == *t) k = j;
        if (k >= 0) {
            const uint8_t *g = sc_lseg + 2 * sc_lo[k];
            for (int j = 0; j < sc_ln[k]; j++, g += 2)
                sq_tline(r, x + (g[0] >> 4) * s, y + (g[0] & 15) * s, x + (g[1] >> 4) * s, y + (g[1] & 15) * s, w, c);
        } else {
            char one[2] = { *t, 0 };
            sq_text(r, x, y, s, one, w, c);
        }
        x += (*t == '1' || *t == '.' ? 4 : 6) * s;
    }
    return x;
}

static int sc_units(const char *t) { int u = 0; for (; *t; t++) u += *t == '1' || *t == '.' ? 4 : 6; return u ? u - 2 : 0; }

static char *sc_cat(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }
static char *sc_num(char *o, int v)
{
    char b[8]; int n = 0;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 7);
    while (n) *o++ = b[--n];
    *o = 0;
    return o;
}

/* a small filled square (dots, inlays): a butt-capped line as long as it is wide */
static void sc_dot(void *r, int32_t x, int32_t y, int32_t d, const uint8_t *c) { sc_line(r, x - d / 2, y, x + d / 2, y, d, c); }

/* seven-segment digits (as Nostromo's and OUTATIME's readouts): x, y top-left, digit w x h (Q10); unlit segments in
 * the deep navy */
static void sc_seven(void *r, int32_t x, int32_t y, int32_t w, int32_t h, const char *t, const uint8_t *c)
{
    static const uint8_t segs[7][4] = { { 0, 0, 1, 0 }, { 1, 0, 1, 1 }, { 1, 1, 1, 2 }, { 0, 2, 1, 2 }, { 0, 1, 0, 2 },
                                        { 0, 0, 0, 1 }, { 0, 1, 1, 1 } };                        /* a .. g */
    static const uint8_t dig[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
    for (; *t; t++, x += w + Q(6)) {
        int m = *t >= '0' && *t <= '9' ? dig[*t - '0'] : 0;
        for (int k = 0; k < 7; k++) {
            int32_t ax = x + segs[k][0] * w, ay = y + segs[k][1] * h / 2, bx = x + segs[k][2] * w, by = y + segs[k][3] * h / 2;
            if (ax == bx) { ay += Q(1.6); by -= Q(1.6); } else { ax += Q(1.6); bx -= Q(1.6); }
            sc_line(r, ax, ay, bx, by, Q(2.2), m >> k & 1 ? c : SC_DEEP);
        }
    }
}

/* a panel with chamfered corners, and its tab (black behind, outlined, the text in the encoder's colour) */
static void sc_panel(void *r, int x, const char *tab, const uint8_t *c)
{
    const int32_t x0 = Q(x), x1 = Q(x + 74), y0 = Q(74), y1 = Q(136), k = Q(3), w = Q(1.2);
    sc_line(r, x0 + k, y0, x1 - k, y0, w, SC_NAVY); sc_line(r, x1 - k, y0, x1, y0 + k, w, SC_NAVY);
    sc_line(r, x1, y0 + k, x1, y1 - k, w, SC_NAVY); sc_line(r, x1, y1 - k, x1 - k, y1, w, SC_NAVY);
    sc_line(r, x1 - k, y1, x0 + k, y1, w, SC_NAVY); sc_line(r, x0 + k, y1, x0, y1 - k, w, SC_NAVY);
    sc_line(r, x0, y1 - k, x0, y0 + k, w, SC_NAVY); sc_line(r, x0, y0 + k, x0 + k, y0, w, SC_NAVY);
    int32_t tx = x0 + Q(4), tw = sc_units(tab) * Q(1) + Q(8);
    sc_line(r, tx, Q(74), tx + tw, Q(74), Q(10), SC_BLACK);
    sc_line(r, tx, Q(69), tx + tw, Q(69), w, c); sc_line(r, tx + tw, Q(69), tx + tw, Q(79), w, c);
    sc_line(r, tx + tw, Q(79), tx, Q(79), w, c); sc_line(r, tx, Q(79), tx, Q(69), w, c);
    sc_text(r, tx + Q(4), Q(71), Q(1), tab, c);
}

/* a string's visible swing in Q15: its level, fading over 1.4 s since its pluck */
static int32_t sc_swing(int string)
{
    for (int i = 0; i < STRUM_PLAYERS; i++) {
        const strum_player_t *p = &G.s.p[i];
        if (!p->active || p->string != string) continue;
        uint32_t t = p->pos >> 16, life = 61740;
        if (t >= life) return 0;
        return (int32_t)((p->target * (int32_t)((life - t) >> 2)) / (int32_t)(life >> 2));
    }
    return 0;
}

extern const op1_engine_t ENGINE_strum;
static void strum_screen_init(void *scr) { (void)scr; op1_engine_knob_steps(&ENGINE_strum, 2, STRUM_PATTERNS); }   /* white: a pattern a detent */

static void strum_screen_update(void *scr, int dt)
{
    int slot = OP1_SCREEN_SLOT & 7;
    int16_t k[4];
    op1_synth_knobs_live(slot, k);
    const int16_t *w = op1_synth_knobs(slot);
    int key = knob_steps(k[0], 12), harm = knob_steps(k[1], STRUM_HARMONIES), pat = knob_steps(k[2], STRUM_PATTERNS);
    int neck = knob_steps(k[3], STRUM_NECKS);
    int32_t swing = w[5] > 0 ? w[5] : 0, human = w[6] > 0 ? w[6] : 0, spread = w[7] > 0 ? w[7] : 0;
    op1_screen_draw(scr, dt);
    void *r = op1_raster();

    /* the chord: the one playing, or the newest key's re-voiced with the knobs */
    int8_t notes[6];
    strum_chord_t c;
    if (G.running) { c = G.chord; for (int i = 0; i < 6; i++) notes[i] = G.notes[i]; }
    else {
        int m = G.last_midi ? G.last_midi : 48;
        c = strum_chord_of(m, key, harm);
        strum_voice_chord(c, strum_reg(m), neck, notes);
    }
    int fr[6], lo = 99, hi = 0, open = 0, np = 0, s0 = 6, s1 = -1;
    for (int i = 0; i < 6; i++) {
        fr[i] = notes[i] < 0 ? -1 : notes[i] - strum_tuning[i];
        if (fr[i] < 0) continue;
        np++; if (i < s0) s0 = i; if (i > s1) s1 = i;
        if (fr[i] == 0) open = 1;
        else { if (fr[i] < lo) lo = fr[i]; if (fr[i] > hi) hi = fr[i]; }
    }

    /* the neck: fret wire f at x 22 + 24 (f - base); low E at the bottom (y 52), high e on top (y 12) */
    int base = hi > 12 ? hi - 12 : 0;
    #define FX(f) (Q(22) + Q(24) * ((f) - base))
    #define SY(i) (Q(52) - Q(8) * (i))
    sc_line(r, Q(22), Q(10), Q(22), Q(54), base ? Q(1.2) : Q(3), base ? SC_NAVY : SC_LAV);
    for (int f = base + 1; f <= base + 12; f++) sc_line(r, FX(f), Q(10), FX(f), Q(54), Q(1.2), SC_NAVY);
    static const uint8_t marks[6] = { 3, 5, 7, 9, 12, 15 };
    for (int j = 0; j < 6; j++) {
        int f = marks[j];
        if (f <= base || f > base + 12) continue;
        int32_t x = FX(f) - Q(12);
        if (f == 12) { sc_dot(r, x, Q(24), Q(3.4), SC_NAVY); sc_dot(r, x, Q(40), Q(3.4), SC_NAVY); }
        else sc_dot(r, x, Q(32), Q(3.4), SC_NAVY);
        char b[4]; sc_num(b, f);
        sc_text(r, x - sc_units(b) * Q(1) / 2, Q(56), Q(1), b, SC_GREY);
    }
    for (int i = 0; i < 6; i++) {
        int32_t y = SY(i), sw = Q(1.75) - Q(0.15) * i;
        if (fr[i] < 0) {
            sc_line(r, Q(22), y, Q(312), y, sw, SC_PLUM);
            sc_line(r, Q(13), y - Q(2.2), Q(17.4), y + Q(2.2), Q(1.2), SC_PLUM);
            sc_line(r, Q(13), y + Q(2.2), Q(17.4), y - Q(2.2), Q(1.2), SC_PLUM);
            continue;
        }
        int32_t x0 = fr[i] ? FX(fr[i]) : Q(22);
        if (fr[i] && x0 > Q(22)) sc_line(r, Q(22), y, x0, y, sw, SC_FRET);
        sc_phase[i] += 900 + 180 * (uint32_t)i;
        int32_t amp = (sc_swing(i) * (Q(2.2) >> 5)) >> 10;                    /* Q10 */
        amp = (amp * sc_sin(sc_phase[i])) >> 15;
        int n = amp ? 20 : 1;
        int32_t px = x0, py = y, span = Q(312) - x0;
        for (int j = 1; j <= n; j++) {
            int32_t x = j == n ? Q(312) : x0 + span / n * j;
            int32_t yy = y + ((amp * sc_sin((uint32_t)(4096 * j / n))) >> 15);
            sc_line(r, px, py, x, yy, sw, SC_WHITE);
            px = x; py = yy;
        }
        if (!fr[i])                                                            /* an open string: O at the nut */
            for (int j = 0; j < 8; j++) {
                uint32_t a = (uint32_t)j * 1024, b = a + 1024;
                sc_line(r, Q(15.2) + (Q(2.2) * sc_sin(a + 2048) >> 15), y + (Q(2.2) * sc_sin(a) >> 15),
                        Q(15.2) + (Q(2.2) * sc_sin(b + 2048) >> 15), y + (Q(2.2) * sc_sin(b) >> 15), Q(1.1), SC_WHITE);
            }
    }
    if (np) {
        int a = open || lo == 99 ? 1 : lo, b = hi < a ? a : hi;               /* the hand: orange over its frets */
        sc_line(r, FX(a - 1) + Q(3), Q(4), FX(b) - Q(3), Q(4), Q(2.2), SC_RED);
        int at = 0;
        for (int i = 0; i < 6; i++) if (fr[i] == lo) at++;
        if (lo != 99 && !open && at >= 3) sc_line(r, FX(lo) - Q(12), SY(s0), FX(lo) - Q(12), SY(s1), Q(5.5), SC_GREEN);
        for (int i = 0; i < 6; i++)
            if (fr[i] > 0) sc_dot(r, FX(fr[i]) - Q(12), SY(i), Q(6.4), notes[i] % 12 == c.root ? SC_BLUE : SC_GREEN);
    }
    #undef FX
    #undef SY

    /* the panels and their tabs (page 2: the tab's page-2 name and value) */
    char t[24];
    if (op1_eng_page[0]) sc_cat(sc_num(sc_cat(t, "SWING "), swing * 100 >> 15), "%"); else sc_cat(sc_cat(t, "KEY "), sc_roots[key]);
    sc_panel(r, 6, t, SC_ENC[0]);
    if (op1_eng_page[1]) sc_cat(sc_num(sc_cat(t, "HUMAN "), human * 100 >> 15), "%"); else sc_cat(t, sc_harmony[harm]);
    sc_panel(r, 84, t, SC_ENC[1]);
    if (op1_eng_page[2]) sc_cat(sc_num(sc_cat(t, "SPREAD "), 10 + (spread * 35 >> 15)), "MS"); else sc_cat(t, strum_pattern_names[pat]);
    sc_panel(r, 162, t, SC_ENC[2]);
    sc_panel(r, 240, "NECK", SC_ENC[3]);

    /* blue: the chord's name, root blue and the rest green, shrunk to fit 64 px */
    int u = sc_units(sc_roots[c.root]) + (*sc_quality[c.quality] ? 2 + sc_units(sc_quality[c.quality]) : 0);
    int32_t s = u * Q(3) > Q(64) ? Q(64) / u : Q(3);
    int32_t x = Q(43) - u * s / 2, y = Q(94) + (Q(3) - s) * 3;
    x = sc_text(r, x, y, s, sc_roots[c.root], SC_BLUE);
    sc_text(r, x, y, s, sc_quality[c.quality], SC_GREEN);
    /* green: its degree in the key, and the key under it */
    sc_cat(sc_cat(t, sc_degrees[(c.degree % 12 + 12) % 12]), sc_quality[c.quality]);
    u = sc_units(t);
    s = u * Q(2.4) > Q(62) ? Q(62) / u : Q(2.4);
    sc_text(r, Q(121) - u * s / 2, Q(94) + (Q(2.4) - s) * 3, s, t, SC_GREEN);
    sc_cat(sc_cat(t, "IN "), sc_roots[key]);
    sc_text(r, Q(121) - sc_units(t) * Q(1) / 2, Q(120), Q(1), t, SC_GREY);

    /* white: the bar. A 16th is 4 px from x 167 (a two-bar pattern: the bar playing) */
    const strum_pattern_t *p = &strum_patterns[pat];
    int cur = G.running && p->steps ? (int)((G.count + p->steps - 1) % p->steps) : -1, half = cur >= 16 ? 16 : 0;
    static const int8_t jit[8] = { 0, 6, -8, 5, -4, 9, -6, 3 };
    int32_t lean = (Q(1) + Q(6) * spread / 32768) * p->spread >> 4;
    for (int b = 0; b < 4; b++) sc_line(r, Q(167 + 16 * b), Q(126), Q(167 + 16 * b), Q(129), Q(1), SC_GREY);
    int32_t xcur = -1;
    for (int i = 0; i < p->n; i++) {
        const strum_hit_t *h = &p->hits[i];
        int st = h->step - half;
        if (st < 0 || st >= 16) continue;
        int32_t sx = Q(167) + Q(4) * st;
        if ((st & 3) == 2) sx += Q(4) * 2 / 3 * swing / 32768;
        else if (st & 1) sx += Q(4) / 3 * swing / 32768;
        sx += jit[i & 7] * Q(0.35) * human / 32768;
        if (st + half == cur) xcur = sx;
        const uint8_t *col = st + half == cur ? SC_WHITE : h->level ? SC_LAV : SC_GREY;
        int32_t lw = Q(1) + Q(0.6) * h->level;
        if (h->stroke == ST_DOWN || h->stroke == ST_TOPD) {
            int32_t top = h->stroke == ST_DOWN ? Q(88) : Q(98), bx = sx + lean;
            sc_line(r, sx, top, bx, Q(120), lw, col);
            sc_line(r, bx - Q(2.8), Q(116), bx, Q(120), lw, col); sc_line(r, bx, Q(120), bx + Q(2.2), Q(115.6), lw, col);
        } else if (h->stroke == ST_UP) {
            sc_line(r, sx + lean, Q(120), sx, Q(98), lw, col);
            sc_line(r, sx - Q(2.2), Q(102.4), sx, Q(98), lw, col); sc_line(r, sx, Q(98), sx + Q(2.8), Q(102), lw, col);
        } else if (h->stroke == ST_RASG) {                          /* a rasgueado: three thin downs, one arrowhead */
            int32_t bx = sx + lean;
            for (int j = -1; j <= 1; j++) sc_line(r, sx + Q(1.3) * j, Q(88), bx + Q(1.3) * j, Q(120), Q(0.8), col);
            sc_line(r, bx - Q(2.8), Q(116), bx, Q(120), lw, col); sc_line(r, bx, Q(120), bx + Q(2.2), Q(115.6), lw, col);
        } else {                                                    /* single strings: a dot at the string's height */
            /* rows 0 (bass) .. 5 (top) as on a six-string voicing; TOP3 the top three, ROLL + k reflected over six */
            int32_t d = Q(2.4) + Q(0.6) * h->level;
            int lo = 0, hi = 0, st2 = h->stroke;
            if (st2 == ST_BASS || st2 == ST_PINCH) lo = hi = 0;
            else if (st2 == ST_ALT) lo = hi = 1;
            else if (st2 == ST_LOW2) lo = hi = 2;
            else if (st2 >= ST_PICK0 && st2 <= ST_PICK3) lo = hi = 5 - (st2 - ST_PICK0);
            else if (st2 == ST_TOP3) { lo = 3; hi = 5; }
            else if (st2 >= ST_ROLL) { int k = st2 - ST_ROLL; while (k >= 10) k -= 10; lo = hi = k < 6 ? k : 10 - k; }
            for (int j = lo; j <= hi; j++) sc_dot(r, sx, Q(117) - Q(5) * j, d, col);
            if (st2 == ST_PINCH) sc_dot(r, sx, Q(117) - Q(25), d, col);
        }
    }
    if (cur >= 0) {
        if (xcur < 0) xcur = Q(167) + Q(4) * (cur - half);
        sc_line(r, xcur, Q(130), xcur, Q(133), Q(2), SC_WHITE);
    }

    /* orange: the fret the shape sits at, and the Neck step */
    int df = open || lo == 99 ? 0 : lo;
    char d[3] = { (char)('0' + df / 10 % 10), (char)('0' + df % 10), 0 };
    sc_seven(r, Q(258), Q(84), Q(12), Q(30), d, SC_RED);
    sc_text(r, Q(277) - sc_units(sc_neck[neck]) * Q(1) / 2, Q(122), Q(1), sc_neck[neck], SC_RED);
}
#undef Q

const op1_screen_t SCREEN_strum = { strum_screen_init, strum_screen_update };

const op1_engine_t ENGINE_strum = { strum_on, strum_render_voice, strum_off,
                                    { OP1_PRESS_PAGE, OP1_PRESS_PAGE, OP1_PRESS_PAGE, 0 } };
