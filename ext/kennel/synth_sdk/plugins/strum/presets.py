#!/usr/bin/env python3
"""Strum: sound presets as OP-1 patch files.
    python3 synth_sdk/plugins/strum/presets.py [OUT_DIR]     -> OUT_DIR/*.aif (default: presets/ next to this script)

An OP-1 synth patch is an AIFC file (16-bit mono, 44.1 kHz, 'sowt') with an APPL chunk holding "op-1" + JSON and an
empty SSND chunk. Saved sounds find the engine by its saved type name, "strum" (kennel docs/preset-identity.md);
knobs[4] holds 0x5300 (OP1_ENGINE_MAGIC alone: a file plugin without a fixed number). Every value stays inside the
ranges the factory presets use (tools/op1r_presets.py in the root project): outside them the firmware imports the
file as a plain sample.

Knobs (strum.c): blue Key, green Harmony, white Pattern, orange Neck; page 2 words: 5 Swing, 6 Human, 7 Spread. Most
presets sit an octave down (octave -1) with Neck on auto, so the keyboard's lower half plays open chords; higher keys
give barre chords and top-string triads.
Adapted from the Hollow Saint presets.py (itself from Hundekraft's MBIRA presets.py).
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import math
import struct
import sys
from pathlib import Path

RANGE_ADSR = [(64, 16320), (64, 16320), (0, 32767), (64, 16320)]
RANGE_FX = {
    "delay": [(3392, 11200), (4969, 32767), (0, 16384), (1332, 32767)],
    "spring": [(1344, 16448), (9920, 16448), (0, 16384), (2047, 26120)],
    "cwo": [(0, 22527), (0, 29055), (0, 32767), (0, 32767)],
}
SELECTOR = 0x5300
KEYS = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']
HARMONIES = ['major', 'major 7', 'minor', 'minor 7', 'dorian', 'mixolydian', 'harmonic minor', 'sus', 'power', 'blues']
PATTERNS = ['once', 'rake', 'quarters', 'eighths', 'folk', 'pop', 'ballad', 'muted 8ths', 'muted folk', 'skank',
            'funk 16ths', 'rasgueado', 'waltz', 'boom chick', 'bass strum', 'carter', 'bossa nova', 'travis', 'travis 2',
            'pima', 'pimami', '6/8 roll', 'arpeggio', 'sweep 8ths', 'slow pick', 'indie 16th', 'crosspick', 'harp']
# (strum_patterns.h's strum_pattern_names, in its order; strum_test checks the two lists agree)
NECKS = ['auto', 'open', 'III', 'V', 'VII', 'IX', 'XII']


def step_word(i, n):
    """the middle of step i of a knob read as n steps (strum.c knob_steps: (word * n) >> 15)"""
    return ((2 * i + 1) * 32768) // (2 * n)


def pct(p):
    return round(p * 32767 / 100)


# name, key, harmony, pattern, neck, Swing %, Human %, Spread %, ADSR, FX, octave
PRESETS = [
    ("campfire",      'C', 'major',      'eighths',    'auto', 0, 35, 15, ("spring", [5000, 12000, 1200, 5000]), -1),
    ("folk song",     'G', 'major',      'folk',       'auto', 0, 30, 10, None, -1),
    ("picker",        'C', 'major',      'travis',     'auto', 0, 20, 0,  ("delay", [7000, 9000, 2500, 5000]), -1),
    ("lullaby",       'D', 'major',      'arpeggio',   'auto', 0, 15, 0,  ("spring", [6000, 13000, 2000, 7000]), -1),
    ("parlour waltz", 'F', 'major',      'waltz',      'auto', 0, 25, 20, None, -1),
    ("slow ballad",   'A', 'minor',      'ballad',     'auto', 0, 30, 35, ("spring", [7000, 12000, 2500, 8000]), -1),
    ("palm mute",     'E', 'mixolydian', 'muted 8ths', 'auto', 0, 15, 5,  None, -1),
    ("bright strum",  'C', 'major',      'eighths',    'auto', 0, 25, 0,  ("delay", [6500, 11000, 2000, 4500]), 0),
    ("let ring",      'C', 'major',      'once',       'auto', 0, 10, 55, ("delay", [9000, 14000, 4000, 9000]), -1),
    ("flamenco",      'E', 'harmonic minor', 'rasgueado', 'auto', 0, 25, 40, None, -1),
    ("bossa",         'D', 'major 7',    'bossa nova', 'auto', 0, 20, 5,  None, -1),
    ("celtic roll",   'D', 'dorian',     '6/8 roll',   'auto', 0, 25, 10, ("delay", [7000, 11000, 2500, 5000]), -1),
]
ADSR = [64, 9000, 32767, 3000]      # full sustain while held; the engine damps the strings itself on release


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


def check(name, what, values, ranges):
    for i, (v, (lo, hi)) in enumerate(zip(values, ranges)):
        if not lo <= v <= hi:
            raise ValueError(f"{name}: {what}[{i}] = {v} is outside {lo}..{hi}")


def meta(p):
    name, key, harmony, pattern, neck, swing, human, spread, fx, octave = p
    knobs = [step_word(KEYS.index(key), 12), step_word(HARMONIES.index(harmony), len(HARMONIES)),
             step_word(PATTERNS.index(pattern), len(PATTERNS)), step_word(NECKS.index(neck), len(NECKS))]
    words = [pct(swing), pct(human), pct(spread)]
    check(name, "knobs", knobs + words, [(0, 32767)] * 7)
    check(name, "adsr", ADSR, RANGE_ADSR)
    if fx:
        check(name, "fx " + fx[0], fx[1], RANGE_FX[fx[0]])
    return {
        "adsr": ADSR + [2048, 5568, 4000, 4000],
        "fx_active": fx is not None,
        "fx_params": (fx or ("delay", [8000] * 4))[1] + [0, 0, 0, 0],
        "fx_type": (fx or ("delay", None))[0],
        "knobs": knobs + [SELECTOR] + words,
        "lfo_active": False,
        "lfo_params": [16000, 0, 0, 16000, 0, 0, 0, 0],
        "lfo_type": "tremolo",
        "name": name,
        "octave": octave,
        "synth_version": 2,
        "type": "strum",
    }


def main():
    if len(sys.argv) > 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1]) if len(sys.argv) == 2 else Path(__file__).resolve().parent / "presets"
    out.mkdir(parents=True, exist_ok=True)
    for p in PRESETS:
        (out / (p[0] + ".aif")).write_bytes(aifc(meta(p)))
    print(f"{len(PRESETS)} presets in {out}")


if __name__ == "__main__":
    main()
