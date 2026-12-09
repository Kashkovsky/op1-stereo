#!/usr/bin/env python3
"""Build hundekraft 3.x firmware (the kennel core and its plugin files) from original R246; release.py uses it for the site."""
import argparse
import copy
import importlib.util
import json
from pathlib import Path
import shutil
import sqlite3
import struct
import subprocess
import sys
import tempfile

import runtime as R
import op1r_plugins as PLUG
import opmods as OPM
import sqlite_cache_patch as SQLC
from profiles import BASES, RELEASED_BASE

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
CATALOG = json.loads((HERE / 'catalog.json').read_text())
PRODUCT_VERSION = '3.3.2'                       # default product version (runtime.PRODUCT keeps the browser's own)
WORK = ROOT / 'build/configurator'
GCC = ROOT / 'toolchain/bfin-gcc/bin/bfin-elf-gcc'


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    obj = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(obj)
    return obj


M = module('mkfw', ROOT / 'tools/engines/mkfw.py')
PRESETS = module('op1r_presets', ROOT / 'tools/op1r_presets.py')
PRESET_POLISH = module('kennel_preset_polish', ROOT / 'tools/presets/polish.py')
PRESET_VARIATION = module('kennel_preset_variation', ROOT / 'tools/presets/variation.py')


def json_write(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2) + '\n')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def all_configs(catalog=CATALOG):
    for mask in range(1 << (7 + len(catalog['utilities']))):
        # bit 6 is the larger table. Kennel bases offer one limit (the largest the catalog lists: 1,024 on 3.3, its own
        # ID bit 65, runtime.config_id) and build only that; other bases keep 100 / 300.
        if catalog['base'].startswith('kennel'):
            caps = (max(catalog['preset_caps']),) if mask & 64 else ()
        else:
            caps = (300,) if mask & 64 else (100,)
        for cap in caps:
            if cap not in catalog['preset_caps']:
                continue
            yield {'schema': 1, 'base': catalog['base'],
                   'synths': [f['id'] for i, f in enumerate(catalog['synths']) if mask & (1 << i)],
                   'effects': [f['id'] for i, f in enumerate(catalog['effects']) if mask & (1 << (i + 4))],
                   'preset_cap': cap,
                   **({'utilities': [f['id'] for i, f in enumerate(catalog['utilities']) if mask & (128 << i)]}
                      if mask >> 7 else {})}


def set_product_version(version):
    """The product version builds are named and branded with (R.PRODUCT, part of the release identity)."""
    R.PRODUCT.update(version=version, label='hundekraft ' + version, slug='hundekraft-' + version)


def release_identity(base, profile=None):
    profile = BASES[RELEASED_BASE] if profile is None else profile
    paths = sorted([HERE / 'builder.py', HERE / 'runtime.py', HERE / 'catalog.json', HERE / 'profiles.py',
                    HERE / 'sqlite_cache_patch.py', HERE / 'sqlite_cache_hook.c', HERE / 'op1r_plugins.py',
                    * (ROOT / 'tools/engines').rglob('*.c'),
                    * (ROOT / 'tools/engines').rglob('*.h'),
                    ROOT / 'tools/engines/engine.ld', ROOT / 'tools/engines/mkfw.py', ROOT / 'tools/op1r_presets.py',
                    * (ROOT / 'tools/fx').rglob('*.c'), * (ROOT / 'tools/fx').rglob('*.h'),
                    * (ROOT / 'tools/engines').rglob('*.svg'), * (ROOT / 'tools/fx').rglob('*.svg')])
    # A release can change without DSP edits: web assets, product version and preset authorship matter too.
    paths += [HERE / 'release.py', ROOT / 'tools/presets/polish.py', ROOT / 'tools/presets/variation.py']
    paths += [p for p in (ROOT / 'web/firmware').iterdir() if p.is_file()]
    paths += list((ROOT / profile['source'] / 'synth_sdk/plugins').glob('*/presets/*.aif'))
    # Core/plugin changes must change release identity too, including fresh local
    # candidates. Do not hash generated output, harnesses or source archives.
    for subtree in ('synth_sdk', 'tools/kennel'):
        root = ROOT / profile['source'] / subtree
        paths += [p for p in root.rglob('*') if p.is_file()
                  and not {'build', 'out', '__pycache__', 'harness', '.git'}.intersection(p.relative_to(root).parts)
                  and not p.name.startswith('test_')
                  and p.suffix in ('.c', '.h', '.S', '.ld', '.json', '.svg', '.aif', '.py', '.inc')]

    paths = sorted(set(paths))
    content = b''.join(str(p.relative_to(ROOT)).encode() + b'\0' + p.read_bytes() for p in paths)
    version = subprocess.check_output([str(GCC), '--version'])
    ident = {'base': base, 'product': R.PRODUCT}
    if PLUG.kennel_diag():
        ident['kn_diag'] = 1                       # kennel's test build (page 7): never the release's identity
    for flag in PLUG.kennel_gfx_flags():           # frame skip off or self-checked: another core
        ident[flag.split('=')[0].lower()] = int(flag.split('=')[1])
    return {'id': R.sha256(content + version + json.dumps(ident, sort_keys=True).encode())[:16],
            'product': dict(R.PRODUCT), 'op1r_commit': profile['commit'], 'experimental': profile['experimental'], 'compiler': version.decode().splitlines()[0]}


def boot_text():
    """Boot screen text under the TE logo: the product label, starting at the left edge and centred with spaces
    (30 spaces centre the 14-character label; the font is about one space per character)."""
    label = R.PRODUCT['label']
    return '\n' * 17 + ' ' * max(0, round(37 - len(label) / 2)) + label


class Builder:
    def __init__(self, firmware, base=RELEASED_BASE):
        if base not in BASES:
            raise ValueError('Unsupported base bundle: ' + base)
        self.profile = BASES[base]
        self.catalog = copy.deepcopy(CATALOG)
        self.catalog['base'] = base
        # Every op1r_plugins entry is offered (their 'bases' lists are historical); removing one would move later bits.
        for f in self.catalog['utilities']:        # kennel rebuilds Maiko's tools; some work differently there
            text = f.pop('kennel_description', None)
            if text:
                f['description'] = text
        self.upstream = ROOT / self.profile['directory']
        upstream = self.upstream
        expected_commit = self.profile['commit']
        if not (upstream / 'data/manifest.json').is_file():
            raise ValueError('Clone op1r into ' + str(upstream) + ' at ' + expected_commit)
        commit = subprocess.check_output(['git', '-C', str(upstream), 'rev-parse', 'HEAD'], text=True).strip()
        if commit != expected_commit:
            raise ValueError('Expected pinned op1r commit ' + expected_commit)
        if subprocess.check_output(['git', '-C', str(upstream), 'status', '--porcelain', '--', 'data']):
            raise ValueError('op1r patch data has local changes; use the pinned release')
        # the kennel core with its plugins: generated (and cached) from the pinned source (op1r_plugins.cached_base)
        source = ROOT / self.profile['source']
        if subprocess.check_output(['git', '-C', str(source), 'rev-parse', 'HEAD'], text=True).strip() != \
                self.profile['source_commit']:
            raise ValueError('Expected pinned kennel commit ' + self.profile['source_commit'])
        PLUG.select(self.profile)
        generated = self.generated = PLUG.cached_base(firmware, WORK)
        self.base_dir = generated / 'patcher/data'
        meta = json.loads((generated / 'base.json').read_text())
        require(not meta['ours_in_db'], 'Generated base must not list our engines')
        self.kennel_choices()
        self.base = json.loads((self.base_dir / 'manifest.json').read_text())
        self.op1 = Path(firmware).read_bytes()
        R.checked(self.op1, self.base['original']['sha256'], 'Original R246')
        self.original = R.unpack(self.op1)
        self.members = R.apply_manifest(self.original, self.base, lambda name: (self.base_dir / name).read_bytes())
        self.release = release_identity(self.base, self.profile)
        sys.path.insert(0, str(upstream))
        self.diff = module('op1r_diff', upstream / 'build_patch.py')

    def kennel_choices(self):
        """Kennel bases: every catalog choice is a kennel plugin file, content/<id>.knl (kennel's naming rule), chosen
        per build (runtime.file_choices); only settings is compiled into the core and it isn't a choice. 'needs' lists
        other choices it can't work without (none today: a plugin imports core exports only).
        On kennel bases op1r_plugins holds every file choice beyond synths / effects / utilities. Entries the catalog
        marks 'always' (the standard set: tape tools, sequencers, drum+, MIDI, pages) ship their file in every
        build and have no box; a configuration that hides one is refused (runtime.normalize)."""
        plugins = ROOT / self.profile['source'] / 'synth_sdk/plugins'
        meta = json.loads((self.generated / 'base.json').read_text())
        # 1,024 presets (kennel 3.3 cores: light table entries, kennel/kn_preset_store.c) is the only one the workshop
        # offers and builds (all_configs, the page's choices()); 300 stays valid here so a 3.x configuration still
        # normalizes, and the page loads saved 100/300 choices as 1,024. No 100 option on kennel bases.
        self.catalog['preset_caps'] = [300, PLUG.PRESET_CAP_MAX]
        self.opmod_data, self.opmod_info = {}, {}  # bundled .opmod files: name -> bytes / opmods.info (opmod_choice)
        for group in ('synths', 'effects', 'utilities', 'op1r_plugins'):
            for f in self.catalog[group]:          # groups: one choice shipping several files ('files', runtime.entry_files)
                if f.get('opmod'):
                    continue                       # (opmod_choice below)
                for name in f.get('files', []):
                    require((self.generated / 'files' / name).is_file() and R.path_ok('content/' + name),
                            f'{f["id"]}: no plugin file {name} that the SysEx update can send')
        for group in ('synths', 'effects', 'utilities', 'op1r_plugins'):
            for f in self.catalog[group]:
                if f.get('reserved'):
                    continue                       # a removed plugin's bit, kept so the later bits stay put
                if f.get('opmod'):
                    self.opmod_choice(f)
                    continue
                kid = PLUG.KENNEL_UTILITY.get(f['id'], f['id']) if group == 'utilities' else f['id'].replace(' ', '_')
                path = plugins / kid / 'plugin.json'
                require(path.is_file(), f'{f["id"]}: kennel has no plugin {kid}')
                meta = json.loads(path.read_text())
                require(meta['name'] == kid, f'kennel plugin {kid}: plugin.json name {meta["name"]} is not its id')
                saved = meta.get('saved_name', kid.replace('_', ' '))
                if group != 'utilities':           # a catalog id is either the kennel id or its saved name
                    require(f['id'] in (kid, saved), f'{f["id"]}: kennel names it {kid} / {saved!r}')
                require(meta.get('loadable'), f'kennel plugin {kid} is compiled into the core, not a file')
                f['file'] = kid + '.knl'           # the naming rule: <id>.knl, nothing else
                require((self.generated / 'files' / f['file']).is_file(), 'Kennel base lacks ' + f['file'])
                require(R.path_ok('content/' + f['file']), 'Plugin file name the SysEx update cannot send: ' + f['file'])
                f['needs'] = []
                if kid != f['id'] or saved != kid:
                    f['saved'] = saved             # saved sounds and the DB name it so (runtime.saved_name)
                f['id'] = kid

    def opmod_choice(self, f):
        """A bundled .opmod choice (catalog "opmod": [manifest id, library ids...]): the newest file of each id in the
        git-ignored input folder (opmods.input_dir, plan D7), shipped as content/<last id part>.opmod. A missing input
        stops the build: a release never drops a catalog item silently."""
        names = []
        for pid in f['opmod']:
            found = OPM.latest(pid)
            require(found, f'{f["id"]}: no {pid} .opmod in {OPM.input_dir()} (the bundled files are not in git; see FILE_MAP.md)')
            path, data, info = found
            require(not info['places'], f'{pid}: patches the OP-1 firmware; the bridge refuses such files')
            require(len(data) <= OPM.MAX_FILE, f'{pid}: bigger than the bridge reads ({OPM.MAX_FILE} bytes)')
            name = pid.split('.')[-1] + '.opmod'
            require(R.path_ok('content/' + name), 'Plugin file name the SysEx update cannot send: ' + name)
            require(self.opmod_data.get(name, data) == data, f'{name}: two different files for one name')
            self.opmod_data[name], self.opmod_info[name] = data, info
            names.append(name)
        f['file'] = names[0]
        if names[1:]:
            f['files'] = names[1:]
        f['needs'] = []

    def file_bytes(self, name):
        """one plugin file's bytes: a bundled .opmod, else the generated base's .knl"""
        return self.opmod_data[name] if name in self.opmod_data else (self.generated / 'files' / name).read_bytes()

    def configured_members(self, config):
        config = R.normalize(config, self.catalog)
        members, sizes = self._configured_members(R.variant_config(config, self.catalog))
        # as runtime.patch in the browser: plugin files not chosen are left out, hidden op1r plugins without a
        # file lose their picker rows
        choices = R.file_choices(self.catalog)
        drop = {'content/' + n for n in R.files(R.variant_config(config, self.catalog), self.catalog) - R.files(config, self.catalog)}
        members = [(m, d) for m, d in members if m.name not in drop]
        members = R.apply_hidden(members, self.catalog, [h for h in config.get('hidden', []) if h not in choices],
                                 R.left_out_rows(config, self.catalog) if choices else [])
        idx = next(i for i, (m, _) in enumerate(members) if m.name == 'OP1_vdk.ldr')
        ldr = members[idx][1]
        blocks = M.ldr_blocks(ldr)
        # Dedicated read-only banner range, outside upstream, Maiko and Workshop images.
        address = 0x01EF0000
        banner = boot_text().encode('ascii') + b'\0'
        banner += bytes((-len(banner)) % 4)
        for _, flags, start, count, _ in blocks:
            require(not count or flags & 0x1000 or start + count <= address or start >= address + len(banner),
                    'Boot branding overlaps an existing load region')
        for offset, opcode, word in ((0, b'\x00\xe1', address & 65535), (4, b'\x40\xe1', address >> 16)):
            at = M.ldr_word(ldr, blocks, M.BOOT_TEXT + offset)
            require(ldr[at:at + 2] == opcode, 'Unexpected boot text instruction')
            ldr = ldr[:at + 2] + struct.pack('<H', word) + ldr[at + 4:]
        final = next(o for o, flags, _, _, _ in blocks if flags & 0x8000)
        ldr = M.fix_first_header(ldr[:final] + M.header(6, address, len(banner), 0) + banner + ldr[final:])
        # SQLite page-cache cap: stops the fixed SQLite pool from filling (Dots/Euclid db2.cpp panics). The kennel
        # core patches the call site itself (as sqlite_cache_patch.py does for a plain R246 build); check it.
        at = M.ldr_word(ldr, M.ldr_blocks(ldr), SQLC.CALL_SITE)
        require(ldr[at:at + 4] != SQLC.STOCK_CALL, 'Base is expected to cap the SQLite page cache')
        members[idx] = (members[idx][0], ldr)
        return members, {**sizes, 'branding_bytes': len(banner), 'branding_address': hex(address)}

    def _configured_members(self, config):
        config = R.normalize(config, self.catalog)
        members = list(self.members)
        idx = {m.name: i for i, (m, _) in enumerate(members)}
        i = idx['OP1_vdk.ldr']
        # Every plugin is in the base or a file; a choice is its file (plugin_files). 300 presets: one fill block.
        ldr = members[i][1]
        if config['preset_cap'] in (300, PLUG.PRESET_CAP_MAX):
            ldr = PLUG.preset_cap(ldr, config['preset_cap'])
        members[i] = (members[i][0], ldr)
        sizes = {'image_bytes': 0, 'memory_bytes': PLUG.preset_table_bytes(config['preset_cap']) if config['preset_cap'] != 100 else 0}
        i = idx['content/op1_factory.db']
        db = members[i][1]
        for feature in self.catalog['synths']:
            if feature['id'] in config['synths'] and not feature.get('file'):
                db = M.patch_db_op1r(db, feature['id'], [16384, 8192, 0, 8192, feature['marker'], 0, 0, 0])
        for feature in self.catalog['effects']:
            if feature['id'] in config['effects'] and not feature.get('file'):
                db = M.patch_db_fx(db, feature['id'], feature['marker'])
        members[i] = (members[i][0], db)
        for group, directory in [('synths', 'engines'), ('effects', 'fx')]:
            # The core loads every compiled-in plugin's screen at boot and halts on a missing SVG
            # (Parser.cpp:162), so all of them ship; the DB row alone decides what is listed.
            names = [f['id'] for f in self.catalog[group]]
            for name in [n for n in names if not any(f['id'] == n and f.get('file') for f in self.catalog[group])]:
                info = copy.copy(members[idx['content/display/iter.svg']][0])
                info.name = f'content/display/{name}.svg'
                path = ROOT / 'tools' / directory / name / (name + '.svg')
                data = M.svg_with_bases(path.read_bytes(), path.relative_to(ROOT))
                members.append((info, data))
        return self.plugin_files(members, config, sizes)

    def plugin_files(self, members, config, sizes):
        """The plugin files this (variant) configuration ships, from the generated base's files/."""
        template = next(m for m, _ in members if m.name == 'content/display/iter.svg')
        total = 0
        for name in sorted(R.files(config, self.catalog)):
            info = copy.copy(template)
            info.name = 'content/' + name
            data = self.file_bytes(name)
            members.append((info, data))
            total += len(data)
        sizes = {**sizes, **self.plugin_memory(config)}
        # A complete boot-menu install supersedes interrupted SysEx work,
        # including same-core reinstalls. te-boot clears only these empty dirs.
        directory = next(m for m, _ in members if m.name == 'content')
        for name in ('op1r_stage', 'kennel_recovery'):
            info = copy.copy(directory); info.name = name
            members.append((info, None))
        return members, {**sizes, 'plugin_file_bytes': total}

    def arena_terms(self):
        """kennel's plugin arena terms (synth_sdk/kn_mem.h through kn_mem.py; kn_boot.c arena_need), or {} for cores
        before the sized arena: release.json plugin_arena, runtime.arena_need"""
        src = ROOT / self.profile['source']
        if not (src / 'synth_sdk/kn_mem.py').exists():
            return {}
        km = module('kennel_mem', src / 'synth_sdk/kn_mem.py')
        if not hasattr(km, 'ARENA_CORE'):
            return {}
        return {'fixed': km.ARENA_CORE + km.ARENA_RUNTIME + km.ARENA_MARGIN, 'per_file': km.ARENA_PER_FILE,
                'align': km.ARENA_ALIGN, 'art_cache': km.ARTCACHE_BYTES, 'max': km.ARENA_MAX,
                'budget_pct': getattr(km, 'ARENA_BUDGET_PCT', 100)}

    @staticmethod
    def file_arena(p):
        """one parsed .knl's arena need and whether it uses the static-art cache (kn_load.c kn_peek, kn_boot.c)"""
        return (p['load_size'] + 3 + 12 * len(p['imports']) + p['image_align'] - 1,
                '_op1_screen_draw_cached' in p['imports'])

    def plugin_memory(self, config):
        """Kennel's plugin memory for this configuration's shipped files, against the core's map (the source's
        synth_sdk/kn_mem.h, read by kn_mem.py): the code arena as kennel's boot sizes it (runtime.arena_need: the
        core's terms, each file's need, the static-art cache), and declared pool buffers (load order, KN_DECL_MAX each).
        A set over the ceiling is refused (its last files could not load). The user's own files come on top at boot.
        Cores before kn_mem.h report nothing."""
        src = ROOT / self.profile['source']
        if not (src / 'synth_sdk/kn_mem.py').exists():
            return {}
        km = module('kennel_mem', src / 'synth_sdk/kn_mem.py')
        kn = module('kennel_release_format', src / 'tools/kennel/reloc.py')
        terms = self.arena_terms()
        used, decl, n, files, foreign = 0, 0, 0, [], 0
        for name in sorted(R.files(config, self.catalog)):
            data = self.file_bytes(name)
            require(len(data) <= km.FILE_MAX, f'{name}: {len(data)} bytes, the core loads files up to {km.FILE_MAX}')
            if name.endswith('.opmod'):
                foreign += OPM.arena(data)         # the bridge's own term (opus_boot.c kn_foreign_need)
                continue
            if not name.endswith('.knl'):
                continue
            p = kn.parse(data)
            a = p['image_align']
            used = (used + a - 1) // a * a + p['load_size']
            files.append(self.file_arena(p))
            n += 1
            b = p.get('bigbuf')
            if b:
                want = min(b['max'], km.DECL_MAX)
                require(decl + b['min'] <= km.DECL_HI - km.DECL_LO, f'{name}: declared pool buffer does not fit')
                decl += (min(want, km.DECL_HI - km.DECL_LO - decl) + km.DECL_ALIGN - 1) // km.DECL_ALIGN * km.DECL_ALIGN
        if terms:
            # The bridge's files load after kennel's and are refused one by one ("plugin memory full") when the arena is
            # full, so they never stop kennel's own files: the build refuses only a set whose .knl files don't fit; the
            # page's memory bar counts the bundled files too and warns (app.js pluginArena).
            require(not R.arena_need(files, terms)['over'],
                    f'Plugin files need {R.arena_need(files, terms)["need"]} bytes of the {terms["max"]}-byte plugin arena')
            arena = R.arena_need(files, terms, foreign)
            room, estimate = terms['max'], arena['need']
        else:                                   # older cores: the fixed range and the earlier estimate
            room = getattr(km, 'ARENA_MAX', km.ARENA_TOP - km.ARENA_LO)
            estimate = used + 512 * n + km.ARTCACHE_BYTES
            require(estimate <= room, f'Plugin files need about {estimate} bytes of the {room}-byte plugin arena')
        return {'plugin_arena_bytes': used, 'plugin_arena_estimate': estimate, 'plugin_arena_room': room,
                'plugin_arena_foreign': foreign,
                'plugin_arena_percent': round(100 * estimate / room, 1),
                'plugin_arena_over_budget': estimate > room * getattr(km, 'ARENA_BUDGET_PCT', 100) // 100,
                'plugin_decl_bytes': decl, 'plugin_decl_room': km.DECL_HI - km.DECL_LO,
                'plugin_fx_lease_bytes': km.FX_BIG_SIZE, 'plugin_file_max': km.FILE_MAX}

    def validate(self, members, config):
        files = {m.name: d for m, d in members}
        base = {m.name: d for m, d in self.members}
        for name, data in files.items():   # every screen the OP-1 will parse at boot, base and ours
            if name.startswith('content/display/') and name.endswith('.svg') and data is not None:
                M.svg_check_decimals(data, name)
        require(all(any(m.name == name and m.isdir() and d is None for m, d in members) for name in ('op1r_stage', 'kennel_recovery')), 'Full install must clear transient updater state')
        R.validate_ldr(files['OP1_vdk.ldr'])
        require(files['te-boot.ldr'] == base['te-boot.ldr'], 'Bootloader changed')
        stock = {m.name: d for m, d in self.original}   # every file the build changes is one a SysEx update must send
        for name, data in files.items():
            if data is not None and stock.get(name) != data:
                require(R.path_ok(name), 'Path the SysEx update cannot send: ' + name)
        # Encrypted blocks are carried unchanged, so no OTP is needed for patching.
        encrypted = lambda data: [data[o:o + 16 + n] for o, f, a, n, arg in M.ldr_blocks(data)
                                  if f & 0x2400 == 0x2400]
        require(encrypted(files['OP1_vdk.ldr']) == encrypted(base['OP1_vdk.ldr']), 'Encrypted blocks changed')
        blocks = M.ldr_blocks(files['OP1_vdk.ldr'])
        capoff = M.ldr_word(files['OP1_vdk.ldr'], blocks, M.SYNTH_CAP_GATE) + 2
        require(int.from_bytes(files['OP1_vdk.ldr'][capoff:capoff + 2], 'little') == config['preset_cap'], 'Wrong preset capacity')
        with tempfile.TemporaryDirectory() as td:
            for label, data in [('new', files['content/op1_factory.db']), ('base', base['content/op1_factory.db'])]:
                Path(td, label).write_bytes(data)
            with sqlite3.connect(Path(td, 'new')) as db, sqlite3.connect(Path(td, 'base')) as old:
                require(db.execute('PRAGMA integrity_check').fetchone() == ('ok',), 'Database integrity check failed')
                config = R.normalize(config, self.catalog)
                hidden = config.get('hidden', []) + R.left_out_rows(config, self.catalog)
                saved = {f['id']: R.saved_name(f) for g in ('synths', 'effects', 'op1r_plugins') for f in self.catalog[g]}
                hidden = [saved.get(h, h) for h in hidden]   # DB rows carry saved names
                for group, table in [('synths', 'synth_types'), ('effects', 'fx_types')]:
                    old_rows = [r for r in old.execute(f'SELECT * FROM {table} ORDER BY id').fetchall()
                                if r[1] not in hidden]
                    new_rows = db.execute(f'SELECT * FROM {table} ORDER BY id').fetchall()
                    require(new_rows[:len(old_rows)] == old_rows, 'Base rows changed')
                    require(not {r[1] for r in new_rows} & set(hidden), 'Hidden plugin still listed')
                    rows = [i for i in config[group] if not any(f['id'] == i and f.get('file') for f in self.catalog[group])]
                    require(len(new_rows) == len(old_rows) + len(rows), 'Wrong selected row count')
                    for f in self.catalog[group]:
                        if f.get('file'):
                            continue               # registered by kennel's loader at boot, not a DB row
                        row = db.execute(f'SELECT default_params FROM {table} WHERE type=?', (f['id'],)).fetchone()
                        require(bool(row) == (f['id'] in config[group]), 'Wrong membership: ' + f['id'])
                        if row:
                            require(json.loads(row[0])[4] == f['marker'], 'Wrong marker: ' + f['id'])
                        require(f'content/display/{f["id"]}.svg' in files, 'Wrong screen membership: ' + f['id'])
        # A valid file can still import a missing service (GCC can introduce
        # memcpy for struct copies). Check the actual linked core's export
        # strings, not every ELF symbol, before offering a release.
        sym = {parts[2]: int(parts[0], 16) for line in
               (self.generated / 'synth_sdk/build/synth.sym').read_text().splitlines()
               if len(parts := line.split()) == 3}
        ldr = files['OP1_vdk.ldr']
        ro = next(ldr[o+16:o+16+n] for o, f, a, n, _ in M.ldr_blocks(ldr)
                  if a == 0x01E00000 and not f & 0x100)
        def word(addr):
            at = addr - 0x01E00000
            require(0 <= at <= len(ro)-4, 'Core export pointer outside image')
            return struct.unpack_from('<I', ro, at)[0]
        count = word(sym['_kn_export_count'])
        require(count <= 1024, 'Invalid core export count')
        exports = set()
        for i in range(count):
            at = word(sym['_kn_exports'] + i*8) - 0x01E00000
            require(0 <= at < len(ro), 'Core export name outside image')
            end = ro.find(b'\0', at, min(at+128, len(ro)))
            require(end >= at, 'Invalid core export name')
            exports.add(ro[at:end].decode('ascii'))
        kn = module('kennel_release_format', ROOT / self.profile['source'] / 'tools/kennel/reloc.py')
        for name, data in files.items():
            if name.startswith('content/') and name.endswith('.knl') and data is not None:
                missing = set(kn.parse(data)['imports']) - exports
                require(not missing, f'{name}: imports not exported by this core: {sorted(missing)}')
        src = ROOT / self.profile['source']
        if (src / 'synth_sdk/kn_mem.py').exists():
            # kennel's runtime regions (kn_mem.h) hold nothing the boot ROM loads: undo, code arena and pool get
            # no LDR block, the .farbss range only the core's own zero FILL block
            km = module('kennel_mem', src / 'synth_sdk/kn_mem.py')
            for _, flags, a, n, _ in M.ldr_blocks(ldr):
                if not n or flags & 0x1000:
                    continue
                require(not (a < km.POOL_HI and a + n > km.UNDO_LO),
                        f'LDR block {a:#x}+{n:#x} overlaps kennel plugin memory {km.UNDO_LO:#x}..{km.POOL_HI:#x}')
                require(not (a < km.FARBSS_HI and a + n > km.FARBSS_LO) or (flags & 0x100 and a == km.FARBSS_LO
                        and a + n <= km.FARBSS_HI), f'LDR block {a:#x}+{n:#x} overlaps the core .farbss range')
        chosen = R.files(config, self.catalog)
        for _, name in R.file_choices(self.catalog).values():
            require(('content/' + name in files) == (name in chosen), 'Wrong plugin file membership: ' + name)

    def preset_pack(self, config, directory):
        """Our presets plus the ones kennel plugins carry (eva, mbira: knobs[4] = 0x5300), kept by
        runtime.preset_keep, written by runtime.preset_zip: the browser filters the variant's pack with the same
        rule and writer (runtime.filter_preset_zip), so both give the same bytes for a configuration."""
        config = R.normalize(config, self.catalog)
        patches = []
        for meta, pcm in PRESETS.presets():
            # Author kennel's factory patches for its compact selector bands.
            if meta['type'] in ('fmbell', 'elg'):
                meta = dict(meta, knobs=list(meta['knobs']))
                q = meta['knobs'][0]
                choice = q >> 11 if meta['type'] == 'fmbell' else (q * 5) >> 15
                meta['knobs'][0] = choice * 512 + 256
            patches.append((meta['type'], meta['name'], PRESETS.aifc(meta, pcm)))
        for folder in sorted((ROOT / self.profile['source'] / 'synth_sdk/plugins').glob('*/presets')):
            # the engine's saved type name: kennel's naming rule (in_a_room -> "in a room"), as saved_name assumes
            patches += [(folder.parent.name.replace('_', ' '), f.stem, f.read_bytes()) for f in sorted(folder.glob('*.aif'))]
        # Fill missing processing, then apply the 38 accepted native-reviewed retunes.
        patches = [(kind, name, PRESET_VARIATION.apply(PRESET_POLISH.apply(data)))
                   for kind, name, data in patches]
        patches = [p for p in patches if R.preset_keep(p[0], R.preset_effect(R.preset_meta(p[2])), config, self.catalog)]
        path = directory / 'presets.zip'
        path.write_bytes(R.preset_zip(patches, config))
        # with items: [engine, fx_type or ''] per preset in pack order, what preset_keep reads (the page counts from it)
        return R.preset_info(path.read_bytes(), config['preset_cap'])

    def variant(self, config, target):
        config = R.normalize(config, self.catalog)
        require('hidden' not in config, 'Hidden op1r plugins are applied at patch time, not prebuilt')
        ident = R.config_id(config, self.catalog)
        directory = target / 'variants' / ident
        directory.mkdir(parents=True, exist_ok=True)
        members, sizes = self.configured_members(config)
        self.validate(members, config)
        original = {m.name: d for m, d in self.members}
        patched, added, directories = [], [], []
        for info, data in members:
            if data is None:
                if info.name not in original:
                    require(info.isdir() and info.name in ('op1r_stage', 'kennel_recovery'), 'Unexpected new directory')
                    directories.append({'path': info.name, 'template': 'content'})
                continue
            name = info.name
            if name in original:
                if data != original[name]:
                    ops = self.diff.file_ops(name, original[name], data, str(directory))
                    patched.append({'path': name, 'orig_sha256': R.sha256(original[name]),
                                    'result_sha256': R.sha256(data), 'ops': ops})
            else:
                blob = name.replace('/', '_')
                (directory / blob).write_bytes(data)
                added.append({'path': name, 'blob': blob, 'sha256': R.sha256(data),
                              'template': 'content/display/iter.svg'})
        manifest = {'config': config, 'release': self.release, 'sizes': sizes,
                    'filename': R.PRODUCT['slug'] + '-' + ident + '.op1',
                    'presets': self.preset_pack(config, directory),
                    'patched_files': patched, 'added_files': added,
                    **({'added_directories': directories} if directories else {}),
                    'result': {'tar_sha256': R.sha256(R.pack_tar(members, order=False))}}
        json_write(directory / 'manifest.json', manifest)
        # Apply the distributed delta independently and compare the complete archive.
        actual = R.apply_manifest(self.members, manifest, lambda n: (directory / n).read_bytes())
        require(R.pack_tar(actual, order=False) == R.pack_tar(members, order=False), 'Generated delta differs from reference')
        return manifest

    def symbol_map(self):
        """The crash screen's symbol map of this base (kennel synth_sdk/symmap.py, build/symbols.json) with the kennel
        commit and the boot label added; None for a base that has none. Decoded by kennel tools/kennel/op1crash.py."""
        path = self.generated / 'synth_sdk/build/symbols.json'
        if not path.exists():
            return None
        m = json.loads(path.read_text())
        files = {n[:-4] for g in ('synths', 'effects', 'utilities', 'op1r_plugins') for f in self.catalog.get(g, [])
                 for n in [f.get('file', '')] + list(f.get('files', [])) if n.endswith('.knl')}
        m['plugins'] = {k: v for k, v in m['plugins'].items() if k in files}   # only the catalog's files
        m.update(kennel_commit=self.profile.get('source_commit'), label=R.PRODUCT['label'])
        return m

    def prepare(self, target, configs, catalog=None):
        target.mkdir(parents=True, exist_ok=True)
        if (sm := self.symbol_map()) is not None:
            (target / 'symbols.json').write_text(json.dumps(sm, separators=(',', ':')))   # one per release
        shutil.copytree(self.base_dir, target / 'base', dirs_exist_ok=True)
        shutil.copy2(self.upstream / 'README.md', target / 'OP1R-README.md')
        shutil.copytree(self.upstream / 'docs/images', target / 'op1r-images', dirs_exist_ok=True)
        shutil.copy2(HERE / 'runtime.py', target / 'runtime.py')
        for name, info in sorted(self.opmod_info.items()):   # a bundled file's licence folder travels with it (dx: Apache-2.0)
            lic = OPM.input_dir() / 'licenses' / info['id']
            if lic.is_dir():
                shutil.copytree(lic, target / 'licenses' / info['id'], dirs_exist_ok=True)
        catalog = self.catalog if catalog is None else catalog
        require(catalog['base'] == self.catalog['base'], 'Release catalog has a different base')
        json_write(target / 'catalog.json', catalog)
        (target / 'screens').mkdir(exist_ok=True)
        for group, folder in [('synths', 'engines'), ('effects', 'fx')]:
            for feature in self.catalog[group]:
                name = feature['id']
                shutil.copy2(ROOT / 'tools' / folder / name / (name + '.svg'), target / 'screens' / (name + '.svg'))
        index = {'schema': 1, 'release': self.release, 'catalog': catalog, 'devupd': bool(self.profile.get('devupd')),
                 'runtime_sha256': R.sha256((target / 'runtime.py').read_bytes()),
                 'base_sha256': R.sha256((target / 'base/manifest.json').read_bytes()), 'variants': {}}
        for config in configs:
            ident = R.config_id(config, self.catalog)
            manifest = self.variant(config, target)
            index['variants'][ident] = {'sha256': R.sha256((target / 'variants' / ident / 'manifest.json').read_bytes()),
                                        'sizes': manifest['sizes'], 'presets': manifest['presets']}
            print(f'Validated {ident}: {config["synths"]} / {config["effects"]} / {config["preset_cap"]}', flush=True)
        json_write(target / 'release.json', index)
        return index


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    build = sub.add_parser('build', help='Build one configuration from original R246')
    build.add_argument('firmware', type=Path)
    build.add_argument('--config', type=Path, required=True)
    build.add_argument('--output', type=Path, help='Defaults to build/<release>-<selection>.op1')
    build.add_argument('--base', choices=BASES, default=RELEASED_BASE, help='build base (default: %(default)s)')
    build.add_argument('--version', default=PRODUCT_VERSION, help='product version (default: %(default)s)')
    args = parser.parse_args()
    try:
        set_product_version(args.version)
        builder = Builder(args.firmware, args.base)
        config = R.normalize(json.loads(args.config.read_text()), builder.catalog)
        screens = R.screen_memory(config, builder.catalog)     # R246's drawing heap (catalog screen_budget)
        require(not screens.get('over'), f"This selection needs {screens.get('over')} bytes more than R246's drawing heap "
                f"allows: leave out a plugin (heaviest: {', '.join(screens.get('heaviest', []))})")
        prebuilt = R.variant_config(config, builder.catalog)
        with tempfile.TemporaryDirectory() as td:
            directory = Path(td)
            builder.prepare(directory, [prebuilt])
            variant_dir = directory / 'variants' / R.config_id(prebuilt, builder.catalog)
            manifest = json.loads((variant_dir / 'manifest.json').read_text())
            out, report = R.patch(builder.op1, builder.base, manifest,
                                  lambda n: (builder.base_dir / n).read_bytes(),
                                  lambda n: (variant_dir / n).read_bytes(), print,
                                  catalog=builder.catalog, config=config)
            builder.validate(R.unpack(out), config)
            presets = (variant_dir / 'presets.zip').read_bytes()
        if args.output is None:
            args.output = ROOT / 'build' / (R.PRODUCT['slug'] + '-' + R.config_id(config, builder.catalog) + '.op1')
        if args.output.resolve() == args.firmware.resolve():
            raise ValueError('Output must not overwrite the original firmware')
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(out)
        args.output.with_suffix('.presets.zip').write_bytes(presets)
        json_write(args.output.with_suffix('.build.json'), report)
        if (sm := builder.symbol_map()) is not None:         # the crash screen's symbol map, next to the firmware
            args.output.with_suffix('.symbols.json').write_text(json.dumps(sm, separators=(',', ':')))
        print(f'Built {args.output}: {report["output_sha256"]}')
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        if isinstance(exc, subprocess.CalledProcessError):
            print((exc.stderr or b'').decode() if isinstance(exc.stderr, bytes) else exc.stderr, file=sys.stderr)
        parser.exit(1, str(exc) + '\n')


if __name__ == '__main__':
    main()
