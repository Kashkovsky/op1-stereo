# Stereo effects per tape track

Goal of the run: a flashable hundekraft 3.3.2 firmware for the original OP-1 (R246) with stereo tape tracks and a
stereo effect per tape track. This unit adds the second half. A tape track can now leave its tape strip as a stereo
pair, and the strip gets one stereo stage, WIDTH, to prove it. The reverse-engineering map behind the hook choice is
`r246-playback-mixer.md` in this folder.

## What changed

**Core (kennel).** No new R246 patch site. Everything happens in kennel's tape mix takeover, after R246's resampler.

- `op1_bus.h`: the tape-track block `op1_tape_blk` keeps its seven fields and layout, and gains two at its end. `tr_r`
  holds the four tracks' right channels. `stereo` points at a byte where the insert sets bit t for a stereo track. A
  new export `op1_tape_stereo()` returns 1. A plugin that calls it is refused by older cores, so a new strip never
  reads the new fields on a core that lacks them. Word 7 of each track's controls gains `OP1_TAPE_TIME` (bits 2..7)
  and `OP1_TAPE_WIDTH` (bits 8..14). `OP1_TAPE_ON` and `OP1_TAPE_FOLLOW` are unchanged.
- `screens/usbtrack.c`: `tr_r[4][64]` sits next to `tr_out`. `kn_tape_run` clears the flag byte, calls the insert and
  returns the stereo tracks it processed. When no track is stereo, `tp_mix` runs the same single `tp_mix_s` call as
  before. With stereo tracks it runs `tp_mix_s` twice. The first pass takes L from `tr_out`. The second takes R from
  `tr_r`, after the mono tracks' samples are copied there. Pan law, rounding and saturation order are the old ones.
  A track that is ON with only a width is wanted, so the core takes the fast path for it.
- `tape/tm.c` (STEFAN): the split sum after the insert reads R from `tr_r` for stereo tracks. STEFAN therefore plays
  stereo tracks too. This is wired, not a mono fallback.
- The mono ABI is unchanged. A 3.3.2-style insert never sets the flag, so the old mix runs. `OP1_PLUGIN_API`,
  `OP1_FEATURE_API` and every existing export are unchanged.

**Strip plugin.**

- `plugins/strip/tw_dsp.h` (new): the stereo stage, Lauridsen's complementary comb. With d the track D samples ago,
  L = x + w·d and R = x − w·d. So (L + R) / 2 = x: the mono fold-down is the dry track and the level does not jump.
  w runs 0..0.75 and D runs 1.0..39.6 ms (20.6 ms by default). Width glides at most 1/16 of full scale per block, so 0
  to full takes 12 blocks (17 ms). A new time first fades the width to 0, moves the delay at rest, then fades back in.
  The delay line is 4 KB per track and is cleared when the stage starts.
- `ts_dsp.h`: after the strip's mono chain, each track in the mask runs the stage. The mono decisions are the 3.3.2
  ones, line for line. A muted track with no pre-fader reader resets the stage. One stage starts a block, since a
  start clears 4 KB. Another track that would start stays mono that block and starts in the next.
- `strip.c`: a WIDTH stop in the Shift + T2 cycle (below). Tape rows are saved as `4:` (word 7 as 4 hex digits)
  while any track has a width, and as the old `3:` otherwise, so 3.4 can still read them. A time set with every
  width at 0 % is not heard, and is not saved.

**Why this effect.** It costs one multiply and two saturated adds a sample. Its memory and cache traffic are fixed:
4 KB of line, 128 bytes read and 128 bytes written per block. It stays mono-compatible. A ping-pong delay needs
300..600 ms lines (26..53 KB per track) and feedback tails that keep a track busy after it stops. A stereo chorus
needs fractional reads per sample. Both cost more for the same proof.

## How a player turns it on

1. Mixer mode, T2 (the EQ page). Press **Shift + T2** to open the strip page. Press **Shift + T2** again until the title
   reads `TRACK n`: that is the TAPE stop. Press **Shift + T2** once more: the title adds `WIDTH`. That is the WIDTH
   stop. The cycle from the EQ page runs synth (or drum) strip, the other instrument strip, TAPE, WIDTH, MASTER, then
   closed.
2. **T1..T4** pick the track. Four marks at the top show the tracks: filled is ON, boxed is the one shown.
3. **Shift + green**, turned clockwise, switches that track's strip ON. This is the same ON as on the TAPE stop.
   At most two tape strips are ON at once. A third shows `2 tape strips at most`.
4. **Blue** turns WIDTH, 0..100 %. 0 % is mono. The V on screen opens with it, the L arm left and the R arm right.
5. **Green** turns TIME, 1.0..39.6 ms. Short times give a phasey, bright spread. 15..30 ms gives a wide, natural one.
   Near 40 ms it turns into a stereo slap.
6. Pushes: **blue** back to 0 % (mono), **green** back to 20.6 ms.
7. Settings are saved with the tape, 2 s after the last change or when the page closes.

The strip's own controls (HPF, LPF, EQ, DRIVE, LEVEL on the TAPE stop) can stay flat. A track that is ON with a width
runs the stage alone.

## CPU estimate

The budget is 580,499 cycles a block (64 frames at 44.1 kHz, 400 MHz) with about 6 % headroom. Tape strips stay capped
at two ON tracks. Every figure below is **inferred** from the compiled code (instruction counts in the build's
objects) plus an assumed ~50 cycles per cold 32-byte line. None is measured on a unit.

| Item | When | Cycles a block |
|---|---|---|
| Stage loop, 8 instructions a sample, -O2 | per stereo track | ~580 |
| Stage call, setup, two spans | per stereo track | ~70 |
| Delay line read, 4..5 cold lines | per stereo track | ~250 |
| Stage code, `tw_block` is 488 bytes, ~16 cold lines | once per block | ~800 |
| Extra `tp_mix_s` pass, 11 instructions a sample | stereo blocks | ~730 |
| Copy of each mono track into `tr_r`, 2 instructions a sample | per mono track, stereo blocks | ~130 |
| Mono blocks (no stereo track) | every takeover block | 3 instructions more than before |
| Stage start: 4 KB line cleared, SDRAM write bound | once, on the start block | ~4,000..6,000 |

- **One stereo track:** ~900 cycles for the stage, plus the cold code, the extra mix pass and three copies: ~2.8k
  cycles cold (0.49 % of the block).
- **Two stereo tracks, the cap:** ~3.6k cycles cold (0.62 %). That fits the headroom next to the two tape strips' own
  mono chains, which cost 17..20k cold each when their stages run (strip README). A track with only a width runs no
  mono chain.
- Turning on any tape strip, a width-only one included, moves the tape onto kennel's own mix (the takeover's fast
  path), as in 3.3.2. That cost is not new.
- **To measure on a unit:** `kn_tape_cyc / kn_tape_calls` and `kn_tape_cy_max` (`usbtrack.c`) time the insert,
  stage included. `tp_cyc / tp_nblk` times the whole tape mix. Read both with a width on and off.

## Under overload

hundekraft's last-resort guard bypasses the heaviest plugin after 64 callbacks in a row overrun the block
(`dispatcher.c` `bypass_blame`). The stereo stages add to the block but are not a plugin, so a heavy FX would take
the blame for their load. The guard now sheds them first.

- If the guard's count is reached in a block where a stereo stage ran, `kn_bypass_tick` (`kennel/kn_shed.c`) sheds
  the stages instead of blaming a plugin. The toast reads `tape width off: CPU`. The count restarts. A plugin is
  blamed only if 64 more overruns follow with the stages shed.
- While shed, `kn_tape_run` (`screens/usbtrack.c`) hands the insert its words with every width at 0. Each stage fades
  out over at most 12 blocks and stops, exactly as when blue goes to 0 %. A track that is ON only for its width
  leaves the takeover. The player's words stay as set and are saved unchanged. Linked pairs keep playing.
- The shed is latched until the player moves any WIDTH (or loads a tape with other widths). It does not come back
  when the load drops. A guard that waits 64 blocks cannot tell whether the stages fit again without trying them, so
  an automatic return near the limit would switch the width on and off every ~100 ms with a toast each time.
- With no stage running, the guard decides on exactly the blocks it did before. The per-plugin budget (a render over
  193k cycles 64 times in a row) is unchanged: it times the plugin's own render, which the stages do not add to.
- `kn_drum_synth.c` keeps its own overrun count per drum provider. It is not shed-aware, so the drum synth can still
  be muted on the same block the stages are shed.

## Hardware test checklist

Prepare a tape with recognisable mono material on two tracks, such as a drum loop on track 1 and a sustained chord on
track 2. Leave pan centred. Listen on headphones, and once on a single speaker or with the master summed to mono.

1. **No change when off.** Flash the build. Play the tape with every strip OFF.
   - *Expected:* exactly as on stock 3.3.2. The tape plays through R246's own mix.
2. **Width on one track.** WIDTH stop, T1, Shift + green ON, blue up to about 60 %.
   - *Expected:* track 1 spreads from the centre to both sides within a fraction of a second, without a click. The
     other tracks stay centred. Blue back down narrows it smoothly, and at 0 % track 1 is centred again.
3. **Mono check.** Sum to mono, or listen to one speaker with the other muted.
   - *Expected (summed):* track 1 sounds as dry as with WIDTH 0 %. No comb or level change.
   - *Expected (one side):* that side sounds comb-filtered, which is normal.
4. **Time.** At 60 % width, sweep green from the left end to the right end.
   - *Expected:* at the left end, a thin phasey spread. In the middle, a wide spread. At the right end, a short
     stereo slap. Each step dips the width for about 35 ms and returns. No click and no pitch wobble.
5. **Two tracks and the cap.** Turn on WIDTH on track 2 as well. Then try Shift + green ON on track 3.
   - *Expected:* both tracks are wide. Track 3 is refused with `2 tape strips at most`.
6. **Pan and level.** Pan track 1 hard left, then hard right. Move its volume.
   - *Expected:* the stereo image follows the balance law. Hard left keeps only the L side.
7. **Mute.** Mute track 1 from the mixer, then unmute.
   - *Expected:* silence while muted. On unmute the width fades in from dry, with no old echo.
8. **Varispeed and reverse.** Play at another speed and in reverse.
   - *Expected:* the width follows the track. TIME is in real time, so it does not change with speed.
9. **STEFAN.** Turn STEFAN on and repeat step 2.
   - *Expected:* the same spread under STEFAN.
10. **Saved with the tape.** Switch to another tape and back, then power-cycle.
    - *Expected:* the width, time and ON settings return on the first tape. The second tape has its own settings.
11. **CPU.** With two wide tracks, a busy synth and three FX, watch the resource monitor (sysmon page 7) and listen.
    - *Expected:* no dropouts. FX class time rises by well under 1 %.
12. **Overload.** With two wide tracks, load the unit until it overruns (heavy FX such as SISTER on every position,
    plus a dense synth part).
    - *Expected:* `tape width off: CPU` first, and both tracks fold to centre without a click. An FX is bypassed only
      if the overload goes on. Turning blue on the WIDTH stop brings the width back.

## What to listen for if it fails

- **One side silent, or a track that jumps to one side.** The R pass is not reaching tape R, or the stereo flag is
  lost. Check `kn_tape_run`'s return value and the second `tp_mix_s` call.
- **The whole tape is quieter or louder on one side with WIDTH at 0 %.** A mono track is not being copied into
  `tr_r` on stereo blocks. Expect step 1 to be fine, and step 2 to tilt the other tracks.
- **A click when WIDTH moves, or a tick at each TIME step.** The glide or the move at rest is not working. Compare
  with `tape_width_test.c`.
- **A short burst of an old sound when a track's width starts.** The line was not cleared at the start.
- **Width that comes back after a mute with an echo of the old take.** The muted reset is not reaching the stage.
- **Crackle or dropouts with two wide tracks.** CPU. Read `kn_tape_cy_max` and `tp_cyc / tp_nblk`. Compare with the
  estimate above.
- **The strip page refuses to load (`strip: ...` toast, or no strip at all).** The core lacks `op1_tape_stereo`. The
  plugin and the core come from different builds.
- **Settings lost on a downgrade.** A `4:` row is not read by 3.4. Set every width back to 0 % before downgrading, so
  the row is saved as `3:`.

## Known limits

- Readers of the track outs hear the left channel only: USB track channels, FX2 aux sends and sidechain sources.
- Live monitoring of the armed track bypasses tape strips, the stage included, because R246 adds the instrument bus
  to tape L / R in its master mix stage. You hear the width on playback, not while recording. The map covers this
  gap in section 3.
- Bounce copies the recorded tracks without the stage, as it does without the strip.
- The stage clips hard at full scale, before the fader. Where x and d peak together, L or R reaches full scale once
  the track peaks above 1 / (1 + w) of it: about 57 % at full width (w = 0.75), 73 % at half width. A loud track at
  high width clips on L and R, the fader cannot undo it, and the mono sum then differs from the dry track. Turn the
  strip's LEVEL down on the TAPE stop before widening a loud track. The DSP is unchanged.
- The strip's start cap (`TS_MAX`) counts mono chain starts. The stage is bounded by the ON cap of two, and starts
  one a block. Two widths switched on in the same block reach stereo one block (1.5 ms) apart.

## Tests

`tests/stereo/run.sh` builds and runs three host tests with the address and UB sanitizers:

- `usbtrack_stereo_test.c` compares the takeover's fast path with the 3.3.2 C mix. It covers mono blocks bit for
  bit, a 3.3.2-style insert, every stereo mask, R = L as mono, the per-block flag, the mask, and the wanted mask.
- `tape_width_test.c` covers the stage (off, impulse response at three times, mono sum, glide, the time move, fade
  out, full scale). It also checks `ts_block` with widths at 0, and on a mono core, against 3.3.2's `ts_block`
  (`ref_ts_block_332.h`) over 6,000 random blocks, and that two stages switched on together start in different
  blocks, each from a silent line.
- `cpu_shed_test.c` runs the core's insert path with the real strip and the guard's count. An overload with a width
  sheds the width (one toast, mono within 13 blocks) and blames no plugin until 64 more overruns. The shed holds
  under low load and ends when the width moves. With no width, 20,000 random blocks blame on the base count's
  blocks.
- `strip_width_page_test.c` drives the WIDTH stop through the feature's input, event and overlay. It covers the
  keys, the cap, lines of at most 16 px, the `4:` and `3:` rows (a time alone saves as `3:`), and a tape switch.

## Hardware result

2026-12-09, owner's OP-1 on test build 1 (`op1-stereo-test1.op1`, SHA-256 `6829f2ea...dfc98`, owner's workshop plugin
set): every checklist step passed. No slap after stop and locate, no echo after unmute.
