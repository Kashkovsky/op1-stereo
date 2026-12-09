#!/usr/bin/env python3
"""LUDWIG's CPU on bcore --memmodel (cold-noalloc, the unit model): ld_seq.h's regimes through cost_guest.c, the
plugin packed and loaded as a tier-2 guest at each load address (T2_L1=1: the L1 pool's stand-ins), plus the hashes.
Unit % of the slot = cold cycles x 0.98 / 580,525 (a 128-sample block at 88.2 kHz). Run every bcore job through
OP1-Emulator's tools/emu_queue.sh.

    python3 synth_sdk/plugins/ludwig/test/cost_sweep.py OUTDIR [--load 0x2980000 ...] [--regimes 0,1,2,3] [--renders 600]
        [--variants cold-noalloc] [--cflags -DX ...] [--json OUT.json]
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import argparse, json, os, re, shutil, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
P = Path(__file__).resolve().parents[1]; SDK = P.parents[1]
sys.path.insert(0, str(SDK / 'harness')); sys.path.insert(0, str(SDK.parent / 'tools/kennel'))
import tier2 as T
LOADS12 = [f'{0x2980000 + k * 0x560:#x}' for k in range(12)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out'); ap.add_argument('--load', nargs='*', default=LOADS12)
    ap.add_argument('--regimes', default='0,1,2,3'); ap.add_argument('--renders', type=int, default=600)
    ap.add_argument('--variants', default='cold-noalloc'); ap.add_argument('--cflags', nargs='*', default=[])
    ap.add_argument('--json'); ap.add_argument('--jobs', type=int, default=int(os.environ.get('KC_JOBS', '2')))
    a = ap.parse_args()
    found = T.setup_env(); t = T.tools(found['toolchain']); emu = found.get('emu_memmodel') or found['emu']
    os.environ['T2_L1'] = '1'
    work = Path(a.out); shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True)
    pd = work / 'ludwig'; shutil.copytree(P, pd, ignore=shutil.ignore_patterns('gen', 'test', '*.md'))
    if a.cflags:
        meta = json.loads((pd / 'plugin.json').read_text()); meta['cflags'] = meta.get('cflags', []) + a.cflags
        (pd / 'plugin.json').write_text(json.dumps(meta))
    import pack
    pack.pack_dir(pd, work / 'ludwig.knl', keep=work / 'objs')
    size = (work / 'ludwig.knl').stat().st_size
    regs = [int(r, 0) for r in a.regimes.split(',')]
    jobs = []
    for ld in a.load:
        os.environ['T2_LOAD'] = ld; T.OUT = work / f'g_{ld}'
        elf, _ = T.build_guest(t, 'ludwig', work / 'ludwig.knl', guest_source=P / 'test/cost_guest.c')
        jobs += [(ld, elf, r, v) for r in regs for v in a.variants.split(',')]

    def one(j):
        ld, elf, reg, v = j
        off, _ = T.elf_section(elf, '.t2cfg'); d = bytearray(elf.read_bytes())
        struct.pack_into('<IIIII', d, off, 3, a.renders, 0, 3, reg)
        p = elf.with_name(f'r_{reg:x}_{v}.elf'); p.write_bytes(d)
        args = [emu, '--fastmem', '--count-packets', '--cycles', *T.memmodel_args(elf, t['nm'], v), str(p)] if v != 'packets' else \
               [found.get('emu_cycles') or emu, '--fastmem', '--count-packets', '--cycles', str(p)]
        r = subprocess.run([str(x) for x in args], capture_output=True, text=True, timeout=3000)
        line = next((s for s in r.stdout.splitlines() if s.startswith('T2')), '')
        vals = {kk: int(vv, 16) for kk, vv in re.findall(r'(\w+)=0x([0-9a-f]+)', line)}
        return j, vals, (r.stderr[-400:] if 'bmax' not in vals else '')
    res = []
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for (ld, elf, reg, v), vals, err in ex.map(one, jobs):
            if err: print(ld, hex(reg), v, 'ERROR', err, vals, flush=True); res.append(dict(load=ld, reg=reg, variant=v, error=err)); continue
            avg = (vals['bsum'] - vals['b0']) / max(1, vals['bn'] - 1)
            pct = vals['bmax'] * 0.98 / 580525 * 100
            print(f'load {ld} regime {reg:#x} {v}: avg {avg:,.0f} max {vals["bmax"]:,} at {vals["bat"]} b0 {vals["b0"]:,} -> {pct:.2f} % hash {vals["hash"]:08x}', flush=True)
            if 'p0' in vals:
                print('   prof per block: ' + ' '.join(f'{nm}={vals.get(f"p{i}", 0) / vals["bn"]:,.0f}' for i, nm in
                      enumerate(('mags', 'phases', 'ifft', 'osc', 'dcl+splice', 'level', 'lease', 'start'))), flush=True)
            res.append(dict(load=ld, reg=reg, variant=v, avg=avg, max=vals['bmax'], at=vals['bat'], b0=vals['b0'], pct=pct, hash=f'{vals["hash"]:08x}'))
    out = dict(knl_bytes=size, rows=res)
    if a.json: json.dump(out, open(a.json, 'w'), indent=1)
    ok = [r for r in res if 'pct' in r]
    if ok: print(f'knl {size:,} B; worst {max(r["pct"] for r in ok):.2f} % ({max(ok, key=lambda r: r["pct"])["load"]}, regime {max(ok, key=lambda r: r["pct"])["reg"]:#x})')


if __name__ == '__main__':
    main()
