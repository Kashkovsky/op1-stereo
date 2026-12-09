#!/usr/bin/env python3
"""PINBOARD sound presets as OP-1 patch files: python3 synth_sdk/plugins/pinboard/presets.py [OUT_DIR]
-> OUT_DIR/*.aif (default: presets/ next to this script). The classic sounds of the VCS3 family: drones,
ring-modulated bells, filter whistles, noise wind, sirens, percussive trapezoid hits, looping trapezoids. The reverb is
the OP-1's stock SPRING on the synth FX slot. Uses MBIRA's writer for the common OP-1 patch format and range checks;
the type name is "pinboard". The "adsr" words are PINBOARD's trapezoid (T2: ATTACK, ON, DECAY, OFF).
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
from pathlib import Path
import importlib.util
import math
import re
import sys

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('kennel_patch_writer', HERE.parent / 'mbira/presets.py')
writer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(writer)

# the 64 patterns by name (pinboard_pins.h PB_PATTERN_NAME, in PATCH's order) and osc 2's intervals (pinboard.h
# PB_TUNE_Q12)
_names = (HERE / 'pinboard_pins.h').read_text().split('PB_PATTERN_NAME[PB_PATTERNS] = {')[1].split('};')[0]
PATTERN = {n.lower(): i for i, n in enumerate(re.findall(r'"([^"]*)"', _names))}
assert len(PATTERN) == 64
TUNE = {n: i for i, n in enumerate(['unison', 'detune', 'fifth', 'octave', '-octave', 'fourth', 'twelfth', '2 oct'])}


def patch(name):
    """PATCH's word for a pattern: step i of 65 (the 64 patterns, then CUSTOM; op1_engine_knob_steps), (2i + 1) * 32767
    // 130, read back as word * 65 >> 15 (pinboard.h pb_step_word)"""
    return (2 * PATTERN[name] + 1) * 32767 // 130


def tune(name):
    return (2 * TUNE[name] + 1) * 2048


def cutoff(hz):
    """FREQUENCY for a resonance of hz at C4 (pinboard.c: 28 Hz * 2^((2048 + k * 38000 / 32768) / 4096))"""
    return max(0, min(32767, round((4096 * math.log2(hz / 28.0) - 2048) * 32768 / 38000)))


def response(k):
    """RESPONSE for the ladder's K (0 .. 6.25; it squeals from 5.0)"""
    return max(0, min(32767, round(k / 6.25 * 32767)))


def w7(ring, rate_hz):
    """word 7: RING (0..127) in bits 0..6, OSC 3 RATE in bits 8..14 (0.025 Hz * 2^(14.3 v / 127))"""
    v = max(0, min(127, round(math.log2(rate_hz / 0.025) * 127 / 14.3)))
    return ring | v << 8


def t2(attack_ms, on_s, decay_ms, off_ms=None):
    """the trapezoid's four words (pinboard.c pb_trap_update); off_ms None = MANUAL (no repeat)"""
    a = max(0.0, min(1.0, math.log2(attack_ms / 2) / 9.965))
    o = max(0.0, min(1.0, math.sqrt(on_s / 4)))
    d = max(0.0, min(1.0, math.log2(decay_ms / 3) / 12.29))
    f = 1.0 if off_ms is None else max(0.0, min(0.94, math.log2(off_ms * 2) / 13.29))
    word = lambda x: round(64 + x * (16320 - 64))
    return [word(a), word(o), round(d * 32767), word(f)]


SPRING = lambda mix, decay=14000: ('spring', [12000, decay, 3000, mix])

# name: knobs (SHAPE, FREQUENCY, RESPONSE, PATCH), Shift words (OSC 2 TUNE, NOISE, word 7), T2, FX, LFO, octave
PRESETS = [
    ('dark drone', [9000, cutoff(700), response(4.2), patch('drift')], [tune('detune'), 4000, w7(0, 0.15)],
     t2(1800, 0, 7000), SPRING(12000, 16000), None, -1),
    ('ring bells', [12000, cutoff(9000), response(1.0), patch('bell')], [tune('twelfth'), 0, w7(110, 0.5)],
     t2(2, 0, 3200), SPRING(10000), None, 1),
    ('whistler', [0, cutoff(260), response(5.5), patch('whistle')], [tune('unison'), 0, w7(0, 5.5)],
     t2(25, 0.05, 900), SPRING(9000), None, 0),
    ('wind', [0, cutoff(1200), response(3.8), patch('wind')], [tune('unison'), 32767, w7(0, 0.12)],
     t2(900, 0.5, 5000), SPRING(12000, 16000), None, 0),
    ('siren', [6000, cutoff(3000), response(2.5), patch('siren')], [tune('fifth'), 0, w7(0, 0.35)],
     t2(60, 0, 1500), SPRING(9000), None, 0),
    ('zap', [26000, cutoff(2500), response(4.5), patch('zap')], [tune('octave'), 0, w7(0, 1.0)],
     t2(2, 0, 180, 4500), SPRING(6000), None, 0),
    ('trapezoid drum', [2000, cutoff(400), response(3.0), patch('zap')], [tune('-octave'), 3000, w7(0, 1.0)],
     t2(2, 0, 260, 4500), SPRING(5000), None, -1),
    ('growl bass', [20000, cutoff(500), response(3.5), patch('growl')], [tune('-octave'), 0, w7(0, 1.0)],
     t2(4, 0.08, 700), None, None, -1),
    ('looping pulse', [22000, cutoff(900), response(4.0), patch('sweep')], [tune('octave'), 0, w7(0, 1.0)],
     t2(5, 0.03, 110, 120), SPRING(8000), None, 0),
    ('ring tremor', [16000, cutoff(5000), response(2.0), patch('ring sweep')], [tune('fourth'), 0, w7(60, 2.2)],
     t2(300, 0, 2500), SPRING(11000), None, 0),
    ('space wah', [24000, cutoff(800), response(4.6), patch('wah')], [tune('detune'), 2500, w7(0, 0.45)],
     t2(40, 0.2, 1600), SPRING(11000), None, 0),
    ('random bleeps', [8000, cutoff(1500), response(4.8), patch('random')], [tune('twelfth'), 0, w7(30, 1.0)],
     t2(2, 0.02, 90, 160), SPRING(10000), None, 1),
    ('chaos', [18000, cutoff(1800), response(4.4), patch('chaos')], [tune('twelfth'), 6000, w7(40, 6.0)],
     t2(10, 0.3, 1800), SPRING(12000), None, 0),
]


def meta(p):
    out = writer.meta(*p)
    out['type'] = 'pinboard'
    return out


def main():
    if len(sys.argv) > 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1]) if len(sys.argv) == 2 else HERE / 'presets'
    out.mkdir(parents=True, exist_ok=True)
    for p in PRESETS:
        (out / (p[0] + '.aif')).write_bytes(writer.aifc(meta(p)))
    print(f'{len(PRESETS)} PINBOARD presets in {out}')


if __name__ == '__main__':
    main()
