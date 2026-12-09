#!/usr/bin/env python3
"""Windwood sound presets as OP-1 patch files: python3 synth_sdk/plugins/windwood/presets.py [OUT_DIR] -> OUT_DIR/*.aif
(default: presets/ next to this script; the generated files are kept there for the user to install)

An OP-1 synth patch is an AIFC file (16-bit mono, 44.1 kHz, 'sowt') with an APPL chunk holding "op-1" + JSON and an
empty SSND chunk (the firmware renders its own preview when it syncs). Saved sounds find windwood by its type name
("type": "windwood", docs/preset-identity.md); knobs[4] holds 0x5300 (OP1_ENGINE_MAGIC alone): a file plugin has no
fixed number. Windwood reads knobs[0..3] only (blue breath, green growl: centre none, down hum, up flutter-tongue;
white bore brightness; red air noise); knobs[5..7] stay 0 (no hidden trim). The stock envelope is the breath: its
attack is the note's crescendo and its level how hard the player blows, so the ADSR shapes the tone as well as the
level. The C4 key plays MIDI 48 at octave 0; the engine speaks in tune over MIDI 36..99, so octave stays 0..+2.
Every value stays inside the ranges the factory presets use (tools/op1r_presets.py).
The engine is nvmsocool's; these presets are Hundekraft's.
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
RANGE_LFO = {
    "tremolo": [(2289, 29816), (-32767, 32767), (-18663, 32767), (0, 32767)],
}
SELECTOR = 0x5300                 # OP1_ENGINE_MAGIC: no fixed number (see above)
POLY, LEGATO = 2048, 10240        # adsr[4]: play mode = value >> 12 (0 poly, 2 legato: a new note slurs the air column)
DELAY = ("delay", [8000, 14000, 8000, 12000])
ROOM = ("spring", [14000, 13000, 3000, 9000])

# name: knobs (breath, growl, bore, air), ADSR (attack, decay, sustain, release), FX, LFO, octave, play mode
# Release words (2026-11-15): R246 reads the release word inverted (rate table 0x7F - (v >> 7), audio-graph.md): HIGH
# release = SHORT. To -60 dB: 4800 = 2.9 s, 6000 = 2.1 s, 10400 = 0.9 s, 13500 = 0.4 s, 15000 = 0.2 s. Pads and drones
# sit at 3600..8000, leads and keys at 7000..13500, basses, plucks, stabs and organs at 13500..16320.
PRESETS = [
    ("concert", [26214, 16384, 16384, 8192], [7168, 9000, 27000, 12300], None, None, 1, POLY),
    ("slur lead", [28000, 16384, 24000, 6000], [5120, 9000, 32000, 12800], DELAY, None, 1, LEGATO),
    ("low reed", [28000, 16384, 13000, 6000], [5632, 9000, 30000, 12800], None, None, 0, POLY),
    ("hollow bass", [17000, 16384, 2500, 2500], [3072, 7680, 26000, 13800], None, None, 0, POLY),
    ("breath flute", [9000, 16384, 22000, 26000], [7680, 9000, 32000, 10300], DELAY, None, 1, POLY),
    ("staccato", [27000, 16384, 18000, 7000], [512, 8704, 20000, 13800], ROOM, None, 1, POLY),
    ("reed pad", [15000, 16384, 9000, 5000], [9984, 12000, 30000, 6800], ROOM, ("tremolo", [2600, 2000, 0, 1500]), 0, POLY),
    ("growl horn", [27500, 7000, 24000, 9000], [4608, 9000, 30000, 12800], None, None, 0, POLY),
    ("flutter", [24000, 26000, 18000, 9000], [6144, 9000, 27000, 12300], None, None, 1, POLY),
    ("multiphonic", [26214, 0, 16384, 8192], [7680, 10000, 30000, 10300], ROOM, None, 0, POLY),
    ("wind tube", [14000, 16384, 32767, 32767], [10240, 12000, 30000, 6300], DELAY, None, 1, POLY),
    ("tin whistle", [21000, 18200, 28000, 12000], [4608, 9000, 30000, 13300], ROOM, None, 2, POLY),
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


def meta(name, knobs, adsr, fx, lfo, octave, mode):
    check(name, "knobs", knobs, [(0, 32767)] * 4)
    check(name, "adsr", adsr, RANGE_ADSR)
    if fx:
        check(name, "fx " + fx[0], fx[1], RANGE_FX[fx[0]])
    if lfo:
        check(name, "lfo " + lfo[0], lfo[1], RANGE_LFO[lfo[0]])
    if not 0 <= octave <= 2:
        raise ValueError(f"{name}: octave {octave} outside 0..2 (the engine speaks MIDI 36..99)")
    return {
        "adsr": list(adsr) + [mode, 5568, 4000, 4000],
        "fx_active": fx is not None,
        "fx_params": (fx or ("delay", [8000] * 4))[1] + [0, 0, 0, 0],
        "fx_type": (fx or ("delay", None))[0],
        "knobs": list(knobs) + [SELECTOR, 0, 0, 0],
        "lfo_active": lfo is not None,
        "lfo_params": (lfo or ("tremolo", [16000, 0, 0, 16000]))[1] + [0, 0, 0, 0],
        "lfo_type": (lfo or ("tremolo", None))[0],
        "name": name,
        "octave": octave,
        "synth_version": 2,
        "type": "windwood",
    }


def main():
    if len(sys.argv) > 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1]) if len(sys.argv) == 2 else Path(__file__).resolve().parent / "presets"
    out.mkdir(parents=True, exist_ok=True)
    for p in PRESETS:
        (out / (p[0] + ".aif")).write_bytes(aifc(meta(*p)))
    print(f"{len(PRESETS)} presets in {out}")


if __name__ == "__main__":
    main()
