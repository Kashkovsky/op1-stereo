#!/usr/bin/env python3
"""Decode a kennel crash screen (synth_sdk/kennel/kn_crash.c) or monitor page 4's hang line with that build's symbol map.

    python3 tools/kennel/op1crash.py SYMBOLS.json [TEXT ...]      (no TEXT: read stdin, e.g. a typed-up photo)

SYMBOLS.json is the build's map (synth_sdk/symmap.py; the root builder puts it next to the firmware as
<name>.symbols.json). Code addresses on the screen are 0x... (core, R246 or L1) or <plugin id>+0x<offset>; data
values are bare hex and are left alone, except after "hang" (page 4: "hang RETN RETS"), where both are code.
Prints one line per address, e.g. "0x01e0a2c4  kn_boot_hook+0x40 (core)", "oxbow+0x1f4  ox_render+0x18 (plugin oxbow)".
After op1r-src 6d765ed / c74a29e (tencur's PR #52, tools/op1crash.py), GPL-3.0-or-later with the OP-1 firmware
permission (PROVENANCE.md). Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission.
"""
import bisect
import json
import re
import sys

STOCK_NEAR = 0x800                               # an R246 name farther below than this is not trusted


def _near(table, a):
    """table: sorted [(addr, size, name)] -> (name, offset) of the symbol holding a, or None"""
    i = bisect.bisect_right([t[0] for t in table], a) - 1
    if i < 0:
        return None
    s, size, name = table[i][:3]
    if size and a >= s + size:
        return None
    return name, a - s


class SymbolMap:
    def __init__(self, m):
        if m.get('format') != 'kennel-symbols':
            raise ValueError('not a kennel symbol map (format kennel-symbols)')
        self.core = sorted(tuple(x) for x in m['core'])
        self.stock = sorted((a, 0, n) for a, n in m['stock'])
        self.plugins = {k: sorted(tuple(x) for x in v['symbols']) for k, v in m['plugins'].items()}

    def code(self, a):
        hit = _near(self.core, a)
        if hit and (hit[1] < 0x10000):
            return f'{hit[0]}+{hit[1]:#x} (core)'
        hit = _near(self.stock, a)
        if hit and hit[1] < STOCK_NEAR:
            return f'{hit[0]}+{hit[1]:#x} (R246)' if hit[1] else f'{hit[0]} (R246)'
        if 0x01900000 <= a < 0x01B00000:
            return 'R246 code'
        return '?'

    def plugin(self, pid, off):
        if pid not in self.plugins:
            return f'? (no plugin {pid} in this map)'
        hit = _near(self.plugins[pid], off)
        return f'{hit[0]}+{hit[1]:#x} (plugin {pid})' if hit else f'? (plugin {pid})'


TOKEN = re.compile(r'\b([a-z][a-z0-9_]*)\+0x([0-9a-fA-F]+)\b|\b0x([0-9a-fA-F]+)\b|\bhang\s+([0-9a-fA-F]{8})\s+([0-9a-fA-F]{8})')


def decode(sm, text):
    """-> [(as shown, decoded)] for every code address in the text, in order"""
    out = []
    for m in TOKEN.finditer(text):
        if m.group(1):
            out.append((m.group(0), sm.plugin(m.group(1), int(m.group(2), 16))))
        elif m.group(3):
            if int(m.group(3), 16) >= 0x01000000:          # (R246's "SEQSTAT 0x21", "STATUS 0x1": not addresses)
                out.append((m.group(0), sm.code(int(m.group(3), 16))))
        else:
            for g in (4, 5):
                out.append((m.group(g), sm.code(int(m.group(g), 16))))
    return out


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if not argv or argv[0] in ('-h', '--help'):
        print(__doc__)
        return 0 if argv else 2
    with open(argv[0]) as f:
        sm = SymbolMap(json.load(f))
    text = ' '.join(argv[1:]) if len(argv) > 1 else sys.stdin.read()
    for shown, name in decode(sm, text):
        print(f'{shown:<20} {name}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
