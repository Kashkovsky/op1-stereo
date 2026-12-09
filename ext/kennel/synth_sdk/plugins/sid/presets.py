#!/usr/bin/env python3
"""Twelve SID settings-only AIFC presets for kennel's current wave/cutoff controls.
Uses the sibling MBIRA writer for the common OP-1 patch format/range checks.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with OP-1 firmware permission.
"""
from pathlib import Path
import importlib.util
import sys
HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('kennel_patch_writer', HERE.parent/'mbira/presets.py')
writer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(writer)
# name, wave index, green, white(log cutoff), red, ADSR, FX, octave.
# Centre of a current 512-unit wave band; covers all six modes without legacy encoding.
# Round Bass uses a half-duty pulse trio through the lowpass, minimum resonance
# and stronger native sustain. The former near-solo triangle was a level outlier.
# The four newer presets (acid saw, pwm pad, ring clang, wind) set the optional trim, measured on the host
# against the first eight. This is preset voicing only: no SID DSP gain or extra effect is introduced.
# Release words (2026-11-15): R246 reads the release word inverted (rate table 0x7F - (v >> 7), audio-graph.md): HIGH
# release = SHORT. To -60 dB: 4800 = 2.9 s, 6000 = 2.1 s, 10400 = 0.9 s, 13500 = 0.4 s, 15000 = 0.2 s. Pads and drones
# sit at 3600..8000, leads and keys at 7000..13500, basses, plucks, stabs and organs at 13500..16320.
PRESETS = [
    ('round bass', 2, 16384, 23000, 0, [64, 5000, 28000, 13800], None, -1),
    ('chip bass', 2, 10000, 25200, 6500, [64, 4500, 19000, 13800], None, -1),
    ('saw lead', 1, 6500, 29200, 5500, [64, 6500, 22000, 12800], None, 0),
    ('pulse keys', 2, 18000, 27800, 3500, [64, 6500, 10000, 11800], None, 0),
    ('soft triangle', 0, 10000, 28000, 2500, [4500, 7000, 22000, 6500],
     ('delay', [7000, 12000, 4000, 5000]), 0),
    ('sync bite', 4, 10923, 30000, 6000, [64, 5500, 12000, 13500], None, 0),
    ('ring bell', 5, 16384, 31000, 3500, [64, 7000, 0, 6000],
     ('spring', [8000, 12000, 3000, 4500]), 0),
    ('noise hats', 3, 0, 31500, 3000, [64, 4500, 0, 14800], None, 0),
    ('acid saw', 1, 5000, 17500, 22000, [64, 3500, 9000, 14500], None, -1, 32767),
    ('pwm pad', 2, 6500, 26500, 3000, [5000, 9000, 24000, 7000],
     ('spring', [6000, 13000, 2500, 5000]), 0, 5600),
    ('ring clang', 5, 5000, 30500, 0, [64, 3500, 0, 13800], None, -1, 25400),
    ('wind', 3, 20000, 17000, 24000, [7000, 10000, 28000, 4300],
     ('spring', [5000, 12000, 2000, 5000]), 0, 13800),
]


def meta(p):
    name, mode, green, white, red, adsr, fx, octave = p[:8]
    trim = p[8] if len(p) > 8 else 0    # optional word 7: the preset trim (Q13, sid.c); 0 = 1x
    out = writer.meta(name, [mode*512+256, green, white, red], [0, 0, trim], adsr, fx, None, octave)
    out['type'] = 'sid'
    return out


def main():
    if len(sys.argv)>2:
        sys.exit(__doc__)
    out = Path(sys.argv[1]) if len(sys.argv)==2 else HERE/'presets'
    out.mkdir(parents=True, exist_ok=True)
    for p in PRESETS:
        (out/(p[0]+'.aif')).write_bytes(writer.aifc(meta(p)))
    print(f'{len(PRESETS)} SID presets in {out}')


if __name__=='__main__':
    main()
