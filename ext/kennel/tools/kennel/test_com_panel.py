#!/usr/bin/env python3
"""The COM panel of the MIDI CC channels (kennel/kn_ccmap.c) is drawn in code: the build never edits R246's
content/display/com.svg (a core-only update over SysEx couldn't carry a stock-file edit), only the two COM data
patches point at kennel, and the polylines in kn_ccmap.c are what display/gen_com_panel.py prints.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import ast
import subprocess
import sys
import unittest
from pathlib import Path

SDK = Path(__file__).resolve().parents[2] / 'synth_sdk'


class ComPanel(unittest.TestCase):
    def test_build_does_not_edit_com_svg(self):
        tree = ast.parse((SDK / 'make_firmware.py').read_text())
        texts = [n.value for n in ast.walk(tree) if isinstance(n, ast.Constant) and isinstance(n.value, (str, bytes))]
        for t in texts:
            t = t.decode('latin-1') if isinstance(t, bytes) else t
            self.assertNotIn('com.svg', t)
            self.assertNotIn('opset', t)
        names = {n.name for n in ast.walk(tree) if isinstance(n, ast.FunctionDef)}
        self.assertNotIn('com_panel_edit', names)

    def test_com_data_patches(self):
        tree = ast.parse((SDK / 'make_firmware.py').read_text())
        patches = next(ast.literal_eval(n.value) for n in ast.walk(tree)
                       if isinstance(n, ast.Assign) and any(getattr(t, 'id', '') == 'DATA_PATCHES' for t in n.targets))
        self.assertEqual(patches[0x0190F718], ('kn_cc_com_knob', 0x01962D30))
        self.assertEqual(patches[0x0190F750], ('kn_cc_com_draw', 0x019655E0))

    def test_tables_match_generator(self):
        out = subprocess.check_output([sys.executable, str(SDK / 'display/gen_com_panel.py')], text=True)
        src = (SDK / 'kennel/kn_ccmap.c').read_text()
        for line in out.splitlines():
            if not line.startswith('//'):
                self.assertIn(line, src)

    def test_panel_inside_the_stock_panel(self):
        out = subprocess.check_output([sys.executable, str(SDK / 'display/gen_com_panel.py')], text=True)
        ys = [int(v) / 1024 for v in __import__('re').findall(r'\{ \d{5,}, (\d+) \}', out)]
        self.assertLessEqual(max(ys), 115.64)          # the stock border's bottom: no lower than R246 draws it
        self.assertGreaterEqual(min(ys), 2.85)


if __name__ == '__main__':
    unittest.main()
