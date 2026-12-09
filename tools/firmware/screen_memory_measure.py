#!/usr/bin/env python3
"""Measure every plugin file's screen cost in R246's TE drawing heap natively, and check or write catalog.json's
screen_bytes and the measurement record (screen_memory_record.json).

    python3 tools/firmware/screen_memory_measure.py --check            build at the pin, one boot, compare
    python3 tools/firmware/screen_memory_measure.py --write            the same, then write catalog + record
    python3 tools/firmware/screen_memory_measure.py --firmware X.op1 --check     measure a firmware you have
    python3 tools/firmware/screen_memory_measure.py --result run/screen-memory-.../result.json --write
                                                                       compare / write an earlier run again

What it measures, the way the hand measurements did (run/oom-oxbow-2026-11-01/probe5.py,
run/reactor-native-2026-11-03/heap-s5):
- boot: kennel parses every plugin file's screen at boot. Since svg-lazy (kennel docs/svg-lazy.md) it parses the
  engine and FX pages only when shown; the tool then pokes the core's kn_svg_eager (its address from the core ELF,
  --elf or the build's own) once the boot has settled, and the next Gfx frame parses every one of them back to back
  through the same loader, so they read as at boot. One boot of an all-files build with an emulator break on
  R246's SVG loader 0x01A503D8 (OP1EMU_BREAK) writes the TE heap's TLSF statistics (0x0106B7CC: signature, used,
  peak) and the screen object at R0 at every load. A document's cost is the used bytes at the next load minus at
  this one (its parse plus the screen's init up to the next load), all on the same boot: never an older base. A
  plugin's screen_bytes is the sum of its documents' costs: `../<file>.knl` (the file carries its SVG), or the core
  SVG a screen-less file names (STOCK_SVG). Opening a screen later frees R246's previous page and reads negative
  (composer -12,544, HOLD -12,536), so it is not the measure.
- panel: line clock has no document; its cost is what its panel adds on the tempo screen (sync following a 48 Hz
  line pulse, Shift held) over the same fork just before (run/latch-2026-11-03/heap.py item_lineclock). One fork of
  the same boot.

The emulator part runs in one tools/emu_queue.sh slot (the script queues itself): it installs the firmware on a
clone of the ordinary R246 fixture (run/rc-af-emu/ordinary-fixture, read only) through te-boot's USB upload, boots
it once (--nand-snapshot) and forks for the panel. Evidence: run/screen-memory-<date>-<n>/ (result.json, logs).
--check exits 1 when a measured value differs from the catalog by more than --tolerance bytes (default 16: a file's
reading moves by 8-16 bytes with the other files in the build, while one build reads the same on every boot), or a
plugin with a screen has no value / a value has no screen. --write sets the values outside the tolerance (the record
keeps each raw reading as 'measured') and writes the record
(kennel commit, each file's sha256) that test_screen_memory_record.py holds the plugins built at the pin against.
"""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import runtime as R                                     # noqa: E402
from profiles import BASES, RELEASED_BASE                # noqa: E402

CATALOG = HERE / 'catalog.json'
RECORD = HERE / 'screen_memory_record.json'
KENNEL = ROOT / BASES[RELEASED_BASE]['source']
FIXTURE = ROOT / 'run/rc-af-emu/ordinary-fixture'        # R246 with ordinary user state; new-ECC nand.img
GROUPS = ('synths', 'effects', 'utilities', 'op1r_plugins')
KENNEL_UTILITY = {'files': 'file'}                       # op1r_plugins.KENNEL_UTILITY (2.x bundle id -> kennel id)
# Screen-less plugin files whose code builds a screen on a core SVG (synth_sdk/display/*.svg, make_firmware.py).
STOCK_SVG = {'quad': 'quadlfo.svg', 'euclid': 'euclid.svg', 'dots': 'dots.svg', 'oracle': 'oracle.svg',
             'peal': 'peal.svg', 'sysmon': 'sysmon.svg'}
PANEL = ('lineclock',)                                   # measured from a fork (panel), not at boot

SVG_LOAD = 0x01A503D8                                    # R246 svg_load(screen name object): parses content/display/<name>
POOL = 0x0106B7CC                                        # TE heap TLSF statistics: signature, used, peak
SIGNATURE = 0x2A59FA59
SYNC, SOURCE = 0x018C1870, 0xFF8010B4                    # tempo sync mode (2: follow), input source (1: line)
MAX_HITS = 1000


def kid(group, ident):
    """catalog id -> kennel plugin id (builder.kennel_choices' naming rule)"""
    return KENNEL_UTILITY.get(ident, ident) if group == 'utilities' else ident.replace(' ', '_')


def entries(catalog):
    """[(group, entry, file)] for every catalog choice that is a plugin file (all of them on the kennel base)"""
    out = []
    for g in GROUPS:
        for f in catalog.get(g, []):
            # (bundled .opmod files have no screen of their own: the bridge draws their pages with R246 text objects
            # and raster lines over kennel's shared empty screen; not measured)
            if not f.get('reserved') and not f.get('opmod'):
                out.append((g, f, kid(g, f['id']) + '.knl'))
    return out


def sha(data):
    return hashlib.sha256(data).hexdigest()


def git(*args, cwd=KENNEL):
    return subprocess.check_output(['git', '-C', str(cwd), *args], text=True).strip()


# ---------------------------------------------------------------------------------------------------------------
# 1. firmware

def all_files_config(catalog):
    return {'schema': 1, 'base': catalog['base'], 'synths': [f['id'] for f in catalog['synths']],
            'effects': [f['id'] for f in catalog['effects']], 'utilities': [f['id'] for f in catalog['utilities']],
            'preset_cap': 300}


def build_firmware(out):
    """The all-files build at the pin, as `builder.py build` makes it, without its drawing-heap refusal (the
    values it would refuse on are the ones being measured). -> path of the .op1"""
    import builder as B
    pin = BASES[RELEASED_BASE]['source_commit']
    if git('rev-parse', 'HEAD') != pin:
        raise SystemExit(f'ext/kennel is not at the pin {pin[:7]} (profiles.py source_commit); pass --firmware')
    b = B.Builder(ROOT / 'firmware/op1_246.op1', RELEASED_BASE)
    config = R.normalize(all_files_config(b.catalog), b.catalog)
    (out / 'config.json').write_text(json.dumps(config, indent=2) + '\n')
    prebuilt = R.variant_config(config, b.catalog)
    import tempfile
    with tempfile.TemporaryDirectory() as td:
        d = Path(td)
        b.prepare(d, [prebuilt])
        vdir = d / 'variants' / R.config_id(prebuilt, b.catalog)
        manifest = json.loads((vdir / 'manifest.json').read_text())
        data, report = R.patch(b.op1, b.base, manifest, lambda n: (b.base_dir / n).read_bytes(),
                               lambda n: (vdir / n).read_bytes(), lambda *a: None, catalog=b.catalog, config=config)
        b.validate(R.unpack(data), config)
    op1 = out / 'firmware.op1'
    op1.write_bytes(data)
    shutil.copy2(b.generated / 'synth_sdk/build/synth.elf', out / 'synth.elf')   # kn_svg_eager's address
    (out / 'firmware.build.json').write_text(json.dumps(report, indent=2) + '\n')
    return op1


def firmware_files(op1):
    """{member name: sha256} of the plugin files and core SVGs in a firmware package"""
    out = {}
    for m, data in R.unpack(Path(op1).read_bytes()):
        if data is not None and (m.name.endswith('.knl') or m.name.startswith('content/display/')):
            out[m.name] = sha(data)
    return out


# ---------------------------------------------------------------------------------------------------------------
# 2. emulator (runs inside an emu_queue slot)

def eager_address(elf):
    """the core's kn_svg_eager (None: a core from before svg-lazy, which parses everything at boot)"""
    nm = subprocess.run([str(ROOT / 'toolchain/bfin/bin/bfin-elf-nm'), str(elf)], capture_output=True, text=True,
                        check=True).stdout
    return next((int(w[0], 16) for w in (l.split() for l in nm.splitlines()) if len(w) == 3 and w[2] == '_kn_svg_eager'),
                None)


def emulator_stage(out, op1, fixture, panel=True, boots=1, eager=None):
    sys.path[:0] = [str(KENNEL / 'synth_sdk/harness/emu'), str(HERE / 'qa')]
    from forkemu import Parent, EMU
    import emulator_matrix as E
    t0 = time.monotonic()
    port = int(os.environ['OP1EMU_USBIP_PORT'])
    fx = out / 'fixture'
    fx.mkdir()
    subprocess.run(['cp', '-c', str(fixture / 'nand.img'), str(fx / 'nand.img')], check=True)
    shutil.copy2(fixture / 'otp.bin', fx / 'otp.bin')
    shutil.copytree(fixture / 'gui', fx / 'gui')
    E.EMU, E.USBIP_PORT, E.JIT_CACHE = Path(EMU), port, None
    E.install(fx, fx / 'nand.img', Path(op1))
    res = {'install_seconds': round(time.monotonic() - t0, 1), 'emulator': str(Path(EMU).resolve()),
           'emulator_sha256': sha(Path(EMU).resolve().read_bytes()), 'boots': []}
    for n in range(boots):
        res['boots'].append(probe_boot(Parent, out / f'boot{n + 1}', fx, panel and n == 0, eager))
    res['seconds'] = round(time.monotonic() - t0, 1)
    return res


def probe_boot(Parent, work, fx, panel, eager=None):
    """One boot with the SVG-loader break; every load's TE heap reading; the panel fork."""
    brk = work / 'brk'
    brk.mkdir(parents=True)
    env = {'OP1EMU_BREAK': f'{SVG_LOAD:#010x},{MAX_HITS}', 'OP1EMU_BREAK_MEM': f'{POOL:08X}:C,r0:40',
           'OP1EMU_BREAK_DIR': str(brk), 'OP1EMU_TEST_INPUT_HZ': '48'}
    r = {'work': str(work)}
    t = time.monotonic()
    with Parent(work / 'session', fx / 'nand.img', fx, env=env, timeout=1200) as p:
        r['boot_seconds'] = p.boot_seconds
        f = p.inline('ui')
        f.send('wait 3000')
        f.sync()
        if eager:                              # svg-lazy core: every engine/FX page now, one Gfx frame, same break
            f.poke(eager, 1)
            f.send('wait-frames 60')
            f.sync()
            r['eager'] = hex(eager)
        magic, used, peak = struct.unpack('<3I', f.dump(POOL, 12, 'te.bin'))
        if magic != SIGNATURE:
            raise RuntimeError('TE heap signature not found at 0x0106B7CC')
        r['te_used'], r['te_peak'] = used, peak
        hits = []
        for i in range(MAX_HITS):              # read every load's name before any fork adds hits of its own
            a, b = brk / f'hit{i}_{POOL:08X}.bin', brk / f'hit{i}_r0.bin'
            if not a.exists():
                break
            m, u, pk = struct.unpack('<3I', a.read_bytes()[:12])
            raw = b.read_bytes() if b.exists() else b''
            ptr = struct.unpack_from('<I', raw, 4)[0] if len(raw) >= 8 else 0
            name = ''
            if ptr and ptr < 0x04000000:       # R0 is the screen's name object: word 1 points at the SVG's name
                name = f.dump(ptr, 64, 'nm.bin').split(b'\0')[0].decode(errors='replace')
            hits.append({'i': i, 'used': u, 'peak': pk, 'name': name, 'r0': raw[:24].hex()})
        if len(hits) >= MAX_HITS:
            raise RuntimeError(f'{MAX_HITS} loader hits: raise MAX_HITS')
        for k, h in enumerate(hits):
            h['cost'] = (hits[k + 1]['used'] if k + 1 < len(hits) else used) - h['used']
        r['loads'] = hits
        if panel:
            try:
                r['panel'] = {'lineclock': lineclock_panel(p)}
            except Exception as e:             # noqa: BLE001  (the boot readings stay)
                r['panel'] = {'lineclock': {'error': repr(e)}}
    r['seconds'] = round(time.monotonic() - t, 1)
    return r


def lineclock_panel(p):
    """The line clock panel over the tempo screen: Shift held minus just before (run/latch-2026-11-03/heap.py)."""
    from userflow import hold
    rows = []
    with p.flow('lineclock') as f:
        def heap(label):
            m, used, peak = struct.unpack('<3I', f.dump(POOL, 12, f'heap{len(rows)}.bin'))
            if m != SIGNATURE:
                raise RuntimeError('TE heap signature')
            rows.append({'label': label, 'used': used, 'peak': peak})
            return used

        def u32(a):
            return struct.unpack('<I', f.dump(a, 4, 'w.bin'))[0]
        f.send(hold('tempo') + '\nwait-frames 30')
        f.sync()
        heap('tempo screen')
        f.poke(SOURCE, 1)
        for _ in range(12):                    # sync: follow (2); PPQ stays at its default, 24
            s = u32(SYNC)
            if s == 2:
                break
            f.send(f'turn enc2 {"cw" if s < 2 else "ccw"} 2 3\nwait-frames 15')
            f.sync()
        sync = u32(SYNC)
        f.send('wait-frames 300')
        f.sync()
        before = heap('following, no Shift yet')
        f.send('press shift\nwait-frames 30')
        f.sync()
        f.screenshot('panel')
        shown = heap('Shift held, panel')
        f.send('release shift\nwait-frames 30')
        f.sync()
        heap('after release')
    if sync != 2:
        raise RuntimeError(f'tempo sync is {sync}, not 2 (follow): the panel would not show')
    return {'cost': shown - before, 'sync': sync, 'heap': rows}


# ---------------------------------------------------------------------------------------------------------------
# 3. what the readings say per plugin

HEAP0_END = 0x01000000                                  # R246 heap 0 (kennel's plugin arena) ends below this


def name_pointer(h):
    """word 1 of the screen name object at R0. Names in R246's data (0x018...) and in heap 0 are kept; names in the
    kennel core's own buffers (0x01E...) are reused, so what they hold after boot may be a later load's name."""
    raw = bytes.fromhex(h['r0'])
    return struct.unpack_from('<I', raw, 4)[0] if len(raw) >= 8 else 0


def doc_file(name):
    """'../reactor.knl', '../../plugins/reactor.knl' -> 'reactor.knl'; core SVGs as they are"""
    return name.rsplit('/', 1)[-1]


def derive(result, catalog):
    """-> {id: {'screen_bytes', 'method', 'docs': [(hit, name, cost)]}} and the notes (unmatched kennel loads)"""
    boot = result['boots'][0]
    files = result['files']
    knl = {doc_file(n): n for n in files if n.endswith('.knl')}
    svg_owner = {v: k for k, v in STOCK_SVG.items()}
    per = {}
    unmatched = []
    for h in boot['loads']:
        d = doc_file(h['name'])
        owner = None
        if d.endswith('.knl') and d in knl:
            owner = d[:-4]
        elif d in svg_owner and name_pointer(h) < HEAP0_END:
            owner = svg_owner[d]          # a plugin's own screen: its name is in its image (heap 0, the arena)
        if owner is None:
            if d.endswith('.knl') or (d in result.get('kennel_svgs', []) and name_pointer(h) < HEAP0_END):
                unmatched.append(h)
            continue
        per.setdefault(owner, []).append((h['i'], h['name'], h['cost']))
    out = {}
    for g, f, file in entries(catalog):
        k = file[:-4]
        rec = {'file': file, 'sha256': files.get('content/' + file)}
        if k in STOCK_SVG:
            rec['svg'] = STOCK_SVG[k]
            rec['svg_sha256'] = files.get('content/display/' + STOCK_SVG[k])
        if k in PANEL:
            pan = (boot.get('panel') or {}).get(k) or {}
            rec.update(method='panel', screen_bytes=pan.get('cost'), error=pan.get('error'))
        elif k in per:
            rec.update(method='boot', screen_bytes=sum(c for _, _, c in per[k]), docs=per[k])
        elif ('content/' + file) in files and f.get('screen_bytes'):
            # in the build but no screen parsed at boot: kennel registered no screen for it (e.g. a ninth sequencer
            # type past KN_SEQ_MAX). Its value can't be measured on this build: the catalog's is carried over.
            rec.update(method='carried', screen_bytes=f['screen_bytes'])
        else:
            rec.update(method='boot', screen_bytes=None)
        out[f['id']] = {x: y for x, y in rec.items() if y is not None or x == 'screen_bytes'}
    return out, unmatched


def compare(measured, catalog, tolerance=0):
    """-> rows (id, catalog, measured, delta, verdict) and whether all agree"""
    rows, ok = [], True
    for g, f, file in entries(catalog):
        m = measured[f['id']]
        have, got = f.get('screen_bytes'), m.get('screen_bytes')
        if m.get('error'):
            verdict = 'ERROR ' + m['error']
        elif m.get('method') == 'carried':
            rows.append((f['id'], have, got, None, 'not loaded at boot: catalog value carried'))
            continue
        elif have is None and got is None:
            continue
        elif have is None:
            verdict = 'NEW (catalog has none)'
        elif got is None:
            verdict = 'NO SCREEN MEASURED'
        elif abs(got - have) <= tolerance:
            verdict = 'ok'
        else:
            verdict = 'DIFFERS'
        ok &= verdict == 'ok'
        rows.append((f['id'], have, got, None if have is None or got is None else got - have, verdict))
    return rows, ok


def write(measured, catalog, result, evidence, tolerance=0):
    text = CATALOG.read_text()
    if json.dumps(json.loads(text), indent=2, ensure_ascii=False) + '\n' != text:
        raise SystemExit('catalog.json is not in json.dumps(indent=2) form: refusing to rewrite it')
    for g, f, file in entries(catalog):
        m = measured[f['id']]
        got, have = m.get('screen_bytes'), f.get('screen_bytes')
        if m.get('method') != 'carried' and got is not None and have is not None and abs(got - have) <= tolerance:
            m['measured'], m['screen_bytes'] = got, have     # within the build-to-build spread: the value stays
            got = have
        if got is not None:
            f['screen_bytes'] = got
        elif 'screen_bytes' in f and not measured[f['id']].get('error'):
            del f['screen_bytes']
    CATALOG.write_text(json.dumps(catalog, indent=2, ensure_ascii=False) + '\n')
    record = {
        'note': 'Written by tools/firmware/screen_memory_measure.py --write. Each plugin file\'s screen cost in R246\'s '
                'TE heap, measured natively on one boot of an all-files build; test_screen_memory_record.py holds the '
                'files built at the pin against these sha256s. Change a plugin, run the tool again.',
        'kennel_commit': result['kennel_commit'], 'firmware_sha256': result['firmware_sha256'],
        'emulator_sha256': result['emulator_sha256'], 'date': result['date'], 'evidence': evidence,
        'plugins': {i: {k: v for k, v in m.items() if k in ('file', 'sha256', 'svg', 'svg_sha256', 'method', 'screen_bytes', 'measured')}
                    for i, m in measured.items()},
    }
    RECORD.write_text(json.dumps(record, indent=2) + '\n')


# ---------------------------------------------------------------------------------------------------------------

def new_out():
    base = ROOT / 'run' / f'screen-memory-{datetime.date.today().isoformat()}'
    n = 1
    while Path(f'{base}-{n}').exists():
        n += 1
    out = Path(f'{base}-{n}')
    out.mkdir(parents=True)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__.split('\n\n', 1)[1])
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true', help='exit 1 unless the catalog matches the measurement')
    mode.add_argument('--write', action='store_true', help='write the measured values and the record')
    ap.add_argument('--firmware', type=Path, help='an all-files .op1 to measure instead of building one at the pin')
    ap.add_argument('--result', type=Path, help='an earlier run\'s result.json: no build, no emulator')
    ap.add_argument('--fixture', type=Path, default=FIXTURE, help='R246 fixture to install on (default: %(default)s)')
    ap.add_argument('--out', type=Path, help='evidence folder (default: run/screen-memory-<date>-<n>)')
    ap.add_argument('--boots', type=int, default=1, help='boots to read (2: also shows the readings repeat)')
    ap.add_argument('--no-panel', action='store_true', help='skip the line clock fork')
    ap.add_argument('--tolerance', type=int, default=16,
                    help='bytes a reading may differ from the catalog and still agree (default %(default)s: the same '
                         'file reads up to 16 bytes apart in builds with other files; --write keeps such values)')
    ap.add_argument('--elf', type=Path, help='the core ELF of --firmware (synth.elf: kn_svg_eager\'s address); without '
                                             'it a --firmware core is taken as parsing everything at boot')
    ap.add_argument('--emu-stage', type=Path, help=argparse.SUPPRESS)      # inside the emu_queue slot
    a = ap.parse_args()

    if a.emu_stage:                                     # the queued half: install, boot, panel
        job = json.loads((a.emu_stage / 'job.json').read_text())
        res = emulator_stage(a.emu_stage, job['firmware'], Path(job['fixture']), job['panel'], job['boots'],
                             job.get('eager'))
        (a.emu_stage / 'emulator.json').write_text(json.dumps(res, indent=1) + '\n')
        return

    catalog = json.loads(CATALOG.read_text())
    if a.result:
        result = json.loads(a.result.read_text())
        out = a.result.resolve().parent
    else:
        out = a.out.resolve() if a.out else new_out()
        out.mkdir(parents=True, exist_ok=True)
        t0 = time.monotonic()
        dirty = bool(git('status', '--porcelain', '--untracked-files=no'))
        if a.firmware:
            op1 = a.firmware.resolve()
            elf = a.elf.resolve() if a.elf else None
            commit = None
        else:
            if dirty:
                raise SystemExit('ext/kennel has local changes; the builder refuses them (pass --firmware)')
            print('Building the all-files firmware at the pin...', flush=True)
            op1 = build_firmware(out)
            elf = out / 'synth.elf'
            commit = BASES[RELEASED_BASE]['source_commit']
        built = round(time.monotonic() - t0, 1)
        job = {'firmware': str(op1), 'fixture': str(a.fixture.resolve()), 'panel': not a.no_panel, 'boots': a.boots,
               'eager': eager_address(elf) if elf else None}
        (out / 'job.json').write_text(json.dumps(job, indent=1) + '\n')
        print(f'Emulator (queued): install, {a.boots} boot(s){"" if a.no_panel else ", line clock fork"} -> {out}',
              flush=True)
        cmd = [sys.executable, str(Path(__file__).resolve()), '--emu-stage', str(out)]
        if not os.environ.get('EMU_SLOT'):
            cmd = [str(ROOT / 'tools/emu_queue.sh')] + cmd
        with (out / 'emulator.log').open('w') as log:
            rc = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT).returncode
        if rc:
            raise SystemExit(f'emulator stage failed ({rc}): {out / "emulator.log"}')
        emu = json.loads((out / 'emulator.json').read_text())
        original = {m.name for m, d in R.unpack((ROOT / 'firmware/op1_246.op1').read_bytes()) if d is not None}
        files = firmware_files(op1)
        result = dict(emu, firmware=str(op1), firmware_sha256=sha(op1.read_bytes()), kennel_commit=commit,
                      kennel_head=git('rev-parse', 'HEAD'), kennel_dirty=dirty, files=files,
                      kennel_svgs=sorted(n.rsplit('/', 1)[-1] for n in files
                                         if n.startswith('content/display/') and n not in original),
                      date=datetime.datetime.now().isoformat(timespec='seconds'), build_seconds=built,
                      total_seconds=round(time.monotonic() - t0, 1))
    measured, unmatched = derive(result, catalog)
    result['measured'], result['unmatched_kennel_loads'] = measured, unmatched
    if len(result['boots']) > 1:                        # the same loads at the same costs on every boot?
        first = [(h['name'], h['cost']) for h in result['boots'][0]['loads']]
        result['repeatable'] = all([(h['name'], h['cost']) for h in b['loads']] == first for b in result['boots'][1:])
    rows, ok = compare(measured, catalog, a.tolerance)
    result['compare'] = rows
    (out / 'result.json').write_text(json.dumps(result, indent=1) + '\n')
    print(f'{"id":14} {"catalog":>9} {"measured":>9} {"delta":>7}  verdict')
    for i, have, got, d, v in rows:
        print(f'{i:14} {have if have is not None else "-":>9} {got if got is not None else "-":>9} '
              f'{d if d is not None else "":>7}  {v}')
    for h in unmatched:
        print(f'note: kennel load {h["i"]} {h["name"]!r} ({h["cost"]} bytes) belongs to no catalog entry')
    if 'repeatable' in result:
        print('repeatable over boots:', result['repeatable'])
    print('boot TE used', result['boots'][0]['te_used'], '| evidence', out / 'result.json')
    if a.write:
        if result.get('kennel_commit') is None:
            raise SystemExit('--write needs a build at the pin (no --firmware): the record names the kennel commit')
        write(measured, catalog, result, str((out / 'result.json').relative_to(ROOT)), a.tolerance)
        print('wrote', CATALOG.relative_to(ROOT), 'and', RECORD.relative_to(ROOT))
    elif a.check and not ok:
        sys.exit(1)


if __name__ == '__main__':
    main()
