#!/usr/bin/env python3
"""Build a private test firmware from a kennel branch or worktree, without moving the pin.

    python3 tools/firmware/build_branch.py ext/kennel/.worktrees/NAME --out run/NAME-DATE [--name FILE] [--version X.Y.Z]

builder.py's prepare + patch on kennel30-plugins with the base's `source` pointed at WORKTREE for this process only
(profiles.py, catalog.json and the pin stay as they are). The worktree must be committed: the builder refuses local
changes. Config: every synth, effect and utility of the catalog, preset cap 300. Release core unless KN_DIAG /
KN_GUISKIP / KN_GUISKIP_VERIFY / KN_CRASHTEST / KN_WDOG are set in the environment (they get their own build cache).

Writes OUT/release/ (base/, variants/<id>/, usable with `make -C synth_sdk/harness whole KENNEL_BUILD=OUT/release`)
and OUT/fw/NAME.op1, NAME.presets.zip, NAME.build.json, NAME.symbols.json (the crash screen's symbol map, kennel
tools/kennel/op1crash.py) and synth.elf (symbols for emulator probes).

No Docker: kennel's make_firmware.py runs its compile in a `bfin-elf-toolchain` Docker image (op1r's default), but
op1r_plugins.py replaces that with our own toolchain in toolchain/bfin (binutils) and toolchain/bfin-gcc (GCC 13.3).
Never commit the outputs (TE firmware and anything built from it)."""
import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/firmware'))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('worktree', help='kennel checkout to build (a worktree under ext/kennel/.worktrees, committed)')
    ap.add_argument('--out', required=True, help='output folder, e.g. run/NAME-YYYY-MM-DD')
    ap.add_argument('--name', help='firmware file name without .op1 (default: kennel-<branch>)')
    ap.add_argument('--version', help='product version shown on the OP-1 (default: builder.PRODUCT_VERSION)')
    ap.add_argument('--firmware', default=str(ROOT / 'firmware/op1_246.op1'), help='TE R246 firmware file')
    a = ap.parse_args()

    wt = Path(a.worktree).resolve()
    commit = subprocess.check_output(['git', '-C', str(wt), 'rev-parse', 'HEAD'], text=True).strip()
    branch = subprocess.check_output(['git', '-C', str(wt), 'rev-parse', '--abbrev-ref', 'HEAD'], text=True).strip()
    name = a.name or f'kennel-{branch}'
    out = Path(a.out).resolve()

    import profiles
    profiles.BASES['kennel30-plugins'].update(source=str(wt.relative_to(ROOT)) if wt.is_relative_to(ROOT) else str(wt),
                                              source_commit=commit)
    import builder as B
    import runtime as R
    B.set_product_version(a.version or B.PRODUCT_VERSION)
    print('kennel', branch, commit, 'product version', a.version or B.PRODUCT_VERSION)

    b = B.Builder(Path(a.firmware), 'kennel30-plugins')
    cat = b.catalog
    config = R.normalize({'schema': 1, 'base': 'kennel30-plugins', 'synths': [f['id'] for f in cat['synths']],
                          'effects': [f['id'] for f in cat['effects']],
                          'utilities': [f['id'] for f in cat['utilities']], 'preset_cap': max(cat['preset_caps'])}, cat)
    prebuilt = R.variant_config(config, cat)
    rel = out / 'release'
    b.prepare(rel, [prebuilt])
    vdir = rel / 'variants' / R.config_id(prebuilt, cat)
    manifest = json.loads((vdir / 'manifest.json').read_text())
    fw, report = R.patch(b.op1, b.base, manifest, lambda n: (b.base_dir / n).read_bytes(),
                         lambda n: (vdir / n).read_bytes(), print, catalog=cat, config=config)
    b.validate(R.unpack(fw), config)

    dest = out / 'fw'
    dest.mkdir(parents=True, exist_ok=True)
    (dest / f'{name}.op1').write_bytes(fw)
    (dest / f'{name}.presets.zip').write_bytes((vdir / 'presets.zip').read_bytes())
    B.json_write(dest / f'{name}.build.json', dict(report, kennel_branch=branch, kennel_commit=commit))
    shutil.copy2(Path(b.base_dir).parent.parent / 'synth_sdk/build/synth.elf', dest / 'synth.elf')
    if (sm := b.symbol_map()) is not None:                   # the crash screen's symbol map (kennel symmap.py)
        sm['kennel_branch'] = branch
        (dest / f'{name}.symbols.json').write_text(json.dumps(sm, separators=(',', ':')))
        print('Symbols', dest / f'{name}.symbols.json')
    knl = sum(1 for m, _ in R.unpack(fw) if m.name.startswith('content/') and m.name.endswith('.knl'))
    print(f'Built {dest / (name + ".op1")} sha256 {report["output_sha256"]} ({knl} plugin files)')
    print('ELF', dest / 'synth.elf')


if __name__ == '__main__':
    main()
