"""Crash-report image map (synth_sdk/kennel/kn_images.h) and tools/kennel/symbolicate.py: the C layout read back in
Python, a relocated callback address turned into file + offset + symbol, core addresses, refusals.

    python3 -m unittest discover -s tools/kennel -p 'test_symbolicate.py'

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
import pack
import reloc
import symbolicate as S

CC = shutil.which('cc')
try:
    pack.find_toolchain()
    HAVE_TC = True
except pack.PackError:
    HAVE_TC = False
FIXTURE = pack.SDK / 'harness/op1p_fixture'
BASE = 0x02981000


@unittest.skipUnless(CC, 'needs a host C compiler')
class Layout(unittest.TestCase):
    def test_c_struct_reads_back(self):
        with tempfile.TemporaryDirectory() as tmp:
            src, exe, out = Path(tmp) / 'm.c', Path(tmp) / 'm', Path(tmp) / 'map.bin'
            src.write_text(r'''#include <stdio.h>
#include <string.h>
#include "kennel/kn_images.h"
static uint32_t words[(16 + 3 * 44) / 4];
int main(int c, char **v) {
    (void)c;
    kn_img_map *m = (kn_img_map *)words;
    m->magic = KN_IMG_MAGIC; m->version = KN_IMG_VERSION; m->rec_size = sizeof(kn_img_rec);
    m->cap = 3; m->count = 2;
    kn_img_rec *r = &m->rec[0];
    r->base = 0x02980000; r->load_size = 300; r->image_size = 200; r->text_size = 120; r->crc = 0xdeadbeef;
    r->file_size = 999; r->format = KN_IMG_KNL; r->kind = 2; r->dir = 1; strcpy(r->id, "fifteen_chars_x");
    r[1] = r[0]; r[1].base = 0x02980200; r[1].format = KN_IMG_OP1P; r[1].dir = 0; strcpy(r[1].id, "a");
    FILE *f = fopen(v[1], "wb"); fwrite(words, 1, sizeof words, f); fclose(f);
    return sizeof(kn_img_rec) != 44 || sizeof(kn_img_map) != 16;
}
''')
            subprocess.run([CC, '-Wall', '-Werror', '-I' + str(pack.SDK), str(src), '-o', str(exe)], check=True)
            subprocess.run([str(exe), str(out)], check=True)
            recs = S.parse_map(out.read_bytes())
        self.assertEqual([r['path'] for r in recs], ['content/fifteen_chars_x.knl', 'plugins/a.op1p'])
        self.assertEqual((recs[0]['base'], recs[0]['load'], recs[0]['image'], recs[0]['text'], recs[0]['crc'],
                          recs[0]['size'], recs[0]['kind']), (0x02980000, 300, 200, 120, 0xdeadbeef, 999, 'fx'))
        self.assertEqual(S.parse_map(S.build_map(recs)), recs)

    def test_refusals(self):
        good = S.build_map([dict(path='plugins/x.knl', base=BASE, load=8, image=8, text=4, crc=1, size=9, kind='fx')])
        for what, data in {'magic': b'\0' * 16, 'short': good[:10], 'records cut': good[:-1],
                           'version': good[:4] + struct.pack('<H', 2) + good[6:]}.items():
            with self.subTest(what), self.assertRaises(S.MapError):
                S.parse_map(data)


@unittest.skipUnless(HAVE_TC, 'needs the Blackfin toolchain')
class Symbols(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.knl = pack.pack_dir(FIXTURE / 'stfx', cls.work / 'stfx.knl', keep=cls.work / 'stfx')[0]
        cls.p = reloc.parse(cls.knl)
        cls.img = reloc.relocate(cls.p, BASE, {})

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def images(self, path='plugins/stfx.knl', crc=None):
        p = self.p
        return [dict(path='content/other.knl', id='other', base=0x02980000, load=0x1000, image=0x800, text=0x400,
                     crc=0, size=1, kind='synth'),
                dict(path=path, id=Path(path).stem, base=BASE, load=p['load_size'], image=p['image_size'],
                     text=p['text_size'], crc=p['crc32'] if crc is None else crc, size=len(self.knl), kind='fx')]

    def test_relocated_callbacks_name_their_functions(self):
        e = self.p['entry_offset']
        init, mono, _, stereo = struct.unpack_from('<IIII', self.img, e)   # what the core will call
        dirs = [str(self.work)]
        imgs = self.images()
        self.assertTrue(S.symbolicate(mono, imgs, (), dirs).endswith('plugins/stfx.knl +%#x (text) _mono' % (mono - BASE)))
        self.assertTrue(S.symbolicate(stereo + 4, imgs, (), dirs).endswith(' _stereo+0x4'))
        self.assertTrue(S.symbolicate(init, imgs, (), dirs).endswith(' _init'))
        self.assertIn('(data) _FX_stfx', S.symbolicate(BASE + e, imgs, (), dirs))
        self.assertIn('(bss)', S.symbolicate(BASE + self.p['load_size'] - 1, imgs, (), dirs))
        # the same file loaded as .op1p: same image, offsets from its own record
        self.assertIn('plugins/stfx.op1p +', S.symbolicate(mono, self.images('plugins/stfx.op1p'), (), dirs))
        # a .knl that is not the loaded one (CRC differs): offset only, no wrong symbol
        self.assertTrue(S.symbolicate(mono, self.images(crc=1), (), dirs).endswith('(text)'))

    def test_core_and_outside(self):
        sym = self.work / 'synth.sym'
        sym.write_text('01e00000 T _start\n01e00100 t _helper\n01e01000 D _table\n')
        core = S.core_symbols(sym)
        self.assertEqual(S.symbolicate(0x01E00106, self.images(), core), '0x01e00106 core _helper+0x6')
        self.assertEqual(S.symbolicate(0x02B00000, self.images()), '0x02b00000 not in a loaded plugin image')

    def test_cli(self):
        m = self.work / 'map.bin'
        m.write_bytes(S.build_map(self.images()))
        mono = struct.unpack_from('<I', self.img, self.p['entry_offset'] + 4)[0]
        r = subprocess.run([sys.executable, str(Path(S.__file__)), '--map', str(m), '--plugins', str(self.work),
                            '--list', hex(mono)], capture_output=True, text=True, check=True)
        self.assertIn('plugins/stfx.knl', r.stdout)
        self.assertTrue(r.stdout.strip().endswith('_mono'), r.stdout)


if __name__ == '__main__':
    unittest.main()
