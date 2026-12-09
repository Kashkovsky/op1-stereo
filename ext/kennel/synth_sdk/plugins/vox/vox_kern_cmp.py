#!/usr/bin/env python3
# Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""VOX's bank kernel (vox_kernel.S) against vx_band_c (vox_dsp.h) on bcore: builds kern_guest.c with vox_kernel.S
(pack.py's flags), runs it, exit 1 on any difference. 16,000 blocks: every generated coefficient set and any
coefficient words, states to the 32-bit ends, inputs from silence to full-scale squares (every saturation the
kernel has), gains and steps anywhere; and the saw kernel on 20,000 random blocks. Also: no instruction of VOX
writes M1 (PmSynth's frame pointer across the input hook, amp.c). Prints SKIP without the toolchain or bcore.

    python3 synth_sdk/plugins/vox/vox_kern_cmp.py
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

P = Path(__file__).resolve().parent
SDK = P.parents[1]
sys.path.insert(0, str(SDK / 'harness'))
import tier2 as T                                     # noqa: E402


def main():
    found = T.setup_env()
    if 'toolchain' not in found or 'emu' not in found:
        print('vox kern: SKIP (toolchain or bcore missing)')
        return 0
    t = T.tools(found['toolchain'])
    env = dict(T.os.environ, PATH=t['path'])
    with tempfile.TemporaryDirectory(prefix='vox-kern-') as tmp:
        tmp = Path(tmp)
        objs = []
        for src in ('kern_guest.c', 'vox_kernel.S'):
            o = tmp / (src.replace('.', '_') + '.o')
            T.sh([t['gcc'], '-O2', '-mcpu=bf524', '-ffreestanding', '-fno-builtin', '-nostdlib', '-fno-common', '-Wall', '-Wno-unused-function',
                  f'-I{SDK}', '-c', str(P / src), '-o', str(o)], env=env)
            objs.append(str(o))
        o = tmp / 'crt.o'
        T.sh([t['as'], '-mcpu=bf524', str(T.HERE / 'tier2/crt.S'), '-o', str(o)])
        libgcc = T.sh([t['gcc'], '-mcpu=bf524', '-print-libgcc-file-name'], env=env).strip()
        elf = tmp / 'kern.elf'
        T.sh([t['ld'], '--no-warn-rwx-segments', '--defsym=T2_STAGE=0x02000000', '-T', str(T.HERE / 'tier2/guest.ld'),
              str(o), *objs, libgcc, '-o', str(elf)])
        r = subprocess.run([found['emu'], '--fastmem', str(elf)], capture_output=True, text=True, timeout=3000)
    out = r.stdout.strip()
    # M1 holds PmSynth's frame pointer across the input hook (amp.c): no VOX code may write it
    with tempfile.TemporaryDirectory(prefix='vox-m1-') as tmp:
        dis = ''
        for src, opt in (('vox.c', '-O2'), ('vox_pitch.c', '-O3'), ('vox_kernel.S', '-O2')):
            o = Path(tmp) / (src + '.o')
            T.sh([t['gcc'], opt, '-mcpu=bf524', '-ffreestanding', '-fno-builtin', '-nostdlib', '-fno-common',
                  f'-I{SDK}', '-c', str(P / src), '-o', str(o)], env=env)
            dis += T.sh([t['ld'].replace('-ld', '-objdump'), '-d', str(o)], env=env)
    m1 = [l for l in dis.splitlines() if re.search(r'\bM1(\.[HL])?\s*(\+|-)?=', l)]
    print('vox M1:', 'FAIL ' + m1[0].strip() if m1 else 'ok (no write in vox.c, vox_pitch.c, vox_kernel.S)')
    if m1:
        return 1
    print('vox kern:', out or r.stderr[-300:])
    return 0 if out.startswith('KERN ok') else 1


if __name__ == '__main__':
    sys.exit(main())
