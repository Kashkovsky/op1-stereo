#!/usr/bin/env python3
"""Symbol map of one kennel build for the crash screen (kennel/kn_crash.c) and the hang record (monitor page 4).
After op1r-src 6d765ed / c74a29e (tencur's PR #52, symmap.py), GPL-3.0-or-later with the OP-1 firmware permission
(PROVENANCE.md); rewritten for kennel's core window and .knl plugin files.

make_firmware.py writes build/symbols.json after a build: the core's code symbols (build/synth.nms, `nm -S -n`), each
packed plugin file's functions and objects as offsets in its image (tools/kennel/pack.py info['symbols'], the same
offsets kn_crash.c prints as <id>+0x<offset>), and the R246 code addresses this source names (function-pointer
macros, Class::method (0x...) in comments, hook sites). The root builder copies it next to the firmware
(<name>.symbols.json) and adds the kennel commit; tools/kennel/op1crash.py decodes a crash screen with it.

Format: {"format": "kennel-symbols", "version": 1, "core_sha256": hex of build/synth.bin, "core": [[addr, size, name]],
"plugins": {id: {"crc": c, "symbols": [[offset, size, name]]}}, "stock": [[addr, name]]}, sorted by address."""
import glob, hashlib, json, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
STOCK = (0x01900000, 0x01B00000)                  # R246 code in SDRAM (kn_crash.c code_addr)
L1 = (0xFFA00000, 0xFFA14000)


def parse_nm(text):
    """bfin-elf-nm -S -n output -> [(addr, size, name)] code symbols (not the hook sites inside R246)"""
    out = set()
    for line in text.splitlines():
        f = line.split()
        if len(f) == 4: a, s, t, n = f
        elif len(f) == 3: (a, t, n), s = f, '0'
        else: continue
        if t in 'tTwW' and not n.startswith(('.', '$')) and not STOCK[0] <= int(a, 16) < STOCK[1]:
            out.add((int(a, 16), int(s, 16), n[1:] if n.startswith('_') else n))   # C names: leading _
    return sorted(out)


def _code(a):
    return STOCK[0] <= a < STOCK[1] or L1[0] <= a < L1[1]


def stock(sdk=HERE):
    """R246 code addresses the source names, {addr: [names]} -> [[addr, 'a / b']]"""
    names = {}
    def add(a, n):
        if _code(a) and n not in names.setdefault(a, []): names[a].append(n)
    hexa = r'0x0?(1[89AB][0-9A-Fa-f]{5}|FFA[0-9A-Fa-f]{5})\b'
    files = [p for p in glob.glob(os.path.join(sdk, '**', '*.[ch]'), recursive=True)
             if not os.path.relpath(p, sdk).startswith(('build', 'harness', 'plugins'))]
    for p in sorted(files):
        with open(p, errors='replace') as f: lines = [l for l in f if '0x' in l]
        for line in lines:
            m = re.match(r'\s*#define\s+(\w+)(?:\([^)]*\))?\s.*\(\*\)[^;]*?\)\s*' + hexa, line)
            if m: add(int(m.group(2), 16), m.group(1))
            for m in re.finditer(r'\b([A-Za-z_]\w*(?:::~?\w+)+)\s*\(?' + hexa, line):
                add(int(m.group(2), 16), m.group(1))
    with open(os.path.join(sdk, 'make_firmware.py')) as f: mf = f.read()
    for m in re.finditer(r"(0x[0-9A-F]{8}): \('(\w+)', bytes\.fromhex\('[0-9a-f]+'\)\)[,}]*\s*(?:#\s*([^#\n]*))?", mf):
        add(int(m.group(1), 16), f'{(m.group(3) or "").strip() or "hook site"} [{m.group(2)}]')
    return [[a, ' / '.join(n)] for a, n in sorted(names.items())]


def make(nm_text, plugins, core_bin=b'', sdk=HERE):
    """plugins: {id: pack info} (crc, symbols)"""
    return {'format': 'kennel-symbols', 'version': 1, 'core_sha256': hashlib.sha256(core_bin).hexdigest(),
            'core': [list(s) for s in parse_nm(nm_text)],
            'plugins': {k: {'crc': v.get('crc', 0), 'symbols': sorted(map(list, v.get('symbols', [])))}
                        for k, v in sorted(plugins.items())},
            'stock': stock(sdk)}


def write(path, m):
    with open(path, 'w') as f: json.dump(m, f, separators=(',', ':'))
    print(f'{path}: {os.path.getsize(path)} B ({len(m["core"])} core, '
          f'{sum(len(p["symbols"]) for p in m["plugins"].values())} plugin, {len(m["stock"])} R246 symbols)')
