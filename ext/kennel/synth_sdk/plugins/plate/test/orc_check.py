#!/usr/bin/env python3
# Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""The new plate against the original's own output: orc_run.c runs newplate_dsp.c (with newplate_kernc.c) on the
stimulus and word changes the original plate was measured with on bcore, and every case's output SHA-256 must equal
the original's (REF below, its output on the same input). The stimulus: 64 stereo frames a block at 44.1 kHz, the
first half of the blocks a log sine sweep 40 Hz-16 kHz at -6 dBFS (right 90 degrees ahead), a fifth white noise, the
rest silence. Words are the original's: 0 size, 1 decay, 2 tone, 3 mix, 4 pre-delay, 5 modulation. Each case also
runs with the rings full of noise at the start (the plate clears no ring: same output). Host only, about 10 s.

    python3 synth_sdk/plugins/plate/test/orc_check.py
"""
import hashlib
import math
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

P = Path(__file__).resolve().parent
DSP = P.parent
DEFAULTS = (19660, 16543, 19660, 11468, 3277, 9830, 0, 0)

# the original plate's output SHA-256 per case (mono: each block's 64 left samples; stereo: left then right)
REF = {
    'default': 'c2931ba6c18939d5f7ae3ff274dd84e2e0a73741fb4450a7192fa6e1db27a75e',
    'max': '59d64e04dc30039c112d6bd0077446c049d1d450b3d8bfb347c8c069957419d6',
    'min': '75160c31aff4f8f53092500c91159c9016bd66be314c7d772a81b7cc6242e4cd',
    'sweep': '206513c618fe48f895473417b43c4c29461fcb4a095c16eaa1256ece33443243',
    'stereo': '6de4f43d0cc10bee0d601b5a733b7ffdd6ad8f507e249a0b57c38f667d78a47f',
    'stereo-max': '9162418129a7ad694a70843b9bbe0eb802248f6f21b8a63d0e58202b9d920733',
    'predelay-max': 'b5abafba7e5dc4dda41856b6483181e8c15d4fe8506a51d308a681a2e2ef3af5',
    'predelay-min': '4c06f301bbc2545d88dc899825e8124ed6c74991d32ea9c69728d200f32f19e1',
    'mod-max': '72b517f39320c8645649630a40779fb7fa08cd3551d05cab16d5025c948cdb6f',
    'mod-min-stereo': 'b488abf202de7bce3e8b90c80fdc71069f7a720a8a766d05ba8bc8f76b3cb2e6',
    'sweep-2000': '5f0e0f65995b41b14891e6a93d89cf4fe78b725de24557505e59abd42db9ca32',   # the plate falls asleep
}


def stimulus(blocks):
    n = blocks * 64
    sweep, noise = (blocks * 50 // 100) * 64, (blocks * 20 // 100) * 64
    out = bytearray(4 * n)
    ph, rng = 0.0, 12345
    f0, f1 = 40.0, 16000.0
    for i in range(n):
        if i < sweep:
            f = f0 * (f1 / f0) ** (i / sweep)
            ph += 2 * math.pi * f / 44100
            lv, rv = int(round(16384 * math.sin(ph))), int(round(16384 * math.cos(ph)))
        elif i < sweep + noise:
            rng = (rng * 1103515245 + 12345) & 0x7FFFFFFF
            lv = (rng >> 15) % 32768 - 16384
            rng = (rng * 1103515245 + 12345) & 0x7FFFFFFF
            rv = (rng >> 15) % 32768 - 16384
        else:
            lv = rv = 0
        struct.pack_into('<hh', out, 4 * i, lv, rv)
    return bytes(out)


def tri(b, period, phase=0.0):
    x = ((b / period) + phase) % 1.0
    return int(round(1000 * (2 * x if x < 0.5 else 2 - 2 * x)))


def permille(v):
    return (32767 * v + 500) // 1000


def cases():
    """name -> (blocks, stereo, [(block, word, value)])"""
    def sweep(blocks, words):
        # words without a knob (4..7) stay at their defaults when swept
        return [(b, k, permille(tri(b, 97 + 31 * k, k / 8)) if k < 4 else DEFAULTS[k])
                for b in range(0, blocks, 4) for k in range(words)]
    knobs = lambda v: [(0, k, v if k < 4 else DEFAULTS[k]) for k in range(8)]  # noqa: E731
    s4 = sweep(600, 4)
    return {
        'default': (600, 0, []), 'max': (600, 0, knobs(32767)), 'min': (600, 0, knobs(0)),
        'sweep': (600, 0, sweep(600, 8)), 'stereo': (600, 1, []), 'stereo-max': (600, 1, knobs(32767)),
        'predelay-max': (600, 0, s4 + [(0, 4, 32767)]), 'predelay-min': (600, 0, s4 + [(0, 4, 0)]),
        'mod-max': (600, 0, s4 + [(0, 5, 32767)]), 'mod-min-stereo': (600, 1, s4 + [(0, 5, 0)]),
        'sweep-2000': (2000, 0, sweep(2000, 8)),
    }


def main():
    bad = 0
    with tempfile.TemporaryDirectory(prefix='plate-orc-') as tmp:
        tmp = Path(tmp)
        exe = tmp / 'orc'
        subprocess.run(['cc', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-Wall',
                        str(P / 'orc_run.c'), str(DSP / 'newplate_dsp.c'), str(DSP / 'newplate_kernc.c'), '-o', str(exe)],
                       check=True)
        stims = {}
        for name, (blocks, stereo, ev) in cases().items():
            if blocks not in stims:
                stims[blocks] = tmp / f'stim{blocks}.bin'
                stims[blocks].write_bytes(stimulus(blocks))
            evf = tmp / 'ev.bin'
            evf.write_bytes(b''.join(struct.pack('<iii', *e) for e in sorted(ev, key=lambda e: e[0])))
            got = []
            for extra in ([], ['garbage']):
                out = tmp / 'out.raw'
                subprocess.run([str(exe), str(stims[blocks]), str(evf), str(blocks), str(stereo), str(out), *extra],
                               check=True)
                got.append(hashlib.sha256(out.read_bytes()).hexdigest())
            ok = got[0] == REF[name] and got[1] == got[0]
            bad += not ok
            print(f'plate orc: {name:15s} {got[0][:12]} {"same" if ok else "DIFFER (ref " + REF[name][:12] + ", noise " + got[1][:12] + ")"}')
    print('plate orc:', 'PASS' if not bad else f'{bad} case(s) differ')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
