"""The cold tier's flag (kn_load.h KN_FLAG_COLD, 0x1000, 2026-11-16): plugin.json "cold" on a feature with no
audio-thread code sets header bit 12; the packer, reloc.py and kn_load.c refuse it on a synth or FX, and the cold rules
(kn_cold_err / reloc.cold_problem: no audio-thread import, none of the audio-thread op1_feature_t fields) agree between
C and Python. Where cold files go (kn_boot.c's two bump pointers) is in harness/matrix.py scenario "cold".
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'synth_sdk'))
import kn_mem
import pack
import reloc

SRC = '''#include "op1_feature.h"
static int input(const op1_input *in) { return in->code == 99; }
static void event(int id, int32_t arg) { (void)id; (void)arg; }
static void overlay(void *r, int32_t s) { (void)r; (void)s; }
static void tick(const op1_beat_t *b) { (void)b; }
static void note(const op1_note *n, int next) { op1_note_on(next, n); }
const op1_feature_t FEATURE_ok = { .api = OP1_FEATURE_API, .priority = 900, .name = "icy",
                                   .event = event, .input = input, .overlay = overlay };
const op1_feature_t FEATURE_tick = { .api = OP1_FEATURE_API, .priority = 900, .name = "icy", .tick = tick };
const op1_feature_t FEATURE_note = { .api = OP1_FEATURE_API, .priority = 900, .name = "icy", .note_on = note,
                                     .note_off = note };
'''
SRC_OBS = '''#include "op1_feature.h"
#include "op1_input.h"
static int obs(const int16_t *in, int source, int jack, uint32_t rate) { return in && source + jack + (int)rate < 0; }
static void event(int id, int32_t arg) { (void)arg; if (id == OP1_EV_REGISTER) op1_input_observe(obs); }
const op1_feature_t FEATURE_obs = { .api = OP1_FEATURE_API, .priority = 900, .name = "icy_obs", .event = event };
'''
WORDS = {2: 'note_on', 3: 'note_off', 6: 'tick', 7: 'seq', 8: 'lfo', 9: 'drum', 10: 'tape', 14: 'midi_in',
         15: 'note_in', 19: 'midi_raw', 21: 'drum_synth'}


class ColdFlag(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.tmp.name)
        cls.exe = cls.work / 'loader'
        subprocess.run([shutil.which('cc'), '-O2', '-Wall', '-Werror', '-o', str(cls.exe),
                        str(pack.SDK / 'harness/kennel_load_host.c'), str(pack.SDK / 'kennel/kn_load.c')], check=True)

        def build(name, src, symbol):
            folder = cls.work / name
            folder.mkdir()
            (folder / f'{name}.c').write_text(src)
            meta = {'name': name, 'kind': 'feature', 'symbol': symbol, 'sources': [f'{name}.c'], 'loadable': True}
            (folder / 'plugin.json').write_text(json.dumps(meta))
            data, _ = pack.pack_dir(folder, cls.work / f'{name}.knl', keep=folder)
            return meta, (folder / f'{name}.ro').read_bytes(), data
        cls.meta, cls.obj, cls.plain = build('icy', SRC, 'FEATURE_ok')
        cls.obs_meta, cls.obs_obj, cls.obs_plain = build('icy_obs', SRC_OBS, 'FEATURE_obs')

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def flagged(self, data, flags=None, kind=None):
        """data with the cold bit set (or `flags`) and the CRC fixed: what a file built on purpose or by mistake has"""
        d = bytearray(data)
        values = list(reloc.HEADER.unpack_from(d))
        values[reloc.FIELDS.index('flags')] = (values[reloc.FIELDS.index('flags')] | reloc.FLAG_COLD) if flags is None else flags
        if kind is not None:
            values[reloc.FIELDS.index('kind')] = kind
        reloc.HEADER.pack_into(d, 0, *values)
        struct.pack_into('<I', d, 12, reloc.crc32(d))
        return bytes(d)

    def load(self, data, exports=('_op1_note_on',), base=kn_mem.COLD_LO):
        """C and Python load (or refuse) it alike; -> (relocated image or None, the C cold line or None)"""
        path, output = self.work / 'input.knl', self.work / 'output.bin'
        path.write_bytes(data)
        output.unlink(missing_ok=True)
        ex = {n: 0x01E00100 + 4 * i for i, n in enumerate(exports)}
        c = subprocess.run([str(self.exe), str(path), hex(base), str(output), *(f'{n}={a:#x}' for n, a in ex.items())],
                           capture_output=True, text=True)
        try:
            py = reloc.relocate(reloc.parse(data, 1), base, ex)
        except reloc.PluginError:
            py = None
        self.assertEqual(c.returncode == 0, py is not None, c.stderr)
        if py is not None:
            self.assertEqual(output.read_bytes(), py)
        line = next((l[5:] for l in c.stdout.splitlines() if l.startswith('cold ')), None)
        return py, line

    def test_bit_and_packer(self):
        self.assertEqual(reloc.FLAG_COLD, 0x1000)
        self.assertEqual(kn_mem.COLD_LO, kn_mem.ARENA_LO)
        self.assertEqual(kn_mem.COLD_HI, kn_mem.ARENA_TOP)
        self.assertLess(kn_mem.COLD_HI, 0x03000000)
        self.assertFalse(reloc.parse(self.plain)['flags'] & reloc.FLAG_COLD)   # old files: no bit, as before
        cold, _ = pack.pack(dict(self.meta, cold=True), self.obj)
        self.assertTrue(reloc.parse(cold)['flags'] & reloc.FLAG_COLD)
        off, _ = pack.pack(dict(self.meta, cold=False), self.obj)
        self.assertEqual(off, self.plain)

    def test_packer_refusals(self):
        for what, meta, obj in [('not a boolean', dict(self.meta, cold=1), self.obj),
                                ('tick', dict(self.meta, cold=True, symbol='FEATURE_tick'), self.obj),
                                ('note pipeline', dict(self.meta, cold=True, symbol='FEATURE_note'), self.obj),
                                ('input observer import', dict(self.obs_meta, cold=True), self.obs_obj),
                                ('synth', dict(self.meta, cold=True, kind='synth'), self.obj)]:
            with self.subTest(what), self.assertRaises(pack.PackError):
                pack.pack(meta, obj)

    def test_loaders_accept_a_cold_feature(self):
        cold, _ = pack.pack(dict(self.meta, cold=True), self.obj)
        img, line = self.load(cold)
        self.assertIsNotNone(img)
        self.assertEqual(line, 'ok')
        self.assertIsNone(reloc.cold_problem(reloc.parse(cold), img))
        self.assertIsNone(reloc.cold_problem(reloc.parse(cold)))
        img, line = self.load(self.plain)                                       # unflagged: no cold check at all
        self.assertIsNotNone(img)
        self.assertIsNone(line)

    def test_cold_rules_agree_between_c_and_python(self):
        for what, data, exports, why in [
                ('tick', self.flagged(pack.pack(dict(self.meta, symbol='FEATURE_tick'), self.obj)[0]), ('_op1_note_on',), 'tick'),
                ('note_on / note_off', self.flagged(pack.pack(dict(self.meta, symbol='FEATURE_note'), self.obj)[0]),
                 ('_op1_note_on',), 'note_on'),
                ('observer import', self.flagged(self.obs_plain), ('_op1_input_observe',), '_op1_input_observe')]:
            with self.subTest(what):
                img, line = self.load(data, exports)
                self.assertIsNotNone(img)                                       # it relocates; the boot refuses it
                py = reloc.cold_problem(reloc.parse(data), img)
                self.assertIn(why, py)
                self.assertTrue(line and line != 'ok' and py.startswith(line), (line, py))
                self.assertEqual(reloc.cold_problem(reloc.parse(data)), py)      # the packer's view: the same

    def test_cold_requires_feature_kind(self):
        for kind in (reloc.KIND_SYNTH, reloc.KIND_FX):
            with self.subTest(kind):
                img, _ = self.load(self.flagged(self.plain, kind=kind))
                self.assertIsNone(img)

    def test_older_core_mask_refuses_the_bit(self):
        """a core before 3.4 (no 0x1000 in its mask) refuses the file as unknown bits, as the format rule asks"""
        old = (pack.SDK / 'kennel/kn_load.c').read_text().replace(' | KN_FLAG_COLD))', '))', 1)
        self.assertNotEqual(old, (pack.SDK / 'kennel/kn_load.c').read_text())
        src = self.work / 'kn_load_old.c'
        src.write_text(old.replace('#include "kn_load.h"', f'#include "{pack.SDK / "kennel/kn_load.h"}"'))
        exe = self.work / 'loader_old'
        subprocess.run([shutil.which('cc'), '-O2', '-o', str(exe), str(pack.SDK / 'harness/kennel_load_host.c'), str(src)],
                       check=True)
        path = self.work / 'old.knl'
        path.write_bytes(pack.pack(dict(self.meta, cold=True), self.obj)[0])
        r = subprocess.run([str(exe), str(path), hex(kn_mem.COLD_LO), str(self.work / 'old.bin')], capture_output=True,
                           text=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('unknown plugin flags', r.stderr)

    def test_word_table_matches_the_header(self):
        self.assertEqual(reloc.COLD_WORDS, WORDS)
        c = (pack.SDK / 'kennel/kn_load.c').read_text()
        self.assertIn('cold_words[] = { 2, 3, 6, 7, 8, 9, 10, 14, 15, 19, 21 }', c)
        for n in reloc.COLD_IMPORTS:
            self.assertIn(f'"{n}"', c)


if __name__ == '__main__':
    unittest.main()
