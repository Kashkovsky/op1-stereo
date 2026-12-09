#!/usr/bin/env python3
"""Twelve OUTATIME sound presets as OP-1 patch files: python3 synth_sdk/plugins/outatime/presets.py [OUT_DIR]
-> OUT_DIR/*.aif (default: presets/ next to this script). Uses the sibling MBIRA writer for the common OP-1 patch format
and range checks; the type name is "outatime". Copy the folder to the OP-1's synth/ folder in disk mode (Shift + COM,
T3), e.g. as synth/outatime/.
"outatime" is upstream's new sound (upstream's .knobs: 1985, 18 mph, 0.31 GW, trail 35; spread 40, tone 50,
flux 30): kennel starts a synth's page-2 words at 0, so this preset is how to get upstream's whole default.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
from pathlib import Path
import importlib.util
import sys

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('kennel_patch_writer', HERE.parent / 'mbira/presets.py')
writer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(writer)

# name: knobs (YEAR, SPEED, POWER, TRAIL), page-2 words (SPREAD, TONE, FLUX), ADSR, FX, LFO, octave[, drive shape]
# The shape (0 warm, 1 hard, 2 tube, 3 fold) is the sound's engine record ("eng_rec", ota_rec.h); left out = warm,
# and 3.2.6 and older drop the member (the sound plays warm). The first four are the 3.2.6 pack, byte for byte apart
# from the release words (corrected 2026-11-15).
# Release words (2026-11-15): R246 reads the release word inverted (rate table 0x7F - (v >> 7), audio-graph.md): HIGH
# release = SHORT. To -60 dB: 4800 = 2.9 s, 6000 = 2.1 s, 10400 = 0.9 s, 13500 = 0.4 s, 15000 = 0.2 s. Pads and drones
# sit at 3600..8000, leads and keys at 7000..13500, basses, plucks, stabs and organs at 13500..16320.
PRESETS = [
    ('outatime', [16549, 6620, 8274, 11584], [13239, 16549, 9929], [64, 9000, 28000, 11300], None, None, 0),
    ('1955 organ', [0, 2000, 0, 3000], [9000, 18000, 16000], [300, 9000, 30000, 13500],
     ('spring', [12000, 14000, 3000, 9000]), None, 0),
    ('88 mph', [16549, 32767, 20000, 26000], [16000, 20000, 12000], [64, 9000, 26000, 12300],
     ('delay', [7000, 14000, 6000, 9000]), None, 0),
    ('2015 glass', [32767, 9000, 4000, 20000], [6000, 12000, 20000], [64, 12000, 20000, 9000],
     ('delay', [9000, 16000, 8000, 12000]), None, 0),
    # 2026-11-15 top-up to 12
    ('flux bass', [15000, 0, 12000, 8000], [0, 17000, 0], [64, 7000, 24000, 13800], None, None, -1),
    ('clip lead', [20000, 3500, 26000, 8000], [10000, 20000, 5000], [64, 8000, 26000, 11800],
     ('delay', [7000, 14000, 6000, 9000]), None, 0, 1),
    ('fold bell', [28000, 0, 14000, 9000], [4000, 18000, 3000], [64, 9000, 0, 6000],
     ('spring', [12000, 14000, 3000, 9000]), None, 1, 3),
    ('hover pad', [4500, 14000, 8000, 2500], [24000, 12000, 22000], [7000, 12000, 28000, 3600],
     ('spring', [12000, 14000, 3000, 9000]), None, 0),
    ('gigawatt', [12000, 0, 26000, 3000], [8000, 4000, 0], [64, 5500, 6000, 14500], None, None, 0, 2),
    ('tine keys', [6000, 1500, 8000, 5000], [8000, 22000, 14000], [64, 9500, 12000, 11800],
     ('spring', [12000, 14000, 3000, 9000]), None, 0),
    ('drift wash', [30000, 26000, 8000, 14000], [30000, 14000, 30000], [8000, 12000, 28000, 3600],
     ('delay', [9000, 16000, 8000, 12000]), None, 0),
    ('scorch', [16000, 0, 6000, 28000], [0, 24000, 0], [64, 5000, 0, 14300], None, None, 0),
]


def meta(p):
    out = writer.meta(*p[:7])
    out['type'] = 'outatime'
    if len(p) > 7:
        out['eng_rec'] = {'e': 'outatime', 'p': [p[7]] + [0] * 15}
    return out


def main():
    if len(sys.argv) > 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1]) if len(sys.argv) == 2 else HERE / 'presets'
    out.mkdir(parents=True, exist_ok=True)
    for p in PRESETS:
        (out / (p[0] + '.aif')).write_bytes(writer.aifc(meta(p)))
    print(f'{len(PRESETS)} OUTATIME presets in {out}')


if __name__ == '__main__':
    main()
