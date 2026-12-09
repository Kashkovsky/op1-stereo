#!/usr/bin/env python3
"""op1r's .op1p plugin file format (synth_sdk/plugload/op1p.h) in Python: build a file from a packed kennel plugin
and read one back. For tests and fixtures only: kennel's own plugins ship as .knl (pack.py); the loader reads .op1p
files op1r's make_plugin.py builds (kn_boot.c load_op1p).

    python3 tools/kennel/op1p.py PLUGIN.knl -o PLUGIN.op1p [--stereo] [--coarse 0,2]

from_knl() converts the image and relocations of a .knl that makes no PC-relative calls into the core (.op1p has
absolute relocations only: ABS32 / HI16 / LO16).
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import reloc as F                                    # noqa: E402

MAGIC, TMAGIC, FORMAT, API = 0x5031504F, 0x5431504F, 1, 1
SYNTH, FX = 0, 1
NO_SCREEN = 0xFFFFFFFF
F_USES_SAMPLE, F_STEREO = 1, 2
IMPORT = 0x80000000
HDR = struct.Struct('<4I16s4I4h4h3I')               # op1p_hdr, 76 bytes
RELOC = struct.Struct('<IIIi')                       # off, type, target, addend
TRAILER = struct.Struct('<4I')                       # magic, bin_off, bin_len, crc32
assert HDR.size == 76


def coarse_bits(knobs):
    return sum(1 << k for k in knobs) << 16


def build(kind, name, image, bss, entry, relocs, imports=(), screen=NO_SCREEN, defaults=(0, 0, 0, 0),
          page2=(0, 0, 0, 0), flags=0, svg=b''):
    """-> .op1p bytes. relocs: (off, type, target, addend) as op1p.h (target | IMPORT for import i)."""
    hdr = HDR.pack(MAGIC, FORMAT, API, kind, name.encode('ascii'), len(image), bss, entry, screen, *defaults,
                   *page2, flags, len(relocs), len(imports))
    binary = hdr + bytes(image) + b''.join(RELOC.pack(*r) for r in relocs) + b''.join(n.encode() + b'\0' for n in imports)
    prefix = b''
    if svg:
        prefix = svg + b'\0'
        prefix += bytes(-len(prefix) % 4)
    return prefix + binary + TRAILER.pack(TMAGIC, len(prefix), len(binary), zlib.crc32(binary) & 0xFFFFFFFF)


def from_knl(data, flags=0, kind=None):
    """a .knl (synth or FX) -> .op1p bytes with the same image, entry and relocations; flags = op1p header flags"""
    p = F.parse(data)
    if p['kind'] not in (F.KIND_SYNTH, F.KIND_FX):
        raise ValueError('.op1p holds synth engines and effects only')
    relocs = []
    for off, typ, sym, addend in p['relocs']:
        if typ == F.R_PCREL24:
            raise ValueError('PC-relative call into the core: .op1p has absolute relocations only')
        target = addend if sym == F.SYM_LOCAL else IMPORT | sym
        relocs.append((off, typ, target, 0 if sym == F.SYM_LOCAL else addend))
    imports = [n[1:] if n.startswith('_') else n for n in p['imports']]   # .op1p names: without the C underscore
    bss = p['load_size'] - p['image_size']                                # bss right after the image
    op1p_kind = (SYNTH if p['kind'] == F.KIND_SYNTH else FX) if kind is None else kind
    return build(op1p_kind, p['type_name'], p['image'], bss, p['entry_offset'], relocs, imports,
                 defaults=p['defaults'], flags=flags)


def parse(data):
    """-> dict: header fields, 'image', 'relocs', 'imports'; ValueError if the trailer or CRC is wrong"""
    magic, bin_off, bin_len, crc = TRAILER.unpack_from(data, len(data) - TRAILER.size)
    if magic != TMAGIC or bin_off + bin_len > len(data) - TRAILER.size:
        raise ValueError('not an .op1p file')
    binary = data[bin_off:bin_off + bin_len]
    if zlib.crc32(binary) & 0xFFFFFFFF != crc:
        raise ValueError('CRC mismatch')
    v = HDR.unpack_from(binary)
    h = dict(zip('magic format api kind name image_size bss_size entry_off screen_off'.split(), v[:9]))
    h['name'] = h['name'].rstrip(b'\0').decode('ascii')
    h['defaults'], h['page2_defaults'] = list(v[9:13]), list(v[13:17])
    h['flags'], n_relocs, n_imports = v[17:20]
    h['image'] = binary[HDR.size:HDR.size + h['image_size']]
    o = HDR.size + h['image_size']
    h['relocs'] = [RELOC.unpack_from(binary, o + i * RELOC.size) for i in range(n_relocs)]
    names = binary[o + n_relocs * RELOC.size:].split(b'\0')
    h['imports'] = [n.decode() for n in names[:n_imports]]
    h['bin_off'] = bin_off
    return h


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('knl')
    ap.add_argument('-o', '--output', required=True)
    ap.add_argument('--stereo', action='store_true', help='set OP1P_F_STEREO (FX with a 16-byte entry)')
    ap.add_argument('--coarse', default='', help='synth knobs turned in 8 steps, e.g. 0,2')
    a = ap.parse_args()
    flags = (F_STEREO if a.stereo else 0) | coarse_bits(int(k) for k in a.coarse.split(',') if k)
    Path(a.output).write_bytes(from_knl(Path(a.knl).read_bytes(), flags))


if __name__ == '__main__':
    main()
