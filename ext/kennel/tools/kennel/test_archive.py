"""Host test: every retired port in synth_sdk/archive still builds to a plugin file with the right id, name and credit.

    python3 -m unittest tools/kennel/test_archive.py

Packs each archive folder through synth_sdk/archive/build.py, reads the file back with reloc.py and checks the id, kind,
saved name, author credit and that every import is an export of the current core (kn_exports.c). Needs the Blackfin
toolchain (OP1-Emulator toolchain/ or KENNEL_TOOLCHAIN); skipped without it. Does not boot anything: whether a file
runs on the current core is README.md's table in the archive folder.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json, re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pack
import reloc

sys.path.insert(0, str(pack.SDK))
import plugins

ARCHIVE = pack.SDK / 'archive'
sys.path.insert(0, str(ARCHIVE))
import build

# id -> (kind, credit the author field must carry: the port's own plugin.json author, unchanged)
KIND = {'kastle': reloc.KIND_SYNTH, 'dx': reloc.KIND_SYNTH, 'him': reloc.KIND_FEATURE, 'dimension': reloc.KIND_SYNTH,
        'matrix': reloc.KIND_FEATURE, 'khorus': reloc.KIND_FX}
PORTS = {n: (k, json.loads((ARCHIVE / n / 'plugin.json').read_text())['author']) for n, k in KIND.items()}

try:
    pack.find_toolchain()
    TOOLCHAIN = True
except pack.PackError:
    TOOLCHAIN = False


class ArchiveBuilds(unittest.TestCase):
    def test_folders(self):
        self.assertEqual(set(build.ports()), set(PORTS))
        self.assertEqual(set(build.REPLACED_BY), set(PORTS))

    def test_not_in_the_default_lists(self):
        engs, fxs = plugins.load()
        ids = {e['id'] for e in engs + fxs + plugins.load_features()}
        self.assertFalse(ids & set(PORTS), ids & set(PORTS))

    @unittest.skipUnless(TOOLCHAIN, 'Blackfin toolchain not found')
    def test_each_port_builds(self):
        exports = set(re.findall(r'"(_\w+)"\s*,\s*\(uint32_t\)', pack.core_exports()))
        self.assertGreater(len(exports), 100)
        with tempfile.TemporaryDirectory() as tmp:
            for name, (kind, credit) in PORTS.items():
                with self.subTest(name):
                    path, info = build.build(name, tmp)
                    self.assertEqual(path.name, name + '.knl')
                    self.assertTrue(pack.file_name_ok(path.name))
                    p = reloc.parse(path.read_bytes())
                    self.assertEqual((p['type_name'], p['kind']), (name, kind))
                    self.assertIn(credit.encode(), p['ext'][reloc.EXT_AUTHOR])
                    self.assertEqual([i for i in p['imports'] if i not in exports], [])


if __name__ == '__main__':
    unittest.main()
