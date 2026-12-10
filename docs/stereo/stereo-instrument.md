# Stereo effects in the synth and drum FX slots

Goal of the run: a flashable hundekraft 3.3.2 firmware for the original OP-1 (R246) with stereo tape tracks, stereo
effects per tape track, and stereo effects in the instrument FX slots. This unit makes the firmware's own stereo FX
plugins run in stereo in the synth and drum FX slots. Before it, such a plugin was stereo on the master only and mono in
a slot (the owner's SISTER test).

## What a player hears

- Pick a stereo FX (SISTER, FATHER, PLATE, RACKVERB, STEVE, WARBLE, JUNI CHORUS) in the synth or drum FX slot. Play
  the instrument. The effect is heard in stereo on the live monitor, at the selected tape track's volume, pan (as a
  balance) and the input level, exactly where the mono FX sat before.
- A take on a single tape track records the effect folded to mono. The fold is the plugin's own rule (table below).
- With the tape's selected track in a linked pair (`stereo-pairs.md`), the monitor uses the selected track's gains,
  as R246 adds the instrument there. Off STEFAN's screen that is the pair's left track.
- Nothing changes with a stock FX, a mono plugin FX, or no FX in the slot. The tape output is bit for bit the same.
- A take on a linked pair with STEFAN on records the effect in stereo: the left track gets the bus plus the FX's left
  difference, the right track the bus plus its right one (`stereo-pairs.md`, "With STEFAN on: stereo takes"). With
  STEFAN off a take on a pair is mono on its left track, and a toast says `stereo takes need STEFAN on`.

## Which plugins run stereo in a slot

| Plugin | In a slot | What a single-track take records | Why |
|---|---|---|---|
| sister, father, plate, rackverb, steve | stereo | (L + R) / 2 | their two sides are a reverb's or copies' spread; the mid is a full mono mix |
| juni_chorus, warble | stereo | the left side | their left side is their mono render, bit for bit, so a take sounds as before. (L + R) / 2 of two opposite LFO phases cancels most of the movement |
| crush, ente | mono | the mono render, as before | for a mono input their stereo entry gives L = R. Stereo would cost CPU and change nothing |
| any other plugin with a stereo entry | mono | the mono render, as before | `op1_plugin.h` promises plugin files that a slot calls only `mono.render`. A third-party file was never checked for running at position 0 / 1. A file in `plugins/` named like one of ours (it replaces ours) counts as third-party |

Ours means compiled into the core or loaded from a `.knl` in `/yaffs2/content` (`kn_boot.c` `kn_fx_shipped`), with the
name in `kn_side.h` `kn_side_fold`.

- STEVE's wet copies are panned linearly, so in (L + R) / 2 its wet part is 6 dB lower than in the old mono render.
  Turn its MIX up for a single-track take.
- A slot FX stays mono while the instrument's bus strip is set to POST and switched on: that insert processes the mono
  bus only, so it would miss the stereo part. sister, father, plate, rackverb and steve run their mono render then.
  juni_chorus and warble keep running their stereo entry with the right side dropped: the bus is their left side, which
  is their mono render bit for bit, and their right delay line stays current, so the stereo that comes back when POST
  goes off reads no stale audio (juni_chorus writes its right ring only in stereo).
- Switching between a (L + R) / 2 fold and the mono render with no FX change (POST on or off, the CPU shed) is
  declicked as an FX switch is: the bus's step is taken out over about 3 ms (`kn_side_dc_id` in the declick's identity).
  The left-side folds never step.
- After `FX stereo off: CPU` (below) the slot runs mono until another FX is picked in it.

## How it works

No new R246 patch site. R246's instrument bus `0xFF800BB4` stays mono, and its own stages keep reading it.

1. `dispatcher.c` `fx_render_dispatch` (the FX render of positions 0 and 1): for a plugin with a stereo entry, the bus
   is copied to a second buffer and the plugin's `render_stereo` runs with L = R = the bus. Its time is charged to the
   plugin's budget as before.
2. `kennel/kn_side.h` `kn_side_split`: the bus gets the fold, and the block keeps each side's difference to it,
   `dl = L - bus` and `dr = R - bus` (32 bits: a left fold's R - L can pass 16 bits).
3. R246's master mix stage, loop 1, adds the bus to tape L / R at the selected track's gains, as stock.
4. `kennel/kn_tape.c` `ci_metro_render` (the metronome entry, right after loop 1) calls `kn_side_monitor` before
   `fr_capture`. It adds `dl` and `dr` to tape L / R at the same gains: volume x level x pan x the input level
   `0x01B4EF6E`, the formula of `screens/fxroute.c` `fr_route_aux`, on a linked pair too: loop 1 does not know the
   pair, so the side goes where the fold went. Tape L / R then hold the FX's L and R at the track's gains, within 1 LSB.
5. FX2 routing with the source "instrument" captures after that, so the master FX gets the stereo instrument.
6. R246's record stage records the bus: the fold. STEFAN's writer (`tape/tm.c` `tm_record`), on a linked pair, writes
   bus + `dl` to the left track and bus + `dr` to the right track, each as a mono take of that side.

**Stale guard.** `fr_snap` (the LFO tick, once a block right after the tape mix) starts each block with no differences.
Only the FX render of that block sets them. A block without a render (the FX switched, turned off, or being initialised)
adds no old difference: it gets one block of the last difference fading to 0, so the image does not jump, then nothing.
A side that starts fades in over its first block. The bus's own switch declick (`kn_dc_mono`) is unchanged.

## CPU

Budget: 580,499 cycles a block. All figures are **inferred**, not measured on a unit.

| Item | Cycles a block |
|---|---|
| The plugin's stereo render minus its mono render | plugin's own: PLATE about +4.4k (60.2k vs 55.8k, its README), FATHER about +8k (9.8 % vs 8.4 %), SISTER about +0.5k packets (16.7k vs 16.2k) |
| The bus copy and the split, 64 samples, 512 bytes of differences written | about 0.7k, plus up to 1k when the lines are cold |
| The monitor add at the metronome entry, 512 bytes read | about 0.7k, plus about 0.8k for 16 cold lines |
| A block with no stereo FX in the slot | two byte stores in `fr_snap`, one byte test at the metronome entry |

Total kennel overhead with a stereo slot FX: about 1.5k warm, 3.5k cold (0.3 to 0.6 %), plus the plugin's own difference.

**Under overload.** The last-resort guard (`kennel/kn_shed.c` `kn_bypass_tick`) bypasses the heaviest plugin after 64
overrun blocks in a row. The stereo render is the part the slot did not cost before, so it goes first:

- Reached in a block where the slot FX ran stereo, the guard turns slot stereo off (`FX stereo off: CPU`) and restarts
  the count. The slot FX runs its mono render from the next block, the side fades out over one block and the bus's
  step is declicked. A plugin is
  bypassed only if 64 more overruns follow.
- The tape width shed (`tape width off: CPU`, `stereo-fx.md`) still comes first when a WIDTH stage ran too. Then slot
  stereo, then a plugin.
- The shed is latched until another FX is picked in the slot (`fx_init`). A load near the limit cannot flap it.
- The per-plugin budget (a render over 193,000 cycles 64 times in a row) now times the stereo render. A plugin near
  that limit in mono can reach it in stereo; it is then muted as before.

To measure on a unit: page 5 / 7 FX time with the same FX in the slot, stereo against mono (put the bus strip on
POST to force mono).

## Hardware test checklist

Use headphones. Prepare a short synth part (a pluck or a chord stab) and an empty tape track.

1. **Stock when off.** Flash the build. Play with no FX, then with the stock filter and a mono plugin FX in the synth slot.
   - *Expected:* as on stereo-pairs. Centred, nothing new.
2. **SISTER in the synth slot.** Pick SISTER in the synth FX slot, play.
   - *Expected:* the tail spreads to both sides, as on the master. No click when picking it.
3. **Pan.** Mixer: pan the selected track hard left, then hard right.
   - *Expected:* the whole instrument, dry and wet, follows the balance. Hard left keeps only the L side.
4. **Single-track take.** Record a few bars on track 3 (unlinked) with SISTER on. Play it back with the FX off.
   - *Expected:* a centred, full mono reverb. No phasey hole, no level drop against the live sound summed to mono.
5. **JUNI CHORUS and WARBLE.** Repeat 2 and 4 with each.
   - *Expected:* wide live. The take sounds as these effects recorded before this build (their left side).
6. **CRUSH, ENTE.** Pick each in the slot.
   - *Expected:* unchanged, centred.
7. **Drum slot.** Drum mode, SISTER in the drum FX slot, play.
   - *Expected:* stereo as in step 2.
8. **FX switch.** Play a long note with PLATE, then scroll to another FX while the tail rings.
   - *Expected:* the tail stops without a click on either side.
9. **Bus strip POST.** Turn the instrument bus strip on and set it to POST, with SISTER in the slot.
   - *Expected:* the slot FX goes mono (centred tail). Set PRE: stereo again.
10. **FX2 instrument source.** Signal flow T2: source instrument, output stereo master, any master FX on.
    - *Expected:* the master FX processes the stereo instrument; the image stays.
11. **Stereo take.** Link 1 + 2, STEFAN on, SISTER in the slot, record on the pair (see `stereo-pairs.md`, step 10a).
    - *Expected:* playback has the same stereo image as the live monitor.
12. **Overload.** SISTER in the slot, a dense 6-voice part, heavy master FX, until it overruns.
    - *Expected:* first `FX stereo off: CPU` and the tail goes centred. An FX is bypassed only if it goes on. Picking
      the FX again brings stereo back.

## What to listen for if it fails

- **The slot FX still centred.** The stereo entry is not taken: the plugin is crush / ente or not one of ours (a file in
  `plugins/` named like it too), the bus strip is on POST, or the guard shed it (toast). Else `fr_snap` ran after the FX render on that path, which clears the side every block.
- **Drum slot centred, synth slot wide.** As above for the drum path: `fr_snap` would follow the drum FX there.
- **The image leans to one side with pan centred.** The monitor gains differ from loop 1's: check `kn_side_gains`
  against the track's volume, level and `0x01B4EF6E`.
- **A crackle or echo of an old tail after an FX switch.** A stale side: `kn_side_block` is not reached each block.
- **A click on one side at an FX switch.** The fade-out block is missing.
- **A single-track take sounds thin or comb-filtered.** The fold rule: a plugin whose sides cancel in (L + R) / 2 needs
  the LEFT rule in `kn_side_fold`.

## Tests

`tests/stereo/slot_stereo_test.c` (in `tests/stereo/run.sh`) runs a block as the callback does: `fr_snap`'s block
start, the FX render as `dispatcher.c` does it, loop 1, then `kn_side_monitor`. It covers the mid / side math (bus +
dl = L and bus + dr = R exactly, a full-scale opposite pair too), tape L / R against the FX's L / R at the gains, the
stale guard over 1,000 blocks of random old buffers, the fade in and out, the fold table (ours by name, anything else
mono) and the slot rule (no stereo entry, shed, POST, juni_chorus and warble fed under POST), the real juni_chorus,
warble and crush (their slot bus equals their mono render), 5,000 blocks of mono FX bit for bit, the gains on a linked
pair, the declick of a fold / mono switch with no FX change, and juni_chorus's R after a POST stretch against a
juni_chorus that never left stereo. `cpu_shed_test.c` adds the slot shed: mono first, blamed 64 blocks later, latched,
and width, then slot stereo, then a plugin. `stefan_rec_test.c` covers the stereo take (`stereo-pairs.md`, Tests).