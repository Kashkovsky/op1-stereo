"""The engine hooks of an engine with its own pages (op1_plugin.h op1_engine_ext2_t, 2026-11-14): plugin.json
engine_input / t4_page / service set header bits 9..11 (0x200 / 0x400 / 0x800) and make the entry 40 bytes; the packer,
reloc.py and kn_load.c accept and refuse the same files (an FX, a sampler, an input engine, a short entry, unknown bits
on an older core's mask). kn_validate's checks of the fields are in synth_sdk/harness/eng_hooks_test.c.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import json
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import pack
import reloc
from test_own_env import OwnEnvelopeFlag

SRC = '''#include "op1_plugin.h"
static void on(void *self, const int16_t *p) { (void)self; (void)p; }
static void render(void *self, int16_t *out, const int16_t *p) { (void)self; (void)p; out[0] = 0; }
static void off(void *self) { (void)self; }
static int done(void *self) { (void)self; return 1; }
static void block(int16_t *bus, int fresh) { (void)fresh; bus[0] = 0; }
static int input(int page, int ev, int a, int b) { return page + ev + a + b > 0; }
static void service(int ev, int32_t arg) { (void)ev; (void)arg; }
static void pinit(void *s) { (void)s; }
static void pupdate(void *s, int dt) { (void)s; (void)dt; }
static const op1_screen_t T2 = {pinit, pupdate}, T4 = {pinit, pupdate};
const op1_engine_ext2_t ENGINE_all = {{{on, render, off, {0,0,0,0}}, done, block, &T2}, input, &T4, service};
const op1_engine_ext2_t ENGINE_input = {{{on, render, off, {0,0,0,0}}, 0, 0, 0}, input, 0, 0};
const op1_engine_ext_t ENGINE_short = {{on, render, off, {0,0,0,0}}, done, block, &T2};
'''
ALL = {'own_envelope': True, 'sum_block': True, 't2_page': True, 't2_swallow': True,
       'engine_input': True, 't4_page': True, 'service': True}


class EngineHookFlags(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        import shutil
        import subprocess
        cls.exe = cls.work / 'loader'
        subprocess.run([shutil.which('cc'), '-O2', '-Wall', '-Werror', '-o', str(cls.exe),
                        str(pack.SDK / 'harness/kennel_load_host.c'), str(pack.SDK / 'kennel/kn_load.c')], check=True)
        folder = cls.work / 'hook_test'
        folder.mkdir()
        (folder / 'hook_test.c').write_text(SRC)
        cls.meta = dict({'name': 'hook_test', 'kind': 'synth', 'symbol': 'ENGINE_all', 'sources': ['hook_test.c'],
                         'loadable': True}, **ALL)
        (folder / 'plugin.json').write_text(json.dumps(cls.meta))
        cls.data, _ = pack.pack_dir(folder, cls.work / 'hook_test.knl', keep=folder)
        cls.obj = (folder / 'hook_test.ro').read_bytes()
        cls.plugin = reloc.parse(cls.data)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    altered = OwnEnvelopeFlag.altered
    load = OwnEnvelopeFlag.load

    def test_bits(self):
        self.assertEqual((reloc.FLAG_ENG_INPUT, reloc.FLAG_T4_PAGE, reloc.FLAG_ENG_SERVICE), (0x200, 0x400, 0x800))
        self.assertEqual(self.plugin['flags'] & 0xFFF, 0xFE0)
        for key, bit in (('engine_input', 0x200), ('t4_page', 0x400), ('service', 0x800)):
            with self.subTest(key):
                one, _ = pack.pack(dict(self.meta, **{k: k == key for k in ('engine_input', 't4_page', 'service')}), self.obj)
                self.assertEqual(reloc.parse(one)['flags'] & reloc.FLAG_EXT2, bit)
        none, _ = pack.pack(dict(self.meta, engine_input=False, t4_page=False, service=False), self.obj)
        self.assertEqual(reloc.parse(none)['flags'] & reloc.FLAG_EXT2, 0)

    def test_loaders_accept(self):
        self.assertIsNotNone(self.load(self.data))
        alone, _ = pack.pack({'name': 'hook_test', 'kind': 'synth', 'symbol': 'ENGINE_input', 'loadable': True,
                              'engine_input': True}, self.obj)                  # no own envelope, sum or T2 page
        self.assertIsNotNone(self.load(alone))

    def test_refusals_agree_between_c_and_python(self):
        own = reloc.FLAG_OWN_ENV
        for what, field, value in [('input engine', 'flags', reloc.FLAG_INPUT | reloc.FLAG_ENG_INPUT),
                                   ('sampler', 'flags', reloc.FLAG_USES_SAMPLE | reloc.FLAG_T4_PAGE),
                                   ('fx kind', 'kind', reloc.KIND_FX),
                                   ('unknown bit 12', 'flags', own | 0x1000),
                                   ('entry past the image', 'entry_offset', self.plugin['image_size'] - 36)]:
            with self.subTest(what):
                self.assertIsNone(self.load(self.altered(field, value)))

    def test_packer_refusals(self):
        for what, change in [('not a boolean', {'service': 1}),
                             ('input engine', {'input_engine': True, 'own_envelope': False, 'sum_block': False,
                                               't2_page': False, 't2_swallow': False}),
                             ('sampler', {'uses_sample': True, 'own_envelope': False, 'sum_block': False,
                                          't2_page': False, 't2_swallow': False}),
                             ('fx kind', {'kind': 'fx', 'own_envelope': False, 'sum_block': False, 't2_page': False,
                                          't2_swallow': False}),
                             ('28-byte entry', {'symbol': 'ENGINE_short'})]:
            with self.subTest(what), self.assertRaises(pack.PackError):
                pack.pack(dict(self.meta, **change), self.obj)


if __name__ == '__main__':
    unittest.main()
