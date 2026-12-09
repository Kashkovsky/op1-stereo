"""The own_envelope flag (KN_FLAG_OWN_ENV), the voice-sum block (KN_FLAG_SUM) and the T2 page (KN_FLAG_T2_PAGE,
KN_FLAG_T2_SWALLOW), alone and together: packer, reloc.py and kn_load.c accept and refuse the same files. No production
plugin is built; tiny synths with op1_engine_env_t / op1_engine_sum_t / op1_engine_ext_t entries are, and the test
plugins synth_sdk/harness/envpage and envpage_swallow (op1_engine_ext_t; t2_swallow, KN_FLAG_T2_SWALLOW)."""
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'synth_sdk'))
import kn_mem  # noqa: E402 (synth_sdk/kn_mem.h)
import pack
import reloc

SRC = '''#include "op1_plugin.h"
static void on(void *self, const int16_t *p) { (void)self; (void)p; }
static void render(void *self, int16_t *out, const int16_t *p) { (void)self; (void)p; out[0] = 0; }
static void off(void *self) { (void)self; }
static int done(void *self) { (void)self; return 1; }
const op1_engine_env_t ENGINE_env = {{on, render, off, {0,0,0,0}}, done};
const op1_engine_t ENGINE_plain = {on, render, off, {0,0,0,0}};
'''


class OwnEnvelopeFlag(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'loader'
        subprocess.run([shutil.which('cc'), '-O2', '-Wall', '-Werror', '-o', str(cls.exe),
                        str(pack.SDK / 'harness/kennel_load_host.c'), str(pack.SDK / 'kennel/kn_load.c')], check=True)
        folder = cls.work / 'env_test'
        folder.mkdir()
        (folder / 'env_test.c').write_text(SRC)
        cls.meta = {'name': 'env_test', 'kind': 'synth', 'symbol': 'ENGINE_env', 'sources': ['env_test.c'],
                    'loadable': True, 'own_envelope': True}
        (folder / 'plugin.json').write_text(json.dumps(cls.meta))
        cls.data, _ = pack.pack_dir(folder, cls.work / 'env_test.knl', keep=folder)
        cls.obj = (folder / 'env_test.ro').read_bytes()
        cls.plugin = reloc.parse(cls.data)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def altered(self, field, value):
        data = bytearray(self.data)
        values = list(reloc.HEADER.unpack_from(data))
        values[reloc.FIELDS.index(field)] = value
        reloc.HEADER.pack_into(data, 0, *values)
        struct.pack_into('<I', data, 12, reloc.crc32(data))
        return bytes(data)

    def load(self, data, base=kn_mem.ARENA_LO):
        path, output = self.work / 'input.knl', self.work / 'output.bin'
        path.write_bytes(data)
        output.unlink(missing_ok=True)
        c = subprocess.run([str(self.exe), str(path), hex(base), str(output)], capture_output=True, text=True)
        try:
            py = reloc.relocate(reloc.parse(data, 1), base, {})
        except reloc.PluginError:
            py = None
        self.assertEqual(c.returncode == 0, py is not None, c.stderr)
        if py is not None:
            self.assertEqual(output.read_bytes(), py)
        return py

    def test_packer_sets_bit_5(self):
        self.assertEqual(reloc.FLAG_OWN_ENV, 0x20)
        self.assertTrue(self.plugin['flags'] & reloc.FLAG_OWN_ENV)
        plain, _ = pack.pack(dict(self.meta, own_envelope=False, symbol='ENGINE_plain'), self.obj)
        self.assertFalse(reloc.parse(plain)['flags'] & reloc.FLAG_OWN_ENV)
        unset = {k: v for k, v in self.meta.items() if k != 'own_envelope'}
        plain, _ = pack.pack(dict(unset, symbol='ENGINE_plain'), self.obj)
        self.assertFalse(reloc.parse(plain)['flags'] & reloc.FLAG_OWN_ENV)

    def test_loaders_accept_the_flagged_synth_and_the_unflagged_prefix(self):
        self.assertIsNotNone(self.load(self.data))
        self.assertIsNotNone(self.load(self.altered('flags', 0)))      # the 16-byte prefix is a valid old entry

    def test_flag_refusals_agree_between_c_and_python(self):
        for what, field, value in [('fx kind', 'kind', reloc.KIND_FX), ('feature kind', 'kind', reloc.KIND_FEATURE),
                                   ('uses_sample', 'flags', reloc.FLAG_OWN_ENV | reloc.FLAG_USES_SAMPLE),
                                   ('input', 'flags', reloc.FLAG_OWN_ENV | reloc.FLAG_INPUT),
                                   ('unknown bit 7', 'flags', reloc.FLAG_OWN_ENV | 0x80),
                                   ('entry too short', 'entry_offset', self.plugin['image_size'] - 16)]:
            with self.subTest(what):
                self.assertIsNone(self.load(self.altered(field, value)))

    def test_packer_refusals(self):
        for what, change in [('not a boolean', {'own_envelope': 1}),
                             ('fx', {'kind': 'fx'}),
                             ('uses_sample', {'uses_sample': True}),
                             ('input_engine', {'input_engine': True})]:
            with self.subTest(what), self.assertRaises(pack.PackError):
                pack.pack(dict(self.meta, **change), self.obj)
        with self.assertRaises(pack.PackError):                        # the entry symbol is only the 16-byte prefix
            pack.pack(dict(self.meta, symbol='ENGINE_plain'), self.obj)


class T2PageFlag(unittest.TestCase):
    """plugin.json t2_page: header bit 7 (0x80), only with own_envelope, a 28-byte entry (harness/envpage)."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'loader'
        subprocess.run([shutil.which('cc'), '-O2', '-Wall', '-Werror', '-o', str(cls.exe),
                        str(pack.SDK / 'harness/kennel_load_host.c'), str(pack.SDK / 'kennel/kn_load.c')], check=True)
        folder = pack.SDK / 'harness/envpage'
        cls.meta = json.loads((folder / 'plugin.json').read_text())
        keep = cls.work / 'obj'
        cls.data, _ = pack.pack_dir(folder, cls.work / 'envpage.knl', keep=keep)
        cls.obj = (keep / 'envpage.ro').read_bytes()
        cls.plugin = reloc.parse(cls.data)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    altered = OwnEnvelopeFlag.altered

    def load(self, data, base=kn_mem.ARENA_LO):                    # as OwnEnvelopeFlag.load, with its imports (sq_*)
        path, output = self.work / 'input.knl', self.work / 'output.bin'
        path.write_bytes(data)
        output.unlink(missing_ok=True)
        exports = {name: base - 0x1000 * (i + 1) for i, name in enumerate(self.plugin['imports'])}
        c = subprocess.run([str(self.exe), str(path), hex(base), str(output)] + [f'{k}={v:#x}' for k, v in exports.items()],
                           capture_output=True, text=True)
        try:
            py = reloc.relocate(reloc.parse(data, 1), base, exports)
        except reloc.PluginError:
            py = None
        self.assertEqual(c.returncode == 0, py is not None, c.stderr)
        if py is not None:
            self.assertEqual(output.read_bytes(), py)
        return py

    def test_packer_sets_bit_7(self):
        self.assertEqual(reloc.FLAG_T2_PAGE, 0x80)
        self.assertEqual(self.plugin['flags'] & (reloc.FLAG_OWN_ENV | reloc.FLAG_T2_PAGE), 0xA0)
        plain, _ = pack.pack(dict(self.meta, t2_page=False), self.obj)
        self.assertEqual(reloc.parse(plain)['flags'] & 0xA0, reloc.FLAG_OWN_ENV)

    def test_loaders_accept_it_and_the_20_byte_prefix(self):
        self.assertIsNotNone(self.load(self.data))
        self.assertIsNotNone(self.load(self.altered('flags', reloc.FLAG_OWN_ENV)))   # an own-envelope engine, stock T2

    def test_refusals_agree_between_c_and_python(self):
        for what, field, value in [('without own_envelope', 'flags', reloc.FLAG_T2_PAGE),
                                   ('input and t2 page', 'flags', reloc.FLAG_INPUT | reloc.FLAG_T2_PAGE),
                                   ('entry too short', 'entry_offset', self.plugin['image_size'] - 24)]:
            with self.subTest(what):
                self.assertIsNone(self.load(self.altered(field, value)))

    def test_packer_refusals(self):
        for what, change in [('not a boolean', {'t2_page': 1}),
                             ('no own_envelope', {'own_envelope': False}),
                             ('input engine', {'own_envelope': False, 'input_engine': True})]:
            with self.subTest(what), self.assertRaises(pack.PackError):
                pack.pack(dict(self.meta, **change), self.obj)


class T2SwallowFlag(unittest.TestCase):
    """plugin.json t2_swallow: header bit 8 (0x100), only with t2_page; the entry stays 28 bytes (harness/envpage_swallow)."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'loader'
        subprocess.run([shutil.which('cc'), '-O2', '-Wall', '-Werror', '-o', str(cls.exe),
                        str(pack.SDK / 'harness/kennel_load_host.c'), str(pack.SDK / 'kennel/kn_load.c')], check=True)
        folder = pack.SDK / 'harness/envpage_swallow'
        cls.meta = json.loads((folder / 'plugin.json').read_text())
        keep = cls.work / 'obj'
        cls.data, _ = pack.pack_dir(folder, cls.work / 'envpage_swallow.knl', keep=keep)
        cls.obj = (keep / 'envpage_swallow.ro').read_bytes()
        cls.plugin = reloc.parse(cls.data)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    altered = OwnEnvelopeFlag.altered
    load = T2PageFlag.load

    def test_packer_sets_bit_8(self):
        self.assertEqual(reloc.FLAG_T2_SWALLOW, 0x100)
        self.assertEqual(self.plugin['flags'] & (reloc.FLAG_OWN_ENV | reloc.FLAG_T2_PAGE | reloc.FLAG_T2_SWALLOW), 0x1A0)
        plain, _ = pack.pack(dict(self.meta, t2_swallow=False), self.obj)
        self.assertEqual(reloc.parse(plain)['flags'] & 0x1A0, 0xA0)

    def test_loaders_accept_it(self):
        self.assertIsNotNone(self.load(self.data))

    def test_refusals_agree_between_c_and_python(self):
        for what, value in [('without t2 page', reloc.FLAG_OWN_ENV | reloc.FLAG_T2_SWALLOW),
                            ('without own envelope', reloc.FLAG_T2_SWALLOW)]:
            with self.subTest(what):
                self.assertIsNone(self.load(self.altered('flags', value)))

    def test_packer_refusals(self):
        for what, change in [('not a boolean', {'t2_swallow': 1}),
                             ('no t2_page', {'t2_page': False})]:
            with self.subTest(what), self.assertRaises(pack.PackError):
                pack.pack(dict(self.meta, **change), self.obj)


SUM_SRC = SRC + '''static void block(int16_t *bus, int fresh) { (void)fresh; bus[0] = 0; }
static void pinit(void *s) { (void)s; }
static void pupdate(void *s, int dt) { (void)s; (void)dt; }
static const op1_screen_t PAGE = {pinit, pupdate};
const op1_engine_sum_t ENGINE_sum = {{on, render, off, {0,0,0,0}}, 0, block};
const op1_engine_ext_t ENGINE_ext = {{on, render, off, {0,0,0,0}}, done, block, &PAGE};
'''


class SumAndT2Flags(unittest.TestCase):
    """plugin.json sum_block (bit 6, 0x40, a 24-byte op1_engine_sum_t) alone, and with own_envelope, t2_page and
    t2_swallow (0x1E0, the 28-byte op1_engine_ext_t with block at +20 and the page at +24): kastle's combination."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'loader'
        subprocess.run([shutil.which('cc'), '-O2', '-Wall', '-Werror', '-o', str(cls.exe),
                        str(pack.SDK / 'harness/kennel_load_host.c'), str(pack.SDK / 'kennel/kn_load.c')], check=True)
        folder = cls.work / 'sum_test'
        folder.mkdir()
        (folder / 'sum_test.c').write_text(SUM_SRC)
        cls.sum_meta = {'name': 'sum_test', 'kind': 'synth', 'symbol': 'ENGINE_sum', 'sources': ['sum_test.c'],
                        'loadable': True, 'sum_block': True}
        cls.all_meta = dict(cls.sum_meta, symbol='ENGINE_ext', own_envelope=True, t2_page=True, t2_swallow=True)
        (folder / 'plugin.json').write_text(json.dumps(cls.sum_meta))
        cls.sum_data, _ = pack.pack_dir(folder, cls.work / 'sum_test.knl', keep=folder)
        cls.obj = (folder / 'sum_test.ro').read_bytes()
        cls.all_data, _ = pack.pack(cls.all_meta, cls.obj)
        cls.data = cls.all_data
        cls.plugin = reloc.parse(cls.all_data)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    altered = OwnEnvelopeFlag.altered
    load = OwnEnvelopeFlag.load

    def test_packer_sets_the_bits(self):
        self.assertEqual(reloc.FLAG_SUM, 0x40)
        self.assertEqual(reloc.parse(self.sum_data)['flags'] & 0x1E0, reloc.FLAG_SUM)
        self.assertEqual(self.plugin['flags'] & 0x1E0, 0x1E0)
        no_swallow, _ = pack.pack(dict(self.all_meta, t2_swallow=False), self.obj)
        self.assertEqual(reloc.parse(no_swallow)['flags'] & 0x1E0, 0xE0)
        no_page, _ = pack.pack(dict(self.all_meta, t2_page=False, t2_swallow=False), self.obj)
        self.assertEqual(reloc.parse(no_page)['flags'] & 0x1E0, 0x60)

    def test_loaders_accept_each_and_both(self):
        self.assertIsNotNone(self.load(self.sum_data))                                    # SUM alone, 24 bytes
        self.assertIsNotNone(self.load(self.all_data))                                    # SUM + T2 + swallow, 28
        self.assertIsNotNone(self.load(self.altered('flags', reloc.FLAG_OWN_ENV | reloc.FLAG_SUM | reloc.FLAG_T2_PAGE)))
        self.assertIsNotNone(self.load(self.altered('flags', reloc.FLAG_OWN_ENV | reloc.FLAG_T2_PAGE)))   # page alone
        self.assertIsNotNone(self.load(self.altered('flags', reloc.FLAG_SUM)))            # the 24-byte prefix

    def test_refusals_agree_between_c_and_python(self):
        size = self.plugin['image_size']
        for what, field, value in [('page and sum without own envelope', 'flags', reloc.FLAG_SUM | reloc.FLAG_T2_PAGE),
                                   ('swallow without page', 'flags', reloc.FLAG_OWN_ENV | reloc.FLAG_SUM | reloc.FLAG_T2_SWALLOW),
                                   ('sum on an input engine', 'flags', reloc.FLAG_SUM | reloc.FLAG_INPUT),
                                   ('sum with uses_sample', 'flags', reloc.FLAG_SUM | reloc.FLAG_USES_SAMPLE),
                                   ('sum entry too short', 'entry_offset', size - 20),
                                   ('both, entry too short', 'entry_offset', size - 24)]:
            with self.subTest(what):
                self.assertIsNone(self.load(self.altered(field, value)))

    def test_packer_refusals(self):
        for what, meta in [('sum_block not a boolean', dict(self.sum_meta, sum_block=1)),
                           ('sum on fx', dict(self.sum_meta, kind='fx')),
                           ('sum with uses_sample', dict(self.sum_meta, uses_sample=True)),
                           ('sum entry is the 20-byte env', dict(self.sum_meta, symbol='ENGINE_env')),
                           ('page entry is the 24-byte sum', dict(self.all_meta, symbol='ENGINE_sum')),
                           ('page and sum without own_envelope', dict(self.all_meta, own_envelope=False)),
                           ('swallow without page', dict(self.all_meta, t2_page=False))]:
            with self.subTest(what), self.assertRaises(pack.PackError):
                pack.pack(meta, self.obj)


if __name__ == '__main__':
    unittest.main()
