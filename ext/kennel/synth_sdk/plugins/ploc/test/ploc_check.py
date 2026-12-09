#!/usr/bin/env python3
"""PLOC's host tests (Nicolas Franck Pauly's tests/*.c, run as in his tools/check.sh: sanitizers, warnings as errors).

    python3 synth_sdk/plugins/ploc/test/ploc_check.py [BUILD_DIR]

Only the include paths of the test files changed (they sit inside the plugin folder here). A pass means his DSP, models,
adapter, controller and both screens behave on the host exactly as his own checks expect; it says nothing about the
Blackfin build (the packed ploc.knl is his release plus `cost`; plocctrl.knl differs by the 2026-11-21 page-flag gate, see PROVENANCE.md).
test_plocctrl_latch.c is ours: other engines' page 2 flags beside PLOCCTRL (blue latch, slot / boot-done / mode events, PLOC left).
GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SDK = HERE.parents[2]
TESTS = ['dsp', 'ploc3', 'ploc4', 'ploc_surface', 'ploc_adapter', 'plocctrl', 'plocctrl_latch', 'ploc_screen', 'ploc_legacy_screen']


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else 'build/ploc-check').resolve()
    out.mkdir(parents=True, exist_ok=True)
    for t in TESTS:
        exe = out / ('test-' + t)
        cmd = ['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unknown-pragmas', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all', f'-I{SDK}', str(HERE / f'test_{t}.c'), '-lm', '-o', str(exe)]
        subprocess.run(cmd, check=True)
        subprocess.run([str(exe)], check=True)
        print('ploc', t, 'ok')


if __name__ == '__main__':
    main()
