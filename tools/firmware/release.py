#!/usr/bin/env python3
"""Build the published workshop site: release data for every bundle configuration plus the web app.

    python3 tools/firmware/release.py firmware/op1_246.op1 --output build/workshop-release
    ... --version 3.2   a candidate with its own product version (default: builder.PRODUCT_VERSION)

The output directory must not exist. It is the complete Pages tree: compare it with the Pages checkout
(`diff -r --exclude .git`) and copy it there only when publishing is requested. Never point --output at the
Pages checkout.

The retired ports are not part of the site (owner 2026-11-18): archive_site.py builds them into the private repo's retired-plugins/.

Configurations: every synth/effect/preset-cap combination with the utilities either all on or all off. Every
plugin file is chosen at patch time (runtime.variant_config / patch), so the release holds only the variants those
fold to. op1r's own synths/effects are chosen at patch time in the browser (config "hidden"), so they need no
variants. The release identity comes from builder.release_identity;
this script only selects configurations and adds web/firmware, so editing it does not change the release id.
"""
import argparse
from pathlib import Path
import shutil
import struct
import sys
import zlib

import builder as B
import cores

BASE = B.RELEASED_BASE


def bundle_configs(catalog):
    utilities = [f['id'] for f in catalog['utilities']]
    for config in B.all_configs(catalog):
        if config.get('utilities', []) in ([], utilities):
            yield config


def feature_metadata(read, address):
    """Read the API-1 feature ABI from a target image, including its actual exclusive claims."""
    api, priority, name = struct.unpack('<HHI', read(address, 8))
    if api != 1:
        raise ValueError(f'Unsupported feature API {api}')

    def string(ptr):
        out = bytearray()
        for i in range(512):
            c = read(ptr + i, 1)
            if c == b'\0':
                return out.decode('ascii')
            out.extend(c)
        raise ValueError('Unterminated feature metadata string')

    claims = []
    pointer, = struct.unpack('<I', read(address + 64, 4))
    if pointer:
        for i in range(256):
            claim, = struct.unpack('<I', read(pointer + i * 4, 4))
            if not claim:
                break
            claims.append(string(claim))
        else:
            raise ValueError('Unterminated feature claims')
    return {'name': string(name), 'kind': 'feature', 'claims': claims,
            'claimsKnown': True, 'priority': priority}


def image_reader(image, base=0):
    def read(address, size):
        offset = address - base
        if offset < 0 or offset + size > len(image):
            raise ValueError('Feature metadata points outside its image')
        return image[offset:offset + size]
    return read


def settings_rows(loader, tab):
    """Extension tag 7 (plugin.json "settings") as the workshop lists it: [{label, type, choices, default, restart,
    push}], read from the actual file. A table the device would refuse gives no rows."""
    try:
        rows = loader.settings_decode(bytes(tab))['rows']
    except (ValueError, IndexError, struct.error):
        return []
    out = []
    for r in rows:
        if not r or r['hidden'] or r['diag']:
            continue
        if r['type'] == 'onoff':
            choices, default = ['OFF', 'ON'], 'ON' if r['default'] else 'OFF'
        elif r['type'] == 'choice':
            choices = [c for c, _ in r['choices']]
            default = next((c for c, v in r['choices'] if v == r['default']), choices[0])
        else:
            choices, default = [f"{r['min']}{r['unit']}", f"{r['max']}{r['unit']}"], f"{r['default']}{r['unit']}"
        push = rows[r['push']]['label'] if r['push'] is not None and rows[r['push']] else None
        out.append({'label': r['label'], 'type': r['type'], 'choices': choices, 'default': default,
                    'restart': r['restart'], 'push': push})
    return out


def plugin_metadata(data, loader, file_name=None):
    """The extension is advisory; runtime feature claims and priority come from the entry object."""
    plugin = loader.parse(data, api_version=1)
    canonical = Path(file_name).stem if file_name else plugin['type_name'].replace(' ', '_')
    if canonical == 'drum+':
        canonical = 'drumplus'
    info = {'name': canonical, 'savedName': plugin['type_name'], 'kind': {1: 'synth', 2: 'fx', 3: 'feature'}[plugin['kind']],
            'claims': [], 'claimsKnown': True, 'priority': None, 'source': 'knl'}
    if 'load_size' in plugin:                  # its plugin arena need (builder.file_arena; app.js pluginArena sums them)
        info['arena'], info['artCache'] = B.Builder.file_arena(plugin)
    tab = plugin.get('ext', {}).get(getattr(loader, 'EXT_SETTINGS', -1))
    if tab:                                    # its rows on the settings page (extension tag 7; app.js shows them)
        info['settings'] = settings_rows(loader, tab)
    if plugin['kind'] == loader.KIND_FEATURE:
        image = bytearray(plugin['image'])
        base = 0x10000000  # distinguish relocated local pointers from unrelocated numeric offsets
        # Only local pointer relocations are needed to read identity/claims. External imports are callbacks,
        # and must never be followed as if they were strings in this plugin.
        pointers = {off: (sym, addend) for off, typ, sym, addend in plugin['relocs'] if typ == loader.R_ABS32}
        for off, (sym, addend) in pointers.items():
            if sym == loader.SYM_LOCAL:
                struct.pack_into('<I', image, off, base + addend)
        read_image = image_reader(image, base)
        def read(address, size):
            if any(address <= base + off < address + size and sym != loader.SYM_LOCAL
                   for off, (sym, _) in pointers.items()):
                raise ValueError('Feature metadata refers to an external import')
            return read_image(address, size)
        info.update(feature_metadata(read, base + plugin['entry_offset']))
        if info['name'] != canonical:
            raise ValueError('Feature object and plugin file names differ')
    return info


def builtin_metadata(elf):
    """Defined FEATURE_* symbols in this exact linked ELF, never a source-tree builtin guess."""
    data = elf.read_bytes()
    if data[:6] != b'\x7fELF\x01\x01':
        raise ValueError('Expected ELF32 little-endian target core')
    shoff, = struct.unpack_from('<I', data, 32)
    entsize, count = struct.unpack_from('<HH', data, 46)
    sections = [struct.unpack_from('<10I', data, shoff + i * entsize) for i in range(count)]
    def read(address, size):
        for section in sections:
            _, typ, flags, addr, off, length, *_ = section
            if typ != 8 and flags & 2 and addr <= address and address + size <= addr + length:
                return data[off + address - addr:off + address - addr + size]
        raise ValueError('Builtin metadata points outside the linked core')
    out = []
    for section in sections:
        if section[1] != 2:
            continue
        strings = sections[section[6]]
        for offset in range(section[4], section[4] + section[5], section[9]):
            name, address, _, _, _, index = struct.unpack_from('<IIIBBH', data, offset)
            start = strings[4] + name
            symbol = data[start:data.index(b'\0', start)].decode('ascii')
            if index and address and symbol.startswith('_FEATURE_'):
                out.append({**feature_metadata(read, address), 'source': 'builtin'})
    return sorted(out, key=lambda item: item['name'])


def core_identity(elf):
    """Inventory's exact .text/.rodata range, so plugin management can check without R246."""
    data = elf.read_bytes()
    if data[:6] != b'\x7fELF\x01\x01':
        raise ValueError('Expected ELF32 little-endian target core')
    shoff, = struct.unpack_from('<I', data, 32)
    entsize, count = struct.unpack_from('<HH', data, 46)
    sections = [struct.unpack_from('<10I', data, shoff + i * entsize) for i in range(count)]
    end = None
    for section in sections:
        if section[1] != 2:
            continue
        strings = sections[section[6]]
        for offset in range(section[4], section[4] + section[5], section[9]):
            name, address, _, _, _, index = struct.unpack_from('<IIIBBH', data, offset)
            start = strings[4] + name
            if index and data[start:data.index(b'\0', start)] == b'__core_ro_end':
                end = address
    start = 0x01E00000
    if end is None or not start < end < 0x01EC0000:
        raise ValueError('Target core identity range is missing or invalid')
    image = bytearray(end - start)
    covered = bytearray(end - start)
    for _, typ, flags, addr, offset, length, *_ in sections:
        lo, hi = max(start, addr), min(end, addr + length)
        if typ != 8 and flags & 2 and hi > lo:
            image[lo-start:hi-start] = data[offset+lo-addr:offset+hi-addr]
            covered[lo-start:hi-start] = b'\1' * (hi-lo)
    if not all(covered):
        raise ValueError('Target core identity has unloaded gaps')
    return {'start': start, 'len': len(image), 'crc': zlib.crc32(image)}


def release_plugin_metadata(builder):
    """All file choices plus builtins from the generated target; fail closed on incomplete metadata."""
    loader = B.module('release_knl_loader', B.ROOT / builder.profile['source'] / 'tools/kennel/reloc.py')
    generated = builder.generated
    files = []
    for path in sorted((generated / 'files').glob('*.knl')):
        files.append({**plugin_metadata(path.read_bytes(), loader, path.name), 'path': 'content/' + path.name,
                      'packed': B.R.packed_size(path.read_bytes())})   # its share of the updater package (package_terms)
    for name, data in sorted(getattr(builder, 'opmod_data', {}).items()):   # bundled .opmod files (the plugin bridge)
        i = builder.opmod_info[name]
        files.append({'name': 'content/' + name, 'savedName': i['id'], 'kind': 'foreign', 'claims': [], 'claimsKnown': True,
                      'priority': None, 'source': 'foreign', 'version': i['version'], 'author': i['author'],
                      'foreignArena': B.OPM.arena(data), 'path': 'content/' + name, 'packed': B.R.packed_size(data)})
    if not files:
        raise ValueError('Kennel target has no plugin files')
    return {'schema': 1, 'complete': True, 'plugins': files,
            'builtins': builtin_metadata(generated / 'synth_sdk/build/synth.elf')}


def package_terms(builder, configs):
    """release.json 'package': the workshop's estimate of the updater package (app.js packageEstimate, before the build
    refuses at runtime.MAX_PACKAGE). The largest variant with all its files: base = its package without the .knl
    files, ratio = what the files add over the sum of their own packed sizes (packed together they come out a little
    smaller). A selection's estimate is base + ratio x the sum of its files' 'packed' (plugin_metadata)."""
    out = None
    for config in configs:
        members, _ = builder.configured_members(config)
        knl = {m.name for m, d in members if d is not None and m.name.startswith('content/') and m.name.endswith(('.knl', '.opmod'))}
        base = B.R.packed_size(B.R.pack_tar([(m, d) for m, d in members if m.name not in knl]))
        whole = B.R.packed_size(B.R.pack_tar(members))
        each = sum(B.R.packed_size(d) for m, d in members if m.name in knl)
        term = {'limit': B.R.MAX_PACKAGE, 'base': base, 'ratio': round((whole - base) / each, 4) if each else 1.0}
        if out is None or whole > out[0]:
            out = (whole, term)
    return out[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('firmware', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--base', default=BASE, choices=B.BASES, help='release base (default: the published one)')
    parser.add_argument('--version', default=B.PRODUCT_VERSION, help='product version (default: %(default)s)')
    parser.add_argument('--history', type=Path, default=B.ROOT / 'build/op1-workshop-pages',
                        help='Pages checkout whose v3 tags give the earlier cores for cores.json (default: %(default)s)')
    parser.add_argument('--local-cores', type=Path, nargs='*', default=[], metavar='SITE',
                        help='local test sites only: earlier local site folders whose cores an OP-1 may run (test '
                             'builds), listed so it updates by patch; never for a published site')
    parser.add_argument('--allow-original', metavar='REASON',
                        help='publish although some OP-1s since 3.1.4 would need op1_246.op1 (say why in the changelog)')
    args = parser.parse_args()
    B.set_product_version(args.version)
    output = args.output.resolve()
    if output.exists():
        parser.exit(1, f'{output} exists; choose a new directory\n')
    if (output / '.git').exists() or output.name == 'op1-workshop-pages':
        parser.exit(1, 'Refusing to write into a Pages checkout\n')
    builder = B.Builder(args.firmware, args.base)
    configs = list(bundle_configs(builder.catalog))
    B.require(B.R.file_choices(builder.catalog), 'Base has no plugin file choices')
    # plugin files are chosen at patch time, so only the variants they fold to are built
    folded = {}
    for config in configs:
        variant = B.R.variant_config(B.R.normalize(config, builder.catalog), builder.catalog)
        folded.setdefault(B.R.config_id(variant, builder.catalog), variant)
    configs = list(folded.values())
    index = builder.prepare(output, configs)
    index['plugin_metadata'] = release_plugin_metadata(builder)
    if builder.arena_terms():                  # kennel's arena terms: the workshop's plugin memory bar (app.js pluginArena)
        index['plugin_arena'] = builder.arena_terms()
    index['package'] = package_terms(builder, configs)
    index['core'] = core_identity(builder.generated / 'synth_sdk/build/synth.elf')
    for key, entry in index['variants'].items():
        entry['core'] = core_identity(builder.generated / 'synth_sdk/build/synth.elf')
    km = B.ROOT / builder.profile['source'] / 'synth_sdk/kn_mem.py'
    if km.exists():                                # the core's own file limit (kn_mem.h); app.js keeps 512 KB without it
        index['plugin_max'] = B.module('kennel_mem', km).FILE_MAX
    B.json_write(output / 'release.json', index)
    # every published core (cores.py): the version a connected OP-1 runs, and core updates without R246
    rows = B.ROOT / builder.profile['source'] / 'synth_sdk/core_rows.json'   # rows the core keeps right at boot
    (output / 'cores.json').write_text(B.json.dumps(cores.build(args.firmware.read_bytes(), output, args.history,
                                                                B.json.loads(rows.read_text()) if rows.exists() else None,
                                                                [p.resolve() for p in args.local_cores]),
                                                    separators=(',', ':')) + '\n')
    # the release gate: every published release with core patches must get this one over USB without R246
    refused = cores.gate(B.json.loads((output / 'cores.json').read_text()), lambda p: (output / p).read_bytes(),
                         index.get('plugin_max'))
    for version, variant, target, why in refused:
        print(f'core patch refused: {version} ({variant}) -> {target}: {why}', file=sys.stderr)
    if refused and not args.allow_original:
        parser.exit(1, 'OP-1s on these releases would need op1_246.op1 (docs/factory-db-route-2026-11-04.md); '
                       'fix the cause or pass --allow-original REASON\n')
    index['cores_sha256'] = B.R.sha256((output / 'cores.json').read_bytes())   # (not part of the release id)
    B.json_write(output / 'release.json', index)
    web = B.ROOT / 'web/firmware'
    for path in web.iterdir():
        if path.is_dir():
            shutil.copytree(path, output / path.name)
        else:
            shutil.copy2(path, output / path.name)
    print(f'Release {index["release"]["id"]} ({index["release"]["product"]["label"]}): '
          f'{len(index["variants"])} variants -> {output}')


if __name__ == '__main__':
    sys.exit(main())
