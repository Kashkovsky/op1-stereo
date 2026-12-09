#!/usr/bin/env python3
"""Build the password-protected beta workshop (the live site's /beta) from a kennel branch.

    python3 tools/firmware/beta_site.py --kennel ext/kennel/.worktrees/beta-3.3-test --out run/beta-site/NAME \
        --version "3.3 beta 1" --password-file run/beta-site/PASSWORD.txt [--require FILE]
    ... --new-password       write a fresh random password into --password-file first (never printed)

What it does, without touching the stable release's inputs (release.py, builder.py, runtime.py, catalog.json,
profiles.py and web/firmware stay as they are; everything below happens in this process or in copies):
- points the kennel30-plugins base at the worktree's commit for this process (as build_branch.py does; no pin check:
  that is for releases), and appends tools/firmware/beta/catalog.json's plugins after the stable op1r_plugins, so
  every stable configuration bit keeps its place;
- builds the release data as release.py does (variants, plugin metadata, arena, core identities, cores.json with
  every stable v3 core from --history, so a stable OP-1 can update to the beta over USB) into OUT-private/site/;
- copies web/firmware (without its README) and changes the copies: every storage key gets a "beta:" prefix, BETA in
  the title, header and a banner, the beta's cards in categories.js, and a manual built from tools/manual/manual.md
  plus tools/firmware/beta/manual.md (tools/manual/build.py, its output folder pointed at the copy);
- builds the default selection's firmware as a reference (OP-1 file, presets, report) into OUT-private/fw/;
- encrypts the site into OUT/beta/ (beta/crypt.mjs: PBKDF2-SHA256 + AES-GCM, node's WebCrypto), adds the login page
  and the service worker (beta/login.html, beta/sw.js), decrypts it all again and checks that nothing else is there.

OUT/beta/ is what gets published (copy it into the Pages checkout as beta/). OUT-private/ holds plaintext firmware
data and must never be published or committed. The password is read from $BETA_PASSWORD or --password-file by
crypt.mjs only; this script never reads or prints it. To change the password: --new-password (or edit the file) and
build again into a new OUT.
"""
import argparse
import hashlib
import json
import os
import re
import secrets
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BETA = HERE / 'beta'                              # login page, service worker, crypt.mjs (every beta line)
OVERLAY = BETA                                    # the line's catalog.json, testing.md, manual.md, cards/ (--overlay)
sys.path.insert(0, str(HERE))

PREFIX = 'beta:'                                  # every browser storage key of the beta (stable keys never match)
PLAIN = {'index.html', 'sw.js', 'site.bin'}       # the only files of OUT/beta besides x/*.bin
# words that must not appear in any published file of OUT/beta (all plaintext would be the login page and sw.js)
MARKERS = [b'kastle', b'khorus', b'dimension', b'matrix', b'release.json', b'variants/', b'OP1_vdk', b'content/',
           b'KNPL', b'presets.zip', b'catalog', b'manual.html', b'hundekraft-selection', b'"plugin_metadata"',
           b'PK\x03\x04', b'SQLite format', b'\x89PNG']


def sub(text, old, new, count=1, name=''):
    """replace exactly `count` occurrences (None: at least one), so a changed app file fails the build"""
    n = text.count(old)
    if (count is None and n < 1) or (count is not None and n != count):
        raise ValueError(f'{name}: expected {count or "1+"} of {old!r}, found {n}')
    return text.replace(old, new)


def resub(text, pattern, new, count=1, name=''):
    out, n = re.subn(pattern, new, text)
    if n != count:
        raise ValueError(f'{name}: expected {count} matches of {pattern!r}, found {n}')
    return out


def head_extras(label):
    """the beta's CSS and the key responder (the service worker asks an open page for the key after a restart)"""
    return ('<style>.beta-tag{font:700 11px/1 "SFMono-Regular",Consolas,monospace;letter-spacing:.12em;background:#e8692e;'
            'color:#fff;padding:5px 7px;border-radius:3px;margin-left:12px;white-space:nowrap}'
            '.beta-banner{padding:10px 24px;background:#f8dcc9;border-bottom:2px solid #e8692e;font-size:13px;line-height:1.5}'
            '.beta-banner strong{font:700 11px "SFMono-Regular",Consolas,monospace;letter-spacing:.12em;color:#9b3a12;margin-right:8px}'
            '.beta-banner a{color:inherit}@media (max-width:640px){.beta-banner{padding:10px 16px}}</style>\n'
            '<script>try{sessionStorage.removeItem("beta:tries")}catch(e){}'
            'if(navigator.serviceWorker){navigator.serviceWorker.addEventListener("message",function(e){'
            'if(e.data&&e.data.type==="beta-key?"&&e.ports[0]){var k=null;try{k=sessionStorage.getItem("beta:key")}catch(x){}'
            'e.ports[0].postMessage({key:k})}});navigator.serviceWorker.startMessages()}</script>\n')


def banner(label):
    return ('<div class="beta-banner" role="note"><strong>BETA</strong>'
            f'This is {label}, a test build for beta testers. It may have bugs, so back up your tapes and sounds first. '
            'To go back, update your OP–1 from the <a href="../">stable workshop</a> '
            '(<a href="manual.html#beta-back">how</a>).</div>')


def brand_page(text, label, title, name):
    """BETA in a page's title, header and banner, and the head extras"""
    text = resub(text, r'<title>[^<]*</title>', f'<title>{title}</title>', 1, name)
    text = sub(text, '</head>', head_extras(label) + '</head>', 1, name)
    edition = '<span class="edition">ORIGINAL OP–1 · R246</span></header>'
    return sub(text, edition, edition.replace('</header>', '<span class="beta-tag">BETA</span></header>') + banner(label), 1, name)


FEEDBACK_PLACEHOLDER = '[FEEDBACK CONTACT]'
# ids in the stable intro that app.js / backup.js look up: kept as hidden stubs so the page's code runs unchanged
INTRO_IDS = ('path-usb', 'path-connect', 'path-build', 'paths-unsure', 'preset-intro-total')


def inline(text):
    """escaped text with **bold** and [label](href)"""
    import html
    text = html.escape(text, quote=False)
    text = re.sub(r'\*\*(.+?)\*\*', r'<strong>\1</strong>', text)
    return re.sub(r'\[([^\]]+)\]\(([^)\s]+)\)', lambda m: f'<a href="{m.group(2)}">{m.group(1)}</a>', text)


def testing_card(source):
    """beta/testing.md -> the "What to test" card: # title, ## areas, paragraphs and - lists"""
    out, items, para = [], [], []
    def flush():
        if para:
            out.append('<p>' + inline(' '.join(para)) + '</p>'); para.clear()
        if items:
            out.append('<ul>' + ''.join(f'<li>{inline(i)}</li>' for i in items) + '</ul>'); items.clear()
    for line in source.splitlines():
        s = line.strip()
        if not s:
            flush()
        elif s.startswith('## '):
            flush(); out.append(f'<h3>{inline(s[3:])}</h3>')
        elif s.startswith('# '):
            flush(); out.append(f'<h2 id="beta-test-title">{inline(s[2:])}</h2>')
        elif s.startswith('- '):
            if para:
                flush()
            items.append(s[2:])
        elif items:
            items[-1] += ' ' + s
        else:
            para.append(s)
    flush()
    return ('<section class="beta-test" id="beta-test" aria-labelledby="beta-test-title">'
            '<span class="beta-test-tag">BETA</span>' + ''.join(out) + '</section>')


def beta_index(text):
    """the beta's workshop page: the stable intro (paths, steps, support) and install text replaced by the
    "What to test" card (beta/testing.md); building, plugin picking, the memory bar and USB stay"""
    a, b = text.index('<section class="intro">'), text.index('<form id="workshop">')
    stubs = '<div hidden>' + ''.join(f'<span id="{i}"></span>' if i not in ('path-connect', 'path-build')
                                     else f'<button type="button" id="{i}"></button>' for i in INTRO_IDS) + '</div>'
    text = text[:a] + testing_card((OVERLAY / 'testing.md').read_text()) + stubs + '\n' + text[b:]
    text = resub(text, r'<section class="support">.*?</section>', '', 1, 'index.html')
    text = resub(text, r'<section class="after"><span>02 / BACK TO MAKING MUSIC</span>.*?</section>', '', 1, 'index.html')
    style = ('<style>.beta-test{margin:32px 0 40px;padding:24px 28px;background:#f3f2ec;border-top:3px solid #e8692e;'
             'font-size:14px;line-height:1.55}.beta-test-tag{font:700 11px "SFMono-Regular",Consolas,monospace;'
             'letter-spacing:.12em;color:#9b3a12}.beta-test h2{font-size:28px;line-height:1.15;margin:6px 0 12px}'
             '.beta-test h3{font-size:17px;margin:26px 0 8px;padding-top:14px;border-top:1px solid var(--line)}'
             '.beta-test p{margin:0 0 10px;max-width:760px}.beta-test ul{margin:0 0 12px;padding-left:20px;max-width:760px}'
             '.beta-test li{margin-bottom:4px}#usb-next{display:none!important}'
             '@media (max-width:640px){.beta-test{padding:18px 16px}}</style>\n')
    return sub(text, '</head>', style + '</head>', 1, 'index.html')


def transform_web(stage, label, overlay):
    """the copied web/firmware files: storage scoped to the beta, BETA marking, the beta's cards"""
    p = stage / 'app.js'
    t = p.read_text()
    t = sub(t, "'hundekraft-build'", f"'{PREFIX}hundekraft-build'", 2, 'app.js')
    t = sub(t, "document.title = `${release.release.product?.label || 'OP–1'} / Firmware workshop`;",
            "document.title = `BETA · ${release.release.product?.label || 'OP–1'} / Firmware workshop`;", 1, 'app.js')
    p.write_text(t)
    p = stage / 'plugin-state.js'
    t = p.read_text()
    t = sub(t, "const PREFIX = 'hundekraft-selection-v1:';", f"const PREFIX = '{PREFIX}hundekraft-selection-v1:';", 1, 'plugin-state.js')
    t = sub(t, "indexedDB.open('hundekraft-own-plugins', 1)", f"indexedDB.open('{PREFIX}hundekraft-own-plugins', 1)", 1, 'plugin-state.js')
    p.write_text(t)
    p = stage / 'index.html'
    p.write_text(beta_index(brand_page(p.read_text(), label, f'BETA · {label} / Firmware workshop', 'index.html')))
    # cards: only the beta's plugins are marked new; each goes first in its category
    p = stage / 'categories.js'
    t = sub(p.read_text(), ', isNew: true', '', None, 'categories.js')
    for cat, items in overlay['cards'].items():
        literal = ''.join('\n    ' + json.dumps(item, ensure_ascii=False) + ',' for item in items)
        t = resub(t, r"(\{id: '" + re.escape(cat) + r"', label: '[^']*', items: \[)", lambda m: m.group(1) + literal, 1, 'categories.js')
    p.write_text(t)
    for png in sorted((OVERLAY / 'cards').glob('*.png')):
        shutil.copy2(png, stage / 'cards' / png.name)


def build_manual(stage, version, label, overlay):
    """tools/manual/build.py's web page from manual.md plus the beta's sections, written into the stage only"""
    sys.path.insert(0, str(ROOT / 'tools/manual'))
    import importlib.util
    spec = importlib.util.spec_from_file_location('beta_manual_build', ROOT / 'tools/manual/build.py')
    mb = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mb)
    mb.WEB, mb.OUT, mb.VERSION = stage, stage / 'manual', version
    mb.FEATURES.update({k: tuple(v) for k, v in overlay['manual'].items()})
    mb.ENGINES.update({'kastle': ('T1', 'kastle'), 'dimension': ('T1', 'dimension'), 'khorus': ('T3', 'khorus'),
                       'chimera': ('T1', 'chimera')})
    text = (ROOT / 'tools/manual/manual.md').read_text()
    for part in (OVERLAY / 'manual.md').read_text().split('@@ before: ')[1:]:
        anchor, body = part.split('\n', 1)
        text = sub(text, anchor + '\n', body.rstrip('\n') + '\n\n' + anchor + '\n', 1, 'manual.md')
    blocks = mb.parse(text)
    screens = json.loads((ROOT / 'tools/manual/screens.json').read_text())
    missing = [b['id'] for b in blocks if b['t'] == 'fig' and b['id'] not in screens]
    if missing:
        raise ValueError('screens.json lacks: ' + ', '.join(missing))
    mb.build_html(blocks, screens, None)          # the annotated images first, as build.py's main does
    html = mb.build_html(blocks, screens, None)
    html = sub(html, "'hundekraft-build'", f"'{PREFIX}hundekraft-build'", None, 'manual.html')
    (stage / 'manual.html').write_text(brand_page(html, label, f'BETA · {label} / Manual', 'manual.html'))


def default_config(catalog):
    """what a fresh browser ticks (app.js renderCatalog): everything, except opt-in op1r plugins (default false)"""
    return {'schema': 1, 'base': catalog['base'], 'synths': [f['id'] for f in catalog['synths']],
            'effects': [f['id'] for f in catalog['effects']], 'utilities': [f['id'] for f in catalog['utilities']],
            'preset_cap': max(catalog['preset_caps']), 'hidden': [f['id'] for f in catalog['op1r_plugins']
                                          if f.get('default') is False and not f.get('always') and not f.get('reserved')]}


def scan(site):
    """-> problems: files besides the lock's own, or a plaintext marker anywhere"""
    problems = []
    for path in sorted(p for p in site.rglob('*') if p.is_file()):
        rel = path.relative_to(site).as_posix()
        if rel not in PLAIN and not re.fullmatch(r'x/[0-9a-f]{32}\.bin', rel):
            problems.append('unexpected file ' + rel)
        data = path.read_bytes()
        if rel in ('index.html', 'sw.js'):
            continue                               # the login page and the lock: checked by the test, not by markers
        for marker in MARKERS:
            if marker in data:
                problems.append(f'{rel} contains {marker!r}')
    return problems


def previous_sites(paths, scratch, REL):
    """earlier betas for cores.json -> ([site folders for cores.build(local=...)], {folder: label}). A build_branch.py
    output has no core identities in its release.json: they come from its fw/synth.elf (the core it was built with),
    in a copy of release.json next to links to its base/ and variants/; its fw/*.op1 must match what they rebuild."""
    import zlib
    out, labels = [], {}
    for i, path in enumerate(p.resolve() for p in paths):
        if (path / 'release.json').is_file() and 'core' in json.loads((path / 'release.json').read_text()):
            rel = json.loads((path / 'release.json').read_text())
            out.append(path)
            labels[path] = rel['release']['product']['label']
            continue
        if not ((path / 'release/release.json').is_file() and (path / 'fw/synth.elf').is_file()):
            raise SystemExit(f'--previous {path}: neither a beta site stage nor a build_branch.py output')
        rel = json.loads((path / 'release/release.json').read_text())
        core = REL.core_identity(path / 'fw/synth.elf')
        rel['core'] = core
        for entry in rel['variants'].values():
            entry['core'] = core
        folder = scratch / f'{i}-{path.name}'
        folder.mkdir(parents=True)
        (folder / 'release.json').write_text(json.dumps(rel))
        for sub_dir in ('base', 'variants'):
            (folder / sub_dir).symlink_to(path / 'release' / sub_dir)
        import runtime as R
        for op1 in (path / 'fw').glob('*.op1'):     # the test build's own file: its OP1_vdk.ldr must be what we list
            ldr = {m.name: d for m, d in R.unpack(op1.read_bytes())}['OP1_vdk.ldr']
            rel_ldr = R.apply_manifest(R.apply_manifest(R.unpack(ARGS_FIRMWARE.read_bytes()),
                                                        json.loads((path / 'release/base/manifest.json').read_text()),
                                                        lambda n: (path / 'release/base' / n).read_bytes()),
                                       json.loads((path / f'release/variants/{next(iter(rel["variants"]))}/manifest.json').read_text()),
                                       lambda n: (path / f'release/variants/{next(iter(rel["variants"]))}' / n).read_bytes())
            built = {m.name: d for m, d in rel_ldr}['OP1_vdk.ldr']
            if (len(built), zlib.crc32(built)) != (len(ldr), zlib.crc32(ldr)):
                raise SystemExit(f'--previous {path}: release/ does not rebuild {op1.name}')
        out.append(folder)
        labels[folder] = rel['release']['product']['label'] + ' (test build)'
    return out, labels


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split('\n\n', 1)[1])
    ap.add_argument('--kennel', required=True, type=Path, help='kennel worktree to build (committed, clean)')
    ap.add_argument('--out', required=True, type=Path, help='new folder; OUT/beta is the site, OUT-private the plaintext')
    ap.add_argument('--version', required=True, help='product version, e.g. "3.3 beta 1"')
    ap.add_argument('--password-file', type=Path, default=ROOT / 'run/beta-site/PASSWORD.txt',
                    help='first line is the password (default: %(default)s; $BETA_PASSWORD wins)')
    ap.add_argument('--new-password', action='store_true', help='write a new random password into --password-file first')
    ap.add_argument('--firmware', type=Path, default=ROOT / 'firmware/op1_246.op1', help='original R246')
    ap.add_argument('--history', type=Path, default=ROOT / 'build/op1-workshop-pages',
                    help='Pages checkout whose v3 tags list the stable cores (default: %(default)s)')
    ap.add_argument('--require', type=Path, help='refuse to build unless this file exists (e.g. the branch\'s TESTING.md)')
    ap.add_argument('--iterations', type=int, default=600000, help='PBKDF2 iterations (default: %(default)s)')
    ap.add_argument('--overlay', type=Path, default=BETA,
                    help='folder with the beta line\'s catalog.json, testing.md, manual.md and cards/ (default: %(default)s, '
                         'the 3.3 ports line; tools/firmware/beta-3.2.7 is the 3.2.7 line)')
    ap.add_argument('--previous', type=Path, action='append', default=[], metavar='DIR',
                    help='an earlier beta an OP-1 may run, so it updates by USB patch: a build of this script '
                         '(its OUT-private/site) or a build_branch.py output (release/ and fw/ with synth.elf, e.g. a '
                         'KN_DIAG test build); repeat for each')
    a = ap.parse_args()

    global ARGS_FIRMWARE, OVERLAY
    OVERLAY = a.overlay.resolve()
    ARGS_FIRMWARE = a.firmware
    out = a.out.resolve()
    private = Path(str(out) + '-private')
    for d in (out, private):
        if d.exists():
            ap.exit(1, f'{d} exists; choose a new --out\n')
    if 'op1-workshop-pages' in str(out):
        ap.exit(1, 'Refusing to write into a Pages checkout\n')
    if a.require and not a.require.exists():
        ap.exit(1, f'{a.require} does not exist yet; not building\n')
    if a.new_password:
        a.password_file.parent.mkdir(parents=True, exist_ok=True)
        fd = os.open(a.password_file, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        with os.fdopen(fd, 'w') as f:
            f.write(secrets.token_urlsafe(18) + '\n')  # 24 characters, 144 bits
    if not os.environ.get('BETA_PASSWORD') and not a.password_file.is_file():
        ap.exit(1, f'No password: set $BETA_PASSWORD or create {a.password_file} (or pass --new-password)\n')
    if subprocess.run(['git', '-C', str(ROOT), 'check-ignore', '-q', str(a.password_file.resolve())]).returncode:
        if a.password_file.is_file():
            ap.exit(1, f'{a.password_file} is not git-ignored; keep the password out of tracked files\n')

    wt = a.kennel.resolve()
    git = lambda *args: subprocess.check_output(['git', '-C', str(wt), *args], text=True).strip()
    commit, branch = git('rev-parse', 'HEAD'), git('rev-parse', '--abbrev-ref', 'HEAD')
    if git('status', '--porcelain', '--untracked-files=no'):
        ap.exit(1, f'{wt} has uncommitted changes; build from a commit\n')

    import profiles
    profiles.BASES[profiles.RELEASED_BASE].update(source=str(wt), source_commit=commit)
    import builder as B
    import runtime as R
    import release as REL
    import cores

    overlay = json.loads((OVERLAY / 'catalog.json').read_text())
    have = {f['id'] for g in ('synths', 'effects', 'utilities', 'op1r_plugins') for f in B.CATALOG[g]}
    for entry in overlay['op1r_plugins']:
        if entry['id'] in have:
            ap.exit(1, f'{entry["id"]} is in the stable catalog already; drop it from the beta overlay\n')
        B.CATALOG['op1r_plugins'].append(dict(entry))
    B.set_product_version(a.version)
    R.PRODUCT['slug'] = 'hundekraft-' + re.sub(r'[^A-Za-z0-9.]+', '-', a.version).strip('-')
    label = R.PRODUCT['label']
    print(f'kennel {branch} {commit}; {label}', flush=True)

    stage = private / 'site'
    builder = B.Builder(a.firmware, profiles.RELEASED_BASE)
    folded = {}
    for config in REL.bundle_configs(builder.catalog):
        variant = R.variant_config(R.normalize(config, builder.catalog), builder.catalog)
        folded.setdefault(R.config_id(variant, builder.catalog), variant)
    index = builder.prepare(stage, list(folded.values()))
    elf = builder.generated / 'synth_sdk/build/synth.elf'
    index['plugin_metadata'] = REL.release_plugin_metadata(builder)
    if builder.arena_terms():
        index['plugin_arena'] = builder.arena_terms()
    index['core'] = REL.core_identity(elf)
    for key, entry in index['variants'].items():
        entry['core'] = REL.core_identity(elf)
    km = wt / 'synth_sdk/kn_mem.py'
    if km.exists():
        index['plugin_max'] = B.module('kennel_mem', km).FILE_MAX
    B.json_write(stage / 'release.json', index)
    rows = wt / 'synth_sdk/core_rows.json'
    earlier, labels = previous_sites(a.previous, private / 'previous', REL)
    data = cores.build(a.firmware.read_bytes(), stage, a.history, json.loads(rows.read_text()) if rows.exists() else None,
                       earlier)
    seen, by_id = set(), {json.loads((f / 'release.json').read_text())['release']['id']: f for f in earlier}
    for r in data['releases']:                    # earlier betas: their own names, one entry per release
        if r.get('local'):
            r['label'] = labels[by_id[r['release']]]
            r['version'] = f"earlier-{r['release'][:8]}"
    data['releases'] = [r for r in data['releases'] if not r.get('local') or
                        (r['release'] not in seen and not seen.add(r['release']))]
    (stage / 'cores.json').write_text(json.dumps(data, separators=(',', ':')) + '\n')
    # the stable releases' OP-1s that can't take the beta as a USB patch: they are asked for op1_246.op1 instead
    refused = cores.gate(data, lambda p: (stage / p).read_bytes(), index.get('plugin_max'))
    # and the earlier betas (test builds too): cores.gate leaves local entries out, so check them here
    target_variants = [c['variant'] for r in data['releases'] if r['version'] == data['current'] for c in r['cores']]
    for r in data['releases']:
        for c in (r['cores'] if r.get('local') else []):
            for v in target_variants:
                files, why = R.core_update(data, v, {'size': c['ldr']['size'], 'crc': c['ldr']['crc']}, c['core'],
                                           lambda p: (stage / p).read_bytes())
                if why:
                    refused.append((r['label'], c['variant'], v, why))
    index['cores_sha256'] = R.sha256((stage / 'cores.json').read_bytes())
    B.json_write(stage / 'release.json', index)

    web = ROOT / 'web/firmware'
    for path in web.iterdir():
        if path.name == 'README.md':
            continue                               # the Pages repository's readme, not part of the beta
        (shutil.copytree if path.is_dir() else shutil.copy2)(path, stage / path.name)
    transform_web(stage, label, overlay)
    build_manual(stage, a.version, label, overlay)

    # the reference firmware for what a fresh browser selects (the in-browser build must give the same bytes)
    config = R.normalize(default_config(builder.catalog), builder.catalog)
    prebuilt = R.variant_config(config, builder.catalog)
    vdir = stage / 'variants' / R.config_id(prebuilt, builder.catalog)
    manifest = json.loads((vdir / 'manifest.json').read_text())
    fw, report = R.patch(builder.op1, builder.base, manifest, lambda n: (builder.base_dir / n).read_bytes(),
                         lambda n: (vdir / n).read_bytes(), lambda text: None, catalog=builder.catalog, config=config)
    builder.validate(R.unpack(fw), config)
    presets = R.filter_preset_zip((vdir / 'presets.zip').read_bytes(), config, builder.catalog)
    dest = private / 'fw'
    dest.mkdir(parents=True)
    stem = R.PRODUCT['slug']
    (dest / f'{stem}.op1').write_bytes(fw)
    (dest / f'{stem}.presets.zip').write_bytes(presets)
    B.json_write(dest / f'{stem}.build.json', report)
    shutil.copy2(elf, dest / 'synth.elf')
    # every box ticked: no rows to hide, so the browser's build must give these exact bytes (with rows hidden, the
    # factory DB differs only in the SQLite version stamp and freed bytes of the browser's SQLite)
    every = R.normalize({k: v for k, v in default_config(builder.catalog).items() if k != 'hidden'}, builder.catalog)
    every_fw, every_report = R.patch(builder.op1, builder.base, manifest, lambda n: (builder.base_dir / n).read_bytes(),
                                     lambda n: (vdir / n).read_bytes(), lambda text: None, catalog=builder.catalog, config=every)
    banned = [str(p.relative_to(stage)) for p in stage.rglob('*') if p.is_file() and p.suffix in ('.html', '.js', '.json', '.md', '.txt', '.py')
              and re.search(r'opus|orbit3d|opmod|lizardman(?!245)', p.read_text(errors='ignore'), re.I)]
    if banned:
        raise SystemExit('Names that must not appear on the site: ' + ', '.join(banned[:10]))
    arena = builder.plugin_memory(config)
    screens = R.screen_memory(config, builder.catalog)

    site = out / 'beta'
    build_id = hashlib.sha256(f'{commit}{index["release"]["id"]}{secrets.token_hex(8)}'.encode()).hexdigest()[:16]
    crypt = ['node', str(BETA / 'crypt.mjs')]
    subprocess.run(crypt + ['encrypt', '--in', str(stage), '--out', str(site), '--password-file', str(a.password_file),
                            '--iterations', str(a.iterations), '--build', build_id], check=True)
    shutil.copy2(BETA / 'login.html', site / 'index.html')
    checked = json.loads(subprocess.run(crypt + ['check', '--site', str(site), '--in', str(stage), '--password-file',
                                                 str(a.password_file)], check=True, capture_output=True, text=True).stdout)
    problems = scan(site)
    if problems:
        raise SystemExit('Plaintext in the published folder:\n' + '\n'.join(problems[:20]))
    record = {'kennel_branch': branch, 'kennel_commit': commit, 'version': a.version, 'label': label,
              'release_id': index['release']['id'], 'build': build_id, 'variants': sorted(index['variants']),
              'default_config_id': R.config_id(config, builder.catalog), 'default_config': config,
              'firmware': f'fw/{stem}.op1', 'firmware_sha256': report['output_sha256'],
              'presets_sha256': R.sha256(presets), 'all_ticked_config_id': R.config_id(every, builder.catalog),
              'all_ticked_sha256': every_report['output_sha256'], 'plugin_memory': arena, 'screen_memory': screens,
              'gate_refused': [list(r) for r in refused], 'encrypted_files': checked['files'],
              'iterations': checked['iterations'], 'cores': [r['label'] for r in json.loads((stage / 'cores.json').read_text())['releases']],
              'previous': [str(p.resolve()) for p in a.previous]}
    B.json_write(private / 'build.json', record)
    print(f'{label}: release {index["release"]["id"]}, {len(index["variants"])} variant(s), {checked["files"]} files '
          f'encrypted -> {site}')
    print(f'default selection {record["default_config_id"]}: {report["output_sha256"]} '
          f'(plugin memory {arena.get("plugin_arena_percent")} %, screens over by {screens.get("over", 0)})')
    print('USB patch from stable and earlier betas: ' + ('every one listed (stable since 3.1.4)' if not refused else
          'refused for ' + ', '.join(sorted({f'{v} ({why})' for v, _, _, why in refused}))))
    print(f'plaintext (never publish): {private}')
    if FEEDBACK_PLACEHOLDER in (OVERLAY / 'testing.md').read_text():
        print(f'note: {OVERLAY / "testing.md"} still says {FEEDBACK_PLACEHOLDER}')


if __name__ == '__main__':
    main()
