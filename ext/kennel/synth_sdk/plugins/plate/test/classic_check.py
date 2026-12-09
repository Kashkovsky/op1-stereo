#!/usr/bin/env python3
# Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""CLASSIC against PLATE before the new plate: builds classic_run.h's run (host C, through the FX entry) once with
this tree's plate.c in CLASSIC and once with kennel efbc3591's plate.c / plate_dsp.c / plate_dsp.h / plate_tables.h
(3.3 beta 4; taken from git), prints both hashes and exits 1 when they differ. Equal hashes: the same output sample for
sample for that run (synth and master, every knob, words 5..7 moving, a switch to the new plate and back). Prints SKIP
when the commit is not in this clone.

    python3 synth_sdk/plugins/plate/test/classic_check.py
"""
import subprocess
import sys
import tempfile
from pathlib import Path

P = Path(__file__).resolve().parent
DSP = P.parent
SDK = P.parents[2]
OLD = 'efbc3591'
FILES = ('plate.c', 'plate_dsp.c', 'plate_dsp.h', 'plate_tables.h')
DRIVER = '#include <stdio.h>\n#include "%s"\n' \
         'int main(void){printf("%%016llx\\n",(unsigned long long)classic_run());return 0;}\n'


def build_run(tmp, name, srcs, inc, defs):
    d = tmp / (name + '.c')
    d.write_text(DRIVER % (P / 'classic_run.h'))
    exe = tmp / (name + '.exe')
    subprocess.run(['cc', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                    '-DOP1_HOST', '-DFX_HOST_TEST', *defs, f'-I{inc}', f'-I{SDK}', str(d), *map(str, srcs), '-o', str(exe)],
                   check=True)
    return subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.strip()


def main():
    root = subprocess.run(['git', 'rev-parse', '--show-toplevel'], cwd=P, capture_output=True, text=True).stdout.strip()
    rel = DSP.relative_to(Path(root).resolve())
    with tempfile.TemporaryDirectory(prefix='plate-classic-') as tmp:
        tmp = Path(tmp)
        old = tmp / 'old'
        old.mkdir()
        for f in FILES:
            r = subprocess.run(['git', 'show', f'{OLD}:{rel}/{f}'], cwd=P, capture_output=True)
            if r.returncode:
                print(f'plate classic: SKIP ({OLD} not in this clone)')
                return 0
            (old / f).write_bytes(r.stdout)
        a = build_run(tmp, 'now', [DSP / n for n in ('plate.c', 'plate_dsp.c', 'newplate_dsp.c', 'newplate_kernc.c')], DSP, [])
        b = build_run(tmp, 'old', [old / 'plate.c', old / 'plate_dsp.c'], old, ['-DPLATE_OLD'])
    print(f'plate classic: CLASSIC {a}, {OLD} {b}', 'same' if a == b else 'DIFFER')
    return 0 if a == b else 1


if __name__ == '__main__':
    sys.exit(main())
