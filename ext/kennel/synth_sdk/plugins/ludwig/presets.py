#!/usr/bin/env python3
"""LUDWIG's factory sounds (written to presets/ next to this file, or the folder given).

    python3 presets.py [out_dir]

Each sound sets the page-1 knobs (HAMMER, STRETCH, SUSTAIN, TONE; 16384 = the recorded piano) and the page-2 words
(5 RELEASE, 6 ATTACK, 7 TUNING in bits 0..6 and PEDAL in bit 8, both 0 here; 0 = natural, TUNING step i = i). Word 4 is 0x5300 (no order number: the
sound finds the engine by its saved type name, "ludwig"; without the file it falls back to the stock iter and keeps its
name). LUDWIG has its own envelope, so the T2 words don't reach it; they are written plain (poly; portamento word 64,
the same glide-table entry as 0, as bloodmoon's). No LFO, no FX. The values are picked by the engine's knob laws (README.md), not by ear yet.
Container code from drift/presets.py (Hundekraft).
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import math
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SEL = 0x5300


def tuning(i):
    return i


PEDAL = 1 << 8                                                               # word 7 bit 8: the dampers stay up


#  name           HAMMER STRETCH SUSTAIN TONE   RELEASE ATTACK TUNING
SOUNDS = [
    ('a grand',     16384, 16384, 16384, 16384,     0,     0, 0),
    ('soft felt',    6554, 15000, 18000, 11500,     0,     0, 0),
    ('bright',      19661, 18500, 16384, 23000,     0,     0, 0),
    ('muted',        9830, 16384,  6000,  9000,     0,     0, 0),
    ('stretched',   16384, 24000, 16384, 18500,     0,     0, tuning(3)),     # Young
    ('bell keys',   13107, 30000, 24000, 19000,  4505,     0, 0),
    ('sustained',   13107, 16384, 27000, 14500, 18007,     0, 0),
    ('harmonic',    11469,     0, 20000, 13500,     0, 24576, 0),             # pure partials, the synth's onset
    ('baroque',     19661, 10000,  9000, 24000,     0,     0, tuning(4)),     # Werckmeister III
    ('meantone',    14746, 14000, 14000, 17500,     0,     0, tuning(6)),     # 1/6-comma meantone
    ('vallotti',    16384, 16384, 18000, 16384,     0,     0, tuning(7)),     # Vallotti A440
    ('pedal down',  15000, 14000, 21000, 15500,  7206,     0, tuning(5) | PEDAL),   # Kirnberger III, dampers up
]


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


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / 'presets'
    out.mkdir(parents=True, exist_ok=True)
    for name, *w in SOUNDS:
        assert len(name) <= 15 and name == name.lower() and all(0 <= x <= 32767 for x in w), name
        k = w[:4] + [SEL] + w[4:]
        meta = {'adsr': [64, 9000, 32767, 3000, 2048, 64, 4000, 4000], 'fx_active': False,
                'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': k, 'lfo_active': False,
                'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': name, 'octave': 0,
                'synth_version': 2, 'type': 'ludwig'}
        (out / (name + '.aif')).write_bytes(aifc(meta))
        print(f'{name:11s} {k}')
    print(f'{len(SOUNDS)} LUDWIG presets in {out}')


if __name__ == '__main__':
    main()
