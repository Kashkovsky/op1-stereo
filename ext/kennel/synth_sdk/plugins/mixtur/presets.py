#!/usr/bin/env python3
"""Twelve normal OP-1 presets for mixtur (the engine has no internal program bank).
    python3 presets.py [OUT_DIR]      -> OUT_DIR/*.aif (default: presets/ next to this script)
Knob words (mixtur.c): 0..3 dividers A..D, undertone n = (word >> 9) % 25 (0 = off; written here as n * 512 + 256),
4 the selector 0x5300 + order 8 (plugins/ORDERS.md), 5 formant 1 (180 Hz * 2^(4.5 x), x = word / 32768),
6 formant 2 (500 Hz * 2^(3.5 x)), 7 resonance (Q = 0.7 * 32^(x^0.6)). The four page-1 knobs are selectors, so no preset puts a value LFO on them. Undertones under
40 Hz fade (silent at 25 Hz), so the dividers and octaves keep the chosen undertones audible from the middle keys up.
Levels were matched on the host against the default patch (dry, no OP-1
envelope/FX/LFO); FX and LFO values stay inside the factory presets' ranges (tools/op1r_presets.py).
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later + OP-1 firmware permission.
"""
import json, math, struct, sys
from pathlib import Path
HERE = Path(__file__).resolve().parent


def ieee_extended(x):
    exp = int(math.floor(math.log2(x)))
    return struct.pack(">HQ", exp + 16383, int(x / 2 ** exp * 2 ** 63))


def chunk(cid, body):
    return cid + struct.pack(">I", len(body)) + body + (b"\0" if len(body) & 1 else b"")


def aifc(meta):
    comm = struct.pack(">hIh", 1, 0, 16) + ieee_extended(44100) + b"sowt" + b")Signed integer (little-endian) linear PCM"
    js = json.dumps(meta, separators=(",", ":"), sort_keys=True).encode() + b"\n"
    if len(js) & 1:
        js += b" "
    body = (chunk(b"FVER", bytes.fromhex("a2805140")) + chunk(b"COMM", comm) + chunk(b"APPL", b"op-1" + js)
            + chunk(b"SSND", struct.pack(">II", 0, 0)))
    return b"FORM" + struct.pack(">I", len(body) + 4) + b"AIFC" + body


SELECTOR = 0x5300 + 8                  # order 8
FX_OFF = ('delay', [8000, 8000, 8000, 8000])
LFO_OFF = ('tremolo', [16000, 0, 0, 16000])
DELAY = ('delay', [9000, 14000, 8000, 12000])
SPRING = ('spring', [16448, 15000, 2000, 10239])


def patch(name, knobs, adsr, fx=None, lfo=None, octave=0):
    f, l = fx or FX_OFF, lfo or LFO_OFF
    return {'adsr': list(adsr) + [2048, 5568, 4000, 4000], 'fx_active': fx is not None, 'fx_params': f[1] + [0, 0, 0, 0],
            'fx_type': f[0], 'knobs': knobs[:4] + [SELECTOR] + knobs[4:], 'lfo_active': lfo is not None,
            'lfo_params': l[1] + [0, 0, 0, 0], 'lfo_type': l[0], 'name': name, 'octave': octave, 'synth_version': 2,
            'type': 'mixtur'}


def div(n):
    return n * 512 + 256 if n else 0


def f1(hz):
    return round(math.log2(hz / 180) / 4.5 * 32768)


def f2(hz):
    return round(math.log2(hz / 500) / 3.5 * 32768)


def res(q):
    return round((math.log(q / 0.7) / math.log(32)) ** (1 / 0.6) * 32768)


def mx(name, ns, form, q, adsr, fx=None, lfo=None, octave=0):
    return patch(name, [div(n) for n in ns] + [f1(form[0]), f2(form[1]), res(q)], adsr, fx, lfo, octave)


# dividers A..D (0 = off), formants (Hz), resonance Q; adsr: attack, decay, sustain, release
# Release words (2026-11-15): R246 reads the release word inverted (rate table 0x7F - (v >> 7), audio-graph.md): HIGH
# release = SHORT. To -60 dB: 4800 = 2.9 s, 6000 = 2.1 s, 10400 = 0.9 s, 13500 = 0.4 s, 15000 = 0.2 s. Pads and drones
# sit at 3600..8000, leads and keys at 7000..13500, basses, plucks, stabs and organs at 13500..16320.
PATCHES = [
    mx('under organ', (1, 2, 3, 4), (600, 1500), 2, [64, 8000, 32767, 13800], SPRING),
    mx('dusk choir', (1, 2, 3, 5), (570, 840), 5, [7000, 12000, 30000, 6300], SPRING,
       ('tremolo', [2500, 5000, 2000, 2000])),
    mx('bird cry', (1, 2, 5, 7), (1600, 3000), 9, [64, 6000, 12000, 12300], DELAY, octave=1),
    mx('under bass', (1, 2, 0, 0), (300, 870), 1.5, [64, 6000, 16000, 14300], octave=-1),
    mx('vowel lead', (1, 0, 0, 0), (730, 1090), 4, [100, 7000, 28000, 12300], DELAY),
    mx('octave stack', (1, 2, 4, 8), (1100, 2800), 2.5, [64, 8000, 32767, 13500], octave=1),
    mx('fourth drone', (1, 2, 3, 6), (450, 1200), 4, [8000, 12000, 30000, 5300], ('cwo', [5000, 10000, 20000, 24000])),
    mx('ghost keys', (1, 5, 6, 7), (520, 1300), 3, [64, 9000, 10000, 11300], SPRING, octave=1),
    mx('nasal pluck', (1, 2, 3, 0), (530, 1840), 4, [64, 4500, 0, 13800]),
    mx('deep cluster', (4, 5, 6, 7), (200, 600), 1.5, [6000, 12000, 28000, 6300], SPRING, octave=1),
    mx('ee keys', (1, 3, 5, 0), (300, 2290), 3.5, [64, 8000, 14000, 11300]),
    mx('dark brass', (1, 2, 4, 6), (800, 1400), 3, [900, 8000, 26000, 12300], ('punch', [6000, 8000, 12000, 18000])),
]


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / 'presets'
    out.mkdir(parents=True, exist_ok=True)
    for meta in PATCHES:
        (out / (meta['name'] + '.aif')).write_bytes(aifc(meta))
    print(f'{len(PATCHES)} mixtur presets in {out}')


if __name__ == '__main__':
    main()
