"""Host test for the C loader (synth_sdk/kennel/kn_load.c) against the reference loader reloc.py.

    python3 -m unittest discover -s tools/kennel -p 'test_*.py'

Every plugin in synth_sdk/plugins is packed, then loaded by both at two addresses: the images must be equal. Then
mutated files (bytes changed with the CRC fixed up, so the structural checks run, and truncated files) must be
accepted or refused by both alike, with equal images when accepted. Needs a host C compiler and the Blackfin
toolchain (for packing); skipped without them.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pack
import reloc

SDK = pack.SDK
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'synth_sdk'))
import kn_mem  # noqa: E402 (synth_sdk/kn_mem.h)
BASES = (kn_mem.ARENA_LO, kn_mem.ARENA_LO + 0x1F000)
IMPORT_BASE = 0x01E00100
HEAP0_BASE = 0x00404000                    # an arena in heap 0 (kn_boot.c): every core call takes a stub
HOST_CAP = 1 << 20                         # image buffer of harness/kennel_load_host.c
CC = shutil.which('cc')
try:
    pack.find_toolchain()
    HAVE_BFIN = True
except pack.PackError:
    HAVE_BFIN = False


@unittest.skipUnless(CC and HAVE_BFIN, 'needs a host C compiler and the Blackfin toolchain')
class LoaderTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'kennel_load_host'
        subprocess.run([CC, '-O2', '-Wall', '-Werror', '-o', str(cls.exe), str(SDK / 'harness/kennel_load_host.c'),
                        str(SDK / 'kennel/kn_load.c')], check=True)
        cls.files = {}
        for d in sorted(p.parent for p in (SDK / 'plugins').glob('*/plugin.json')):
            if not pack.generated_ready(d):                # build-time data without a firmware tree: skip
                continue
            out = cls.work / d.name
            out.mkdir()
            pack.pack_dir(d, out / (d.name + '.knl'))
            cls.files[d.name] = (out / (d.name + '.knl')).read_bytes()

    def load_c(self, data, base, exports, api=1, stubs=False):
        f = self.work / 'in.knl'
        o = self.work / 'out.bin'
        f.write_bytes(data)
        if o.exists():
            o.unlink()
        r = subprocess.run([str(self.exe), str(f), hex(base), str(o)] + [f'{n}={a:#x}' for n, a in exports.items()],
                           capture_output=True, text=True, env={'KN_API': str(api), 'KN_STUBS': '1' if stubs else '0'})
        return (o.read_bytes() if r.returncode == 0 else None), r.stderr.strip()

    def test_settings_table(self):
        """tag 7 (plugin.json "settings"): the loader records it and never refuses the file for it; kn_setpage.c
        checks the table (harness/settings_test.c covers malformed ones)"""
        data = bytearray(self.files['randomiser'])
        h = reloc.parse(bytes(data))
        tab = h['ext'][reloc.EXT_SETTINGS]
        meta = json.loads((SDK / 'plugins/randomiser/plugin.json').read_text())
        self.assertEqual(tab, reloc.settings_table('randomiser', meta['settings']))
        self.assertEqual([r['label'] for r in reloc.settings_decode(tab)['rows']], ['SYNTH', 'ENV', 'LFO', 'FX'])
        f = self.work / 'st.knl'
        def run():
            f.write_bytes(bytes(data))
            return subprocess.run([str(self.exe), str(f), hex(BASES[0]), str(self.work / 'st.bin')] +
                                  [f'{n}={a:#x}' for n, a in self.exports(bytes(data)).items()],
                                  capture_output=True, text=True, env={'KN_API': '1'})
        r = run()
        self.assertEqual(r.returncode, 0, r.stderr)
        at = bytes(data).index(tab)
        self.assertIn(f'settings {len(tab)} at {at}', r.stdout)
        data[at] = 9; data[at + 1] = 200                 # a broken table (version, count): the file still loads
        hoff = reloc.header_offset(bytes(data))
        struct.pack_into('<I', data, hoff + 12, reloc.crc32(bytes(data), hoff + 12))
        r = run()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(f'settings {len(tab)} at {at}', r.stdout)

    def load_py(self, data, base, exports, api=1, stubs=False):
        try:
            return reloc.relocate(reloc.parse(data, api), base, exports, stubs), ''
        except reloc.PluginError as e:
            return None, str(e)

    def exports(self, data):
        try:
            names = reloc.parse(data)['imports']
        except reloc.PluginError:
            names = []
        return {n: IMPORT_BASE + 0x40 * i for i, n in enumerate(names)}

    def test_same_image_as_reloc(self):
        for name, data in self.files.items():
            ex = self.exports(data)
            for base in BASES:
                with self.subTest(plugin=name, base=hex(base)):
                    c, cerr = self.load_c(data, base, ex)
                    py, _ = self.load_py(data, base, ex)
                    self.assertIsNotNone(c, cerr)
                    self.assertEqual(c, py)

    def test_call_stubs(self):
        """the heap-0 arena (kn_boot.c) is more than 16 MiB below the core: without stubs a core call can't reach, with
        them (kn_relocate_far) both loaders put the same stubs after the image; at the old arena none is needed"""
        far = HEAP0_BASE
        for name, data in self.files.items():
            ex = self.exports(data)
            p = reloc.parse(data)
            calls = {ex[p['imports'][s]] + a for o, t, s, a in p['relocs'] if t == reloc.R_PCREL24 and s != reloc.SYM_LOCAL}
            with self.subTest(plugin=name):
                c, cerr = self.load_c(data, far, ex, stubs=True)
                py, perr = self.load_py(data, far, ex, stubs=True)
                self.assertIsNotNone(c, cerr)
                self.assertEqual(c, py)
                s0 = (p['load_size'] + 3) & ~3
                self.assertEqual(len(c), s0 + reloc.STUB_SIZE * len(calls) if calls else p['load_size'])
                self.assertLessEqual(len(c) - p['load_size'], 3 + reloc.STUB_SIZE * len(p['imports']))
                for k in range(len(calls)):                  # each stub: P1.L = t; P1.H = t; JUMP (P1); NOP
                    w = struct.unpack_from('<6H', c, s0 + reloc.STUB_SIZE * k)
                    self.assertEqual((w[0], w[2], w[4], w[5]), (0xE109, 0xE149, 0x0051, 0))
                    self.assertIn(w[1] | w[3] << 16, calls)
                if calls:
                    self.assertIsNone(self.load_c(data, far, ex)[0])          # no stubs: out of reach
                self.assertEqual(self.load_c(data, BASES[0], ex, stubs=True)[0], self.load_c(data, BASES[0], ex)[0])

    def peek_c(self, data, api=1):
        """kn_peek (kn_boot.c's arena sizing): (result, need, load_size, str_off, str_size)"""
        f = self.work / 'peek.knl'
        f.write_bytes(data)
        r = subprocess.run([str(self.exe), str(f), '0', str(self.work / 'peek.bin')], capture_output=True, text=True,
                           env={'KN_API': str(api), 'KN_PEEK': '1'})
        v = r.stdout.split()
        return int(v[1]), int(v[3]), int(v[5]), int(v[7]), int(v[8])

    def test_peek_sizes(self):
        """the header look before loading gives what the loader takes at most: load_size, the call stubs' room and the
        alignment pad; the string table is where the import names are"""
        for name, data in self.files.items():
            p = reloc.parse(data)
            with self.subTest(plugin=name):
                r, need, load, so, sn = self.peek_c(data)
                self.assertEqual((r, load), (0, p['load_size']))
                self.assertEqual(need, p['load_size'] + 3 + reloc.STUB_SIZE * len(p['imports']) + p['image_align'] - 1)
                strings = data[so:so + sn].split(b'\0')
                self.assertTrue(all(n.encode() in strings for n in p['imports']))
                c, _ = self.load_c(data, HEAP0_BASE, self.exports(data), stubs=True)
                self.assertLessEqual(len(c) + p['image_align'] - 1, need)       # what kn_relocate_far used
        self.assertEqual(self.peek_c(self.files['supersaw'], api=2)[0], -1)    # a file for another core counts 0
        self.assertEqual(self.peek_c(b'<svg>no header after this')[0], 1)

    def test_peek_accepts_what_parse_accepts(self):
        """mutated and cut files: whatever the loader accepts, kn_peek accepts with the same load_size"""
        rnd = random.Random(2)
        for name in ('supersaw', 'nostromo', 'clouds', 'chord'):
            if name not in self.files:
                continue
            base = self.files[name]
            for i in range(120):
                d = bytearray(base)
                if i % 10 == 9:
                    d = d[:rnd.randrange(len(d))]
                else:
                    h = reloc.header_offset(base)
                    for _ in range(rnd.randint(1, 3)):
                        pos = h + rnd.randrange(144) if i % 2 else rnd.randrange(len(d))
                        d[pos] = rnd.randrange(256)
                    try:                                     # the CRC fixed up, so the header checks run
                        hh = reloc.header_offset(bytes(d))
                        struct.pack_into('<I', d, hh + 12, reloc.crc32(bytes(d), hh + 12))
                    except (reloc.PluginError, struct.error):
                        pass
                with self.subTest(plugin=name, case=i):
                    try:
                        p = reloc.parse(bytes(d), 1)
                    except reloc.PluginError:
                        continue
                    r, need, load, _, _ = self.peek_c(bytes(d))
                    self.assertEqual((r, load), (0, p['load_size']))
                    self.assertGreaterEqual(need, p['load_size'] + 3 + reloc.STUB_SIZE * len(p['imports']))

    def test_missing_import_and_api(self):
        data = next(d for d in self.files.values() if reloc.parse(d)['imports'])
        self.assertIsNone(self.load_c(data, BASES[0], {})[0])
        plain = next(d for d in self.files.values() if not reloc.parse(d)['imports'])   # (supersaw imports the sine quarter)
        self.assertIsNone(self.load_c(plain, BASES[0], {}, api=2)[0])
        self.assertIsNotNone(self.load_c(plain, BASES[0], {})[0])

    def test_mutations_agree(self):
        rnd = random.Random(1)
        for name in ('supersaw', 'tape', 'clouds', 'chord'):
            base = self.files[name]
            ex = self.exports(base)
            for i in range(150):
                d = bytearray(base)
                if i % 10 == 9:
                    d = d[:rnd.randrange(len(d))]
                else:
                    for _ in range(rnd.randint(1, 3)):
                        pos = rnd.randrange(min(len(d), 400) if i % 2 else len(d))
                        d[pos] = rnd.randrange(256)
                    if len(d) >= 16:
                        struct.pack_into('<I', d, 12, reloc.crc32(bytes(d)))
                with self.subTest(plugin=name, case=i):
                    c, cerr = self.load_c(bytes(d), BASES[0], ex)
                    py, perr = self.load_py(bytes(d), BASES[0], ex)
                    if py is not None and len(py) > HOST_CAP:     # the host runner's buffer, not a format rule
                        continue
                    self.assertEqual(c is None, py is None, f'C: {cerr!r} / reloc.py: {perr!r}')
                    if c is not None:
                        self.assertEqual(c, py)

    def bigdecl(self):
        """the matrix test plugin that declares a pool buffer (KN_FLAG_BIGBUF + extension 4 -> op1_bigbuf_t)"""
        if not hasattr(self, '_bigdecl'):
            out = self.work / 'bigdecl.knl'
            pack.pack_dir(SDK / 'harness/matrix_plugins/bigdecl', out)
            type(self)._bigdecl = out.read_bytes()
        return self._bigdecl

    def desc(self, data, mn=None, mx=None, magic=None, version=None, ptr=None):
        p = reloc.parse(data)
        d = bytearray(data)
        at = p['image_file_offset'] + p['bigbuf']['offset']
        for k, v in enumerate((magic, version, mn, mx, ptr)):
            if v is not None:
                struct.pack_into('<I', d, at + 4 * k, v)
        h = reloc.header_offset(data)
        struct.pack_into('<I', d, h + 12, reloc.crc32(bytes(d), h + 12))
        return bytes(d)

    def test_bigbuf_descriptor(self):
        good = self.bigdecl()
        self.assertEqual(reloc.parse(good)['bigbuf']['max'], 0x80000)
        cases = {'valid': (good, True), 'min 0': (self.desc(good, mn=0), True),
                 'max over 512 KB (clamped at grant)': (self.desc(good, mn=0, mx=0x200000), True),
                 'min > max': (self.desc(good, mn=0x1000, mx=0x800), False),
                 'max 0': (self.desc(good, mn=0, mx=0), False),
                 'min over 512 KB': (self.desc(good, mn=0x80004, mx=0x100000), False),
                 'magic': (self.desc(good, magic=0x12345678), False), 'version 2': (self.desc(good, version=2), False),
                 'ptr set in the file': (self.desc(good, ptr=4), False)}
        sup = bytearray(self.files['supersaw'])               # the flag without the extension entry
        h = reloc.header_offset(bytes(sup))
        struct.pack_into('<I', sup, h + 36, struct.unpack_from('<I', sup, h + 36)[0] | reloc.FLAG_BIGBUF)
        struct.pack_into('<I', sup, h + 12, reloc.crc32(bytes(sup), h + 12))
        cases['flag without descriptor'] = (bytes(sup), False)
        noflag = bytearray(good)                               # the extension entry without the flag
        h = reloc.header_offset(good)
        struct.pack_into('<I', noflag, h + 36, struct.unpack_from('<I', noflag, h + 36)[0] & ~reloc.FLAG_BIGBUF)
        struct.pack_into('<I', noflag, h + 12, reloc.crc32(bytes(noflag), h + 12))
        cases['descriptor without flag'] = (bytes(noflag), False)
        for what, (data, ok) in cases.items():
            with self.subTest(case=what):
                c, cerr = self.load_c(data, BASES[0], {})
                py, perr = self.load_py(data, BASES[0], {})
                self.assertEqual(c is not None, ok, cerr)
                self.assertEqual(py is not None, ok, perr)
                if ok:
                    self.assertEqual(c, py)

    def test_old_core_refuses_bigbuf(self):
        """a core from before the pool (c57646d) refuses a file with the flag: "unknown plugin flags", no crash"""
        old = self.work / 'old'
        for rel in ('synth_sdk/kennel/kn_load.c', 'synth_sdk/kennel/kn_load.h'):
            r = subprocess.run(['git', '-C', str(SDK), 'show', 'c57646d:' + rel], capture_output=True)
            if r.returncode:
                self.skipTest('c57646d not in this checkout')
            (old / Path(rel).parent.name).mkdir(parents=True, exist_ok=True)
            (old / Path(rel).parent.name / Path(rel).name).write_bytes(r.stdout)
        (old / 'harness').mkdir(exist_ok=True)
        shutil.copy(SDK / 'harness/kennel_load_host.c', old / 'harness')
        exe = old / 'old_load_host'
        subprocess.run([CC, '-O2', '-Wall', '-o', str(exe), str(old / 'harness/kennel_load_host.c'),
                        str(old / 'kennel/kn_load.c')], check=True)
        f, o = self.work / 'old_in.knl', self.work / 'old_out.bin'
        for data, want in ((self.bigdecl(), False), (self.files['supersaw'], True)):
            f.write_bytes(data)
            r = subprocess.run([str(exe), str(f), hex(BASES[0]), str(o)] + [f'{n}={a:#x}' for n, a in self.exports(data).items()],
                               capture_output=True, text=True, env={'KN_API': '1'})
            self.assertEqual(r.returncode == 0, want, r.stderr)
            if not want:
                self.assertIn('unknown plugin flags', r.stderr)


if __name__ == '__main__':
    unittest.main()
