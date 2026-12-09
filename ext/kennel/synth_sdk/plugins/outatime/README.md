# outatime

A time-travel synth, ported from imported GPL-3.0 code (upstream commit f0d2216; PROVENANCE.md). Each
voice has three oscillators, the flux capacitor's arms. YEAR morphs their wave from 1955 to 2015, SPEED sets their
time drift, POWER drives a strong overdrive, and TRAIL is the ignition: each note opens a resonant filter and burns
down. The sound is upstream's `ota_dsp.c` and `ota_tables.h`. `outatime.c` is new glue for kennel's engine API.

## Controls

| Knob | Page 1 | Page 2 (press the encoder) |
|---|---|---|
| Blue | Year, 1955 to 2015: a triangle (round, organ-like), then a saw (1985), then a sine folded up to 8 times (glassy). The filter opens with the year | Spread: the outer arms detuned up to 20 cents (preset word 5) |
| Green | Speed, 0 to 88 mph: the time drift. The arms sit a third of a cycle apart on one slow modulator, up to 30 years either way and up to 1.9 Hz | Tone: darker or brighter within the year (preset word 6) |
| White | Power, 0 to 1.21 GW: overdrive from 1x to 40x, its level matched so any power sounds as loud | Flux: the ensemble, a three-phase pitch modulation up to 22 cents at 0.4 to 3 Hz (preset word 7) |
| Red | Trail: the ignition. Each note opens the filter up to three octaves and lets it burn down over 40 ms to 1.4 s, with more resonance as trail goes up | (none) |

Shift + orange (the red encoder) picks the drive's shape for the sound: warm (tanh), hard (a clip), tube (the negative
side clipping at 0.6: even harmonics) or fold (a wavefolder), one detent a step. A sound is warm until you pick
another. The amp envelope, glide and play modes are the OP-1's own.

### Where the shape is kept (2026-11-11)

Not in the eight words: word 7 is flux over its whole range, and R246 takes nothing outside 0..32767 in a plugin
engine's word (the first attempt, branch `ota-shapes`, put the shape in bit 15: saving such a sound panicked). The shape
is value 0 of the sound's engine record (`ota_rec.h`; the core's `op1_engine_record`, kennel ARCHITECTURE.md "Engine
records"), the JSON member `"eng_rec": {"e": "outatime", "p": [shape, 0, ...]}` saved beside the words. It goes with the
sound through the slot save, a preset save and load and a reboot. Picking outatime again from the engine list starts
warm, as its words start at the defaults. Every released sound has no record and plays as before (`harness/ota_shape_test.c`
renders the four presets of the 3.2.6 pack, bit for bit warm). On 3.2.6 and older the member is dropped: the sound plays
warm.

## Screen

The owner's time-machine page from upstream (art v3): the car on the road, the speedometer, the time circuits and the
flux capacitor. DEST shows the set year, PRES the first arm's year as the drift moves it, LAST the year before the last
change. The needle follows the car's speed up to the set speed, and the fire starts once it gets there. The rods glow
with power and breathe with the drift while a note plays, and current runs along the time cables. A paged knob's tab
shows its page-2 name and value. While Shift is held, the trail tab shows DRIVE and the shape (WARM, HARD, TUBE, FOLD).

`import_art.py` took the art out of the upstream checkout (`outatime-art.svg`, `outatime-art-places.json`). `gen_svg.py`
writes `outatime.svg` (all still, drawn through the static-art cache) and `outatime_geom.h`. `outatime_screen.c` draws
the live parts with upstream's code. The page is scaled once, uniformly (0.946, about x 160 and the top edge), so the
panels' bottom edge ends at y 138 (the OLED bottom margin). Stroke widths are kept.

## What differs from upstream

- **Rate.** The tables are upstream's, made for 88.2 kHz voices with 128-sample blocks. They are not regenerated.
  On the unit the OS's voices run at 88.2 kHz (OP1-Emulator `docs/emu-audio-clock-2026-10-21.md`, and upstream's
  `api.md`), so the sound matches upstream there. Kennel's host harness (`audio.py`) and the emulator's default link
  write voices out at 44.1 kHz. In those takes the drift and the ignition run at half speed and the filter sits an
  octave low.
- **The overdrive runs on the sum, as upstream's** (2026-11-11). Upstream drives the sum of all voices in its `block()`
  hook, after the OS's envelope. Kennel's core now has that hook (`sum_block`): the chain runs once a block on the
  voices' sum, 64 samples at 44.1 kHz after R246's envelopes, decimator and 35 Hz high-pass, before the synth FX:
  drive, level match, DC blocker, fizz lowpass, +4 dB and the soft limiter, with upstream's own 44.1 kHz constants
  (fizz 21800, DC leak 47, followers 1,024 samples, the match ramped over 64). The velocity is applied in each voice
  before the sum, as upstream's OS does. The drive reads the knob words the last voice rendered with; a sound newly
  in use starts the drive's state from rest. From 2026-10-28 to 2026-11-11 the chain ran in every voice at 88.2 kHz
  (poles moved to that rate), so a chord was driven note by note and releases faded a driven sound. Upstream's fizz
  constant 21800 is a pole at about 7.7 kHz, not the 7 kHz its comment names (20681); kept as upstream runs it.
- **Page 2 instead of shift.** Upstream's shift layer (spread, tone, flux) is kennel's page 2 on blue, green and white.
  Page-2 turns move at kennel's rate, not upstream's 3 of 99 per detent. Kennel starts a synth's page-2 words at 0
  (`page2_defaults` is FX-only in the core), so a new sound has spread 0, tone 0 (about two octaves darker than
  upstream's 50) and flux 0. Upstream's new sound is the `outatime` preset.
- **Settings.** Upstream's "always driving" (off) has no synth-plugin equivalent in kennel: the car drives only while a
  note plays. Its "overdrive type" (a setting there) is the sound's own here, on Shift + orange (2026-11-11), kept in the
  sound's engine record. `block()` reads it once a block.
- **Voice init.** Kennel has no voice-build callback, so a voice is set up at its first note.
- **Silence ends at 0 (2026-11-09, our own fix).** The drive's DC blocker and the fizz low-pass rounded their steps
  down, so after a note the blocker stayed at a small positive value and the fizz at a small negative one forever.
  The effects after the engine never fell silent. Both steps now round away from 0, in `ota_dsp.c` and in
  `ota_kern.S` (still bit-exact with each other: `kern_check.py`). Upstream found the same bug later; we fixed
  it without taking its newer code.
- **Screen.** The time circuits show the whole stamp like upstream: month, day, the row's year, AM/PM, hour and minute.
  The year is the row's own (DEST, PRES, LAST as before); the rest is the OP-1's clock through the core export
  `op1_clock_tm` (kennel had no clock service before 2026-11-16), read once a second and cached as text (`ota_clock.h`).
  Month and AM/PM use 14-segment letters in the digits' stroke; the month starts 3 units right of upstream's place so it clears
  our wider stroke-font label. An unset RTC shows its base date (JAN 01, 12:00 AM). The plugin needs a core with the export.
  The labels (DEST, PRES, LAST, MPH)
  and the tabs' names use kennel's stroke font. Upstream used the OP-1's own font, which is firmware data. The tab
  names shrink to fit the tab. Colours are kennel's fixed encoder colours, not upstream's themes. Upstream's kept-pixel zones
  are gone: the still art is the static-prefix cache and every live part is drawn each frame. Round line ends became
  flat ones, with segments lengthened by half their width to keep the same ink, and dots are two crossing lines. The
  trail tab stays lit on page 2.

## Presets

`presets.py` writes twelve sounds to `presets/`: outatime (upstream's new sound: 1985, 18 mph, 0.31 GW, trail 35;
spread 40, tone 50, flux 30), 1955 organ, 88 mph and 2015 glass (the 3.2.6 pack), and eight more (2026-11-15): flux bass
(octave -1), clip lead (hard clip), fold bell (wavefolder), hover pad, gigawatt (tube, full power), tine keys, drift wash
and scorch (the trail at its longest). The hard, tube and fold ones carry their drive shape as an engine record
(`"eng_rec"`); the others are warm. Host renders without the OP-1's envelope and effects
land between -12.6 and -18.4 dBFS RMS.

## Status

- Host renders (`harness/audio.py outatime`, sanitizers on) are clean, including every knob and page-2 word at 0,
  half and full and 30 random settings. Across each sweep the level stays within about -13 to -18 dBFS RMS.
- bcore cost (`plugin_cost.py --write`, 2026-11-11, the drive on the sum): 8,979 packets per voice call (the sum
  block's sixth included), 568 per voice start: six voices 54.4K, 26 % of the slot model; it fits its slot now.
  Per shape (`plugin_cost.py --stalls`, 2026-11-11, branch `ota-shapes`, the shape forced for the run): warm 8,997 / 568,
  hard 8,698 / 561, tube 9,054 / 570, fold 8,771 / 562 packets (voice / start); plugin.json holds the worst (tube's
  packets; tube's voice and hard's start with stalls). Reading the record adds one call a block. With
  the drive in every voice it was 16,004 / 1,255 (96K, 46 %; plugin.json still said 24,876 from before the kernel).
- CPU (2026-10-30, branch `opt-outatime`): on the Blackfin a voice's block runs in `ota_kern.S`, hand-scheduled
  passes (two since the drive moved to the sum: the arms, the filter and velocity) with 16 x 16 multiplies only (the C loops stay in `ota_dsp.c` for the host and as the reference:
  `kern_check.py` compares the two on bcore). The knob values are cached and redone only when a knob moves. The
  voices live in the L1 synth partition (`op1_l1_claim_state`), with the tables after them. Same samples as before
  (exact_check with the pool off and on). bcore: about 82,000 packets for six voices' worst block, down from 153,000.
- Screen: about 270 to 420 raster lines a frame in the harness, and up to about 760 with a long trail of fire.
  Native draw cost is not measured.
- Drive shapes in the emulator (2026-11-11, OP1-Emulator `run/ota-shapes2-2026-11-11/`): Shift + orange stepped warm,
  hard, tube, fold with a chord held; each time the core's record and the engine's own shape read the step before the
  take. Saved (slot save and a preset save) without a panic; after a reboot the sound is hard, picked again it is warm,
  the saved preset loaded is hard. 3.2.6 installed over that NAND plays the sound warm.
- Not done yet: listening on the emulator and the OP-1, and a native audio review.
