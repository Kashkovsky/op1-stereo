#!/usr/bin/env python3
# Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""Writes pinboard_tables.h, PINBOARD's tables (python3 gen_tables.py; numpy).

The filter: the EMS VCS3 diode ladder as Zambon & Fontana write it (DAFx-11, eq. 1: four capacitor voltages, tanh
couplings, v_out = (K + 1/2) v_C4), linearised (tanh x ~ x) except the input term, in units of 2*gamma:
    v1' = w (u + v2 - v1),  v2' = w (v1 - 2 v2 + v3),  v3' = w (v2 - 2 v3 + v4),  v4' = w (v3 - 4/3 v4)
    u = tanh(eta (x - (K + 1/2) v4)),  eta = 1.836
It self-oscillates from K = 5.0 (the VCS3's RESPONSE knob, 0..10) at 0.9836 w, and rolls off 12 dB over the first
octave above its -3 dB point, then 18 (Sound On Sound's measured knee). Our own reduced model; no code is ported.
Discretised zero-delay (trapezoidal / TPT): y = H s + m u with H = (I - g A)^-1, m = g H e1, s <- 2 y - s, the
feedback solved per sample on the linear part (u_lin = eta (x - c S) / (1 + eta c q), S = H[3] s, q = m[3]) and then
clipped (the input tanh).
  PB_LAD[i]   for a resonance (self-oscillation) frequency fr = PB_F0 * 2^(i/16) Hz, i = 0 .. PB_LAD_N - 1 (10 octaves):
              D = H - I (4 x 4) and m (4), Q15, int16 (all under 0.9), in pinboard_kern.S's order (LAD_ORDER: the dual
              MACs' operand pairs, row 0 and row 3, m0 and m3, row 1 and row 2, m1 and m2; pinboard.c PB_SET). g = tan(pi fr / fs) / 0.98360 so the digital loop rings
              at fr; fs = 88.2 kHz (a voice call is 128 samples at 88.2 kHz on R246). The -3 dB point at K = 0 is
              fr / 2.94.
  PB_FQ[j]    the input stage's F / 1.5 (Q13) for eta c q = j / 32 (pinboard.c: F = eta (4/3) / (1 + eta c q),
              linear between entries), j = 0 .. 64
  PB_RCP[i]   2^21 / (64 + i), i = 0 .. 64: pinboard.c's pb_rcp (1 / x from x's top 7 bits, linear between)
  PB_SINE[i]  sin(2 pi i / 1024), Q15, i = 0 .. 1024 (one guard sample)
  PB_EXP2[i]  2^(i / 256) * 32768 - 32768 (Q15 fraction above 1), i = 0 .. 256: block-rate pitch and cutoff"""
import math
import numpy as np

FS = 88200.0
ETA = 1.836
W_OSC = 0.9835987819                     # imaginary part of the loop's eigenvalue at K = 5.0 (per unit w)
F0, STEPS, N = 28.0, 16, 161             # fr 28 Hz .. 28.7 kHz
ETA43 = (int(round(ETA * 8192)) * 4 + 1) // 3   # pinboard.c PB_ETA43
# PB_LAD's order: indices into D (row-major, 0..15) then m (16..19)
LAD_ORDER = [0, 12, 1, 13, 2, 14, 3, 15, 16, 19, 4, 8, 5, 9, 6, 10, 7, 11, 17, 18]
A = np.array([[-1, 1, 0, 0], [1, -2, 1, 0], [0, 1, -2, 1], [0, 0, 1, -4 / 3]], float)
E1 = np.array([1.0, 0, 0, 0])


def coefs(fr):
    g = math.tan(math.pi * fr / FS) / W_OSC
    H = np.linalg.inv(np.eye(4) - g * A)
    return H - np.eye(4), g * H @ E1


def q15(v):
    r = int(round(v * 32768))
    assert -32768 <= r <= 32767, v
    return r


def main():
    rows = []
    for i in range(N):
        D, m = coefs(F0 * 2 ** (i / STEPS))
        r = [q15(v) for v in D.flatten()] + [q15(v) for v in m]
        rows.append([r[k] for k in LAD_ORDER])
    sine = [int(round(32767 * math.sin(2 * math.pi * i / 1024))) for i in range(1025)]
    exp2 = [int(round(32768 * (2 ** (i / 256) - 1))) for i in range(257)]
    out = ['/* pinboard_tables.h: written by gen_tables.py (its docstring says what each table is). Do not edit. */',
           '/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */',
           '#ifndef PINBOARD_TABLES_H', '#define PINBOARD_TABLES_H', '#include <stdint.h>',
           f'#define PB_F0_HZ {F0:g}', f'#define PB_LAD_N {N}', f'#define PB_LAD_STEPS {STEPS}',
           f'#define PB_ETA_Q13 {int(round(ETA * 8192))}',
           'static const int16_t PB_LAD[PB_LAD_N][20] __attribute__((aligned(4))) = {    /* 32-bit pairs for pinboard_kern.S */']
    out += ['    {' + ', '.join(map(str, r)) + '},' for r in rows]
    fq = [int(round(ETA43 * 32768 / (32768 + 1024 * j))) for j in range(65)]
    rcp = [int(round(2 ** 21 / (64 + i))) for i in range(65)]
    out += ['};', 'static const int16_t PB_FQ[65] = {']
    out += ['    ' + ', '.join(map(str, fq[i:i + 16])) + ',' for i in range(0, 65, 16)]
    out += ['};', 'static const uint16_t PB_RCP[65] = {']
    out += ['    ' + ', '.join(map(str, rcp[i:i + 16])) + ',' for i in range(0, 65, 16)]
    out += ['};', 'static const int16_t PB_SINE[1025] = {']
    out += ['    ' + ', '.join(map(str, sine[i:i + 16])) + ',' for i in range(0, 1025, 16)]
    out += ['};', 'static const uint16_t PB_EXP2[257] = {']
    out += ['    ' + ', '.join(map(str, exp2[i:i + 16])) + ',' for i in range(0, 257, 16)]
    out += ['};', '#endif', '']
    open(__file__.rsplit('/', 1)[0] + '/pinboard_tables.h' if '/' in __file__ else 'pinboard_tables.h', 'w').write('\n'.join(out))
    print('pinboard_tables.h:', N, 'ladder rows, max |coef|', max(max(abs(v) for v in r) for r in rows))


if __name__ == '__main__':
    main()
