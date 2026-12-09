#!/usr/bin/env python3
# Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""PINBOARD's Blackfin kernels (pinboard_kern.S) against its own C passes on bcore: builds kern_guest.c with
pinboard.c twice (with pinboard_kern.S, and with PINBOARD_C_LOOP and the symbols renamed ref_*), runs it, exit 1 on
any difference. Covers knob, T2, tilt words and boards (pattern or custom), pitch words over the whole 32-bit range and render orders.
Prints SKIP without the toolchain or bcore. --c builds both sides from the C (a check of the check); PB_KEEP=path
keeps the guest ELF.

    python3 synth_sdk/plugins/pinboard/kern_check.py [--c]
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

P = Path(__file__).resolve().parent
SDK = P.parents[1]
sys.path.insert(0, str(SDK / 'harness'))
import tier2 as T                                     # noqa: E402

REF = ['-DPINBOARD_C_LOOP'] + [f'-D{n}=ref_{n}' for n in ('ENGINE_pinboard', 'pb_live')]


def main():
    found = T.setup_env()
    if 'toolchain' not in found or 'emu' not in found:
        print('pinboard kern: SKIP (toolchain or bcore missing)')
        return 0
    both_c = '--c' in sys.argv
    t = T.tools(found['toolchain'])
    env = dict(T.os.environ, PATH=t['path'])
    with tempfile.TemporaryDirectory(prefix='pinboard-kern-') as tmp:
        tmp = Path(tmp)
        objs = []
        for src, name, extra in (('kern_guest.c', 'guest', []),
                                 ('pinboard.c', 'pinboard', ['-DPINBOARD_C_LOOP'] if both_c else []),
                                 ('pinboard_kern.S', 'kern', []), ('pinboard.c', 'ref', REF)):
            o = tmp / (name + '.o')
            T.sh([t['gcc'], '-O2', '-mcpu=bf524', '-ffreestanding', '-fno-builtin', '-nostdlib', '-fno-common', '-Wall',
                  *extra, f'-I{SDK}', '-c', str(P / src), '-o', str(o)], env=env)
            objs.append(str(o))
        o = tmp / 'crt.o'
        T.sh([t['as'], '-mcpu=bf524', str(T.HERE / 'tier2/crt.S'), '-o', str(o)])
        libgcc = T.sh([t['gcc'], '-mcpu=bf524', '-print-libgcc-file-name'], env=env).strip()
        elf = tmp / 'kern.elf'
        T.sh([t['ld'], '--no-warn-rwx-segments', '--defsym=T2_STAGE=0x02000000', '-T', str(T.HERE / 'tier2/guest.ld'),
              str(o), *objs, libgcc, '-o', str(elf)])
        if T.os.environ.get('PB_KEEP'):                # keep the guest (debugging a fault: objdump it)
            shutil.copy(elf, T.os.environ['PB_KEEP'])
        r = subprocess.run([found['emu'], '--fastmem', str(elf)], capture_output=True, text=True, timeout=3000)
    out = r.stdout.strip()
    print('pinboard kern:', out or r.stderr[-300:])
    return 0 if out.startswith('KERN ok') else 1


if __name__ == '__main__':
    sys.exit(main())
