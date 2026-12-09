"""plugin.json "settings" (docs/plugin-format.md "Settings table"): the packer's checks and the table format
(reloc.settings_table / settings_decode). The device side is harness/settings_test.c.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import reloc  # noqa: E402

SDK = Path(__file__).resolve().parents[2] / 'synth_sdk'
ONOFF = {'id': 'octlock', 'label': 'OCT LOCK', 'type': 'onoff', 'default': 0}


def table(rows, name='hold', title=None):
    return reloc.settings_table(name, rows, title)


class SettingsTableTest(unittest.TestCase):
    def test_round_trip(self):
        rows = [None, dict(ONOFF), {'id': 'ppq', 'label': 'PPQ', 'type': 'choice', 'default': 1, 'push': 'sync',
                                    'choices': [{'label': 'OFF'}, {'label': '24'}]},
                {'id': 'level', 'label': 'LEVEL', 'type': 'number', 'min': 0, 'max': 7, 'default': 3, 'unit': 'DB',
                 'restart': True},
                {'id': 'sync', 'label': 'SYNC', 'type': 'onoff', 'default': 0, 'only': 'diag'}]
        d = reloc.settings_decode(table(rows, title='HOLD IT'))
        self.assertEqual(d['title'], 'HOLD IT')
        self.assertIsNone(d['rows'][0])
        self.assertEqual(d['rows'][2]['choices'], [('OFF', 0), ('24', 1)])
        self.assertEqual(d['rows'][2]['push'], 4)
        self.assertTrue(d['rows'][4]['hidden'] and d['rows'][4]['diag'] and d['rows'][3]['restart'])
        self.assertEqual((d['rows'][3]['min'], d['rows'][3]['max'], d['rows'][3]['unit']), (0, 7, 'DB'))

    def test_randomiser(self):
        """the RANDOMISER page: four rows on randomiser.scope whose defaults OR to the released 0x0F"""
        m = json.loads((SDK / 'plugins/randomiser/plugin.json').read_text())
        rows = reloc.settings_decode(table(m['settings'], 'randomiser'))['rows']
        self.assertEqual({r['key'] for r in rows}, {'scope'})
        bits = 0
        for r in rows:
            bits |= (r['mask'] if r['default'] else 0) if r['type'] == 'onoff' else r['default']
        self.assertEqual(bits, 0x0F)
        self.assertEqual(rows[2]['choices'], [('OFF', 0), ('KEEP TYPE', 0x14), ('NEW TYPE', 0x04)])
        self.assertEqual(rows[3]['choices'], [('OFF', 0), ('KEEP TYPE', 0x28), ('NEW TYPE', 0x08)])

    def test_refused(self):
        bad = [
            [dict(ONOFF, label='Oct lock')],                                   # lower case
            [dict(ONOFF, label='OCTAVE LOCKED')],                              # 13 characters
            [dict(ONOFF, id='Oct')],
            [dict(ONOFF), dict(ONOFF)],                                         # id twice
            [dict(ONOFF, type='slider')],
            [dict(ONOFF, default=2)],
            [{'id': 'c', 'label': 'C', 'type': 'choice', 'choices': [{'label': 'A'}]}],   # one choice
            [{'id': 'c', 'label': 'C', 'type': 'choice', 'default': 5, 'choices': [{'label': 'A'}, {'label': 'B'}]}],
            [{'id': 'c', 'label': 'C', 'type': 'choice', 'choices': [{'label': 'KEEP TYPE 1'}, {'label': 'B'}]}],
            [{'id': 'n', 'label': 'N', 'type': 'number', 'min': 0, 'max': 100, 'default': 0}],   # 100 steps
            [{'id': 'n', 'label': 'N', 'type': 'number', 'min': 0, 'max': 7, 'default': 9}],
            [{'id': 'n', 'label': 'N', 'type': 'number', 'min': 0, 'max': 7, 'unit': 'DBFS'}],
            [dict(ONOFF, key='k', mask=3), dict(ONOFF, id='b', key='k', mask=1)],   # masks overlap
            [dict(ONOFF, key='k'), dict(ONOFF, id='b', key='k')],                   # shared without masks
            [{'id': 'c', 'label': 'C', 'type': 'choice', 'mask': 2, 'choices': [{'label': 'A', 'value': 0}, {'label': 'B', 'value': 4}]}],
            [dict(ONOFF, push='octlock')],                                       # push on an onoff row
            [dict(ONOFF, id=f'r{i}') for i in range(9)],                        # 9 rows
            [dict(ONOFF, extra=1)],
            [{'id': 'c', 'label': 'LONG LABEL X', 'type': 'choice', 'choices': [{'label': 'KEEP TYPES'}, {'label': 'B'}]}],   # 23
            [],
        ]
        for rows in bad:
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                table(rows)
        with self.assertRaises(ValueError):
            table([ONOFF], title='a title')

    def test_limits(self):
        table([dict(ONOFF, id=f'r{i}') for i in range(8)])                     # 8 rows: two pages
        with self.assertRaises(ValueError):
            table([dict(ONOFF, id=f'r{i}') for i in range(8)] + [None])        # an empty slot takes a place too
