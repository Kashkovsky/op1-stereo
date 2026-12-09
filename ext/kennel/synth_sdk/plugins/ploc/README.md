# PLOC and PLOCCTRL

By Nicolas Franck Pauly, https://github.com/nicolasfpauly/ploc (commit 0a8bd9e8bb8e4c733276afce827f3a1e31bbcae6,
2026-11-17), PLOC 0.6.2 with its controller PLOCCTRL 0.6.1 (`../plocctrl/`). GPL-3.0-or-later with the OP-1 firmware
permission, as in the repository's NOTICE (the same text as kennel's). Imported from his `source/plugins/ploc` and
`source/plugins/plocctrl`; the source files (except `plocctrl.c`, below), plugin.json fields (`name`, `author`, `version`, the knob defaults) and the
generated screen `ploc.svg` are unchanged. PLOC is a water-inspired synth: drops, spray and ripples as pitched sounds.

What is different from his tree:

- `plugin.json`: PLOC lost `"order": 0` (kennel reads any `order` as a plugin number, 1..31, and PLOC is a loadable
  synth without one; saved sounds use the same 0x5300 either way) and gained `cost` (plugin_cost.py: 22,688 packets a
  voice, 10,160 a start). `cost` is stored in the plugin file, so `ploc.knl` is 12 bytes longer than his release
  (header size and CRC change, the code and data are the same). Without `cost`, both files pack byte for byte to his
  `ploc.knl` and `plocctrl.knl` (sha256 1847f070..., bd779165...).
- `plocctrl.c` (2026-11-21): its `key_sync` and its mode-change clear write `op1_eng_page` only while the slot shows
  PLOC (`ploc_shown`, his `p6_linked`). `op1_eng_page` is every engine's page flags and the core runs `key_sync` on
  every key event, so his file closed any other engine's blue page 2 on the push's release (MONOLIT, AMP: page 2 showed
  only while blue was held). PLOC's own behaviour is unchanged; `plocctrl.knl` no longer equals his release.
  `test/test_plocctrl_latch.c` (ours) checks the latch beside PLOCCTRL.
  Later the same day (branch `ploc-flags`): its slot and boot-done events cleared all four flags for any engine too;
  now every path writes `op1_eng_page` only while PLOC is shown (its own counters still reset). When the slot stops
  showing PLOC, PLOCCTRL clears only PLOC's own marks (blue's `0x80|knob`, white's and red's `PLOC6_TOKEN|order`),
  never the core's 0/1 flags of the next engine. The core clears all four on a slot or engine change at the next key
  or knob event (`eng_page_follow`); this covers a change with no input event (program change, preset load).
- `presets/`: his eight presets (`plugins/ploc-presets.zip` in his repository: flow eau, flow voile, goutte, lac calme,
  perle fine, pluie vive, pouic air, ruissel), the AIFC files unchanged. They save the effects reverb, spring,
  snowglobe and delay.
- `test/`: his host tests (`tests/test_*.c` and `ploc6_host_nodes.h`) with the include paths changed to this layout;
  `test/ploc_check.py` runs them as his `tools/check.sh` does (run by `make check`).
- Not imported: his build and preview tools, the Figma downloads (`figma-assets/`, the source of `ploc.svg`), the design
  JSON, the vendored design kit, the presets' AIFC generators' output. `presets.py`, `presets4.py` and `make_tables.py`
  are his and are kept as source; nothing here runs them.

The two files are saved under their own names: `ploc` is a loadable synth without an order (its sounds find it by the
saved name "ploc"), `plocctrl` a feature that claims `key:synth:ploc-editor`. PLOCCTRL reorders the physical knobs and
adds the Shift pages; it does nothing for other engines. It writes the knob words through R246 addresses
(0x01A00D14, 0x01DDD7E8, 0x01DD7F78, 0x01DE4C40, text calls 0x01A61904..0x01A6259C): R246's own code and data, not
kennel's.
