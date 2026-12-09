#!/usr/bin/env python3
"""VOX: sound presets as OP-1 patch files.
    python3 synth_sdk/plugins/vox/presets.py [OUT_DIR]     -> OUT_DIR/*.aif (default: presets/ next to this script)
    python3 synth_sdk/plugins/vox/presets.py --levels       the source-only level pass (needs harness/build/vox_test)

An OP-1 synth patch is an AIFC file (16-bit mono, 44.1 kHz, 'sowt') with an APPL chunk holding "op-1" + JSON and an
empty SSND chunk. Saved sounds find the engine by its saved type name, "vox" (kennel docs/preset-identity.md);
knobs[4] holds 0x5300 (OP1_ENGINE_MAGIC alone: a file plugin without a fixed number). Every value stays inside the
ranges the factory presets use (tools/op1r_presets.py in the root project): outside them the firmware imports the
file as a plain sample.

Knobs (vox.c): blue WAVE, green FORMANT (16384 = 0, +-12 semitones at the ends), white RESPONSE, red AIR; page 2
words: 5 BANDS (8 / 12 / 16 / 20 / 24, the middle of each step), 6 HOLD (OFF / HOLD); word 7 the hidden preset trim
(Q13, 8192 = 1x). The ideas are the design's (OP1-Emulator docs/vocoder-autotune-design-2026-11-04.md section 5);
"One Vowel" is its "Frozen Aah" with HOLD on. Talk Bass is a low saw for one key at a time: a patch can't save the
stock play mode, so mono is up to the player (the ADSR page).

Trims: a source-only level pass (--levels: harness/vox_test --level, VOX's own voices playing C-E-G into the host model
with a synthetic vowel / fricative modulator, no ADSR, FX or OP-1 input path) measured each preset at trim 1x; each
trim brings it to -18 dBFS rms within 0.5 dB. Not a native or a listening level.
Adapted from strum's presets.py.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import math
import struct
import subprocess
import sys
from pathlib import Path

RANGE_ADSR = [(64, 16320), (64, 16320), (0, 32767), (64, 16320)]
RANGE_FX = {
    "delay": [(3392, 11200), (4969, 32767), (0, 16384), (1332, 32767)],
    "spring": [(1344, 16448), (9920, 16448), (0, 16384), (2047, 26120)],
    "phone": [(8286, 20480), (3072, 3968), (1536, 7776), (7168, 17408)],
}
SELECTOR = 0x5300
BANDS = [8, 12, 16, 20, 24]
TARGET_DB = -18.0


def step_word(i, n):
    """the middle of step i of a page-2 word read as n steps (vox_dsp.h: (word * n) >> 15)"""
    return ((2 * i + 1) * 32768) // (2 * n)


def formant(st):
    return 16384 + round(st / 12 * 16383)


# name, (WAVE, FORMANT st, RESPONSE, AIR), bands, hold, trim, ADSR, FX, octave. WAVE: 0 saw, 8192 square,
# 16383 10 % pulse, 24576 3-saw stack, 32767 noise
# Release words (2026-11-15): R246 reads the release word inverted (rate table 0x7F - (v >> 7), audio-graph.md): HIGH
# release = SHORT. To -60 dB: 4800 = 2.9 s, 6000 = 2.1 s, 10400 = 0.9 s, 13500 = 0.4 s, 15000 = 0.2 s. Pads and drones
# sit at 3600..8000, leads and keys at 7000..13500, basses, plucks, stabs and organs at 13500..16320.
PRESETS = [
    ("robot choir",  (0,     0,   30000, 12000), 20, 0, 9792, (64, 3000, 30000, 13500),   ("delay", [6000, 9000, 2000, 4000]), 0),
    #   20 bands, a saw, fast and narrow: the classic robot; play it with chord mode
    ("night radio",  (12000, 0,    4000,  6000),  8, 0, 3380, (300, 5000, 26000, 12300),  ("phone", [12000, 3500, 4000, 11000]), 0),
    #   8 bands of a pulse, smooth: a voice from far away
    ("whisper",      (32767, 0,   16384, 28000), 20, 0, 11243, (600, 6000, 28000, 11300),  ("spring", [5000, 12000, 1500, 5000]), 0),
    #   a noise carrier and a lot of AIR: no pitch, only breath
    ("glass throat", (16000, 5,   22000, 20000), 20, 0, 13104, (64, 4000, 28000, 13300),   ("delay", [7000, 10000, 2500, 5000]), 0),
    #   FORMANT +5 on a narrow pulse: small and bright
    ("basement",     (0,     -7,   8000,  4000), 16, 0, 4959, (6000, 8000, 30000, 10300), None, -1),
    #   FORMANT -7, a slow attack: a big voice under the floor
    ("string speak", (24576, 0,    3000,  4000), 24, 0, 8638, (2000, 8000, 30000, 7000), ("spring", [6000, 13000, 2000, 7000]), 0),
    #   the 3-saw stack, smooth followers, a long release: strings that talk
    ("one vowel",    (22000, 0,   12000,  6000), 20, 1, 12215, (3000, 9000, 32000, 6300), ("delay", [9000, 14000, 4000, 9000]), 0),
    #   HOLD: sing "aah" once, then play chords on that vowel
    ("talk bass",    (0,     -3,  20000,  2000), 16, 0, 8499, (64, 5000, 28000, 14300),   None, -1),
    #   a low saw, FORMANT -3: one key at a time
    ("phone line",   (8192,  0,   30000,     0),  8, 0, 6410, (64, 4000, 30000, 13500),   ("phone", [14000, 3500, 3000, 12000]), 0),
    #   8 narrow bands, a square, no AIR
    ("breathy choir", (27500, 2,  9000, 14000), 24, 0, 17860, (1800, 8000, 30000, 8000), ("spring", [6000, 13000, 2000, 6000]), 0),
    #   a saw stack with a little noise in it, smooth followers, 24 bands: a choir that breathes
    ("toy voice",    (8192,  9,  32000,  2000), 12, 0, 9603, (64, 3500, 26000, 13500),   None, 1),
    #   12 fast bands, a square, FORMANT +9, an octave up: a talking toy
    ("talk lead",    (3000, -2,  24000,  3000), 24, 0, 9482, (64, 5000, 28000, 12800),   ("delay", [6500, 9000, 2000, 4500]), 0),
    #   saw to square, 24 bands, fast followers: a lead line that speaks, one key at a time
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


def check(name, what, values, ranges):
    for i, (v, (lo, hi)) in enumerate(zip(values, ranges)):
        if not lo <= v <= hi:
            raise ValueError(f"{name}: {what}[{i}] = {v} is outside {lo}..{hi}")


def words(p):
    name, (wave, st, resp, air), bands, hold, trim, adsr, fx, octave = p
    return [wave, formant(st), resp, air], step_word(BANDS.index(bands), 5), step_word(hold, 2), trim


def meta(p):
    name, _, _, _, _, adsr, fx, octave = p
    knobs, w5, w6, trim = words(p)
    check(name, "knobs", knobs + [w5, w6, trim], [(0, 32767)] * 7)
    check(name, "adsr", adsr, RANGE_ADSR)
    if fx:
        check(name, "fx " + fx[0], fx[1], RANGE_FX[fx[0]])
    return {
        "adsr": list(adsr) + [2048, 5568, 4000, 4000],
        "fx_active": fx is not None,
        "fx_params": (fx or ("delay", [8000] * 4))[1] + [0, 0, 0, 0],
        "fx_type": (fx or ("delay", None))[0],
        "knobs": knobs + [SELECTOR, w5, w6, trim],
        "lfo_active": False,
        "lfo_params": [16000, 0, 0, 16000, 0, 0, 0, 0],
        "lfo_type": "tremolo",
        "name": name,
        "octave": octave,
        "synth_version": 2,
        "type": "vox",
    }


def levels():
    exe = Path(__file__).resolve().parents[2] / 'harness/build/vox_test'
    if not exe.exists():
        sys.exit(f'{exe} missing: make -C synth_sdk/harness build/vox_test')
    for p in PRESETS:
        knobs, w5, w6, trim = words(p)
        db = float(subprocess.check_output([str(exe), '--level', *map(str, knobs), str(w5), str(w6), str(p[7])], text=True))
        want = round(8192 * 10 ** ((TARGET_DB - db) / 20))
        now = db + 20 * math.log10(trim / 8192)
        print(f'{p[0]:14} {db:6.1f} dBFS at 1x; trim {trim} -> {now:6.1f} dBFS; for {TARGET_DB}: {want}')


def main():
    if sys.argv[1:] == ['--levels']:
        return levels()
    if len(sys.argv) > 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1]) if len(sys.argv) == 2 else Path(__file__).resolve().parent / "presets"
    out.mkdir(parents=True, exist_ok=True)
    for p in PRESETS:
        (out / (p[0] + ".aif")).write_bytes(aifc(meta(p)))
    print(f"{len(PRESETS)} presets in {out}")


if __name__ == "__main__":
    main()
