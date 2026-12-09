"""Coarse engine knobs in the .knl format (plugin.json "coarse", op1r 44): header flag bits 16..19, synth only, the
same verdict from the C loader (kennel/kn_load.c) and reloc.py. The stepping itself: harness/coarse_test.c.

    python3 -m unittest discover -s tools/kennel -p 'test_coarse.py'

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
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'synth_sdk'))
import kn_mem  # noqa: E402 (synth_sdk/kn_mem.h)
import pack
import reloc

CC = shutil.which('cc')
try:
    pack.find_toolchain()
    HAVE_TC = True
except pack.PackError:
    HAVE_TC = False
SRC = '''#include "op1_plugin.h"
static void on(void *s, const int16_t *p) { (void)s; (void)p; }
static void render(void *s, int16_t *o, const int16_t *p) { (void)s; for (int i = 0; i < 128; i++) o[i] = p[0]; }
const op1_engine_t ENGINE_c = {on, render, 0, {1,0,0,0}};
static void fx_init(int pos) { (void)pos; }
static void fx_render(int pos, int16_t *b, const int16_t *p) { (void)pos; b[0] = p[0]; }
const op1_fx_t FX_c = {fx_init, fx_render, {0,0,0,0}};
'''


@unittest.skipUnless(CC and HAVE_TC, 'needs a host C compiler and the Blackfin toolchain')
class Coarse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'loader'
        subprocess.run([CC, '-O1', '-Wall', '-Werror', '-o', str(cls.exe), str(pack.SDK / 'harness/kennel_load_host.c'),
                        str(pack.SDK / 'kennel/kn_load.c')], check=True)
        (cls.work / 'c.c').write_text(SRC)
        gcc, _ = pack.find_toolchain()
        obj = cls.work / 'c.o'
        pack.run([gcc, *pack.CFLAGS, f'-I{pack.SDK}', '-c', str(cls.work / 'c.c'), '-o', str(obj)])
        cls.ro = pack.link_relocatable([str(obj)], cls.work / 'c.ro').read_bytes()
        cls.meta = {'name': 'coarse_t', 'kind': 'synth', 'symbol': 'ENGINE_c', 'sources': ['c.c'], 'loadable': True}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def verdict(self, data):
        path = self.work / 'in.knl'
        path.write_bytes(data)
        c = subprocess.run([str(self.exe), str(path), hex(kn_mem.ARENA_LO), str(self.work / 'out.bin')],
                           capture_output=True, text=True)
        try:
            py = reloc.parse(data, 1)
        except reloc.PluginError as e:
            py = str(e)
        self.assertEqual(c.returncode == 0, isinstance(py, dict), (c.stderr, py))
        return py if isinstance(py, dict) else c.stderr.strip()

    def test_flag_bits_and_loader(self):
        for knobs, bits in (([], 0), ([0], 1), ([0, 3], 9), ([1, 2, 3, 0], 15)):
            with self.subTest(knobs):
                data, _ = pack.pack(dict(self.meta, coarse=knobs), self.ro)
                p = self.verdict(data)
                self.assertEqual(p['flags'] >> 16 & 15, bits)
                self.assertEqual(p['flags'] & ~0xF0000, 0)
                self.assertEqual(p['coarse'], sorted(knobs))

    def test_packer_refuses(self):
        for change in ({'coarse': [4]}, {'coarse': [-1]}, {'coarse': [0, 0]}, {'coarse': 1}, {'coarse': ['0']},
                       {'coarse': [True]}, {'kind': 'fx', 'symbol': 'FX_c', 'coarse': [0]}):
            with self.subTest(change), self.assertRaises(pack.PackError):
                pack.pack(dict(self.meta, **change), self.ro)

    def test_loader_refuses_coarse_fx_and_unknown_bits(self):
        fx, _ = pack.pack(dict(self.meta, kind='fx', symbol='FX_c'), self.ro)
        for flags, why in ((1 << 16, 'coarse knobs require synth kind'), (1 << 20, 'unknown plugin flags')):
            with self.subTest(flags):
                d = bytearray(fx)
                v = list(reloc.HEADER.unpack_from(d))
                v[reloc.FIELDS.index('flags')] = flags
                reloc.HEADER.pack_into(d, 0, *v)
                struct.pack_into('<I', d, 12, reloc.crc32(bytes(d)))
                self.assertIn(why, self.verdict(bytes(d)))


if __name__ == '__main__':
    unittest.main()
