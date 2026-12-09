#!/usr/bin/env python3
"""Reference loader for kennel plugin files (docs/plugin-format.md): check a file, then relocate its image.

    python3 tools/kennel/reloc.py FILE.knl BASE [SYMBOL=ADDR ...] [-o image.bin]

This is the spec the C loader follows: same checks, same order, same results. `parse` refuses anything the
loader must skip; `relocate` returns the image (text, rodata, data, then bss as zeros) as it must sit at BASE.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import re
import struct
import sys
import zlib

MAGIC = b'KNPL'
FORMAT_VERSION = 1
HEADER_SIZE = 144
HEADER = struct.Struct('<4sHHII HBB16sI 4h4h 22I')
EXT_CLAIMS, EXT_AUTHOR, EXT_VERSION = 1, 2, 3          # extension table tags (docs/plugin-format.md)
EXT_BIGBUF = 4                                         # u32 image offset of the op1_bigbuf_t (flag bit 4)
EXT_COST = 5                                           # u32 x 2: declared worst-block cost, bcore packets (information)
# 6: reserved (the randomiser's word layouts, branch rnd-scope)
EXT_SETTINGS = 7                                       # plugin.json "settings": the settings page's rows (settings_table)
BIGBUF = struct.Struct('<6I')                          # magic, version, min, max, ptr, size
BIGBUF_MAGIC, BIGBUF_VERSION, BIGBUF_MAX = 0x42424E4B, 1, 0x80000   # BIGBUF_MAX = kn_mem.h KN_DECL_MAX
assert HEADER.size == HEADER_SIZE
RELOC = struct.Struct('<IBBHi')          # offset, type, reserved, sym, addend
IMPORT = struct.Struct('<I')             # name offset in the string table
NONE = 0xFFFFFFFF
SYM_LOCAL = 0xFFFF

KIND_SYNTH, KIND_FX, KIND_FEATURE = 1, 2, 3
KINDS = {'synth': KIND_SYNTH, 'fx': KIND_FX, 'feature': KIND_FEATURE}
FLAG_USES_SAMPLE, FLAG_PAGE2, FLAG_STEREO, FLAG_INPUT, FLAG_BIGBUF, FLAG_OWN_ENV, FLAG_SUM, FLAG_T2_PAGE = 1, 2, 4, 8, 0x10, 0x20, 0x40, 0x80
FLAG_T2_SWALLOW = 0x100
FLAG_ENG_INPUT, FLAG_T4_PAGE, FLAG_ENG_SERVICE = 0x200, 0x400, 0x800   # synth: op1_engine_ext2_t (40 bytes), op1_plugin.h
FLAG_EXT2 = FLAG_ENG_INPUT | FLAG_T4_PAGE | FLAG_ENG_SERVICE
FLAG_COARSE_SHIFT, FLAG_COARSE_MASK = 16, 0xF0000      # synth: bit 16 + k = knob k in 8 steps ("coarse")
FLAG_COLD = 0x1000                                     # feature: no audio-thread code, loads into the cold tier (kn_load.h)
# kn_load.c kn_cold_imports / cold_words: what a cold file may not import, and the op1_feature_t words that must be 0
COLD_IMPORTS = ('_op1_input_observe', '_op1_bus_insert', '_op1_bus_mod_set', '_op1_tape_insert', '_op1_sampler_register',
                '_op1_drum_synth_register', '_op1_l1_claim', '_op1_countin_register', '_op1_fx_big', '_op1_fx_fast')
COLD_WORDS = {2: 'note_on', 3: 'note_off', 6: 'tick', 7: 'seq', 8: 'lfo', 9: 'drum', 10: 'tape', 14: 'midi_in',
              15: 'note_in', 19: 'midi_raw', 21: 'drum_synth'}
FEATURE_WORDS = 22                                     # op1_feature_t, 88 bytes

R_ABS32, R_HI16, R_LO16, R_PCREL24 = 1, 2, 3, 4
R_NAMES = {R_ABS32: 'ABS32', R_HI16: 'HI16', R_LO16: 'LO16', R_PCREL24: 'PCREL24'}
R_FIELD = {R_ABS32: (0, 4), R_HI16: (0, 2), R_LO16: (0, 2), R_PCREL24: (-2, 4)}   # field start rel. offset, size
PCREL24_MIN, PCREL24_MAX = -(1 << 24), (1 << 24) - 2                                # bytes, even
STUB_SIZE = 12                                   # call stub: P1.L = t; P1.H = t; JUMP (P1); NOP (kn_load.h)

FIELDS = ('magic format_version header_size file_size crc32 api_version kind legacy_order type_name flags '
          'd0 d1 d2 d3 p0 p1 p2 p3 text_size rodata_offset rodata_size data_offset data_size bss_offset '
          'bss_size image_size image_align entry_offset screen_offset image_file_offset reloc_offset '
          'reloc_count import_offset import_count strings_offset strings_size svg_offset svg_size '
          'svg_name ext_offset').split()


class PluginError(Exception):
    """The file is broken or does not fit this core: the loader skips it with this message."""


def crc32(data, crc_at=12):
    """CRC-32 (zlib) over the whole file with the 4 CRC bytes at crc_at taken as zero."""
    return zlib.crc32(data[:crc_at] + b'\0\0\0\0' + data[crc_at + 4:]) & 0xFFFFFFFF


def cstr(buf, off, what):
    end = buf.find(b'\0', off)
    if off >= len(buf) or end < 0:
        raise PluginError(f'{what}: string at {off} runs past the string table')
    try:
        return buf[off:end].decode('ascii', 'strict')
    except UnicodeDecodeError:
        raise PluginError(f'{what}: string at {off} not ASCII') from None


def header_offset(data):
    """0, or for a file that starts with its screen SVG: the 4-byte boundary after the SVG's NUL."""
    if data[:4] == MAGIC:
        if len(data) < 8:                               # magic, version and header size
            raise PluginError('not a kennel plugin (magic)')
        return 0
    end = data.find(b'\0')
    pos = end + 1
    while end >= 0 and data[pos:pos + 2] == b'KV':   # per-panel art chunks (kennel/kn_svgvar.c): 'KV' code 0 | u32 size | text | NUL
        size = struct.unpack_from('<I', data, pos + 4)[0] if pos + 8 <= len(data) else 0
        if data[pos + 3] or size < 10 or pos + size > len(data) or data[pos + size - 1]:
            raise PluginError('screen SVG chunk malformed')
        pos += size
    hoff = (pos + 3) & ~3
    if end < 0 or not data[:1] == b'<' or data[hoff:hoff + 4] != MAGIC or len(data) < hoff + 8:
        raise PluginError('not a kennel plugin (magic)')
    return hoff


def parse_ext(data, off, first):
    """Extension table: {tag: bytes}. Entries u16 tag, u16 length, bytes, padding to 4; tag 0 ends it."""
    if off == 0:
        return {}
    if off % 4 or off < first or off >= len(data):
        raise PluginError('extension table outside the file or misaligned')
    out = {}
    while True:
        if off + 4 > len(data):
            raise PluginError('extension table runs past the file')
        tag, n = struct.unpack_from('<HH', data, off)
        if tag == 0:
            return out
        if off + 4 + n > len(data):
            raise PluginError('extension entry runs past the file')
        val = data[off + 4:off + 4 + n]
        if tag in (EXT_CLAIMS, EXT_AUTHOR, EXT_VERSION):
            if not val or val[-1] != 0 or any(b >= 0x80 for b in val):
                raise PluginError(f'extension {tag}: not NUL-terminated ASCII')
            if tag == EXT_CLAIMS and len(val) > 1 and val[-2] != 0:
                raise PluginError('claims list not double-NUL-terminated')
        if tag == EXT_BIGBUF and (n != 4 or tag in out):
            raise PluginError('bigbuf entry malformed')
        out[tag] = val
        off += 4 + ((n + 3) & ~3)


def parse(data, api_version=None):
    """Check a plugin file and return a dict of its header fields plus image, relocs, imports, svg."""
    hoff = header_offset(data)
    version, header_size = struct.unpack_from('<HH', data, hoff + 4)
    if version != FORMAT_VERSION:
        raise PluginError(f'format version {version} not supported (this loader: {FORMAT_VERSION})')
    if header_size < HEADER_SIZE or len(data) < hoff + header_size:
        raise PluginError('header too short')
    h = dict(zip(FIELDS, HEADER.unpack_from(data, hoff)))
    h['header_offset'] = hoff
    if h['file_size'] != len(data):
        raise PluginError(f'file size {len(data)} != header {h["file_size"]}')
    if crc32(data, hoff + 12) != h['crc32']:
        raise PluginError('CRC mismatch')
    if api_version is not None and h['api_version'] != api_version:
        raise PluginError(f'plugin API {h["api_version"]}, core has {api_version}')
    if h['kind'] not in KINDS.values():
        raise PluginError(f'unknown kind {h["kind"]}')
    if h['legacy_order'] > 31:
        raise PluginError(f'legacy order {h["legacy_order"]} > 31')
    name = h['type_name']
    if b'\0' not in name or name[0] == 0:
        raise PluginError('type name empty or not NUL-terminated')
    try:
        h['type_name'] = name[:name.index(b'\0')].decode('ascii', 'strict')
    except UnicodeDecodeError:
        raise PluginError('type name not ASCII') from None

    def span(off, size, what, align=4):
        if off % align or off + size > len(data) or off < hoff + header_size:
            raise PluginError(f'{what} ({off}+{size}) outside the file or misaligned')
        return data[off:off + size]

    a = h['image_align']
    if a < 4 or a & (a - 1):
        raise PluginError(f'image alignment {a} not a power of two >= 4')
    for k in ('rodata', 'data', 'bss'):
        if h[k + '_offset'] % 4:
            raise PluginError(f'{k} offset misaligned')
    if not (h['text_size'] <= h['rodata_offset'] <= h['rodata_offset'] + h['rodata_size'] <= h['data_offset']
            <= h['data_offset'] + h['data_size'] == h['image_size'] <= h['bss_offset']):
        raise PluginError('section layout out of order')
    total = h['bss_offset'] + h['bss_size']
    if total > 0xFFFFFFFF:                              # as kn_load.c: addresses are 32-bit
        raise PluginError('plugin too large')
    h['load_size'] = total
    h['image'] = span(h['image_file_offset'], h['image_size'], 'image')
    strings = span(h['strings_offset'], h['strings_size'], 'strings', 1)
    if strings and strings[-1] != 0:
        raise PluginError('string table not NUL-terminated')
    imports = span(h['import_offset'], h['import_count'] * IMPORT.size, 'imports')
    h['imports'] = [cstr(strings, IMPORT.unpack_from(imports, i * 4)[0], 'import')
                    for i in range(h['import_count'])]
    raw = span(h['reloc_offset'], h['reloc_count'] * RELOC.size, 'relocations')
    relocs = []
    for i in range(h['reloc_count']):
        off, typ, res, sym, addend = RELOC.unpack_from(raw, i * RELOC.size)
        if typ not in R_NAMES or res:
            raise PluginError(f'relocation {i}: unknown type {typ}')
        start, size = R_FIELD[typ]
        if off + start < 0 or off + start + size > h['image_size'] or (off + start) % 2:
            raise PluginError(f'relocation {i}: offset {off:#x} outside the image')
        if sym == SYM_LOCAL:
            if typ == R_PCREL24:
                raise PluginError(f'relocation {i}: local PCREL24 (must be resolved by the packer)')
            if not 0 <= addend <= total:
                raise PluginError(f'relocation {i}: target {addend:#x} outside the plugin')
        elif sym >= h['import_count']:
            raise PluginError(f'relocation {i}: import {sym} out of range')
        relocs.append((off, typ, sym, addend))
    if h['flags'] & ~(FLAG_USES_SAMPLE | FLAG_PAGE2 | FLAG_STEREO | FLAG_INPUT | FLAG_BIGBUF | FLAG_OWN_ENV | FLAG_SUM | FLAG_T2_PAGE |
                      FLAG_T2_SWALLOW | FLAG_EXT2 | FLAG_COARSE_MASK | FLAG_COLD):
        raise PluginError('unknown plugin flags')
    if h['flags'] & FLAG_COLD and h['kind'] != KIND_FEATURE:
        raise PluginError('cold flag requires feature kind')
    if h['flags'] & FLAG_COARSE_MASK and h['kind'] != KIND_SYNTH:
        raise PluginError('coarse knobs require synth kind')
    if h['flags'] & FLAG_INPUT and (h['kind'] != KIND_SYNTH or h['flags'] & FLAG_USES_SAMPLE):
        raise PluginError('input flag requires nonsampler synth')
    if h['flags'] & FLAG_INPUT and h['entry_offset'] + 32 > h['image_size']:
        raise PluginError('input entry object truncated')
    if h['flags'] & FLAG_OWN_ENV and (h['kind'] != KIND_SYNTH or h['flags'] & (FLAG_USES_SAMPLE | FLAG_INPUT)):
        raise PluginError('own envelope requires nonsampler, noninput synth')
    if h['flags'] & FLAG_OWN_ENV and h['entry_offset'] + 20 > h['image_size']:
        raise PluginError('own envelope entry object truncated')
    if h['flags'] & FLAG_SUM and (h['kind'] != KIND_SYNTH or h['flags'] & (FLAG_USES_SAMPLE | FLAG_INPUT)):
        raise PluginError('sum block requires nonsampler, noninput synth')
    if h['flags'] & FLAG_SUM and h['entry_offset'] + 24 > h['image_size']:
        raise PluginError('sum block entry object truncated')
    if h['flags'] & FLAG_T2_PAGE and not h['flags'] & FLAG_OWN_ENV:
        raise PluginError('t2 page requires own envelope')
    if h['flags'] & FLAG_T2_PAGE and h['entry_offset'] + 28 > h['image_size']:
        raise PluginError('t2 page entry object truncated')
    if h['flags'] & FLAG_T2_SWALLOW and not h['flags'] & FLAG_T2_PAGE:
        raise PluginError('t2 swallow requires t2 page')
    if h['flags'] & FLAG_EXT2 and (h['kind'] != KIND_SYNTH or h['flags'] & (FLAG_USES_SAMPLE | FLAG_INPUT)):
        raise PluginError('engine hooks require nonsampler, noninput synth')
    if h['flags'] & FLAG_EXT2 and h['entry_offset'] + 40 > h['image_size']:
        raise PluginError('engine hooks entry object truncated')
    if h['flags'] & FLAG_STEREO and h['kind'] != KIND_FX:
        raise PluginError('stereo flag requires FX kind')
    h['relocs'] = relocs
    for k in ('entry_offset', 'screen_offset'):
        if h[k] != NONE and (h[k] >= total or h[k] % 4):
            raise PluginError(f'{k} {h[k]:#x} outside the plugin')
    if h['entry_offset'] == NONE:
        raise PluginError('no entry object')
    entry_size = 84 if h['kind'] == KIND_FEATURE else 16 if h['kind'] == KIND_SYNTH else 12
    if h['entry_offset'] + entry_size > h['image_size']:
        raise PluginError('entry object truncated')
    if h['screen_offset'] != NONE and h['screen_offset'] + 8 > h['image_size']:
        raise PluginError('screen object truncated')
    if h['flags'] & FLAG_STEREO and h['entry_offset'] + 16 > h['image_size']:
        raise PluginError('stereo entry object truncated')
    if h['svg_offset'] or h['svg_name'] != NONE:     # reserved
        raise PluginError('reserved svg fields not 0 / none')
    if bool(hoff) != bool(h['svg_size']) or (hoff and (not h['svg_size'] <= hoff or data[h['svg_size'] - 1] != 0)):
        raise PluginError('svg prefix does not match the header')
    h['svg'] = data[:h['svg_size'] - 1] if hoff else b''   # the file starts with the SVG text and its NUL
    h['ext'] = parse_ext(data, h['ext_offset'], hoff + header_size)
    h['claims'] = [c.decode('ascii') for c in h['ext'].get(EXT_CLAIMS, b'').split(b'\0') if c]
    c = h['ext'].get(EXT_COST, b'')                     # declared cost: any other length is ignored, never refused
    h['cost'] = list(struct.unpack('<II', c)) if len(c) == 8 else [0, 0]
    h['bigbuf'] = None                                  # declared pool buffer (kn_load.c, same checks and order)
    if bool(h['flags'] & FLAG_BIGBUF) != (EXT_BIGBUF in h['ext']):
        raise PluginError('bigbuf flag and descriptor disagree')
    if h['flags'] & FLAG_BIGBUF:
        bd, = struct.unpack('<I', h['ext'][EXT_BIGBUF])
        if bd % 4 or bd < h['data_offset'] or bd + BIGBUF.size > h['image_size']:
            raise PluginError('bigbuf descriptor outside .data or misaligned')
        magic, version, mn, mx, ptr, size = BIGBUF.unpack_from(h['image'], bd)
        if magic != BIGBUF_MAGIC or version != BIGBUF_VERSION:
            raise PluginError('bigbuf descriptor magic or version')
        if mn > mx or not mx:
            raise PluginError('bigbuf min > max or max 0')
        if mn > BIGBUF_MAX:
            raise PluginError('bigbuf min larger than 512 KB')
        if ptr or size:
            raise PluginError('bigbuf ptr / size not 0 in the file')
        if any(off + 4 > bd and off < bd + BIGBUF.size + 2 for off, *_ in relocs):
            raise PluginError('relocation inside the bigbuf descriptor')
        h['bigbuf'] = {'offset': bd, 'min': mn, 'max': mx}
    h['defaults'] = [h.pop(f'd{i}') for i in range(4)]
    h['page2_defaults'] = [h.pop(f'p{i}') for i in range(3)] if h['flags'] & FLAG_PAGE2 else None
    h['coarse'] = [k for k in range(4) if h['flags'] >> (FLAG_COARSE_SHIFT + k) & 1]
    h.pop('p3')
    return h


def cold_problem(plugin, image=None):
    """kn_load.c kn_cold_err: None if a cold file keeps the cold rules (or isn't cold), else why the loader refuses it.
    image: the relocated image (relocate()), whose op1_feature_t at entry_offset is checked; None: the file's own image,
    where a word counts as set when it is nonzero or a relocation writes it (the packer's check, no exports needed)."""
    if not plugin['flags'] & FLAG_COLD:
        return None
    if plugin['kind'] != KIND_FEATURE:
        return 'cold flag requires feature kind'
    bad = [n for n in plugin['imports'] if n in COLD_IMPORTS]
    if bad:
        return f'cold file imports an audio-thread service ({", ".join(bad)})'
    e = plugin['entry_offset']
    if e + 4 * FEATURE_WORDS > plugin['image_size']:
        return 'cold feature entry truncated'
    img = plugin['image'] if image is None else image
    written = {r[0] for r in plugin['relocs']} if image is None else set()
    set_ = [n for w, n in COLD_WORDS.items()
            if struct.unpack_from('<I', img, e + 4 * w)[0] or e + 4 * w in written]
    if set_:
        return f'cold file has audio-thread code ({", ".join(set_)})'
    return None


def relocate(plugin, base, exports, stubs=False):
    """Image (load_size bytes) placed at `base`; exports maps import names to core addresses.
    stubs (kn_relocate_far, docs/plugin-format.md "Call stubs"): a PCREL24 into the core out of reach from `base` goes to
    a 12-byte stub after the image (from the first 4-byte boundary at or after load_size, one per distinct target in the
    order first needed) that jumps there absolutely; the result is then longer than load_size."""
    if base % plugin['image_align']:
        raise PluginError(f'base {base:#x} not aligned to {plugin["image_align"]}')
    addrs = []
    for name in plugin['imports']:
        if name not in exports:
            raise PluginError(f'import {name} not exported by the core')
        addrs.append(exports[name])
    img = bytearray(plugin['image']) + bytes(plugin['load_size'] - plugin['image_size'])
    s0, targets = (plugin['load_size'] + 3) & ~3, []
    for off, typ, sym, addend in plugin['relocs']:
        v = (base + addend if sym == SYM_LOCAL else addrs[sym] + addend) & 0xFFFFFFFF
        if typ == R_ABS32:
            struct.pack_into('<I', img, off, v)
        elif typ == R_HI16:
            struct.pack_into('<H', img, off, v >> 16)
        elif typ == R_LO16:
            struct.pack_into('<H', img, off, v & 0xFFFF)
        else:                                            # off = second halfword of a 32-bit CALL / JUMP.L
            pc = base + off - 2
            d = v - pc
            if stubs and not d % 2 and not PCREL24_MIN <= d <= PCREL24_MAX:
                if v not in targets:
                    targets.append(v)
                d = base + s0 + STUB_SIZE * targets.index(v) - pc
            if d % 2 or not PCREL24_MIN <= d <= PCREL24_MAX:
                raise PluginError(f'PCREL24 at {off:#x}: {plugin["imports"][sym]} out of reach from {pc:#x}')
            d = (d >> 1) & 0xFFFFFF
            hw = struct.unpack_from('<H', img, off - 2)[0]
            struct.pack_into('<HH', img, off - 2, (hw & 0xFF00) | (d >> 16), d & 0xFFFF)
    if plugin['flags'] & FLAG_STEREO:
        end = base + plugin['text_size']
        if end > 0x100000000:
            raise PluginError('stereo text address overflow')
        for offset in (0, 4, 12):
            ptr, = struct.unpack_from('<I', img, plugin['entry_offset'] + offset)
            if not ptr or ptr & 1 or not base <= ptr or ptr + 2 > end:
                raise PluginError('stereo callback outside plugin text')
    if plugin['flags'] & FLAG_INPUT:
        end = base + plugin['text_size']
        for offset in (0, 4, 16, 20, 24):
            ptr, = struct.unpack_from('<I', img, plugin['entry_offset'] + offset)
            if offset == 24 and not ptr: continue
            if not ptr or ptr & 1 or not base <= ptr or ptr + 2 > end:
                raise PluginError('input callback outside plugin text')
    if targets:
        img += bytes(s0 - plugin['load_size'])
        for v in targets:
            img += struct.pack('<6H', 0xE109, v & 0xFFFF, 0xE149, v >> 16, 0x0051, 0)
    return bytes(img)


def main(argv):
    out = None
    if '-o' in argv:
        i = argv.index('-o')
        out = argv[i + 1]
        argv = argv[:i] + argv[i + 2:]
    if len(argv) < 2:
        sys.exit(__doc__)
    p = parse(open(argv[0], 'rb').read())
    exports = {k: int(v, 0) for k, v in (a.split('=', 1) for a in argv[2:])}
    img = relocate(p, int(argv[1], 0), exports)
    kind = {v: k for k, v in KINDS.items()}[p['kind']]
    print(f'{p["type_name"]} ({kind}, order {p["legacy_order"]}): image {p["image_size"]} + bss {p["bss_size"]}, '
          f'{len(p["relocs"])} relocations, imports {", ".join(p["imports"]) or "none"}')
    if out:
        open(out, 'wb').write(img)


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except PluginError as e:
        sys.exit(f'error: {e}')


# ---- plugin.json "settings" (docs/plugin-format.md "Settings table"; kennel/kn_setpage.c reads it) ----
SET_TYPES = {'onoff': 1, 'choice': 2, 'number': 3}
SET_RESTART, SET_DIAG, SET_HIDDEN = 1, 2, 4
SET_FONT = set('ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -+/.:#%_,')
SET_ID = re.compile(r'^[a-z0-9_]{1,15}$')


def _font(s, mx, what):
    if not isinstance(s, str) or not s or len(s) > mx or set(s) - SET_FONT:
        raise ValueError(f'{what} {s!r}: 1..{mx} characters of A-Z 0-9 space - + / . : # % _ , (capitals only)')


def _i32(v, what):
    if not isinstance(v, int) or isinstance(v, bool) or not -2**31 <= v < 2**31:
        raise ValueError(f'{what}: an int32')
    return v


def settings_table(name, rows, title=None):
    """plugin.json "settings" (a list; null = an empty slot) -> the packed table (bytes). ValueError when invalid.
    Format: u8 version 1, u8 entries, title NUL; per entry u8 type (0 empty), u8 flags, u8 choices, u8 push (index
    + 1, 0 none), i32 default, min, max, step, u32 mask, then id, label, key, unit (NUL-terminated), then per choice
    its label (NUL-terminated) and value (i32). All little-endian, unaligned."""
    if not isinstance(rows, list) or not 1 <= len(rows) <= 16:
        raise ValueError('"settings": a list of 1..16 entries')
    if title is not None:
        _font(title, 14, 'title')
    ids = {r['id']: i for i, r in enumerate(rows) if isinstance(r, dict) and 'id' in r}
    pushed = {r['push'] for r in rows if isinstance(r, dict) and 'push' in r}
    out = bytearray([1, len(rows)]) + (title or '').encode('ascii') + b'\0'
    keys = {}
    slots = 0
    allowed = {'id', 'label', 'type', 'default', 'choices', 'min', 'max', 'step', 'unit', 'key', 'mask', 'restart',
               'only', 'push', 'help'}
    for i, r in enumerate(rows):
        if r is None:
            slots += 1
            out += bytes(24) + b'\0\0\0\0'
            continue
        if not isinstance(r, dict) or set(r) - allowed:
            raise ValueError(f'setting {i}: unknown fields {sorted(set(r) - allowed) if isinstance(r, dict) else r!r}')
        sid = r.get('id', '')
        if not SET_ID.match(sid):
            raise ValueError(f'setting {i}: id {sid!r} must be [a-z0-9_], 1..15 characters')
        if list(ids).count(sid) != 1 or ids[sid] != i:
            raise ValueError(f'setting {sid}: id used twice')
        typ = SET_TYPES.get(r.get('type'))
        if not typ:
            raise ValueError(f'setting {sid}: type must be onoff, choice or number')
        _font(r.get('label'), 12, f'setting {sid}: label')
        key = r.get('key', sid)
        if not SET_ID.match(key):
            raise ValueError(f'setting {sid}: key {key!r} must be [a-z0-9_], 1..15 characters')
        if len(name) + 1 + len(key) > 31:
            raise ValueError(f'setting {sid}: "{name}.{key}" is longer than 31 characters')
        mask = r.get('mask', 0)
        if not isinstance(mask, int) or not 0 <= mask < 2**32:
            raise ValueError(f'setting {sid}: mask must be a u32')
        flags = (SET_RESTART if r.get('restart') else 0) | (SET_DIAG if r.get('only') == 'diag' else 0)
        if r.get('only') not in (None, 'diag'):
            raise ValueError(f'setting {sid}: only must be "diag"')
        hidden = sid in pushed
        if hidden:
            flags |= SET_HIDDEN
            if typ != 1:
                raise ValueError(f'setting {sid}: a push target must be onoff')
        else:
            slots += 1
        unit = r.get('unit', '')
        if unit:
            if typ != 3:
                raise ValueError(f'setting {sid}: unit is for numbers')
            _font(unit, 3, f'setting {sid}: unit')
        if 'help' in r and (not isinstance(r['help'], str) or len(r['help']) > 120):
            raise ValueError(f'setting {sid}: help is text of 120 characters at most')
        push = 0
        if 'push' in r:
            p = ids.get(r['push'])
            if p is None or p == i or typ == 1 or not isinstance(rows[p], dict) or rows[p].get('type') != 'onoff' or 'push' in rows[p]:
                raise ValueError(f'setting {sid}: push must name an onoff setting of this plugin')
            push = p + 1
        d = _i32(r.get('default', 0), f'setting {sid}: default')
        mn = mx = 0
        st = 1
        choices = b''
        nch = 0
        if typ == 1:
            mx = 1
            if d not in (0, 1):
                raise ValueError(f'setting {sid}: an onoff default is 0 or 1')
            bits = (mask or 1) if d else 0
        elif typ == 2:
            ch = r.get('choices')
            if not isinstance(ch, list) or not 2 <= len(ch) <= 8:
                raise ValueError(f'setting {sid}: 2..8 choices')
            vals = []
            for k, c in enumerate(ch):
                if not isinstance(c, dict) or set(c) - {'label', 'value'}:
                    raise ValueError(f'setting {sid}: choice {k} is {{label, value}}')
                _font(c.get('label'), 10, f'setting {sid}: choice label')
                v = _i32(c.get('value', k), f'setting {sid}: choice value')
                if mask and v & ~mask & 0xFFFFFFFF:
                    raise ValueError(f'setting {sid}: choice value {v} outside the mask')
                vals.append(v)
                choices += c['label'].encode('ascii') + b'\0' + struct.pack('<i', v)
            if len(set(vals)) != len(vals) or d not in vals:
                raise ValueError(f'setting {sid}: choice values must differ and the default must be one of them')
            nch = len(ch)
            bits = d
        else:
            if mask:
                raise ValueError(f'setting {sid}: a number takes no mask')
            mn, mx = _i32(r.get('min', 0), f'setting {sid}: min'), _i32(r.get('max', 0), f'setting {sid}: max')
            st = _i32(r.get('step', 1), f'setting {sid}: step')
            if st < 1 or mn >= mx or (mx - mn) // st > 64 or not mn <= d <= mx:
                raise ValueError(f'setting {sid}: min < max, step >= 1, at most 64 steps, default inside')
            bits = d
        vals = [c['label'] for c in r['choices']] if typ == 2 else ['OFF'] if typ == 1 else [f'{mn}{unit}', f'{mx}{unit}']
        tag = rows[push - 1]['label'] if push else ''
        if len(r['label']) + 1 + max(map(len, vals)) + (len(tag) + 1 if tag else 0) > 22:
            raise ValueError(f'setting {sid}: the label, a space and the longest value' + (' with its push tag' if tag else '')
                             + ' take more than 22 characters (one line on the page)')
        if key in keys:
            other = keys[key]
            if not mask or not other or mask & other:
                raise ValueError(f'setting {sid}: key {key!r} shared without masks that do not overlap')
            keys[key] |= mask
        else:
            keys[key] = mask
        out += struct.pack('<BBBBiiiiI', typ, flags, nch, push, d, mn, mx, st, mask)
        out += b'\0'.join(x.encode('ascii') for x in (sid, r['label'], key, unit)) + b'\0' + choices
    if slots > 8:
        raise ValueError('"settings": at most 8 rows (2 pages), push targets not counted')
    return bytes(out)


def settings_decode(tab):
    """The packed table -> {'title', 'rows': [{id, label, type, key, default, choices: [(label, value)], min, max,
    step, unit, mask, restart, diag, push}] or None for an empty slot} (release.py, tests)."""
    if len(tab) < 3 or tab[0] != 1:
        raise ValueError('settings table version')
    n, o = tab[1], 2
    def cstr():
        nonlocal o
        e = tab.index(b'\0', o)
        s, o = tab[o:e].decode('ascii'), e + 1
        return s
    title = cstr()
    rows = []
    names = {v: k for k, v in SET_TYPES.items()}
    for _ in range(n):
        typ, flags, nch, push, d, mn, mx, st, mask = struct.unpack_from('<BBBBiiiiI', tab, o)
        o += 24
        sid, label, key, unit = cstr(), cstr(), cstr(), cstr()
        ch = []
        for _ in range(nch):
            lb = cstr()
            ch.append((lb, struct.unpack_from('<i', tab, o)[0]))
            o += 4
        rows.append(None if not typ else {'id': sid, 'label': label, 'type': names.get(typ, '?'), 'key': key,
                                          'default': d, 'choices': ch, 'min': mn, 'max': mx, 'step': st, 'unit': unit,
                                          'mask': mask, 'restart': bool(flags & SET_RESTART),
                                          'diag': bool(flags & SET_DIAG), 'hidden': bool(flags & SET_HIDDEN),
                                          'push': push - 1 if push else None})
    return {'title': title, 'rows': rows}
