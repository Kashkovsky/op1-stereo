"""R246's seven patch-job format calls go to kennel/kn_patch_sql.c (the 3.3 beta 4 Gin + FX crash, db2.cpp:129
"unrecognized token"): each `CALL snprintf(0x01BA340C, 5000, "UPDATE ..._slots SET patch='%s' WHERE id=%i")` in
make_firmware.py HOOKS with its stock bytes, a section at that address in link.ld, `call _kn_patch_sql` in hook.S, and
the source in the core build. A site left out saves an oversized patch the old way and stops the OP-1.
R246's inserts with user text (the 3.3.1 drum kit upload crash, db2.cpp:129 'near "11": syntax error': a ' in a kit
name or folder) go to kn_insert_sql / kn_slot_insert_sql the same way (INSERT_SITES).

    python3 -m unittest discover -s tools/kennel -p 'test_*.py'

Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import re
import unittest
from pathlib import Path

SDK = Path(__file__).resolve().parents[2] / 'synth_sdk'
SITES = {0x0193F664: '08e33a6b',   # drum kit load job 0x0193F578
         0x0193FB28: '08e3d868',   # drum type job 0x0193F86C
         0x0193FE2C: '08e35667',   # .. its second save
         0x01940468: '08e33864',   # synth type job 0x0193FFAC
         0x019405D4: '08e38263',   # slot save job 0x01940574, drum (the crash: kn_ds_slot_save_job -> here)
         0x0194063E: '08e34d63',   # .. synth
         0x019408AC: '08e31662'}   # synth preset load job 0x019407DC


INSERT_SITES = {0x019956F4: ('05e3f2ba', 'kn_insert_sql'),        # user preset insert 0x019955EC (table, patch, folder)
                0x01995AA6: ('05e319b9', 'kn_slot_insert_sql'),   # synth slot row 0x01995A40 (id, patch)
                0x01995CEE: ('05e3f5b7', 'kn_slot_insert_sql')}   # drum slot row 0x01995C88 (id, patch)


class PatchSqlHooks(unittest.TestCase):
    def test_every_site_hooked(self):
        mf = (SDK / 'make_firmware.py').read_text()
        link = (SDK / 'link.ld').read_text()
        hook = (SDK / 'hook.S').read_text()
        for addr, orig in SITES.items():
            m = re.search(rf"0x{addr:08X}: \('(hook_psql\d)', bytes\.fromhex\('{orig}'\)\)", mf)
            self.assertIsNotNone(m, f'0x{addr:08X} not in HOOKS with its stock CALL bytes')
            sec = m[1]
            self.assertIn(f'.{sec} 0x{addr:08X} : {{ KEEP(*(.{sec})) }}', link)
            self.assertRegex(hook, rf'\.section \.{sec},"ax"\n\tcall _kn_patch_sql;')
        self.assertIn("'kennel/kn_patch_sql.c'", mf)

    def test_every_insert_hooked(self):
        mf = (SDK / 'make_firmware.py').read_text()
        link = (SDK / 'link.ld').read_text()
        hook = (SDK / 'hook.S').read_text()
        for addr, (orig, fn) in INSERT_SITES.items():
            m = re.search(rf"0x{addr:08X}: \('(hook_isql\d)', bytes\.fromhex\('{orig}'\)\)", mf)
            self.assertIsNotNone(m, f'0x{addr:08X} not in HOOKS with its stock CALL bytes')
            sec = m[1]
            self.assertIn(f'.{sec} 0x{addr:08X} : {{ KEEP(*(.{sec})) }}', link)
            self.assertRegex(hook, rf'\.section \.{sec},"ax"\n\tcall _{fn};')


if __name__ == '__main__':
    unittest.main()
