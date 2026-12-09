#!/usr/bin/env python3
"""Check an OP-1 L1 dump (kn_l1dump.bin, docs/stereo/l1-dump.md) and split it into raw .bin files.

    tools/stereo/l1dump_check.py kn_l1dump.bin            # check, then write kn_l1dump.ffa00000.bin and .ff800000.bin
    tools/stereo/l1dump_check.py kn_l1dump.bin --check    # check only

Exit status 0: magic, version, header CRC, length and every section's CRC-32 are right; 1 otherwise (nothing written).
The dump and the files made from it are R246 code: never commit them (.gitignore has kn_l1dump*.bin)."""
import argparse, struct, sys, zlib
from pathlib import Path

MAGIC = b'KNL1DUMP'
NAMES = {0xFFA00000: 'L1 code (DTEST)', 0xFF800000: 'L1 data A, SRAM half'}
L1RT = {0: 'not run', 1: 'written', 2: 'refused: firmware differs', 3: 'refused: audio running', 4: 'read-back failed'}


def parse(data):
    """-> (notes, [(addr, length, payload bytes)]); raises ValueError on any mismatch"""
    if len(data) < 24 or data[:8] != MAGIC:
        raise ValueError('no KNL1DUMP magic: not a dump, or the dump was cut short')
    version, n, notes = struct.unpack_from('<III', data, 8)
    if version != 1:
        raise ValueError(f'format version {version}, this script reads 1')
    head = 24 + 12 * n
    if n == 0 or n > 16 or len(data) < head:
        raise ValueError(f'{n} sections: header damaged')
    if struct.unpack_from('<I', data, head - 4)[0] != zlib.crc32(data[:head - 4]):
        raise ValueError('header CRC-32 wrong: header damaged')
    secs, at = [], head
    for i in range(n):
        addr, length, crc = struct.unpack_from('<III', data, 20 + 12 * i)
        body = data[at:at + length]
        if len(body) != length:
            raise ValueError(f'section {i} at {addr:#010x}: {len(body)} of {length} bytes: file cut short')
        if zlib.crc32(body) != crc:
            raise ValueError(f'section {i} at {addr:#010x}: CRC-32 {zlib.crc32(body):#010x}, header says {crc:#010x}: damaged copy')
        secs.append((addr, length, body))
        at += length
    if at != len(data):
        raise ValueError(f'{len(data) - at} bytes after the last section')
    return notes, secs


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dump', type=Path)
    ap.add_argument('--check', action='store_true', help='check only, write nothing')
    a = ap.parse_args()
    try:
        notes, secs = parse(a.dump.read_bytes())
    except (OSError, ValueError) as e:
        print(f'{a.dump}: BAD: {e}')
        return 1
    print(f'{a.dump}: OK, {len(secs)} sections')
    print(f'  L1 patches at boot: {L1RT.get(notes & 0xFF, notes & 0xFF)}; L1 decimator state {notes >> 8 & 0xFF} '
          f'(1 installed at 0xFFA005D4); STEFAN {"on: its CALLs at 0xFFA0217A / 0xFFA02DCA" if notes >> 16 & 1 else "off"}')
    for addr, length, body in secs:
        line = f'  {addr:#010x}..{addr + length:#010x}  {length:6d} bytes  crc {zlib.crc32(body):#010x}  {NAMES.get(addr, "")}'
        if not a.check:
            out = a.dump.with_name(f'{a.dump.stem}.{addr:08x}.bin')
            out.write_bytes(body)
            line += f'  -> {out}'
        print(line)
    return 0


if __name__ == '__main__':
    sys.exit(main())
