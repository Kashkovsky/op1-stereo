#!/usr/bin/env python3
"""The retired-ports archive: the six ports retired in 3.3.1 (kastle, dx, him, dimension, matrix, khorus), kept in this
private repo (retired-plugins/<version>/) and NOT published on the workshop site or its GitHub repo (owner 2026-11-18).

    python3 tools/firmware/archive_site.py retired-plugins/3.3.1 [--kennel DIR]

Per port, OUTPUT_DIR/<id>/ holds the built plugin file (<id>.knl), a source archive (<id>-source.tar.gz: the port's
folder, the facet3d files HIM and KHORUS read, LICENSE and NOTICE) and a README.md; OUTPUT_DIR/index.html lists them
in the site's style. Plugin files are built with kennel's synth_sdk/archive/build.py (the Blackfin toolchain,
OP1-Emulator toolchain/ or $KENNEL_TOOLCHAIN); the source files get the same comment cleaning as the source release
(source_archive.py: the executable text must not change). Run it by hand after a kennel change to the ports; nothing here
needs the emulator and nothing is published from here.
"""
import argparse
import gzip
import hashlib
import html
import importlib.util
import io
import json
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
RETIRED_IN = '3.3.1'
LICENCE = 'GPL-3.0-or-later with the OP-1 firmware permission (kennel\'s licence; LICENSE and NOTICE are in the source archive)'

# Names of the files that replaced the ports (the bundled files the workshop installs now).
PORTS = {
    'kastle': dict(
        title='KASTLE', kind='synth', line='an FM drone with a castle and its village on screen',
        by='displayname808', based_on='displayname808\'s castle 1.0, with three changes from castle 1.1',
        replaced_by='castle', ported='rebuilt in kennel\'s own code under the original\'s GPL-3.0 licence',
        licence_extra='The original castle plugin is GPL-3.0, as the project maintainer was told; no written copy is linked.',
        works='expected to work without the bundled castle file', needs='Nothing from the core. It has no fixed order number; the OP-1 gives it one at start-up.',
        note=None),
    'dx': dict(
        title='DX', kind='synth', line='plays DX7 voices: six-operator FM, 32 algorithms, banks from .syx files',
        by='LizardMan', based_on='LizardMan\'s DX voice player 0.4.1', replaced_by='dx',
        licence_extra='The FM follows Google\'s Music Synthesizer for Android (MSFA), Apache License 2.0. Those notices stay in the '
                      'source headers and in NOTICE.',
        works='works without the bundled dx file (checked in the emulator)',
        needs='Its bank folder /yaffs2/user/dx on the OP-1.',
        note='This file is called "dx", like the bundled dx file that replaced it.'),
    'him': dict(
        title='HIM', kind='drum synth', line='a synthesized drum kit; every hit throws a solid into a glass box',
        by='LizardMan', based_on='LizardMan\'s drum engine 0.1.9 and 3D renderer 0.2.5', replaced_by='sim',
        licence_extra='',
        works='expected to work without the bundled sim file',
        needs='The core\'s drum synth hook and its 3D drawing calls (both still in the core). The file adds its own drum type and kits at start-up.',
        note=None),
    'dimension': dict(
        title='DIMENSION', kind='synth', line='six voices, one morphing oscillator and a thick ensemble',
        by='LizardMan', based_on='LizardMan\'s engine 1.0.4 (the sound is written from a specification; the screen is ported)',
        replaced_by='dimension', licence_extra='',
        works='expected to work without the bundled dimension file', needs='Nothing from the core.',
        note='This file is called "dimension", like the bundled dimension file that replaced it.'),
    'matrix': dict(
        title='MATRIX', kind='LFO type', line='an LFO type with up to eight rows, each an LFO or an envelope',
        by='LizardMan', based_on='LizardMan\'s Matrix 0.5.1', replaced_by='matrix', licence_extra='',
        works='does not work (untested)',
        needs='A picture for its LFO page, matrixlfo.svg, in the OP-1\'s content/display folder. Older firmware builds copied it there; '
              'the current ones do not, and the plugin file does not carry it.',
        note='Do not install it on the current firmware. The picture matrixlfo.svg is in the source archive; the plugin file '
             'cannot bring it along.'),
    'khorus': dict(
        title='KHORUS', kind='effect', line='a chorus with up to three voices and a triangle or sine sweep',
        by='LizardMan', based_on='LizardMan\'s chorus 2.3.0 and 3D renderer 0.2.6', replaced_by='chorus', licence_extra='',
        works='expected to work without the bundled chorus file', needs='The core\'s 3D drawing calls (still in the core).', note=None),
}
CREDIT = '{by}. Kennel port by Hundekraft.'
# the facet3d files HIM and KHORUS read from synth_sdk/f3 (their plugin.json: sdk_include_dirs, host_sources)
F3_USERS = {'him', 'khorus'}


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def _module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _cleaner():
    """source_archive's comment cleaning (loaded by path; it imports nothing of the builder)"""
    return _module('archive_site_source_clean', HERE / 'source_archive.py')


def clean_source(clean, name, data):
    """the source release's rule for one file: comments and docstrings only; the executable text must not change"""
    suffix = Path(name).suffix
    if clean.protected(name):
        return data
    if suffix in {'.c', '.h', '.S', '.ld'}:
        try:
            s = data.decode()
        except UnicodeDecodeError:
            return data
        out = clean.C_LEX.sub(lambda m: clean.clean_comment(m[0]) if m[0].startswith(('/*', '//')) else m[0], s)
        if clean.c_without_comments(s) != clean.c_without_comments(out) or s.count('\n') != out.count('\n'):
            raise ValueError('Executable source changed: ' + name)
        return out.encode()
    if suffix == '.py':
        s = data.decode()
        out = clean.clean_python(s)
        if clean.python_semantics(s) != clean.python_semantics(out):
            raise ValueError('Python syntax changed: ' + name)
        return out.encode()
    return data


def source_archive(kennel, name):
    """-> deterministic tar.gz bytes: <name>-source/{archive/<name>/..., f3/... (HIM, KHORUS), LICENSE, NOTICE}"""
    sdk = kennel / 'synth_sdk'
    clean = _cleaner()
    files = {}
    for p in sorted((sdk / 'archive' / name).rglob('*')):
        if p.is_file() and '__pycache__' not in p.parts and p.suffix != '.pyc':
            files['synth_sdk/archive/%s/%s' % (name, p.relative_to(sdk / 'archive' / name).as_posix())] = p.read_bytes()
    if name in F3_USERS:
        for p in sorted((sdk / 'f3').iterdir()):
            files['synth_sdk/f3/' + p.name] = p.read_bytes()
    for legal in ('LICENSE', 'NOTICE'):
        files[legal] = (kennel / legal).read_bytes()
    root = name + '-source'
    buf = io.BytesIO()
    with gzip.GzipFile(filename='', mode='wb', fileobj=buf, mtime=0) as gz, tarfile.open(fileobj=gz, mode='w') as tar:
        for rel, data in sorted(files.items()):
            data = clean_source(clean, rel, data)
            info = tarfile.TarInfo(root + '/' + rel)
            info.size, info.mode, info.mtime = len(data), 0o644, 0
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def readme(name, meta, plugin, knl, src):
    version = plugin.get('version')
    ver = f'{version} (plugin.json)' if version else f'none set in plugin.json; it ports {meta["based_on"]}'
    ported = meta.get('ported', "ported with the author's permission")
    lic = LICENCE + '.' + (' ' + meta['licence_extra'] if meta['licence_extra'] else '')
    lines = [
        f'# {meta["title"]} (retired)', '',
        f'{meta["title"]}: {meta["line"]}. A {meta["kind"]} in the hundekraft workshop until {RETIRED_IN}.', '',
        f'- By: {CREDIT.format(by=meta["by"])}',
        f'- Based on: {meta["based_on"]}, {ported}.',
        f'- Version: {ver}',
        f'- Licence: {lic}',
        f'- Retired in {RETIRED_IN}. Replaced by the bundled {meta["replaced_by"]} file.',
        f'- Files: `{name}.knl` ({len(knl)} bytes, sha256 `{sha256(knl)}`) and `{name}-source.tar.gz` '
        f'({len(src)} bytes, sha256 `{sha256(src)}`).', '',
        '## Install it by hand', '',
        *(['MATRIX does not work on the current firmware (see below), so these steps are only for reference.', '']
          if meta['works'].startswith('does not work') else []),
        f'1. Open the workshop and untick the bundled {meta["replaced_by"]} file. While it is on the OP-1, the OP-1 refuses this '
        'port at start-up, so the two never clash.',
        '2. Pick **Your plugins** in the category list, next to synths, effects and tools.',
        f'3. Drop `{name}.knl` on the page, or choose it with the file picker. The page checks the file and keeps it in this browser.',
        '4. Press **Review changes** and check the list together with your other choices.',
        '5. Connect the OP-1 and send the update over USB. The OP-1 restarts and the page confirms what was installed.', '',
        'Only add plugin files from people you trust: they run as firmware code. If the OP-1 does not start, restart it once '
        'without plugin files, reconnect in the workshop and remove the plugin.', '',
        '## Does it work on the current firmware?', '',
        f'Status: {meta["works"]}. The file builds and every call it makes still exists in the core. The OP-1 loads it only '
        f'when the bundled {meta["replaced_by"]} file is not on it; with that file there, the port is refused at start-up and '
        f'the workshop lists it as not loaded. '
        + ('Both cases were checked in the emulator on 3.3.1.' if name == 'dx' else
           'Only DX was run on 3.3.1 (in the emulator); this one was not run after the retirement.'), '',
        f'Needs: {meta["needs"]}', '']
    if meta['note']:
        lines += [meta['note'], '']
    saved = ('Sounds saved with the old port now open in the bundled %s file, which has a different word layout.' % name
             if name in ('dx', 'dimension') else
             'Sounds saved with it find nothing while its file is missing and fall back to a stock engine, effect, kit or LFO.')
    lines += [saved, '',
              '## Build it yourself', '',
              f'The source archive holds the port\'s folder, with its credits. To build it you also need the kennel source release '
              f'(the SDK headers) and the Blackfin toolchain: `python3 synth_sdk/archive/build.py {name}` packs the folder into '
              f'`{name}.knl`.', '']
    return '\n'.join(lines)


def index_page(rows):
    def esc(s):
        return html.escape(s, quote=True)
    body = []
    for name, meta, plugin, knl, src in rows:
        body.append(
            f'<li id="{name}"><h2>{esc(meta["title"])}</h2><p>{esc(meta["line"][0].upper() + meta["line"][1:])}.</p>'
            f'<p class="by">{esc(meta["kind"].capitalize())} · by {esc(CREDIT.format(by=meta["by"]))} '
            f'Replaced in {RETIRED_IN} by the bundled {esc(meta["replaced_by"])} file.</p>'
            f'<p>On the current firmware: <b>{esc(meta["works"])}</b>.</p>'
            f'<p class="files"><a href="{name}/{name}.knl" download>{name}.knl</a> ({len(knl) / 1024:.0f} KB) · '
            f'<a href="{name}/{name}-source.tar.gz" download>source</a> · <a href="{name}/README.md">README</a></p></li>')
    return f'''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>hundekraft / Retired plugins</title>
<link rel="icon" href="../favicon.ico?v=3" sizes="any"><link rel="icon" type="image/png" href="../favicon-32.png?v=3"><link rel="apple-touch-icon" href="../apple-touch-icon.png?v=3">
<link rel="stylesheet" href="../style.css">
<style>.archive{{max-width:820px;padding-bottom:40px}}.archive ol,.archive ul{{line-height:1.6;font-size:14px;color:var(--muted)}}.archive>ul.ports{{list-style:none;padding:0;display:grid;gap:12px}}
.ports li{{background:#f3f2ec;padding:20px 18px 22px;border:1px solid var(--line)}}.ports h2{{margin:0 0 8px;font-size:26px}}.ports p{{margin:0 0 8px;font-size:14px;line-height:1.5;color:var(--ink)}}
.ports .by{{color:var(--muted);font-size:12px}}.ports .files{{font:12px "SFMono-Regular",Consolas,monospace;margin:12px 0 0}}.archive h2.sec{{font-size:22px;margin-top:36px}}</style>
</head>
<body>
<header><a href="../index.html" class="wordmark">hundekraft <span>instruments / experiments</span></a><nav class="tabs" aria-label="Pages"><a href="../index.html">Workshop</a><a href="../manual.html">Manual</a></nav><span class="edition">ORIGINAL OP–1 · R246</span></header>
<main class="archive">
<section class="intro"><div class="eyebrow">ARCHIVE / RETIRED IN {RETIRED_IN}</div><h1>Retired plugins</h1>
<p>Six plugins left the workshop in {RETIRED_IN} because the bundled files replace them. Here they are for anyone who still wants one: the plugin file, its source and a short README each.</p></section>
<ul class="ports">
{chr(10).join(body)}
</ul>
<h2 class="sec">Install one by hand</h2>
<ol>
<li>Open the <a href="../index.html">workshop</a> and untick the bundled file that replaced the port. While it is on the OP–1, the port is refused at start-up.</li>
<li>Pick <b>Your plugins</b> in the category list.</li>
<li>Drop the <code>.knl</code> file on the page, or choose it with the file picker.</li>
<li>Press <b>Review changes</b>, check the list, then send the update to your OP–1 over USB.</li>
</ol>
<p>Only add plugin files from people you trust: they run as firmware code. If the OP–1 does not start, restart it once without plugin files, reconnect in the workshop and remove the plugin. Check each entry's status above first.</p>
<p>All six are under GPL-3.0-or-later with the OP–1 firmware permission; DX's FM parts also carry Google's Apache-2.0 notices. The credits are in each README and in the <a href="../manual.html#credits">manual</a>.</p>
</main>
<footer><span><a href="../index.html">Back to the workshop</a></span><span>An independent firmware workshop · Not affiliated with Teenage Engineering.</span></footer>
</body>
</html>
'''


def build(output, kennel=None, toolchain=None):
    """write OUTPUT/{index.html, <id>/{<id>.knl, <id>-source.tar.gz, README.md}} for the six ports -> {id: {file: sha256}}"""
    kennel = Path(kennel) if kennel else ROOT / 'ext/kennel'
    output = Path(output)
    if not (kennel / 'synth_sdk/archive/build.py').is_file():
        raise FileNotFoundError(f'{kennel} has no synth_sdk/archive/build.py (the kennel pin must include the archive)')
    builder = _module('kennel_archive_build', kennel / 'synth_sdk/archive/build.py')
    if set(builder.ports()) != set(PORTS):
        raise ValueError(f'archive ports {sorted(builder.ports())} differ from this page\'s {sorted(PORTS)}')
    for name, want in builder.REPLACED_BY.items():
        if PORTS[name]['replaced_by'] != want:
            raise ValueError(f'{name}: replaced by {want} in kennel, {PORTS[name]["replaced_by"]} here')
    tc = str(toolchain or (ROOT / 'toolchain'))
    rows, out = [], {}
    for name, meta in PORTS.items():
        plugin = json.loads((kennel / 'synth_sdk/archive' / name / 'plugin.json').read_text())
        if meta['by'] not in plugin.get('author', ''):
            raise ValueError(f'{name}: author credit {meta["by"]!r} missing from plugin.json "author"')
        folder = output / name
        folder.mkdir(parents=True, exist_ok=True)
        path, _ = builder.build(name, folder, tc)
        knl = path.read_bytes()
        src = source_archive(kennel, name)
        (folder / f'{name}-source.tar.gz').write_bytes(src)
        (folder / 'README.md').write_text(readme(name, meta, plugin, knl, src))
        rows.append((name, meta, plugin, knl, src))
        out[name] = {f'{name}.knl': sha256(knl), f'{name}-source.tar.gz': sha256(src)}
    (output / 'index.html').write_text(index_page(rows))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('output', type=Path)
    ap.add_argument('--kennel', type=Path, help='kennel checkout (default: ext/kennel)')
    a = ap.parse_args()
    if a.output.exists():
        ap.exit(1, f'{a.output} exists; choose a new directory\n')
    print(json.dumps(build(a.output, a.kennel), indent=1))


if __name__ == '__main__':
    sys.exit(main())
