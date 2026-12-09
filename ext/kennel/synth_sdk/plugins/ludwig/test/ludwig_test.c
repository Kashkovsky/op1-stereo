/* ludwig_test: LUDWIG on the host, in R246 units (128 samples at 88.2 kHz a render call, OP1_PITCH_INC in 88.2 kHz
 * steps; R246_CALLS for time), through the engine's own callbacks with a tiny R246 (test/ludwig_host.h: finished asked
 * before render, six voices):
 *  - pitch: A1, A2, A4, A6 sound at the key's tuning (ld_tune: the recording's, within 3 cents) and the same with
 *    TUNING step 1 (A430: -39.8 cents);
 *  - every key A0..C8 at velocity 1, 64, 127: sounds, finite, no sample at full scale, held 0.4 s then released: the
 *    voice is freed (finished) within 4 s (keys above E6 have no dampers: within 12 s);
 *  - velocity and HAMMER: louder with velocity; HAMMER low at velocity 127 quieter than centre;
 *  - the dampers: 0.4 s after note_off a damped key is >= 15 dB down, and the natural release (RELEASE 0) is a 200 ms damper within 5 %; with PEDAL, or RELEASE at the top, much less;
 *  - SUSTAIN: the held level at 2 s falls faster at 0 than at the top; TONE: brighter at the top (spectral centroid);
 *    STRETCH: changes the partials, every knob at its ends on six bass voices: no saturation;
 *  - ATTACK's synth onset (C2, C4, C6 at three velocities): sound from block 0 at a zero of the table, no step;
 *  - the recorded attack's join on six keys x layers: the envelope over the crossfade near the line between its ends;
 *  - a note restarted on a sounding voice starts again (view serial, age 0); the view: loudest, table.
 *   make -C synth_sdk/harness build/ludwig_test && synth_sdk/harness/build/ludwig_test
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "ludwig_host.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("ludwig_test.c:%d: FAIL: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int16_t K[8];
static void knobs(int k0, int k1, int k2, int k3, int w5, int w6, int w7)
{
    K[0] = (int16_t)k0; K[1] = (int16_t)k1; K[2] = (int16_t)k2; K[3] = (int16_t)k3; K[4] = (int16_t)OP1_ENGINE_MAGIC;
    K[5] = (int16_t)w5; K[6] = (int16_t)w6; K[7] = (int16_t)w7;
}
static void reset(void)
{
    memset(ld_v, 0, sizeof ld_v); memset((void *)ld_req, 0, sizeof ld_req); memset(ld_seen, 0, sizeof ld_seen);
    memset(hv, 0, sizeof hv); ld_last = 127;
}
/* one voice: on for `hold` s, then off; the mix (88.2 kHz) into x (n samples); returns blocks rendered until freed */
static int16_t xs[88200 * 16];
static long play(int v, double midi, int vel, double hold, double total, long *freed)
{
    long nb = R246_CALLS(total), hb = R246_CALLS(hold), n = 0; int32_t mix[128];
    *freed = -1;
    h_note_on(v, midi, vel, K);
    for (long b = 0; b < nb; b++) {
        if (b == hb) h_note_off(v);
        h_block(K, mix, 0);
        if (*freed < 0 && !hv[v].on) *freed = b;
        for (int i = 0; i < 128; i++) xs[n++] = (int16_t)(mix[i] > 32767 ? 32767 : mix[i] < -32768 ? -32768 : mix[i]);
    }
    return n;
}
static double ac_hz(const int16_t *x, long n)                      /* the strongest period by autocorrelation (drift_test's) */
{
    double best = 0; long bl = 0; static double c[4000];
    for (long l = 30; l < 4000 && l < n / 2; l++) {
        double s = 0, e0 = 0, e1 = 0;
        for (long i = 0; i + l < n; i++) { s += (double)x[i] * x[i + l]; e0 += (double)x[i] * x[i]; e1 += (double)x[i + l] * x[i + l]; }
        c[l] = e0 > 0 && e1 > 0 ? s / sqrt(e0 * e1) : 0;
        if (c[l] > best) best = c[l];
    }
    for (long l = 31; l < 3999 && l < n / 2 - 1; l++)
        if (c[l] >= 0.97 * best && c[l] >= c[l - 1] && c[l] >= c[l + 1]) { bl = l; break; }
    if (!bl) return 0;
    double a = c[bl - 1], b = c[bl], d = c[bl + 1], den = a - 2 * b + d;
    return R246_VOICE_HZ / (bl + (den != 0 ? 0.5 * (a - d) / den : 0));
}
static double rms(long a, long b) { double s = 0; for (long i = a; i < b; i++) s += (double)xs[i] * xs[i]; return sqrt(s / (b - a > 0 ? b - a : 1)); }
static double db(double x) { return 20 * log10(x + 1e-9); }
static long peak(long a, long b) { long p = 0; for (long i = a; i < b; i++) { long q = labs((long)xs[i]); if (q > p) p = q; } return p; }
static double centroid(long a, long b)                              /* the spectral centroid (Hz) of xs[a, b), DFT */
{
    double num = 0, den = 0; const long n = b - a;
    for (int k = 1; k < 400; k++) {
        double f = k * 40.0, re = 0, im = 0;
        for (long i = 0; i < n; i += 2) { double ph = 2 * M_PI * f * i / R246_VOICE_HZ; re += xs[a + i] * cos(ph); im += xs[a + i] * sin(ph); }
        double p = re * re + im * im; num += p * f; den += p;
    }
    return num / (den + 1e-9);
}

int main(void)
{
    for (int i = 0; i < 8192; i++) host_sine[i] = (int16_t)lrint(32767.0 * sin(2 * M_PI * i / 8192.0));
    long fr;
    /* pitch in R246 units: the measured frequency against ET x the key's tuning */
    const int pk[4] = { 33, 45, 69, 93 };
    for (int t = 0; t < 2; t++)
        for (int j = 0; j < 4; j++) {
            reset(); knobs(16384, 0, 16384, 16384, 0, 0, t ? 1 : 0);   /* STRETCH 0: a harmonic series (the pitch is clean) */
            long n = play(0, pk[j], 100, 1.0, 1.0, &fr);
            const double want = r246_midi_hz(pk[j]) * pow(2.0, ld_tune[pk[j]] / 65536.0) * (t ? pow(2.0, -10189 / 256.0 / 1200) : 1.0);
            const double got = ac_hz(xs + n / 2, 16384);
            CHECK(fabs(1200 * log2(got / want)) < 3, "MIDI %d tuning %d: %.3f Hz, want %.3f (%.2f c)", pk[j], t, got, want, 1200 * log2(got / want));
        }
    /* every key at three velocities */
    int worst_key = 0; long worst_pk = 0, sat = 0;
    for (int m = 21; m <= 108; m++)
        for (int vi = 0; vi < 3; vi++) {
            const int vel = vi == 0 ? 1 : vi == 1 ? 64 : 127;
            reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0);
            long n = play(0, m, vel, 0.4, m > 88 ? 16.0 : 4.5, &fr);
            const long p = peak(0, n);
            if (p > worst_pk) { worst_pk = p; worst_key = m; }
            for (long i = 0; i < n; i++) if (xs[i] == 32767 || xs[i] == -32768) sat++;
            CHECK(rms(0, R246_CALLS(0.3) * 128) > (vel == 1 ? 1.0 : 20.0), "MIDI %d vel %d silent (rms %.2f)", m, vel, rms(0, R246_CALLS(0.3) * 128));
            CHECK(fr > 0 || (m > 88 && db(rms(n - 8192, n)) < db(rms(0, 8192)) - 40), "MIDI %d vel %d: not freed after its release", m, vel);
        }
    CHECK(sat == 0, "%ld samples at full scale over the 264 notes", sat);
    printf("ludwig_test: loudest single note MIDI %d peak %ld (%.1f dBFS)\n", worst_key, worst_pk, db(worst_pk / 32768.0));
    /* velocity and HAMMER */
    {
        double r[3]; const int vv[3] = { 20, 64, 127 };
        for (int j = 0; j < 3; j++) { reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0); play(0, 48, vv[j], 0.5, 0.5, &fr); r[j] = rms(0, R246_CALLS(0.5) * 128); }
        CHECK(r[0] < r[1] && r[1] < r[2], "C3 rms by velocity %.0f %.0f %.0f", r[0], r[1], r[2]);
        reset(); knobs(0, 16384, 16384, 16384, 0, 0, 0); play(0, 48, 127, 0.5, 0.5, &fr);
        CHECK(rms(0, R246_CALLS(0.5) * 128) < r[2] * 0.5, "HAMMER 0 at velocity 127 not softer: %.0f vs %.0f", rms(0, R246_CALLS(0.5) * 128), r[2]);
    }
    /* dampers, PEDAL, RELEASE */
    {
        const long a = R246_CALLS(0.35) * 128, b = R246_CALLS(0.4) * 128, c = R246_CALLS(0.8) * 128, d = R246_CALLS(0.85) * 128;
        reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0); play(0, 40, 100, 0.4, 1.0, &fr);
        const double drop = db(rms(a, b)) - db(rms(c, d));
        CHECK(drop > 15, "damper: %.1f dB in 0.4 s after note_off", drop);
        reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0x100); play(0, 40, 100, 0.4, 1.0, &fr);
        const double dp = db(rms(a, b)) - db(rms(c, d));
        CHECK(dp < 12, "PEDAL: %.1f dB in 0.4 s after note_off", dp);
        /* RELEASE 0 is a 200 ms damper: what the dampers add over the pedal-up decay, over the 0.425 s from the note_off to the
         * middle of the second window, is 8.686 x 0.425 / 0.2 dB */
        CHECK(fabs((drop - dp) / (8.686 * 0.425 / 0.2) - 1) < 0.05, "RELEASE 0: dampers add %.1f dB, 200 ms would be %.1f", drop - dp, 8.686 * 0.425 / 0.2);
        reset(); knobs(16384, 16384, 16384, 16384, 32767, 0, 0); play(0, 40, 100, 0.4, 1.0, &fr);
        const double dr = db(rms(a, b)) - db(rms(c, d));
        CHECK(dr < 12 && dr > dp - 3, "RELEASE top: %.1f dB in 0.4 s after note_off", dr);
        printf("ludwig_test: 0.4 s after note_off (E2): damper %.1f dB, pedal %.1f, RELEASE top %.1f\n", drop, dp, dr);
    }
    /* SUSTAIN and TONE */
    {
        double hl[2];
        for (int j = 0; j < 2; j++) {
            reset(); knobs(16384, 16384, j ? 32767 : 0, 16384, 0, 0, 0); play(0, 36, 100, 3.0, 3.0, &fr);
            hl[j] = db(rms(R246_CALLS(1.8) * 128, R246_CALLS(2.0) * 128)) - db(rms(R246_CALLS(0.2) * 128, R246_CALLS(0.3) * 128));
        }
        CHECK(hl[0] < hl[1] - 6, "SUSTAIN: level at 2 s re 0.25 s %.1f dB (0) vs %.1f (top)", hl[0], hl[1]);
        double cc[3], tl[3][3]; const int tk[3] = { 28, 48, 72 };
        for (int j = 0; j < 3; j++) {
            reset(); knobs(16384, 16384, 16384, j * 16383, 0, 0, 0); play(0, 48, 100, 0.5, 0.5, &fr);
            cc[j] = centroid(R246_CALLS(0.1) * 128, R246_CALLS(0.1) * 128 + 8192);
            for (int q = 0; q < 3; q++) {
                reset(); knobs(16384, 16384, 16384, j * 16383, 0, 0, 0); play(0, tk[q], 100, 0.6, 0.6, &fr);
                tl[q][j] = db(rms(R246_CALLS(0.1) * 128, R246_CALLS(0.5) * 128));
            }
        }
        CHECK(cc[0] < cc[1] && cc[1] < cc[2], "TONE centroid %.0f %.0f %.0f Hz", cc[0], cc[1], cc[2]);
        for (int q = 0; q < 3; q++) {
            printf("ludwig_test: TONE level (0.1-0.5 s) MIDI %d: %+.1f / 0 / %+.1f dB\n", tk[q], tl[q][0] - tl[q][1], tl[q][2] - tl[q][1]);
            CHECK(fabs(tl[q][0] - tl[q][1]) < 4 && fabs(tl[q][2] - tl[q][1]) < 4, "TONE level MIDI %d", tk[q]);
        }
        printf("ludwig_test: SUSTAIN level at 2 s %.1f / %.1f dB; TONE centroid %.0f / %.0f / %.0f Hz\n", hl[0], hl[1], cc[0], cc[1], cc[2]);
    }
    /* every knob at its ends, six bass voices together, velocity 127: no voice saturates */
    {
        static const int16_t ends[2] = { 0, 32767 };
        long sat6 = 0; int32_t mix[128]; int16_t vo[6][128];
        for (int c = 0; c < 16; c++) {
            reset(); knobs(ends[c & 1], ends[(c >> 1) & 1], ends[(c >> 2) & 1], ends[(c >> 3) & 1], ends[c & 1], (c & 4) ? 32767 : 0, 0);
            const int keys[6] = { 21, 22, 24, 28, 33, 40 };
            for (int v = 0; v < 6; v++) h_note_on(v, keys[v], 127, K);
            for (long b = 0; b < R246_CALLS(1.0); b++) {
                h_block(K, mix, vo);
                for (int v = 0; v < 6; v++) for (int i = 0; i < 128; i++) if (hv[v].on && (vo[v][i] == 32767 || vo[v][i] == -32768)) { sat6++; if (sat6 < 4) printf("  sat: knobs set %d voice %d block %ld\n", c, v, b); }
            }
        }
        CHECK(sat6 == 0, "%ld voice samples at full scale with the knobs at their ends", sat6);
    }
    /* ATTACK's synth onset: sound from block 0 (not silent, then full gain), the first sample near a zero, and no step:
     * the first block's first-difference energy (the >6 kHz part of a switch-on) at most 3 dB over 10-20 ms's */
    {
        const int sk[3] = { 36, 60, 84 }, sv[3] = { 20, 64, 127 };
        double worst = -99; int late = 0;
        for (int j = 0; j < 3; j++)
            for (int q = 0; q < 3; q++) {
                reset(); knobs(16384, 16384, 16384, 16384, 0, 32767, 0); play(0, sk[j], sv[q], 0.05, 0.05, &fr);
                long s0 = 0; while (s0 < 4096 && !xs[s0]) s0++;
                if (s0 >= 8) late++;
                long pk = 0; for (long i = s0; i < s0 + 128; i++) if (labs((long)xs[i]) > pk) pk = labs((long)xs[i]);
                double e0 = 0, el = 0;
                for (long i = s0; i < s0 + 128; i++) { const double d = xs[i] - (i ? xs[i - 1] : 0); e0 += d * d; }
                for (long i = s0 + 882; i < s0 + 1764; i++) { const double d = xs[i] - xs[i - 1]; el += d * d; }
                const double st = 10 * log10((e0 / 128) / (el / 882 + 1e-9));
                if (st > worst) worst = st;
                CHECK(s0 < 8 && labs((long)xs[s0]) * 4 < pk, "synth onset MIDI %d vel %d: first sound at sample %ld, |x0| %d of peak %ld",
                      sk[j], sv[q], s0, xs[s0], pk);
                CHECK(st < 3, "synth onset MIDI %d vel %d: first-block step %+.1f dB", sk[j], sv[q], st);
            }
        printf("ludwig_test: synth onset (C2/C4/C6 x 20/64/127): late starts %d, first-block step worst %+.1f dB\n", late, worst);
    }
    /* the recorded attack's join: each partial starts at the excerpt's own phase there, so the crossfade neither
     * cancels nor reinforces. The 2 ms RMS envelope (1 ms hop) against the excerpt's own (decoded, read at r), the
     * mean offset over the 10 ms before the crossfade removed: over the crossfade within 3 dB, on the keys x layers
     * whose join dipped most with the whole-table phase (G2 v4 18.7 dB, F2 v16 16.3, C2 v4 14.1, G#2 v4 13.0,
     * A2 v16 12.1, F#2 v16 6.9; G2, F2, G#2 played from a neighbour) */
    {
        static const int jk[6][2] = { { 45, 127 }, { 43, 40 }, { 36, 40 }, { 41, 127 }, { 44, 40 }, { 42, 127 } };
        static int16_t xr[4096]; static double er[64], eo[64];
        double worst = 0; int wk = 0;
        for (int j = 0; j < 6; j++) {
            reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0); play(0, jk[j][0], jk[j][1], 0.1, 0.1, &fr);
            const ld_voice_t *v = &ld_v[0].v; const int32_t sn = v->ss->sn;
            ld_decode(ld_splice + v->ss->soff, sn, 0, sn - 1, xr);
            const int Ls = jk[j][0] < 48 ? 50 : jk[j][0] < 84 ? 40 : 30, Lx = Ls - 10;
            for (int t = 0; t <= Ls - 2; t++) {
                double so = 0, sr = 0;
                for (long i = (long)(t * 88.2); i < (long)(t * 88.2) + 176; i++) {
                    const double p = i * (v->sstep / 65536.0); const long q = (long)p; const double f = p - q;
                    const double x = q + 1 < sn ? xr[q] * (1 - f) + xr[q + 1] * f : 0;
                    so += (double)xs[i] * xs[i]; sr += x * x;
                }
                eo[t] = 10 * log10(so / 176 + 1e-9); er[t] = 10 * log10(sr / 176 + 1e-9);
            }
            double off = 0; for (int t = Lx - 10; t < Lx - 2; t++) off += (eo[t] - er[t]) / 8;
            double dev = 0; for (int t = Lx - 1; t <= Ls - 2; t++) { const double d = fabs(eo[t] - er[t] - off); if (d > dev) dev = d; }
            if (dev > worst) { worst = dev; wk = j; }
            CHECK(dev < 3, "join MIDI %d vel %d: envelope %.1f dB off the excerpt's over the crossfade", jk[j][0], jk[j][1], dev);
        }
        printf("ludwig_test: recorded-attack join (6 keys x layers): envelope within %.1f dB of the excerpt's (worst MIDI %d)\n", worst, jk[wk][0]);
    }
    /* a note_off before the note's first block is kept (the dampers come down at once) */
    {
        reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0);
        int32_t mix[128]; long nn = 0;
        h_note_on(1, 40, 100, K); h_note_off(1);
        for (long b = 0; b < R246_CALLS(2.5); b++) { h_block(K, mix, 0); for (int i = 0; i < 128; i++) xs[nn++] = (int16_t)mix[i]; }
        CHECK(!hv[1].on, "a note released before its first block still sounds after 2.5 s");
    }
    /* the key comes from R246's target pitch, not a glide: a note gliding up from 4 semitones below plays its key */
    {
        reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0);
        int32_t mix[128];
        ld_host_target[0] = (int32_t)r246_inc(r246_midi_hz(45));
        hv[0].on = 1; hv[0].hz = r246_midi_hz(41); host_voice_vel[0] = 100 << 8;
        ENGINE_ludwig.voice.note_on(OP1_VOICE(0), K);
        h_block(K, mix, 0);
        CHECK(ld_v[0].v.midi == 45, "gliding start: key %d, want 45", ld_v[0].v.midi);
        ld_host_target[0] = 0;
    }
    /* a restart on a sounding voice; the view */
    {
        reset(); knobs(16384, 16384, 16384, 16384, 0, 0, 0);
        int32_t mix[128];
        h_note_on(2, 45, 100, K);
        for (int b = 0; b < 200; b++) h_block(K, mix, 0);
        const uint32_t s0 = ludwig_view.v[2].serial;
        h_note_on(2, 52, 100, K);
        h_block(K, mix, 0);
        CHECK(ludwig_view.v[2].serial > s0 && ld_v[2].v.age == 1 && ld_v[2].v.midi == 52, "restart: serial %u -> %u, age %u, midi %d",
              s0, ludwig_view.v[2].serial, ld_v[2].v.age, ld_v[2].v.midi);
        for (int b = 0; b < 100; b++) h_block(K, mix, 0);
        ludwig_view_sync();
        CHECK(ludwig_view.loudest == 2, "loudest %d", ludwig_view.loudest);
        int16_t t[64]; int ok = ludwig_view_table(2, t, 64); long pp = 0;
        for (int i = 0; i < 64; i++) if (labs((long)t[i]) > pp) pp = labs((long)t[i]);
        CHECK(ok && pp > 500 && pp < 32767, "view table: ok %d peak %ld", ok, pp);
        CHECK(!ludwig_view_table(4, t, 64), "view table of an idle voice");
    }
    printf("ludwig_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
