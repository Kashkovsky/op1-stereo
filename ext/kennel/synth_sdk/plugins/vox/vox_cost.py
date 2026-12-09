#!/usr/bin/env python3
"""VOX's cost on bcore (cost_guest.c on an emu with --cycles: packets per block): six voices + process() at 44.1 kHz,
per band count and WAVE zone, voiced and fricative input, AIR and HOLD on. Prints the table and the declared figures
(plugin.json "cost": voice = ceil(slowest block / 6), start = 0: an input engine's process runs once per block, so its
share is spread over the six voices; a voice start adds nothing, note_on only resets phases). --write sets them.

    python3 synth_sdk/plugins/vox/vox_cost.py [--write]

plugin_cost.py can't measure VOX: tier2/exact_guest.c runs an input engine's process() alone at 22,050, where VOX is a
plain pass-through, and never its voices. Unit % = 0.478 per 1,000 packets (slot_budget.py; the OP-1's own 14 % comes on
top). Packets miss the device's cache and SDRAM stalls: a floor, not a promise.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import math
import re
import subprocess
import sys
import tempfile
from pathlib import Path

P = Path(__file__).resolve().parent
SDK = P.parents[1]
sys.path.insert(0, str(SDK / 'harness'))
import tier2 as T                                     # noqa: E402

PCT = 0.478


def main():
    found = T.setup_env()
    if 'toolchain' not in found or 'emu_cycles' not in found:
        print('vox cost: SKIP (toolchain or bcore emu with --cycles missing)')
        return 0
    t = T.tools(found['toolchain'])
    env = dict(T.os.environ, PATH=t['path'])
    with tempfile.TemporaryDirectory(prefix='vox-cost-') as tmp:
        tmp = Path(tmp)
        objs = []
        for src, opt in (('cost_guest.c', '-O2'), ('vox_pitch.c', '-O3'), ('vox_kernel.S', '-O2')):
            o = tmp / (src.replace('.', '_') + '.o')
            T.sh([t['gcc'], opt, '-mcpu=bf524', '-ffreestanding', '-fno-builtin', '-nostdlib', '-fno-common', '-Wall',
                  '-Wno-unused-function', *(['-DVX_PROFILE'] if '--profile' in sys.argv else []), f'-I{P}', f'-I{SDK}', '-c', str(P / src), '-o', str(o)], env=env)
            objs.append(str(o))
        o = tmp / 'crt.o'
        T.sh([t['as'], '-mcpu=bf524', str(T.HERE / 'tier2/crt.S'), '-o', str(o)])
        libgcc = T.sh([t['gcc'], '-mcpu=bf524', '-print-libgcc-file-name'], env=env).strip()
        elf = tmp / 'cost.elf'
        T.sh([t['ld'], '--no-warn-rwx-segments', '--defsym=T2_STAGE=0x02000000', '-T', str(T.HERE / 'tier2/guest.ld'),
              str(o), *objs, libgcc, '-o', str(elf)])
        r = subprocess.run([found['emu_cycles'], '--fastmem', '--cycles', str(elf)], capture_output=True, text=True,
                           timeout=3000)
    if '--profile' in sys.argv:
        print(r.stdout)
    rows = [{k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', l)} for l in r.stdout.splitlines() if l.startswith('T2')]
    if not rows:
        print('vox cost: FAIL', r.stderr[-400:])
        return 1
    print(f'{"bands":>5} {"wave":>6} {"input":>9} {"voices":>8} {"process":>8} {"block":>8} {"unit %":>7}')
    worst = {}
    for x in rows:
        print(f'{x["bands"]:5} {"sweep" if x["wave"] == 99999 else x["wave"]:>6} {"fricative" if x["fric"] else "voiced":>9} {x["voices_max"]:8,} '
              f'{x["process_max"]:8,} {x["block_max"]:8,} {x["block_max"] * PCT / 1000:6.1f}')
        worst[x['bands']] = max(worst.get(x['bands'], 0), x['block_max'])
    for b, w in sorted(worst.items()):
        print(f'{b} bands: worst block {w:,} packets = {w * PCT / 1000:.1f} % of the unit block (target 35, ceiling 40)')
    top = max(worst.values())
    cost = {'voice': math.ceil(top / 6), 'start': 0}
    print('declared cost', cost)
    if '--write' in sys.argv:
        pj = P / 'plugin.json'
        m = json.loads(pj.read_text())
        m['cost'] = cost
        pj.write_text(json.dumps(m, indent=2) + '\n')
        print('written', pj)
    return 0


if __name__ == '__main__':
    sys.exit(main())
