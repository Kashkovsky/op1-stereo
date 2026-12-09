"""op1crash.py (crash screen decoder) and synth_sdk/symmap.py (the map it reads): no toolchain needed.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import json
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1] / 'synth_sdk'))
import op1crash  # noqa: E402
import symmap  # noqa: E402

NM = """01e00000 00000010 T _kn_entry
01e00010 00000040 T _kn_boot_hook
01e00050 t .Lfoo
0191995c T _hook_inside_r246
ffa0bfb4 00000020 T _kn_l1tramp
01ec0000 00000004 B _kn_hang
"""


class SymmapTest(unittest.TestCase):
    def test_parse_nm(self):
        self.assertEqual(symmap.parse_nm(NM), [(0x01E00000, 0x10, 'kn_entry'), (0x01E00010, 0x40, 'kn_boot_hook'),
                                               (0xFFA0BFB4, 0x20, 'kn_l1tramp')])

    def test_stock_names_hooks(self):
        names = dict((a, n) for a, n in symmap.stock())
        self.assertIn('hook_crash', names[0x0191995C])       # make_firmware.py HOOKS, with its comment

    def test_make(self):
        m = symmap.make(NM, {'oxbow': {'crc': 7, 'symbols': [(0x40, 8, 'b'), (0, 0x40, 'a')]}}, b'x')
        self.assertEqual(m['plugins']['oxbow'], {'crc': 7, 'symbols': [[0, 0x40, 'a'], [0x40, 8, 'b']]})
        self.assertEqual(m['format'], 'kennel-symbols')
        json.dumps(m)


class DecodeTest(unittest.TestCase):
    def setUp(self):
        self.sm = op1crash.SymbolMap({'format': 'kennel-symbols', 'core': [[0x01E00010, 0x40, 'kn_boot_hook']],
                                      'stock': [[0x0191995C, 'te_fatal_show_message']],
                                      'plugins': {'oxbow': {'crc': 1, 'symbols': [[0x100, 0x20, 'ox_render']]}}})

    def test_screen(self):
        text = ('undefined instruction ipend 8018\nsp 1ab0f0 fp 0 reti 0x1e00020\nr0 1e00020 r1 0 r2 5\n'
                'calls -\nstack 0x1919960 oxbow+0x104 0x1a00000 oxbow+0x900 sampler+0x4\n')
        got = op1crash.decode(self.sm, text)
        self.assertEqual(got, [('0x1e00020', 'kn_boot_hook+0x10 (core)'),
                               ('0x1919960', 'te_fatal_show_message+0x4 (R246)'),
                               ('oxbow+0x104', 'ox_render+0x4 (plugin oxbow)'),
                               ('0x1a00000', 'R246 code'),
                               ('oxbow+0x900', '? (plugin oxbow)'),
                               ('sampler+0x4', '? (no plugin sampler in this map)')])

    def test_hang_line(self):
        got = op1crash.decode(self.sm, '4/10 db ok hang 01e00048 0191995c')
        self.assertEqual(got, [('01e00048', 'kn_boot_hook+0x38 (core)'), ('0191995c', 'te_fatal_show_message (R246)')])


if __name__ == '__main__':
    unittest.main()
