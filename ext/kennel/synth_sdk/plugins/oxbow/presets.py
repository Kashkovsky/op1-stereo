#!/usr/bin/env python3
"""Sixteen normal OP-1 Oxbow presets. The synth has no internal program bank.
Knobs (2026-10-28, the macros): TONE, SHAPE, CONTOUR, WARMTH, 0x5300, RESONANCE, FILTER, DRIVE. Re-authored from the
raw-control presets of the same names (cutoff -> TONE with the sustained brightness kept, wave -> SHAPE zone, envelope
amount -> CONTOUR, detune -> WARMTH, resonance -> page-2 RESONANCE; FILTER and DRIVE words unchanged); T2, FX and LFO
as before.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later + OP-1 firmware permission.
"""
import json,math,struct,sys
from pathlib import Path
HERE=Path(__file__).resolve().parent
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


# Release words (2026-11-15): R246 reads the release word inverted (rate table 0x7F - (v >> 7), audio-graph.md): HIGH
# release = SHORT. To -60 dB: 4800 = 2.9 s, 6000 = 2.1 s, 10400 = 0.9 s, 13500 = 0.4 s, 15000 = 0.2 s. Pads and drones
# sit at 3600..8000, leads and keys at 7000..13500, basses, plucks, stabs and organs at 13500..16320.
PATCHES = [{'adsr': [350, 7000, 23000, 12300, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [8878, 13653, 27694, 17867, 21248, 0, 2304, 1600], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'poly brass', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [64, 7000, 25000, 11800, 2048, 5568, 4000, 4000], 'fx_active': True, 'fx_params': [8000, 14000, 8000, 12000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [20088, 24121, 17515, 16161, 21248, 0, 2304, 2600], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'sync lead', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [4800, 10500, 28000, 5300, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [12498, 546, 13847, 20864, 21248, 0, 256, 0], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'pwm string', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [64, 8500, 16000, 8500, 2048, 5568, 4000, 4000], 'fx_active': True, 'fx_params': [14000, 13000, 3000, 9000, 0, 0, 0, 0], 'fx_type': 'spring', 'knobs': [27303, 31700, 23984, 16161, 21248, 0, 256, 600], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'bell xmod', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [64, 6500, 32767, 13700, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [3399, 13653, 29374, 16161, 21248, 1553, 2304, 3500], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'fat bass', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [6500, 11000, 26000, 4300, 2048, 5568, 4000, 4000], 'fx_active': True, 'fx_params': [14000, 13000, 3000, 9000, 0, 0, 0, 0], 'fx_type': 'spring', 'knobs': [6000, 6007, 24000, 22211, 21248, 0, 2304, 0], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'sweep pad', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [64, 8000, 16000, 13900, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [12841, 546, 32767, 16161, 21248, 14961, 1280, 8000], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'bp quack', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [180, 6500, 22000, 13500, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [14439, 6007, 30963, 19423, 21248, 0, 256, 1200], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'brass stab', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [5500, 11000, 26000, 5300, 2048, 5568, 4000, 4000], 'fx_active': True, 'fx_params': [14000, 13000, 3000, 9000, 0, 0, 0, 0], 'fx_type': 'spring', 'knobs': [10300, 546, 0, 24686, 21248, 1426, 1792, 0], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'hollow pad', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [64, 6500, 28000, 11800, 2048, 5568, 4000, 4000], 'fx_active': True, 'fx_params': [8000, 14000, 8000, 12000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [21748, 546, 22328, 14253, 21248, 0, 256, 1000], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'square ld', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [260, 7500, 32767, 11300, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [9821, 13653, 25905, 16161, 21248, 0, 256, 0], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'soft keys', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [64, 7000, 12000, 14500, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [15630, 546, 32767, 9331, 21248, 4275, 256, 2200], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'clav pluck', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [64, 7500, 30000, 13500, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [8000, 6007, 0, 16161, 21248, 12110, 2304, 2800], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'wobble bs', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [100, 8000, 26000, 11300, 2048, 5568, 4000, 4000], 'fx_active': True, 'fx_params': [8000, 14000, 8000, 12000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [19408, 19115, 22328, 16161, 21248, 0, 256, 600], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'fifths ld', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [5000, 11000, 27000, 5300, 2048, 5568, 4000, 4000], 'fx_active': True, 'fx_params': [14000, 13000, 3000, 9000, 0, 0, 0, 0], 'fx_type': 'spring', 'knobs': [6238, 6007, 23984, 20864, 21248, 0, 256, 0], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'vintage pd', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}, {'adsr': [180, 8000, 22000, 11800, 2048, 5568, 4000, 4000], 'fx_active': False, 'fx_params': [8000, 8000, 8000, 8000, 0, 0, 0, 0], 'fx_type': 'delay', 'knobs': [9758, 30037, 30963, 16161, 21248, 0, 2304, 4500], 'lfo_active': False, 'lfo_params': [16000, 0, 0, 16000, 0, 0, 0, 0], 'lfo_type': 'tremolo', 'name': 'xmod growl', 'octave': 0, 'synth_version': 2, 'type': 'oxbow'}]

def main():
    out=Path(sys.argv[1]) if len(sys.argv)>1 else HERE/'presets'
    out.mkdir(parents=True,exist_ok=True)
    for meta in PATCHES:(out/(meta['name']+'.aif')).write_bytes(aifc(meta))
    print(f'{len(PATCHES)} normal Oxbow presets in {out}; no internal programs')
if __name__=='__main__':main()
