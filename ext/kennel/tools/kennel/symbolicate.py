#!/usr/bin/env python3
"""Turn a program counter from an OP-1 crash or a debugger into core symbol or plugin file + offset + symbol.

    python3 tools/kennel/symbolicate.py --map kn_images.bin [--sym synth_sdk/build/synth.sym] [--plugins DIR ...] PC ...

--map: the core's loaded-image map (synth_sdk/kennel/kn_images.h) as raw bytes (an emulator peek or a debugger
       dump): the word at _kn_images (build/synth.sym) is its address in the plugin arena; dump 16 + cap * 44 bytes
       there (cap: the u32 at +8; a dump that holds every record in use is enough).
--sym: bfin-elf-nm output of the core (make_firmware.py writes synth_sdk/build/synth.sym): names core addresses.
--plugins: folders to look for a loaded file's symbols in, by its id: <id>.ro or <id>/<id>.ro (pack.py --keep, the
       `ld -r` object the .knl was packed from) or <id>.sym ("offset name" lines, offsets from the image start, e.g.
       an op1r .op1p's own symbol list). With <id>.knl next to it, its header CRC must match the map's record.
Prints one line per PC, e.g. "0x02980114 plugins/stfx.op1p +0x114 (text) _mono+0x8".
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import argparse
import bisect
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

MAGIC, VERSION = 0x474D494B, 1                       # kn_images.h KN_IMG_MAGIC, KN_IMG_VERSION
HEAD = struct.Struct('<IHHII')                       # magic, version, rec_size, cap, count
REC = struct.Struct('<6I4B16s')                      # base, load, image, text, crc, file size, format kind dir pad, id
FORMATS = {1: 'knl', 2: 'op1p', 3: 'ext'}               # 3: a foreign file (kennel/kn_foreign.h)
KINDS = {1: 'synth', 2: 'fx', 3: 'feature'}


class MapError(Exception):
    pass


def parse_map(data):
    """kn_img_map bytes -> list of record dicts (path, base, load, image, text, crc, size, kind)"""
    if len(data) < HEAD.size:
        raise MapError('image map shorter than its header')
    magic, version, rec_size, cap, count = HEAD.unpack_from(data)
    if magic != MAGIC:
        raise MapError(f'not a kennel image map (magic {magic:#x}; the loader has not run, or a wrong address)')
    if version != VERSION or rec_size != REC.size:
        raise MapError(f'image map version {version} / record size {rec_size}: this tool reads {VERSION} / {REC.size}')
    if count > cap or len(data) < HEAD.size + count * REC.size:
        raise MapError(f'image map: {count} records of {cap}, dump holds {(len(data) - HEAD.size) // REC.size}')
    out = []
    for i in range(count):
        base, load, image, text, crc, size, fmt, kind, d, _, ident = REC.unpack_from(data, HEAD.size + i * REC.size)
        ident = ident.split(b'\0', 1)[0].decode('ascii', 'replace')
        out.append(dict(path=f'{"content" if d else "plugins"}/{ident}.{FORMATS.get(fmt, "?")}', id=ident, base=base,
                        load=load, image=image, text=text, crc=crc, size=size, kind=KINDS.get(kind, str(kind))))
    return out


def build_map(records):
    """the inverse of parse_map, for tests: record dicts (with format 'knl' / 'op1p' in path) -> kn_img_map bytes"""
    body = b''
    for r in records:
        d, rest = r['path'].split('/', 1)
        ident, fmt = rest.rsplit('.', 1)
        body += REC.pack(r['base'], r['load'], r['image'], r['text'], r['crc'], r['size'],
                         {v: k for k, v in FORMATS.items()}[fmt], {v: k for k, v in KINDS.items()}.get(r['kind'], 0),
                         d == 'content', 0, ident.encode('ascii'))
    return HEAD.pack(MAGIC, VERSION, REC.size, len(records), len(records)) + body


def core_symbols(path):
    """bfin-elf-nm output -> sorted [(address, name)] of code symbols (t / T / w / W)"""
    out = []
    for line in Path(path).read_text().splitlines():
        v = line.split()
        if len(v) == 3 and v[1] in 'tTwW':
            out.append((int(v[0], 16), v[2]))
    return sorted(out)


def plugin_symbols(rec, dirs):
    """-> (sorted [(image offset, name)], source description) for a record, or ([], reason)"""
    import pack
    import reloc
    for d in map(Path, dirs):
        for ro in (d / f'{rec["id"]}.ro', d / rec['id'] / f'{rec["id"]}.ro'):
            if ro.exists():
                for knl in (ro.parent / f'{rec["id"]}.knl', d / f'{rec["id"]}.knl'):
                    if rec['path'].endswith('.knl') and knl.exists() and \
                            reloc.parse(knl.read_bytes())['crc32'] != rec['crc']:
                        return [], f'{knl}: CRC differs from the loaded file'
                return [(off, name) for off, _, name in pack.image_symbols(ro.read_bytes())], str(ro)
        sym = d / f'{rec["id"]}.sym'
        if sym.exists():
            rows = [line.split() for line in sym.read_text().splitlines()]
            return sorted((int(v[0], 16), v[-1]) for v in rows if len(v) >= 2), str(sym)
    return [], 'no symbols'


def nearest(table, value):
    """sorted [(address, name)] -> 'name+0xoff' of the last entry at or below value, or None"""
    i = bisect.bisect_right([a for a, _ in table], value) - 1
    if i < 0:
        return None
    a, name = table[i]
    return name if a == value else f'{name}+{value - a:#x}'


def symbolicate(pc, images, core=(), dirs=()):
    for r in images:
        if r['base'] <= pc < r['base'] + r['load']:
            off = pc - r['base']
            part = 'text' if off < r['text'] else 'data' if off < r['image'] else 'bss'
            syms, _ = plugin_symbols(r, dirs) if dirs else ([], '')
            s = nearest(syms, off) if syms else None
            return f'{pc:#010x} {r["path"]} +{off:#x} ({part})' + (f' {s}' if s else '')
    s = nearest(core, pc) if core else None
    return f'{pc:#010x} core {s}' if s else f'{pc:#010x} not in a loaded plugin image'


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--map', required=True, help='raw bytes of _kn_images')
    ap.add_argument('--sym', help='core symbols (bfin-elf-nm output, build/synth.sym)')
    ap.add_argument('--plugins', nargs='*', default=[], help='folders with <id>.ro / <id>.sym')
    ap.add_argument('--list', action='store_true', help='print the map')
    ap.add_argument('pc', nargs='*')
    a = ap.parse_args()
    try:
        images = parse_map(Path(a.map).read_bytes())
    except MapError as e:
        sys.exit(f'error: {e}')
    if a.list:
        for r in images:
            print(f'{r["base"]:#010x} {r["load"]:7d} text {r["text"]:7d} {r["kind"]:7s} {r["path"]} crc {r["crc"]:08x}')
    core = core_symbols(a.sym) if a.sym else []
    for pc in a.pc:
        print(symbolicate(int(pc, 0), images, core, a.plugins))


if __name__ == '__main__':
    main()
