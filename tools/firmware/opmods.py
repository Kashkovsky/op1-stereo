"""Bundled .opmod files (the plugin bridge, kennel synth_sdk/opus/): the workshop's catalog entries with "opmod" ship a
file the author let us redistribute, as content/<name>.opmod beside the .knl files (the bridge reads /yaffs2/content/
and /yaffs2/opus/; a pushed opus/ copy of the same name wins).

Inputs are never in git (an .opmod is the author's file): the builder reads them from OPMOD_DIR, default
firmware/opus/ (git-ignored, like R246), searched recursively. Several copies of one id: the newest manifest version
wins (plan D7, "latest at build time"); equal versions with different bytes are refused. The file is data here:
nothing on the host runs it.

Copyright (C) 2026 Hundekraft. GPL-3.0-or-later.
"""
import os
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAGIC, HDR = 0x444D504F, 0x60
PER_FILE, LFO_STATE = 6144, 20 * 1024        # opus_boot.c PER_FILE, LFO_STATE (kn_foreign_need)
MAX_FILE = 512 * 1024                         # opus.h OPMOD_MAX_FILE


def input_dir():
    return Path(os.environ.get('OPMOD_DIR') or ROOT / 'firmware/opus')


def info(data):
    """An .opmod's header and manifest, checked as the bridge's ol_check starts (magic, format, size, CRC with bytes
    12..15 as 0) -> {id, name, author, version, img, zero, crc, lfo, places, manifest}; ValueError when it isn't one."""
    if len(data) < HDR or struct.unpack_from('<I', data)[0] != MAGIC:
        raise ValueError('not an .opmod file')
    fmt, hdr = struct.unpack_from('<HH', data, 4)
    size, crc = struct.unpack_from('<II', data, 8)
    if fmt != 1 or hdr < HDR:
        raise ValueError('a newer .opmod format')
    if size != len(data):
        raise ValueError('damaged: size')
    if zlib.crc32(data[:12] + b'\0\0\0\0' + data[16:]) != crc:
        raise ValueError('damaged: crc')
    w = struct.unpack_from('<20I', data, 0x10)
    man = data[w[0]:w[0] + w[1]].decode('utf-8', 'replace')
    lines = {}
    for line in man.splitlines():
        k, _, v = line.strip().partition(' ')
        if k and not k.startswith('#'):
            lines.setdefault(k, []).append(v.strip())
    first = lambda k: (lines.get(k) or [''])[0]
    return {'id': first('id'), 'name': first('name'), 'author': first('author'), 'version': first('version'),
            'img': w[3], 'zero': w[4], 'crc': crc, 'places': w[19], 'manifest': lines,
            'lfo': any('lfo' in v for v in lines.get('adds', []))}


def arena(data):
    """The heap-0 arena the bridge counts for this file at boot (opus_boot.c kn_foreign_need): PER_FILE, the image and
    the zero fill each rounded as there, LFO_STATE when the manifest adds an LFO type."""
    i = info(data)
    return PER_FILE + (LFO_STATE if i['lfo'] else 0) + ((i['img'] + 63) & ~31) + ((i['zero'] + 63) & ~31)


def version_key(v):
    out = []
    for part in (v or '0').split('.')[:4]:
        n = ''.join(c for c in part if c.isdigit())
        out.append(int(n) if n else 0)
    return out + [0] * (4 - len(out))


def latest(plugin_id, folder=None):
    """(path, bytes, info) of the newest valid file with this manifest id under folder; None when there is none."""
    best = None
    for path in sorted(Path(folder or input_dir()).rglob('*.opmod')):
        data = path.read_bytes()
        try:
            i = info(data)
        except ValueError:
            continue
        if i['id'] != plugin_id:
            continue
        if best and version_key(i['version']) == version_key(best[2]['version']) and data != best[1]:
            raise ValueError(f'{plugin_id} {i["version"]}: two different files ({best[0]}, {path})')
        if not best or version_key(i['version']) > version_key(best[2]['version']):
            best = (path, data, i)
    return best
