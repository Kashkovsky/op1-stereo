#!/usr/bin/env python3
# Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""The new plate's Blackfin kernels (newplate_kern.S) against their C (newplate_kernc.c) on bcore, and the whole DSP
built for the Blackfin against the host build: kern_guest.c on bcore compares each kernel with its C on random and
extreme inputs, then hashes a 3,000-block run of np_process; the host build of kern_guest.c (C kernels) must print
the same hash. Exit 1 on any difference; SKIP without the toolchain or bcore.

    python3 synth_sdk/plugins/plate/test/kern_check.py
"""
import subprocess
import sys
import tempfile
from pathlib import Path

P = Path(__file__).resolve().parent
DSP = P.parent
SDK = P.parents[2]
sys.path.insert(0, str(SDK / 'harness'))
import tier2 as T                                     # noqa: E402


def main():
    found = T.setup_env()
    if 'toolchain' not in found or 'emu' not in found:
        print('plate kern: SKIP (toolchain or bcore missing)')
        return 0
    t = T.tools(found['toolchain'])
    env = dict(T.os.environ, PATH=t['path'])
    with tempfile.TemporaryDirectory(prefix='plate-kern-') as tmp:
        tmp = Path(tmp)
        host = tmp / 'host'
        subprocess.run(['cc', '-O1', '-Wall', str(P / 'kern_guest.c'), str(DSP / 'newplate_dsp.c'),
                        str(DSP / 'newplate_kernc.c'), '-o', str(host)], check=True)
        want = subprocess.run([str(host)], check=True, capture_output=True, text=True).stdout.strip().split('=')[1]
        objs = []
        for src, extra in ((P / 'kern_guest.c', []), (DSP / 'newplate_dsp.c', []), (DSP / 'newplate_kern.S', []),
                           (DSP / 'newplate_kernc.c', ['-DNP_KERN_REF'])):
            o = tmp / (src.name.replace('.', '_') + ''.join(extra) + '.o')
            T.sh([t['gcc'], '-O2', '-mcpu=bf524', '-ffreestanding', '-fno-builtin', '-nostdlib', '-fno-common', '-Wall',
                  *extra, f'-I{SDK}', '-c', str(src), '-o', str(o)], env=env)
            objs.append(str(o))
        o = tmp / 'crt.o'
        T.sh([t['as'], '-mcpu=bf524', str(T.HERE / 'tier2/crt.S'), '-o', str(o)])
        libgcc = T.sh([t['gcc'], '-mcpu=bf524', '-print-libgcc-file-name'], env=env).strip()
        elf = tmp / 'kern.elf'
        T.sh([t['ld'], '--no-warn-rwx-segments', '--defsym=T2_STAGE=0x02000000', '-T', str(T.HERE / 'tier2/guest.ld'),
              str(o), *objs, libgcc, '-o', str(elf)])
        r = subprocess.run([found['emu'], '--fastmem', str(elf)], capture_output=True, text=True, timeout=3000)
    out = r.stdout.strip()
    ok = out.startswith('KERN ok') and out.endswith('hash=' + want)
    print('plate kern:', out or r.stderr[-300:], '(host ' + want + ')', 'PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
