"""op1r .op1p files in kennel's loader (synth_sdk/plugload/op1p_load.c, kennel/kn_validate.c): old 12-byte mono FX,
op1r 42's 16-byte stereo FX (OP1P_F_STEREO), op1r 44's coarse synth knobs, flag and import refusals.

    python3 -m unittest discover -s tools/kennel -p 'test_op1p.py'

Fixtures: small import-free plugins packed with pack.py and converted with op1p.from_knl, then loaded by
harness/op1p_load_host.c (the production parse / relocate / check steps of kn_boot.c load_op1p). An accepted image
must equal reloc.py's relocation of the source .knl. Needs a host C compiler and the Blackfin toolchain.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import op1p
import pack
import reloc

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'synth_sdk'))
import kn_mem  # noqa: E402 (synth_sdk/kn_mem.h)
BASE = kn_mem.ARENA_LO
CC = shutil.which('cc')
try:
    pack.find_toolchain()
    HAVE_TC = True
except pack.PackError:
    HAVE_TC = False

FIXTURE = pack.SDK / 'harness/op1p_fixture'          # stfx: stereo FX, stsyn: synth (import-free)


@unittest.skipUnless(CC and HAVE_TC, 'needs a host C compiler and the Blackfin toolchain')
class Op1p(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'op1p_load_host'
        subprocess.run([CC, '-O1', '-Wall', '-Werror', '-Wno-unknown-pragmas', '-I' + str(pack.SDK), '-o', str(cls.exe),
                        str(pack.SDK / 'harness/op1p_load_host.c'), str(pack.SDK / 'plugload/op1p_load.c'),
                        str(pack.SDK / 'kennel/kn_validate.c')], check=True)
        cls.fx = pack.pack_dir(FIXTURE / 'stfx', cls.work / 'stfx.knl')[0]
        cls.synth = pack.pack_dir(FIXTURE / 'stsyn', cls.work / 'stsyn.knl')[0]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def load(self, data, exports=()):
        path, out = self.work / 'in.op1p', self.work / 'out.bin'
        path.write_bytes(data)
        out.unlink(missing_ok=True)
        r = subprocess.run([str(self.exe), str(path), hex(BASE), str(out), *exports], capture_output=True, text=True)
        if r.returncode:
            return None, r.stderr.strip()
        v = r.stdout.split()
        info = {v[i]: int(v[i + 1], 0) for i in range(0, len(v), 2)}
        info['image'] = out.read_bytes()
        return info, None

    def expected_image(self, knl):
        return reloc.relocate(reloc.parse(knl), BASE, {})

    # ---- a 12-byte mono FX entry at the very end of the image: what op1r < 42 files have ----
    def mono_tail(self, flags=0):
        """the FX's mono prefix copied to the end of the image (its two callback relocations with it)"""
        p = reloc.parse(self.fx)
        e, size = p['entry_offset'], p['image_size']
        image = bytearray(p['image']) + p['image'][e:e + 12]
        relocs = []
        for off, typ, sym, addend in p['relocs']:
            target = addend + 12 if addend >= size else addend      # bss moves up by the 12 bytes
            relocs.append((off, typ, target, 0))
            if e <= off < e + 8:
                relocs.append((off - e + size, typ, target, 0))
        bss = p['load_size'] - size
        return op1p.build(op1p.FX, p['type_name'], image, bss, size, relocs, flags=flags), size

    def test_old_mono_fx_12_byte_entry(self):
        data, entry = self.mono_tail()
        info, err = self.load(data)
        self.assertIsNone(err)
        self.assertEqual(info['stereo'], 0)
        callbacks = struct.unpack_from('<II', info['image'], entry)
        self.assertTrue(all(BASE <= c < BASE + entry for c in callbacks), callbacks)

    def test_old_mono_fx_file_has_no_stereo(self):
        info, err = self.load(op1p.from_knl(self.fx))       # 16 bytes there, but no flag: never read
        self.assertIsNone(err)
        self.assertEqual(info['stereo'], 0)
        self.assertEqual(info['image'], self.expected_image(self.fx))

    def test_stereo_fx(self):
        info, err = self.load(op1p.from_knl(self.fx, op1p.F_STEREO | 5 << 8))   # with a preferred number too
        self.assertIsNone(err)
        img = info['image']
        self.assertEqual(img, self.expected_image(self.fx))
        e = reloc.parse(self.fx)['entry_offset']
        self.assertEqual(info['stereo'], struct.unpack_from('<I', img, e + 12)[0])
        self.assertTrue(BASE <= info['stereo'] < BASE + reloc.parse(self.fx)['text_size'])

    def test_stereo_flag_with_truncated_entry(self):
        data, _ = self.mono_tail(op1p.F_STEREO)               # entry + 16 runs past the image
        self.assertEqual(self.load(data), (None, 'error: header'))

    def stereo_callback(self, target):
        """the stereo FX with its render_stereo word changed: None = 0 and no relocation, else a local target"""
        p = reloc.parse(self.fx)
        field = p['entry_offset'] + 12
        image = bytearray(p['image'])
        relocs = []
        for off, typ, sym, addend in p['relocs']:
            if off == field:
                if target is None:
                    struct.pack_into('<I', image, off, 0)
                    continue
                addend = target
            relocs.append((off, typ, addend, 0))
        return op1p.build(op1p.FX, p['type_name'], image, p['load_size'] - p['image_size'], p['entry_offset'],
                          relocs, flags=op1p.F_STEREO)

    def test_stereo_callback_missing_or_outside(self):
        p = reloc.parse(self.fx)
        cases = {'missing': None, 'odd': 1, 'in bss': p['image_size'], 'past the plugin': p['load_size']}
        for what, target in cases.items():
            with self.subTest(what):
                self.assertEqual(self.load(self.stereo_callback(target)),
                                 (None, 'error: invalid plugin descriptor or callback'))
        self.assertIsNotNone(self.load(self.stereo_callback(0))[0])   # the first instruction: inside

    def test_stereo_flag_on_synth_and_unknown_flags(self):
        for what, data in {'stereo synth': op1p.from_knl(self.synth, op1p.F_STEREO),
                           'bit 2': op1p.from_knl(self.fx, 4),
                           'bit 20': op1p.from_knl(self.synth, 1 << 20),
                           'bit 31': op1p.from_knl(self.fx, 1 << 31)}.items():
            with self.subTest(what):
                self.assertEqual(self.load(data), (None, 'error: unknown or misplaced header flags'))

    def test_synth_and_coarse(self):
        info, err = self.load(op1p.from_knl(self.synth))
        self.assertIsNone(err)
        self.assertEqual((info['kind'], info['stereo'], info['coarse']), (op1p.SYNTH, 0, 0))
        self.assertEqual(info['image'], self.expected_image(self.synth))
        info, err = self.load(op1p.from_knl(self.synth, op1p.coarse_bits([0, 3]) | op1p.F_USES_SAMPLE))
        self.assertIsNone(err)
        self.assertEqual(info['coarse'], 0b1001)
        info, err = self.load(op1p.from_knl(self.fx, op1p.coarse_bits([1])))   # FX: op1r ignores it, so do we
        self.assertIsNone(err)
        self.assertEqual(info['coarse'], 0)

    def test_missing_import(self):
        p = reloc.parse(self.synth)
        data = op1p.build(op1p.SYNTH, p['type_name'], p['image'], p['load_size'] - p['image_size'], p['entry_offset'],
                          [(o, t, a, 0) for o, t, s, a in p['relocs']], imports=['op1_nope'])
        self.assertEqual(self.load(data), (None, 'error: an import is not exported by the core'))
        self.assertIsNotNone(self.load(data, ['op1_nope=0x01E00100'])[0])

    def test_round_trip(self):
        h = op1p.parse(op1p.from_knl(self.fx, op1p.F_STEREO))
        self.assertEqual((h['kind'], h['name'], h['flags']), (op1p.FX, 'stfx', op1p.F_STEREO))


if __name__ == '__main__':
    unittest.main()
