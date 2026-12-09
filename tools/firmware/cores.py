#!/usr/bin/env python3
"""cores.json: every hundekraft core the workshop has published, so a connected OP-1 can be told which version it
runs and its core updated without the original R246 (docs/sysex-update.md "Core patches").

Per release: the running core's identity (release.json `core`, one per variant), the OP1_vdk.ldr that release wrote
(size, CRC-32 and its ops from R246: replace offset/old/new, insert offset/size/blob), the factory DB's digest without
the rows the core writes at boot (runtime.factory_digest) and the base's added (non-plugin) files. The ops are the published manifests' own, so this file adds no firmware
bytes the site didn't already carry. Sizes and CRCs need R246 at build time; the browser never does.

    python3 tools/firmware/cores.py firmware/op1_246.op1 SITE_DIR [--history build/op1-workshop-pages]
"""
import argparse
import json
import re
import subprocess
import sys
import zlib
from pathlib import Path

import runtime as R

LDR = 'OP1_vdk.ldr'
FACTORY = 'content/op1_factory.db'


def ldr_ops(manifest, prefix):
    out = []
    for f in manifest['patched_files']:
        if f['path'] != LDR:
            continue
        for op in f['ops']:
            if op['op'] == 'replace':
                out.append(['r', op['offset'], op['old'], op['new']])
            elif op['op'] == 'insert':
                out.append(['i', op['offset'], op['size'], prefix + op['blob'], op['sha256']])
            elif op['op'] == 'truncate':
                out.append(['t', op['offset']])
            else:
                raise ValueError('Unknown patch operation')
    return out


def entry(original, release, base, variants, read, owned=None):
    """read(path relative to the site) -> bytes. variants: {key: manifest}. owned: (rows, tables) the factory digest
    leaves out (build() passes one set for every release; default: the release's file plugins)."""
    members = R.unpack(original)
    built = R.apply_manifest(members, base, lambda n: read('base/' + n))
    by_base = {m.name: d for m, d in built}
    cores = []
    for key in sorted(variants):
        v = variants[key]
        out = {m.name: d for m, d in R.apply_manifest(built, v, lambda n, k=key: read(f'variants/{k}/' + n))}
        ldr = out[LDR]
        cores.append({'variant': key, 'core': release['variants'][key].get('core', release.get('core')),
                      'ldr': {'size': len(ldr), 'crc': zlib.crc32(ldr),
                              'ops': ldr_ops(base, 'base/') + ldr_ops(v, f'variants/{key}/')}})
    product = release['release'].get('product') or {}
    return {'version': product.get('version'), 'label': product.get('label'), 'release': release['release']['id'],
            'factory': R.factory_digest(by_base[FACTORY], *(owned or (R.boot_owned_types(release['catalog']),))),
            'files': {f['path']: [f['sha256'], f.get('blob')] for f in base['added_files']
                      if not f['path'].endswith(('.knl', '.op1p'))},       # blob None: a copy of an R246 file
            'cores': cores}


def stock(original):
    ldr = {m.name: d for m, d in R.unpack(original)}[LDR]
    return {'version': 'R246', 'label': 'R246', 'release': None, 'factory': None, 'files': {},
            'cores': [{'variant': None, 'core': None, 'ldr': {'size': len(ldr), 'crc': zlib.crc32(ldr), 'ops': []}}]}


def from_site(original, site, owned=None):
    site = Path(site)
    read = lambda p: (site / p).read_bytes()
    release = json.loads(read('release.json'))
    variants = {k: json.loads(read(f'variants/{k}/manifest.json')) for k in release['variants']}
    return entry(original, release, json.loads(read('base/manifest.json')), variants, read, owned)


def version_key(v):
    return tuple(int(x) for x in re.findall(r'\d+', v))


def tagged(pages, before):
    """[(read, release.json)] for every v3.x tag of the Pages checkout older than `before` (the version being built)."""
    tags = subprocess.run(['git', '-C', str(pages), 'tag', '--list', 'v3*'], capture_output=True, text=True,
                          check=True).stdout.split()
    out = []
    for tag in sorted(tags, key=version_key):
        if version_key(tag) >= version_key(before):
            continue
        read = lambda p, t=tag: subprocess.run(['git', '-C', str(pages), 'show', f'{t}:{p}'], capture_output=True,
                                               check=True).stdout
        out.append((read, json.loads(read('release.json'))))
    return out


def from_tags(original, pages, before, owned=None):
    out = []
    for read, release in tagged(pages, before):
        variants = {k: json.loads(read(f'variants/{k}/manifest.json')) for k in release['variants']}
        out.append(entry(original, release, json.loads(read('base/manifest.json')), variants, read, owned))
    return out


def build(original, site, history, rows=None, local=()):
    """rows: the target core's kennel synth_sdk/core_rows.json (parsed), or None for a core without kn_core_rows.h.
    The rows left out of every factory digest are the ones the target core keeps right at boot: its core_rows and
    every release's file plugins (row_ensure / kn_seq_row_ensure, in every 3.x core).
    local: earlier local (unpublished) site folders, for a local test site only: their cores are listed as
    "<version>-local-<release id>" entries marked local, so an OP-1 running one of those test builds updates by patch;
    the release gate leaves them out."""
    release = json.loads((Path(site) / 'release.json').read_bytes())
    version = (release['release'].get('product') or {}).get('version')
    # one set of left-out rows for every entry, so all factory digests in this file compare alike
    owned = set().union(*(R.boot_owned_types(r['catalog']) for _, r in tagged(history, version)),
                        R.boot_owned_types(release['catalog']))
    tables = {'kennel_seq_owned'}
    if rows:
        more, t = R.core_rows(rows)
        owned |= more
        tables |= t
    current = from_site(original, site, (owned, tables))
    extra = []
    for folder in local:
        e = from_site(original, folder, (owned, tables))
        if e['release'] == current['release']:
            continue
        e.update(version=f"{e['version']}-local-{e['release'][:8]}", label=f"{e['label']} (local test build)", local=True)
        extra.append(e)
    return {'schema': 1, 'current': current['version'],
            'releases': [stock(original)] + from_tags(original, history, current['version'], (owned, tables)) + extra +
                        [current]}


FIRST_PATCH = '3.1.4'                     # the first release whose devupd takes core patches (DU_CAP_PATCH)


def gate(data, read, limit=None):
    """The release gate: [(version, variant, target variant, reason)] for every published release since FIRST_PATCH
    that can't get the current one over USB without R246 (runtime.core_update), or whose patch or a sent file is
    over `limit` bytes (release.json plugin_max). Empty: every such OP-1 updates by patch."""
    rel = data['releases']
    target = next(r for r in rel if r['version'] == data['current'])
    out = []
    for r in rel:
        if r is target or r.get('local') or not r['version'] or r['version'] == 'R246' or \
                version_key(r['version']) < version_key(FIRST_PATCH):
            continue
        for c in r['cores']:
            for t in target['cores']:
                files, why = R.core_update(data, t['variant'], {'size': c['ldr']['size'], 'crc': c['ldr']['crc']},
                                           c['core'], read)
                if not why and limit and any(len(b) > limit for _, b in files):
                    why = 'size'
                if why:
                    out.append((r['version'], c['variant'], t['variant'], why))
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument('firmware', type=Path)
    p.add_argument('site', type=Path)
    p.add_argument('--history', type=Path, default=Path(__file__).resolve().parents[2] / 'build/op1-workshop-pages')
    p.add_argument('--core-rows', type=Path, default=Path(__file__).resolve().parents[2] / 'ext/kennel/synth_sdk/core_rows.json',
                   help="the target core's core_rows.json (default: %(default)s; ignored when missing)")
    a = p.parse_args()
    data = build(a.firmware.read_bytes(), a.site, a.history,
                 json.loads(a.core_rows.read_text()) if a.core_rows.exists() else None)
    (a.site / 'cores.json').write_text(json.dumps(data, separators=(',', ':')) + '\n')
    print(', '.join(r['version'] for r in data['releases']))


if __name__ == '__main__':
    sys.exit(main())
