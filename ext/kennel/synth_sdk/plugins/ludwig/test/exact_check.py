#!/usr/bin/env python3
"""LUDWIG host == Blackfin, bit for bit: ld_seq.h's regimes (chords, restarts, knob sweeps, fast playing, a random
sequence over the whole range with releases, the pedal and page-2 words) hashed over every output sample, on the host
(exact_host.c, cc) and on bcore (cost_guest.c, the packed plugin file loaded as a tier-2 guest, with the L1 pool's
stand-ins; LD_T2_L1=poison / evict / nofresh: tier2.py's lease tests, nofresh must differ). Exit 1 on any difference; SKIP without the toolchain or bcore. About 20 s.
    python3 synth_sdk/plugins/ludwig/test/exact_check.py
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import os, re, shutil, struct, subprocess, sys, tempfile
from pathlib import Path
P = Path(__file__).resolve().parents[1]; SDK = P.parents[1]
sys.path.insert(0, str(SDK / 'harness')); sys.path.insert(0, str(SDK.parent / 'tools/kennel'))
import tier2 as T
RUNS = [(0x0, 600), (0x1, 600), (0x2, 600), (0x3, 600), (0x100, 400), (0x200, 400), (0x400, 400), (0x600, 600),
        (0x4, 3000), (0x104, 2000)]


def main():
    found = T.setup_env()
    if 'toolchain' not in found or 'emu' not in found:
        print('ludwig exact: SKIP (toolchain or bcore missing)'); return 0
    t = T.tools(found['toolchain'])
    with tempfile.TemporaryDirectory(prefix='ludwig-exact-') as tmp:
        tmp = Path(tmp)
        host = tmp / 'exact_host'
        subprocess.run(['cc', '-O2', '-DOP1_HOST', f'-I{SDK}', f'-I{P}', str(P / 'test/exact_host.c'), '-lm', '-o', str(host)], check=True)
        r = subprocess.run([str(host)] + [str(x) for reg, n in RUNS for x in (hex(reg), n)], capture_output=True, text=True, check=True)
        want = {int(m.group(1), 0): m.group(2) for m in re.finditer(r'REG (\S+) renders \d+ hash=([0-9a-f]+)', r.stdout)}
        pd = tmp / 'ludwig'; shutil.copytree(P, pd, ignore=shutil.ignore_patterns('gen', 'test', '*.md'))
        import pack
        pack.pack_dir(pd, tmp / 'ludwig.knl', keep=tmp / 'objs')
        os.environ['T2_L1'] = os.environ.get('LD_T2_L1', '1'); T.OUT = tmp / 'g'
        elf, _ = T.build_guest(t, 'ludwig', tmp / 'ludwig.knl', guest_source=P / 'test/cost_guest.c')
        bad = 0
        for reg, n in RUNS:
            off, _ = T.elf_section(elf, '.t2cfg'); d = bytearray(elf.read_bytes())
            struct.pack_into('<IIIII', d, off, 3, n, 0, 3, reg)
            p = elf.with_name(f'r_{reg:x}.elf'); p.write_bytes(d)
            o = subprocess.run([found['emu'], '--fastmem', str(p)], capture_output=True, text=True, timeout=600).stdout
            m = re.search(r'hash=0x([0-9a-f]+)', o)
            got = f'{int(m.group(1), 16):08x}' if m else 'none'
            ok = got == want.get(reg)
            bad += not ok
            print(f'ludwig exact: regime {reg:#x} x {n}: host {want.get(reg)} bfin {got} {"ok" if ok else "DIFFER"}')
    print('ludwig exact:', 'all bit-exact' if not bad else f'{bad} differ')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
