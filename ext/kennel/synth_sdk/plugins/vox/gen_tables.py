#!/usr/bin/env python3
"""Writes vox_tables.h: VOX's filter bank, followers and lookup tables, so the OP-1 never computes a coefficient.

    python3 synth_sdk/plugins/vox/gen_tables.py          (needs numpy and scipy; run from anywhere)

Bands: N = 8, 12, 16, 20, 24, log-spaced 120 Hz..8 kHz (8 bands: 150 Hz..5 kHz). Each band is two identical
Chamberlin state-variable band-passes in cascade (4th order), the input scaled by the damping q so the peak gain is
about 1:   lp += f bp;  hp = q (x - bp) - lp;  bp += f hp;   out = bp.
f and q are fitted per band (scipy) so the cascade's exact digital response peaks at the band centre with the target
-3 dB width; the fit uses the quantised words (f and q in Q15, both below 1: vox_dsp.h's kernel), and every band's
poles are checked inside the unit circle. Three response sets per band count (RESPONSE: wide, mid, narrow; 4th-order -3 dB width
1.2, 0.9 and 0.6 of the band spacing). Followers (block rate, 64 samples at 44.1 kHz): attack 5 ms (low band) ..
2 ms (top), release 60 .. 15 ms at RESPONSE's smooth end, twice as fast at the robotic end (as the source-only Mac
model, OP1-Emulator docs/design/vocoder/prototype/vox_proto.py). Output gain per band: the de-emphasis matching the
modulator's pre-emphasis (+6 dB/oct 1..8 kHz, undone at 0.75 as the model found), divided by the band's peak gain
squared (the modulator and the carrier pass the same band). The carrier is flattened per band in vox_dsp.h.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import math
from pathlib import Path

import numpy as np
from scipy import optimize

FS = 44100
VOICE_FS = 88200
BLOCK = 64
COUNTS = (8, 12, 16, 20, 24)
WIDTHS = (1.2, 0.9, 0.6)                     # 4th-order -3 dB width / band spacing: wide, mid, narrow
DEEMPH_EXP = 0.75
ATT = (5.0, 2.0)                             # ms, lowest .. top band, at the smooth end
REL = (60.0, 15.0)
FAST = 2.0                                   # the robotic end: followers this much faster


def edges(n):
    return (150.0, 5000.0) if n == 8 else (120.0, 8000.0)


def resp(f, q, fr):
    """the stage's exact response: s[n] = A s[n-1] + B x[n], out = bp[n]"""
    zi = np.exp(-2j * np.pi * fr / FS)
    a22 = 1 - f * q - f * f
    return f * q * (1 - zi) / ((1 - zi) * (1 - a22 * zi) + f * f * zi * zi)


def measure(f, q, fc):
    """(peak Hz, -3 dB width in octaves, peak gain) of the two-stage cascade"""
    fr = np.geomspace(fc / 6, min(fc * 6, 22000), 6000)
    h = np.abs(resp(f, q, fr)) ** 4
    i = int(np.argmax(h))
    lf = math.log(fr[i])
    if 0 < i < len(h) - 1:
        y0, y1, y2 = np.log(h[i - 1:i + 2])
        lf += 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2) * (math.log(fr[i + 1]) - math.log(fr[i]))
    half = h[i] / 2
    lo = np.where(h[:i] < half)[0]
    hi = np.where(h[i:] < half)[0]
    flo = np.interp(half, [h[lo[-1]], h[lo[-1] + 1]], [fr[lo[-1]], fr[lo[-1] + 1]]) if len(lo) else fr[0]
    fhi = np.interp(half, [h[i + hi[0]], h[i + hi[0] - 1]], [fr[i + hi[0]], fr[i + hi[0] - 1]]) if len(hi) else fr[-1]
    return math.exp(lf), math.log2(fhi / flo), math.sqrt(h[i])


def radius(f, q):
    a = np.array([[1, f], [-f, 1 - f * q - f * f]])
    return max(abs(np.linalg.eigvals(a)))


def words(f, q):
    return min(32767, int(round(f * 32768))), min(32767, int(round(q * 32768)))


def fit(fc, b4):
    b2 = b4 / 0.644
    q0 = 2 * math.sinh(math.log(2) / 2 * b2)

    def err(p):
        f, q = p
        if f <= 0 or q <= 0 or q >= 1 or f >= 32767 / 32768 or radius(f, q) >= 0.99995:
            return 1e6
        c, b, _ = measure(f, q, fc)
        return (math.log2(c / fc) * 40) ** 2 + ((b - b4) * 20) ** 2

    s = optimize.minimize(err, [min(0.99, 2 * math.sin(math.pi * fc / FS)), min(q0, 0.99)], method='Nelder-Mead',
                          options={'xatol': 1e-8, 'fatol': 1e-12, 'maxiter': 6000})
    best = None
    F0, Q0 = words(*s.x)
    for F in range(F0 - 2, F0 + 3):                       # the quantised words around the fit
        for Q in range(Q0 - 2, min(Q0 + 3, 32768)):
            if F > 32767:
                continue
            f, q = F / 32768, Q / 32768
            if radius(f, q) >= 0.99995:
                continue
            c, b, g = measure(f, q, fc)
            e = (math.log2(c / fc) * 40) ** 2 + ((b - b4) * 20) ** 2
            if best is None or e < best[0]:
                best = (e, F, Q, c, b, g, radius(f, q))
    return best[1:]


def preemph(fc):
    w1, w2 = 2 * math.pi * 1000.0, 2 * math.pi * 8000.0
    s = 1j * 2 * math.pi * fc
    return abs((1 + s / w1) / (1 + s / w2))


def coef(ms):
    return min(32767, int(round(32768 * (1 - math.exp(-(BLOCK / FS) / (ms / 1000.0))))))


def main():
    coefs = [[] for _ in WIDTHS]
    gains = [[] for _ in WIDTHS]
    meas = [[] for _ in WIDTHS]
    att = [[], []]
    rel = [[], []]
    centres, offs, semis = [], [], []
    for n in COUNTS:
        lo, hi = edges(n)
        offs.append(len(centres))
        fc = [lo * (hi / lo) ** (k / (n - 1)) for k in range(n)]
        spacing = math.log2(hi / lo) / (n - 1)
        semis.append(int(round(256 / (12 * spacing))))  # bands per semitone, Q8
        centres += fc
        for s, w in enumerate(WIDTHS):
            for k, c in enumerate(fc):
                F, Q, pk, bw, g, r = fit(c, spacing * w)
                coefs[s].append((Q << 16) | F)
                meas[s].append((pk, bw, g, r))
                gains[s].append(preemph(c) ** -DEEMPH_EXP / (g * g))
        for k in range(n):
            x = k / (n - 1)
            for e, fast in enumerate((1.0, FAST)):
                att[e].append(coef((ATT[0] + (ATT[1] - ATT[0]) * x) / fast))
                rel[e].append(coef((REL[0] + (REL[1] - REL[0]) * x) / fast))
    gq = [[int(round(4096 * v)) for v in s] for s in gains]   # Q12
    worst = max(m[3] for s in meas for m in s)
    err_c = max(abs(math.log2(m[0] / c)) * 1200 for s in meas for m, c in zip(s, centres))
    err_w = max(abs(m[1] / (math.log2(edges(n)[1] / edges(n)[0]) / (n - 1) * w) - 1) for s, w in zip(meas, WIDTHS)
                for n, o in zip(COUNTS, offs) for m in s[o:o + n])
    note_inc = [min(2 ** 31 - 1, int(round(440 * 2 ** ((m - 69) / 12) / VOICE_FS * 2 ** 32))) for m in range(128)]
    log2t = [int(round(256 * math.log2(1 + i / 32))) for i in range(32)]          # Q8, mantissa 1 + i/32
    exp2t = [int(round(32768 * 2 ** (i / 32))) for i in range(32)]               # Q15, 2^(i/32)
    total = len(centres)

    def arr(name, typ, vals, per=12):
        rows = [', '.join(str(v) for v in vals[i:i + per]) for i in range(0, len(vals), per)]
        return f'static const {typ} {name}[{len(vals)}] = {{\n ' + ',\n '.join(rows) + '};\n'

    out = ['/* Generated by gen_tables.py: VOX bands, followers and lookup tables. Do not edit.',
           f' * Fit: band centres within {err_c:.1f} cents, -3 dB widths within {100 * err_w:.1f} % of the target,'
           f' largest pole radius {worst:.5f}.',
           ' * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */',
           '#ifndef VOX_TABLES_H', '#define VOX_TABLES_H', '#include <stdint.h>',
           f'#define VX_COUNTS {len(COUNTS)}', f'#define VX_SETS {len(WIDTHS)}', f'#define VX_TOTAL {total}',
           f'#define VX_MAXB {max(COUNTS)}', '']
    out.append(arr('vx_count', 'uint8_t', list(COUNTS)))
    out.append(arr('vx_off', 'uint8_t', offs))
    out.append(arr('vx_semis', 'uint16_t', semis))
    out.append('/* q (Q15) << 16 | f (Q15), per response set (wide, mid, narrow), the band counts back to back */\n')
    out.append(f'static const uint32_t vx_coef[{len(WIDTHS)}][{total}] = {{\n' + ',\n'.join(
        ' {' + ', '.join(f'0x{v:08x}' for v in s) + '}' for s in coefs) + '};\n')
    out.append('/* output gain per band (Q12): de-emphasis / peak gain squared */\n')
    out.append(f'static const uint16_t vx_gain[{len(WIDTHS)}][{total}] = {{\n' + ',\n'.join(
        ' {' + ', '.join(str(v) for v in s) + '}' for s in gq) + '};\n')
    out.append('/* follower coefficients per block (Q15): [smooth end, robotic end] */\n')
    out.append(f'static const uint16_t vx_att[2][{total}] = {{\n' + ',\n'.join(
        ' {' + ', '.join(str(v) for v in s) + '}' for s in att) + '};\n')
    out.append(f'static const uint16_t vx_rel[2][{total}] = {{\n' + ',\n'.join(
        ' {' + ', '.join(str(v) for v in s) + '}' for s in rel) + '};\n')
    out.append(arr('vx_centre', 'uint16_t', [int(round(c)) for c in centres]))
    out.append('/* OP1_PITCH_INC of each MIDI note (88.2 kHz steps), for the screen\'s held-key names */\n')
    out.append(arr('vx_note_inc', 'int32_t', note_inc, 8))
    out.append(arr('vx_log2', 'uint16_t', log2t))
    out.append(arr('vx_exp2', 'uint16_t', exp2t))
    out.append(f'/* AIR\'s direct path: the de-emphasis at 6.5 kHz (Q12) */\n#define VX_AIR_DEEMPH {int(round(4096 * preemph(6500) ** -DEEMPH_EXP))}\n')
    out.append('#endif\n')
    Path(__file__).with_name('vox_tables.h').write_text('\n'.join(out))
    print(f'vox_tables.h: {total} bands x {len(WIDTHS)} sets; centres within {err_c:.1f} cents, widths within '
          f'{100 * err_w:.1f} %, largest pole radius {worst:.5f}')


if __name__ == '__main__':
    main()
