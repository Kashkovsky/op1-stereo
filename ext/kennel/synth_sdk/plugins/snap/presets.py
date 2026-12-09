#!/usr/bin/env python3
"""SNAP: sound presets as OP-1 patch files.
    python3 synth_sdk/plugins/snap/presets.py [OUT_DIR]     -> OUT_DIR/*.aif (default: presets/ next to this script)

An OP-1 synth patch is an AIFC file (16-bit mono, 44.1 kHz, 'sowt') with an APPL chunk holding "op-1" + JSON and an
empty SSND chunk. Saved sounds find the engine by its saved type name, "snap" (kennel docs/preset-identity.md);
knobs[4] holds 0x5300 (OP1_ENGINE_MAGIC alone: a file plugin without a fixed number). Every value stays inside the
ranges the factory presets use (tools/op1r_presets.py in the root project): outside them the firmware imports the
file as a plain sample.

Knobs (snap.c): blue SPEED, green HUMAN, white FORMANT, red VOICES; page 2 words: 5 TARGET (AUTO / CHROM / KEYS),
6 RANGE (LOW / MID / HIGH); word 7 the hidden preset trim (Q13, 8192 = 1x). The ADSR shapes the key voices (each held
key sings your voice at its pitch). The trims come from a source-only level pass (snap_test.c's voice-like input
gliding 200 -> 300 Hz with vibrato, keys C4 E4 G4 at 3/4 envelope where the preset uses them, RMS over 0.5..2 s
against Hard Snap): nobody has listened yet, and the native envelope, LFO and FX review is open (CLAUDE.md).
Adapted from strum's presets.py.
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
}
SELECTOR = 0x5300
TARGETS = ['auto', 'chrom', 'keys']
RANGES = ['low', 'mid', 'high']


def step_word(i, n):
    """the middle of step i of a knob read as n steps (OP1_PRESS_PAGE_STEPS: (word * n) >> 15)"""
    return ((2 * i + 1) * 32768) // (2 * n)


def speed_word(ms):
    """SPEED: 0 is hard; else 1..400 ms on the log scale of snap.c sn_speed_us (2^(8.64 (w - 512) / 32255) ms)"""
    return 0 if ms <= 0 else min(32767, round(512 + math.log2(ms) * 32255 / 8.64))


def formant_word(st):
    """FORMANT: -4..+4 semitones, a dead band of +-600 words at the centre (snap.c sn_formant_cents)"""
    if st == 0:
        return 16384
    u = 600 + round(abs(st) * 100 * 15784 / 400)
    return 16384 + u if st > 0 else 16384 - u


def pct(p):
    return round(p * 32767 / 100)


# name, SPEED ms, HUMAN %, FORMANT st, VOICES word (0 lead, 16384 lead and keys, 32767 keys), TARGET, RANGE, trim,
# ADSR (the key voices), FX, octave
# Release words (2026-11-15): R246 reads the release word inverted (rate table 0x7F - (v >> 7), audio-graph.md): HIGH
# release = SHORT. To -60 dB: 4800 = 2.9 s, 6000 = 2.1 s, 10400 = 0.9 s, 13500 = 0.4 s, 15000 = 0.2 s. Pads and drones
# sit at 3600..8000, leads and keys at 7000..13500, basses, plucks, stabs and organs at 13500..16320.
PRESETS = [
    ("hard snap",    0,   0,  0,     0, 'auto',  'mid', 8192, (64, 9000, 32767, 13300),     None, 0),
    #   the robot step: notes jump, vibrato flattened
    ("natural",     40,  80,  0,     0, 'auto',  'mid', 8192, (64, 9000, 32767, 13300),     None, 0),
    #   gentle correction; long notes and singing that is already close stay yours
    ("choir of one", 5,  50,  0, 16384, 'auto',  'mid', 6900, (2500, 9000, 30000, 7000),
     ("spring", [6000, 13000, 2500, 7000]), 0),
    #   your voice plus one more of you per key: try chord mode
    ("keys only",    0,   0,  0, 32767, 'auto',  'mid', 11650, (300, 9000, 32767, 12300),   None, 0),
    #   only the keys sing, with your voice: a robot singer played from the keyboard
    ("duet",        12,  50,  0, 20000, 'auto',  'mid', 9450, (1500, 9000, 30000, 11300),
     ("delay", [6500, 9000, 2000, 4500]), 0),
    #   the lead a little under one key voice: hold a third or a sixth above
    ("slow glide", 200,  25,  0,     0, 'chrom', 'mid', 8192, (64, 9000, 32767, 13300),     None, 0),
    #   lazy pitch that drifts into each note
    ("big throat",   5,  40, -3,     0, 'auto',  'mid', 8500, (64, 9000, 32767, 13300),     None, 0),
    #   a larger throat, same notes
    ("small throat", 5,  40,  3,     0, 'auto',  'mid', 9500, (64, 9000, 32767, 13300),     None, 0),
    #   a smaller throat, same notes
    ("voice lead",   15,  20,  0,     0, 'keys',  'mid', 7820, (64, 9000, 32767, 13300),     None, 0),
    #   sing one note, then play: your lead voice takes the pitch of the newest key
    ("choir pad",    30,  60,  1, 26000, 'chrom', 'mid', 10090, (2800, 9000, 30000, 7000),
     ("spring", [6500, 13000, 2500, 7000]), 0),
    #   mostly key voices, a slow swell and a long tail: hold a chord and hum
    ("low singer",   8,   50, -2,     0, 'auto',  'low', 8480, (64, 9000, 32767, 13300),     None, 0),
    #   for deep voices: the LOW range follows pitch down to 70 Hz, a little bigger throat
    ("bright singer", 3,  30,  2,     0, 'auto',  'high', 9190, (64, 9000, 32767, 13300),
     ("delay", [6500, 9000, 2000, 4500]), 0),
    #   for high voices: the HIGH range answers fast, a smaller throat, a light echo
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


def meta(p):
    name, speed, human, formant, voices, target, rng, trim, adsr, fx, octave = p
    knobs = [speed_word(speed), pct(human), formant_word(formant), voices]
    words = [step_word(TARGETS.index(target), 3), step_word(RANGES.index(rng), 3), trim]
    check(name, "knobs", knobs + words, [(0, 32767)] * 7)
    check(name, "adsr", list(adsr), RANGE_ADSR)
    if fx:
        check(name, "fx " + fx[0], fx[1], RANGE_FX[fx[0]])
    return {
        "adsr": list(adsr) + [2048, 5568, 4000, 4000],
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
        "type": "snap",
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
