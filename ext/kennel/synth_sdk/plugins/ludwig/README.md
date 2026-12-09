# LUDWIG

A grand piano for the OP-1, rebuilt every 1.45 ms from measurements of a real one. Loadable synth, no order number
(saved type "ludwig"), own envelope. The measurements come from the **Salamander Grand Piano V3** by **Alexander
Holm** (a Yamaha C5, CC-BY 3.0, https://creativecommons.org/licenses/by/3.0/). Screen art: Beethoven by **Rackes**
(op-forums).

This LUDWIG replaces the physically modelled piano that had the name before (branch `ludwig`, never released); that
engine gets its own name later.

## Controls

| Knob | Page 1 (turn) | Shift + turn |
|---|---|---|
| blue | **HAMMER**: which recorded velocity layer plays. Centre: the key's velocity. Turn down for a softer layer, up for a harder one (up to five of the six kept layers either way). | **RELEASE**: the dampers. 0 = natural (200 ms), up to about 2.6 s (x13 over the range) |
| green | **STRETCH**: the inharmonicity. 0 = a pure harmonic series, centre = the recorded piano, top = up to 8 x the stretch (bell, clang) | **ATTACK**: lower half = the recorded attack, upper half = the synth's own onset (from the first block, at a zero of the wave) |
| white | **SUSTAIN**: how fast a note decays after its first 93 ms. Centre = the recording, 0 = 4 x faster, top = 4 x slower | **TUNING** (8 steps): equal A440, equal A430, Vallotti, Young, Werckmeister III, Kirnberger III, 1/6-comma meantone (all A430), Vallotti A440 (old LUDWIG's set) |
| orange | **TONE**: brightness, -4 .. +4 dB per octave about the note's spectral centre, level-compensated; centre = flat | **PEDAL**: the dampers stay up. Turn right = on, left = off; Shift + push toggles it (saved with the sound) |

HAMMER and STRETCH apply to the next notes; SUSTAIN, TONE, RELEASE and PEDAL also change sounding notes. The Shift
words (5, 6 and 7: TUNING in bits 0..6, PEDAL in bit 8) read 0 as the natural setting, since a new sound has zeros there.

**A push resets the knob** to the value it had when the sound loaded (Shift + push: the Shift word; Shift + orange
push is PEDAL's toggle instead). The screen keeps the loaded values per slot and takes a new set when 3 or more words
change in one frame (a turn changes one at a time; a change to the Shift words 5..7 alone is always a turn, as ATTACK's
two steps, 8192 and 24576, are further apart than a load's one-word threshold).

The OP-1's own keys always send velocity 127, so they play the hardest layer (Salamander's layer 16) with HAMMER at the
centre. Turn HAMMER down to play softer. MIDI velocity picks the layer through the sample set's velocity ranges.

## Screen

Rackes' Beethoven: the head (blue face, white hair) is the static SVG, the red squares and the green wave are drawn
live (`ludwig_screen.c`). The art and its drawing come from the earlier piano engine's screen (branch `piano`),
geometry unchanged: `gen_svg.py` writes `ludwig.svg` and `ludwig_geom.h` from `art/` (the trace, `fit_art.py`,
`check.py`). Changes forced by the OLED, as before: the drawing is lifted 6.5 px once and moved 8 px right once (`XSHIFT` in
`gen_svg.py`; the art's ink was centred on x ~152 of the 320 canvas, so on the unit it sat 9-10 px left; now the wave's
ink is x 42..278 and the squares are centred on x ~160), and each square turns only within the angles that keep its ink
inside y 3..138 (x 2..318 is checked too; the ranges did not change).

- The green wave: at rest the art's square wave. While a note sounds, its plateaus follow the table the loudest voice
  is playing (rebuilt on the screen's thread every other frame), blended in as that voice rises above -70 dB.
- The squares: the outer one stays still. The second rocks with HAMMER, the third turns with STRETCH, and a strike
  kicks both. The innermost spins on each strike and slows as the loudest voice fades.
- Text: four corners, one per knob: HAMMER top left (blue), STRETCH top right (green), SUSTAIN bottom left (white),
  TONE bottom right (orange); with Shift RELEASE, ATTACK, TUNING and PEDAL in the same corners. Name in the knob's
  colour, value in white, shown only while the knob is turned or reset: held 2 s, then dimmed out over 0.3 s. Left
  corners start at x 6 (ink stays left of the squares), right ones end at x 314 (= 320 - 6; both at most 80 units wide); the bottom ones end at y 132.6 as
  the old temperament line did. While PEDAL is on a small PEDAL stays bottom right (when the corner is free).
- The head is drawn from a table (`ludwig_geom.h`: 55 polylines, 803 points) as raster lines, and `ludwig.svg` is
  empty, as MOAI's: the screen no longer holds the SVG in R246's heap. The table comes from the same strokes as the
  old SVG (`art/ludwig_head.svg`, lifted); in the host render it matches the SVG's within antialiasing flecks.

PEDAL and TUNING live in word 7 (the engine's Shift layer, `op1_engine_shift`): TUNING bits 0..6 (0..7), PEDAL bit 8.
The engine reads both from its own params; the four presses are `OP1_PRESS_PAGE` and the screen clears the flag.

## T2 page

LUDWIG has its own envelope, so R246's ADSR page would do nothing: the engine entry is an `op1_engine_ext_t`
(plugin.json `"t2_page": true` and `"t2_swallow": true`, so the T2 encoders change nothing; `block` 0, `t2` = `SCREEN_ludwig_t2` in `ludwig_screen.c`) and T2 shows a short guide in the
stroke font: `LUDWIG HAS ITS OWN ENVELOPE`, one line per encoder in its colour (BLUE HAMMER SHIFT: RELEASE, GREEN STRETCH
SHIFT: ATTACK, WHITE SUSTAIN SHIFT: TUNING, ORANGE TONE SHIFT: PEDAL), then `PUSH: RESET TO PRESET VALUE` and
`SHIFT + PUSH ORANGE: PEDAL ON/OFF` in white. Three columns (x 19, 89, 169 on the 320 x 160 canvas; the block is centred on x 160), ink x 19..~303,
y 12..~129 (3 px from the 376 x 188 panel's edge holds; goldens `engine_ludwig_t2`, `engine_ludwig_t2_376`). The page reads
and changes nothing; the T2 knobs still turn the slot's (unused) T2 words. Native capture and OLED check open.

## Presets

`presets.py` writes 12 sounds to `presets/` (type "ludwig", no FX or LFO, portamento off). The values come from the knob
laws above, not from listening yet:

| name | HAMMER | STRETCH | SUSTAIN | TONE | RELEASE | ATTACK | TUNING (word 7 bits 0..6) |
|---|---|---|---|---|---|---|---|
| a grand | 16384 | 16384 | 16384 | 16384 | 0 | 0 | equal |
| soft felt | 6554 | 15000 | 18000 | 11500 | 0 | 0 | equal |
| bright | 19661 | 18500 | 16384 | 23000 | 0 | 0 | equal |
| muted | 9830 | 16384 | 6000 | 9000 | 0 | 0 | equal |
| stretched | 16384 | 24000 | 16384 | 18500 | 0 | 0 | Young |
| bell keys | 13107 | 30000 | 24000 | 19000 | 4505 | 0 | equal |
| sustained | 13107 | 16384 | 27000 | 14500 | 18007 | 0 | equal |
| harmonic | 11469 | 0 | 20000 | 13500 | 0 | 24576 (synth onset) | equal |
| baroque | 19661 | 10000 | 9000 | 24000 | 0 | 0 | Werckmeister III |
| meantone | 14746 | 14000 | 14000 | 17500 | 0 | 0 | 1/6-comma meantone |
| vallotti | 16384 | 16384 | 18000 | 16384 | 0 | 0 | Vallotti A440 |
| pedal down | 15000 | 14000 | 21000 | 15500 | 7206 | 0 | Kirnberger III, PEDAL on (word 7 bit 8) |

## How it works

Salamander recorded every third key (A0, C1, D#1 .. C8) at 16 velocities. LUDWIG keeps six of them (1, 4, 7, 10,
13, 16), left microphone only. The plugin carries no recordings except each note's first 30-50 ms (below).

- **Per key, measured offline** (`gen/analyze.py`): the pitch (the mean dominant pitch of partials 1-12 over layers
  4/10/16), the partial frequencies (one long FFT of both channels; layer 16's, the stiff-string series where a partial
  was not found), and per kept layer each partial's amplitude at 320 analysis frames over the first 3.05 s.
- **Per voice and block** (128 samples at 88.2 kHz, `ludwig_voice.h`): each partial's level is read from 44 keyframes
  (8-bit codes, 0.376 dB steps, unit norm a keyframe, plus a level track). The two nearest kept layers are blended in the
  log domain. TONE's tilt is added, then the level goes through 2^(-c/16). Each partial sits in the slot nearest its
  ratio f_k / f0 and turns by its own offset from that slot, (h - slot) x f0 x t. One inverse FFT then gives a 256-point
  table below C4, 128-point above, so the inharmonic partials play at their own frequencies. DRIFT's oscillator plays the
  table (linear interpolation, the previous table crossfaded into the new over the block), then its DC blocker and the
  level ramp.
- **Keys between the sampled ones** (two of every three): spectral resampling, as a sampler would do it. The key uses
  the nearest sampled key's partial levels (partial n to n) and partial ratios at its own pitch, and reads that key's
  keyframes at r = f0 / f0_donor. The pitch comes from f0 and B interpolated in cents and log B between the sampled
  keys. The owner chose this by ear over a learned model (`docs/drift-piano.md`).
- **The attack**: the note starts with the donor layer's first 50 ms below C3, 40 ms below C6, 30 ms above. That
  excerpt is resampled by r with a 4-tap Catmull-Rom read and handed to the synth over a 10 ms crossfade,
  power-normalised by the two signals' correlation. Each partial of the synth starts at the excerpt's own phase
  ("Join", below), and the synth is pulled to the excerpt's level, relaxing over 100 ms. The correlation and the pull
  come from the float model for every played key and layer (`gen/model.py` splice_phased), and the synth does no work
  until the crossfade.
- **Zone gain**: each sampled key's level is pulled onto a straight dB line through the sampled keys within 12
  semitones, per layer (Salamander's F#2 is about 2.3 dB loud and A2 about 2 dB quiet). The owner's chromatic7 fitted
  one line over A1..C3 at layer 10. On the A1..C3 run the level step at a zone edge is now 0.22 dB on average
  (chromatic7 run 2: 0.27; a 7-semitone window gave 0.45). The gains there differ from chromatic7's by up to 1.5 dB
  (C3 -2.0 against -0.5, A2 +1.0 against +2.2).
- **After 3.05 s** (the analysis' end) the level keeps falling at each layer's own slope (a line through its last
  second, at least 1 dB/s).
- **Envelope**: own envelope. A key-up lowers the dampers (200 ms, or RELEASE up to about 2.6 s). Keys above E6 have no dampers, as on a
  grand. PEDAL holds them up. A voice is freed when its level is 93 dB down.
- **Tuning**: the key comes from R246's target pitch (never a glide's start), then the recording's own per-key tuning and
  the temperament; the OP-1's pitch (bend, glide) is multiplied in each block.

## Data (`ludwig_data.h`, generated)

`python3 -I gen/analyze.py SALAMANDER/44.1khz16bit analysis.npz` (about 12 s), then
`python3 -I gen/gen_data.py analysis.npz SALAMANDER/44.1khz16bit ludwig_data.h [--json report.json] [--wav-ab DIR]`
(about 30 s) and `python3 -I gen/gen_tables.py ludwig_tables.h`. Sizes in the plugin file (761,140 bytes of data, the
packed file 800,652 bytes with the screen of the 1 MiB cap, and that much of the 5 MiB plugin arena):

| part | bytes |
|---|---|
| magnitude codes, 30 keys x 6 layers x 44 keyframes x N partials (unpadded rows) | 338,976 |
| level tracks | 15,840 |
| attack excerpts (180, BFPD8) | 384,588 |
| partial phases at the join, 30 keys x 6 layers x N partials (8 bits) | 7,704 |
| partial ratios, per-key tables (tuning, donor, splice constants), grid | 14,032 |

The attack excerpts are **samples from the recording** (CC-BY 3.0 allows it with credit; PROVENANCE.md says so). As
plain int16 at 44.1 kHz they would take about 680 KB. The codec here, BFPD8, uses 16-sample groups of 18 bytes: a shift,
the group's first sample, then fifteen int8 steps, quantised in a closed loop. Its error against the 16-bit originals is
51.8-83.6 dB down (median 66.0) over all 180. Plain block floating point (BFP8) would be 44.6-49.2 dB down, with white
noise above the attacks' own top octaves. A/B file: OP1-Emulator `run/ludwig2-2026-11-14/splice-ab/`.

## Output level (2026-11-14, after the test firmware)

The first test firmware played about 13 dB under DRIFT (peaks -28..-39 dBFS against DRIFT's -14..-25). The cause is not
a LUDWIG-only loss: R246 plays every synth voice about 17 dB down (the key gain 0.4961 x (1 - key / 256), then the
master and the bus high-pass; DRIFT's model in OP1-Emulator `run/neural-osc-2026-11-14-volume/model.py` predicts a host
C4 render at -47.3 dBFS RMS, the native take measured -48.3). DRIFT's voices run near int16 full scale, while LUDWIG's
old output scale (the recording's full scale -> 8192) left 12 dB of headroom in every voice: velocity 127 peaked at
-11.1 dBFS at most (the top keys' recorded attacks), -14.9 for the median key.
- `LD_LOUD` (`ludwig.c`): +10.5 dB, 1.75 octaves added to the log2 output scale, for the synth and the recorded attack
  alike (the attack's gain cap moves with it). The top keys' attacks at velocity 127 now peak at -0.5 dBFS a voice;
  that sets the gain. Peak parity with DRIFT needs about +8..+10 dB, RMS parity +14..+16 (a piano's crest factor):
  a linear gain can't give both.
- A block-rate limiter on the synth: when this block's gain could reach the rail, the new table's peak x gain must
  stay under 7/8 of full scale, else the gain drops by the excess (log2, no division). At the knob centre it changes
  nothing audible (residual against the old build x 2^1.75 at -49 dB or lower); it acts at bright TONE and the synth
  onset with velocity 127 (bass keys, up to -5 dB at the extreme STRETCH 0 + SUSTAIN max + TONE max + synth onset).
- Host checks: 88 keys x velocity 1/32/64/100/127 x 28 knob sets (centre, the 16 end sets, TONE / STRETCH / ATTACK
  extremes, 4 random): no voice sample at the rail, loudest -0.05 dBFS; R246's bus model on six-voice ff chords (A0..E4,
  C2..E4, C3..G4, C5..G6; centre, TONE max, synth onset + TONE max): bus peak -3.4 dBFS at most.
- CPU after the change (the packed file with the screen, 802,104 B; same 12 loads, cold): worst 31.8 % (regime 2, random
  knobs; chord 0: 31.7, velocity 127: 31.1, velocity 127 + random knobs: 31.2, restarts 28.7, fast 16.6, registers 26.1,
  synth onset 23.7). `plugin_cost` was not re-run.
- Not measured natively yet: the presets' new takes and a six-voice ff chord on R246.

## Synth onset (2026-11-15)

ATTACK's upper half used to stay silent for 4 blocks (5.8 ms, the partial set-up) and then switch on at full gain: a
burst above 6 kHz (OP1-Emulator `run/ep-2026-11-15/host/onset.py` found it in the Rhodes study). Now the synth plays
from block 0, starting where its first table is nearest zero, no ramp (ramps of 1.5-6 ms measured worse against the
recordings). The same path serves keys with no excerpt (above MIDI 109, or r >= 1.1). Host numbers, every sampled key
at velocity 127 / 40 / 5 (exact layers 16 / 4 / 1) against the Salamander recording, energy above 6 kHz in 5 ms windows
(OP1-Emulator `run/ludwig-onset-2026-11-15/onset_ab.py`): over 5.5-10.5 ms +22.9 dB mean, +49.3 worst before; +4.2 /
+32.8 after. The onset step with each signal's 25-30 ms level removed: +24.3 / +49.5 before, +10.1 / +41.5 after (the
rest is the soft top keys, F#7..C8, whose recordings start with little high end). `ludwig_test` checks C2/C4/C6 at
three velocities: sound from sample 0, |x[0]| under a quarter of the block's peak, the first block's first-difference
energy at most 3 dB over 10-20 ms's (worst +0.5 dB; the old build: +13.4 dB and a 512-sample silence). The recorded
path is bit-identical. CPU (cost_sweep, 12 loads, cold): worst 32.75 % (regime 2;
chord 0: 32.6, restarts 29.4, fast 16.3, velocity 127: 32.0, 127 + random knobs 32.1, registers 26.9, synth onset 0x800:
31.9 (was 23.7; 35.2 with every partial set up in block 0, hence the 48-a-block join), 0x900: 31.3). The recorded
regimes render the same samples as before; their ~1 % rise is code layout. `plugin_cost` not re-run (its regimes use
the recorded attack).

The recorded path's crossfade, measured the same way: no >6 kHz burst at the join (the window over the crossfade is
no higher than the synth after it). Two findings, not changed here:
- The lowest keys' synth (A0..A1) carries 15-24 dB more energy above 6 kHz than the recording, steadily from the
  crossfade on (not a click).
- The join's level: 2 ms RMS envelope against the recording across the crossfade, mean deviation 1.17 dB (0.53 where
  the splice correlation rho >= 0.9, 1.88 below 0.7), worst A2 v16 (rho 0.48) a 12.1 dB dip and F#2 v16 6.9 dB; the
  soft top keys (rho 0.01..0.13) deviate 3.5-5.9 dB but as much after the join. Fixed since ("Join", below).

## Join: each partial at the excerpt's phase (2026-11-15)

The synth's partials used to start from a fixed pattern (+-i by slot parity), and the splice could only turn the whole
table (64 steps, the best correlation): where the excerpt and the synth correlated poorly they partly cancelled or
reinforced in the crossfade. Now (the Rhodes study's fix, OP1-Emulator `run/ep-2026-11-15/host/fix_splice.py`):
- `gen/model.py` fit_phases: per sampled key x layer, each partial's phase in the excerpt by least squares at its
  measured frequency (h x f0, h as the engine's Q16) over the excerpt's last max(10 ms, 2 periods) (weight 1 over the
  crossfade, 0.3 before, lightly regularised), taken at the crossfade's centre, with the DC blocker's phase at that
  frequency taken off. 8 bits a partial (`ld_set_t.ph`, 7,704 B); the key's crossfade centre is `ld_skey_t.xc`.
- The engine (`ld_partials`): the donor's crossfade centre falls at the played sample nx = xc / r; each partial starts
  at p0 = ph - (slot x inc + y) x nx - y (y: its slot offset a sample), so it reaches the excerpt's phase there at its
  own rate (STRETCH included). `ld_phs` (C and asm) reads p0 (Q16 turns) instead of building the fixed pattern; the
  synth onset fills p0 with that pattern, so it is bit-identical (exact_host hashes of 0x800 / 0x900 unchanged).
- The whole-table search and `ld_pk_pos0` are gone (only 3 of 528 played key x layer pairs correlated better with it
  by more than 0.05). `ld_pk_rho` / `ld_pk_pull` come from the phase-matched float model. Stored rho over the 528:
  mean 0.80 -> 0.92, median 0.85 -> 0.98, below 0.7 115 -> 41, below 0.5 36 -> 28 (what stays low is D6 and up,
  mostly the soft top keys, whose excerpts are mostly noise). Levels and zone gains unchanged (byte-identical tables).
- Host (OP1-Emulator `run/ludwig-phase-2026-11-15/join_all.py`: all 88 keys x 6 layers against the donor layer's
  recording resampled by r): mean join deviation 1.15 -> 0.46 dB; old rho < 0.7 (113): 1.93 -> 0.90; below C6 (378):
  1.36 -> 0.39, worst point 18.7 -> 6.1 dB (G2 v4 18.7 -> 0.9, C2 v4 14.1 -> 0.5, A2 v16 12.1 -> 0.6, F#2 v16 6.9 ->
  0.5); played keys (r != 1) 1.16 -> 0.46. The worst ten are now the soft top keys (C8 v1 20 dB), as far off after the
  join as in it. The 90-case `join_env.py` run: 1.17 -> 0.54 dB. `ludwig_test` checks six of the worst (envelope within
  3 dB of the excerpt's over the crossfade: 1.4 dB now, the old build 3.3-18.9).
- Peaks: the synth now continues the recorded waveform, which is peakier than the fixed pattern. Six ff bass voices
  (A0..E2) sum to 69,338 at the knob centre (was 56,068, +1.9 dB) and 79,433 at TONE max (was 72,582). No voice
  reaches the rail (ludwig_test's knob ends); R246's bus model was not re-run.
- A/B (host, source only): OP1-Emulator `run/ludwig-phase-2026-11-15/ab.wav` / `.m4a` and `ab.txt`.
- CPU (cost_sweep, 12 loads, cold): worst 33.90 % (synth onset 0x800, was 31.9; 0x900 33.1, was 31.3: the same samples,
  the start phase now a load per partial and a store at set-up), regime 2 32.87 (32.75), chord 0 32.68, restarts 29.53,
  fast 18.36 (16.3), velocity 127 31.82, 127 + random knobs 31.97, registers 26.63. Bit-exact on bcore (exact_check).
  `plugin_cost` not re-run.
- Not fixed: B2 and B5 (MIDI 47, 83) take Ls from the played key (50 / 40 ms), but their donors' excerpts (C3, C6) are
  sized for the donor's (40 / 30 ms x 1.07), so the excerpt runs out inside the crossfade. Their join stays 1.1-1.6 dB
  off (B5 unchanged by this fix).

## CPU and memory

Unit model (bcore memmodel, cold, `test/cost_sweep.py`), six voices on the unsampled bass keys A#0 B0 C#1 D1 E1 F1 at
velocity 64 (between layers 7 and 10), 12 load addresses 0x2980000 + k x 0x560: worst block 33.3 % of the 35 % slot
(steady about 20-22 %). The worst block is a chord's crossfade, where the synth and the six excerpts both run.
- L1: `OP1_L1_SYNTH`, 8,016 B: the six voices' previous tables as state (`op1_l1_claim_state`, 3,096 B), the phasor,
  twiddle, exp, bit-reverse, log2 and Catmull-Rom tables and the block's scratch.
- Blackfin kernels (`ludwig_kern.S`, each bit-exact with its C spec in `ludwig_voice.h`): magnitudes, phases, the real
  FFT's pre-pass, the first two FFT stages fused, one FFT stage, oscillator with DC blocker and level, the splice read.
- A note's set-up is spread: block 0 does pitch, layers and splice, then partial slots go 48 a block from block 1. The
  synth starts at the crossfade. With the synth onset (no excerpt) the slots go 48 a block from block 0 and each chunk
  plays as soon as it is set up (lowest first; the closed-form phase keeps a joining partial continuous and the
  table crossfade fades it in over the block); the oscillator starts at the first table's sample nearest zero.

## Files

`ludwig.c` (glue: knobs, note start, envelope, splice, block), `ludwig_voice.h` (the voice, C specs of the kernels),
`ludwig_kern.S`, `ludwig_dsp.h` (packed complex int16 ops, host = Blackfin), `ludwig_types.h`, `ludwig_data.h` and
`ludwig_tables.h` (generated), `ludwig_engine.h`, `ludwig_view.h` / `ludwig_view.c` (the screen's interface: strikes,
knobs, each voice's level and age, the table a voice plays, rebuilt on the GUI thread). `gen/`: `analyze.py`,
`gen_data.py`, `gen_tables.py`, `model.py` (the float reference). `test/`: `ludwig_test.c` (host, in `make check`),
`exact_check.py` (host == Blackfin on bcore, in `make check`), `cost_sweep.py` + `cost_guest.c` + `ld_seq.h` (CPU),
`exact_host.c`, `ludwig_render.c` (host renders for listening), `ludwig_host.h`. The screen: `ludwig_screen.c`,
`ludwig.svg` + `ludwig_geom.h` (from `gen_svg.py`), `ludwig-art.png` and `art/`. `presets.py` and `presets/`.

## Test firmware and native checks (2026-11-14)

OP1-Emulator `run/ludwig2-2026-11-14-fw/` (notes in `notes.txt` there). Built from kennel ca01cf05 with
`scripts/build_fw.py` (build_branch.py with an in-memory catalog entry for LUDWIG; VAPORA and GIN left out, as the
all-files build was over the updater's 15,000,000-byte package limit): `fw/kennel-drift-piano.op1`, sha256
91fc2f15...5a080c. The final head's `ludwig.knl` packs byte-identical to the installed one (sha256 60f0a1b5...).

- Boot (fx323 fixture, default panel): LUDWIG in the type list, the loaded text equals the build's, chord and scale
  off, FX / LFO flags off, portamento 0, all words set and read back. Screens of rest, a chord, each knob and each
  page-2 knob, PEDAL, idle: `fwcheck-v1/run/*/`, `montage-400.png` (that first run still had the fixture's LFO on
  LUDWIG's slot, so HAMMER moved a little in those pictures; the audio below is from the second run, LFO off). Voice
  level in the view 0.3 s after a C4 strike: -32 / -22 / -18.5 / -14 dB at velocity 30 / 64 / 100 / 127, inside the
  screen's live-wave window (above -40 dB).
- Panel b edge check (`scripts/panel_edge_ludwig.py`): ink on the panel in every state; smallest margins left 6, right
  3 (a readout with the knobs at their ends), top 5, bottom 26 px.
- Screen memory (`screen_memory_measure.py`, one boot): 36,240 bytes of the TE heap.
- PEDAL natively (red push): `op1_eng_page[3]` = 1 and the view's pedal = 1; 0.5 s after the key-up C4 is at -71.7 dBFS
  with PEDAL against -102.1 without (the damper). With PEDAL on, an orange turn left every word as it was.
- Velocity (C4, HAMMER centre): the OP-1 keyboard with R246's key velocity poked to 30 / 64 / 100 / 127 and USB MIDI
  note-ons at the same velocities reach the engine alike (strike velocity and key read back). RMS over 1 s from the
  onset -66.2 / -56.0 / -52.1 / -48.3 dBFS on both paths (within 0.01 dB); power centroid over the first 0.5 s 530 /
  639 / 705 / 729 Hz on both (within 0.3 Hz); onset-aligned correlation 0.96-0.98.
- Presets, native dry takes (each from the same silent boot; chord, scale, FX and LFO off and portamento 0, all read
  back; a phrase over three octaves, one held note each, then a C-E-G chord, three held): all 11 played, no clips. The
  level is low: peaks -28 to -39 dBFS, RMS -54 to -64 dBFS (DRIFT's takes: peaks about -16 to -25). `takes/index.txt`,
  `audition.wav` / `.m4a` (presets, then the velocity takes, then PEDAL off / on).
- CPU: the audio code did not change in step B, so the step A sweep stands.

## Open

- PEDAL moved to word 7 bit 8 (Shift + orange) after the native checks above (they used the red push, with the core's
  page flag); the 2026-11-14 screen redesign is host-tested only (goldens, ludwig_test, exact_check). A turn that lands
  in the frame of a push (before the screen clears the core's page flag) edits that knob's word 5..7: rare. The `RND_MOD` clear in render (products round to nearest even) is not modelled by bcore.
- The output level after `LD_LOUD` (Output level, above) is not yet measured natively; the owner's ear decides.
- Undamped keys above E6 played ff hold their voice for up to about 16 s (until 93 dB down).
- The owner's ear on the native takes and presets (the preset values come from the knob laws, not from listening), the
  screen and PEDAL on the unit's OLED, the unit.
