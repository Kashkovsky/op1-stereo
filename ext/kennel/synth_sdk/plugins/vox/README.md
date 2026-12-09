# VOX

A vocoder for the OP-1. Sing or talk into the input and play the keys: the keys play the carrier, your voice shapes it.
Original design (OP1-Emulator `docs/vocoder-autotune-design-2026-11-04.md`, sections 1, 2, 4, 5 and the owner's
decisions in 9). No TE code or artwork; the look is not the OP-1 Field vocoder's.

Plugin id `vox`, an input engine (`"input_engine": true`), loadable, no order number: saved sounds find it by name and
keep `knobs[4] = 0x5300`.

## How it works

The engine's six voices are the carrier. Each held key renders a band-limited wave. The core applies the ADSR, sums
the voices and decimates them 2:1 into `decim_out_buf` (0xFF801E50, 64 samples at 44.1 kHz), then calls `process()`
where `core_bus_highpass` would run. `process()` reads that buffer as the carrier and the input as the modulator, and
writes the vocoded block to `mix_bus`. Chord mode, scale mode, MIDI, the sequencers, the ADSR and the T4 LFO on WAVE
all reach the carrier with no code of ours.

The route was checked in the emulator before any DSP was written (OP1-Emulator `run/vox-native-2026-11-04/spike`):
with a test `process()` that wrote the inverted buffer through a 2 Hz tremolo, holding C4 gave a 261 Hz saw with the
tremolo on it; chord mode on one key gave C, E and G; the level fell on release.

Signal path (`vox_dsp.h`):

- Modulator: two one-pole high-passes (about 80 Hz), pre-emphasis (+6 dB/oct from 1 to 8 kHz), then a gate and
  a 4:1 levelling compressor worked out once a block in the log2 domain (-12 to +24 dB). Below the gate threshold a
  1:5 expander closes it after 44 ms. The threshold (`VX_GATE`, about -46 dBFS of the pre-emphasised peak) is a guess
  to tune on the unit's mic.
- Bank: 8, 12, 16, 20 or 24 bands, log-spaced 120 Hz to 8 kHz (8 bands: 150 Hz to 5 kHz). Each band is two
  Chamberlin state-variable band-passes in cascade (4th order), run on the modulator and the carrier at once: one
  32-bit word holds both lanes, and `vox_kernel.S` does both with Blackfin's two MACs (8 packets a sample per stage).
  `gen_tables.py` fits each band's f and q, as the quantised words, to the target centre and -3 dB width. Three
  response sets (wide, mid, narrow). The SVF keeps low bands accurate in 16-bit words. Its integrators are the
  accumulators and 32-bit states, so the state carries the fraction and nothing drifts: no limit cycle, no DC after
  a burst. One compromise: f must stay below 1, so the 8 kHz top band of the narrow sets sits up to 28 cents
  off and comes out a little wider.
- Followers: mean |y| per block of each modulator band, then an asymmetric one-pole. Attack 5 ms (lowest band)
  to 2 ms (top), release 60 to 15 ms at the smooth end of RESPONSE, twice as fast at the robotic end.
- Gains: FORMANT remaps the envelopes across bands (output band k takes band k - d, interpolated). The carrier is
  flattened per band: each band's gain is scaled by the mean carrier band level over its own, at most 4x. That keeps
  a saw's top bands as present as a noise carrier's, and it keeps the ADSR, because only the spectral tilt is
  divided out, not the level. De-emphasis matching the pre-emphasis comes next (undone at 0.75, as the source-only
  model found; without it the output is far too bright). Each gain ramps across the block.
- AIR: the voiced/unvoiced score comes from the high/low energy ratio (a 5 kHz high-pass against a 1.5 kHz
  low-pass) and zero crossings. While unvoiced, noise at the carrier's level fades into the carrier of the top
  quarter of the bands. AIR also adds the 5 kHz high-passed voice straight to the output.
- HOLD: while a key is down, the loudest recent voiced spectrum is kept. When the voice goes quiet (by level, so a
  loud "s" still plays through), that spectrum holds until all keys are up. A key counts only while its voice
  renders, so a lost note-off or an engine switch with a key down holds nothing. Nothing is saved.
- Gate: when the voice comes back over the gate after a closed stretch (digital silence, or hiss below it), the gain
  goes straight to 0 dB (or the compressor's cut) instead of climbing out of the expander; the make-up still comes
  slowly.
- Output: the bands' sum, make-up, AIR's direct path, the preset trim (word 7), then a soft knee to full scale.
- 22,050 Hz: an emulator run with the old pacing calls `process()` at 22,050. VOX then passes `(carrier + input) / 2`
  and skips the vocoder.

Carrier voices (`vox.c`): blue WAVE sweeps saw, then square, then a pulse narrowing to 10 %, then a 3-saw stack
(±9 cents), then noise. The saws are polyBLEP, rendered at half the voice rate (64 samples at 44.1 kHz, each written
twice). The core's half-band decimator removes the images, and the bank keeps nothing above 9 kHz. Pitch is
`OP1_PITCH_INC` (88.2 kHz steps) at the block's start. `vx_saw_add` in `vox_kernel.S` is the saw loop; it ramps its gain across the block, so WAVE (a turn or the LFO) moves without steps at the block edges, and the pulse width moves by the second saw's increment.

## Knobs

| | Blue | Green | White | Red |
|---|---|---|---|---|
| Page 1 | WAVE: saw .. square .. pulse .. stack .. noise | FORMANT: -12..+12 semitones | RESPONSE: smooth, wide, slow .. narrow, fast, robotic | AIR: sibilance and breath |
| Page 2 (push blue or green: both switch) | BANDS: 8, 12, 16, 20, 24 (a fresh sound: 20, from plugin.json's `page2_defaults`; an unset word: 12, where the knob's first step starts) | HOLD: OFF / HOLD | Push: RESPONSE back to the middle | Push: AIR back to its default (8192) |

Word 7 is the hidden preset trim (Q13, 8192 = 1x). RESPONSE switches between the three filter sets at a quarter and
three quarters of the knob, with a one-block fade and 1,024 words (3 %) of hysteresis, so a knob or LFO resting on a
boundary doesn't flip back and forth. The followers' speed follows the knob continuously. BANDS changes
also fade for one block.

T2 is the INPUT page (`vx_input_page.h`, written so the pitch-correction engine can include it): the source (MIC, LINE,
RADIO, USB), INPUT GAIN in blue at the top (turn blue: -12..+24 dB in 1 dB steps), a level meter with a clip mark,
the detected note (TE names, as Amp's tuner) with cents and Hz, and the added delay (0 ms for VOX). The gain is
kennel's, not the plugin's: `kennel/kn_input.c` trims the input before `process()` (one value per source, kennel
settings `input.gain.mic` / `line` / `radio` / `usb`, not saved with the sound), so the gate, the compressor, the meter
and the pitch readout all see the trimmed signal. At 0 dB the engine gets the input buffer itself.

Built-in mic and speaker: a vocoder through the speaker can feed back into the mic. Use headphones.

## Screen

`vox.svg` holds only the baseline (y 116). Everything else is drawn in code, as in the mockups (`docs/design/vocoder/
mockups/vox_page1.svg`, `vox_page2.svg`, `t2_input.svg`), with the owner's 2026-11-06 UX pass. Each knob's value sits
under its label: WAVE as the nearest named shape (SAW, SQR, PULSE, STACK, NOISE), FORMANT in whole semitones (as
`vx_process` reads it), RESPONSE and AIR in %. Lavender bars follow the output band gains, up from y 112. White caps
sit above them, closer and thinner as RESPONSE gets faster. The voice's own band envelopes (before FORMANT) are drawn
twice: dashed and dim green where they were sung, and solid green moved sideways by FORMANT's band shift, so the bars
sit under the solid line; a small green arrow at the loudest band points from one to the other. Red sparks grow with
AIR and flash on "s" sounds. The blue wave at the left morphs with WAVE. The held keys are blue dots under the
baseline, and the chord's name is lavender at the bottom left. Page 2's settings show small at the bottom right
(BANDS n, HOLD ON / OFF) all the time; page 2 is only needed to change them. Lowest ink about y 136.

## Cost

Measured with `vox_cost.py` (a bare-metal guest on bcore `--cycles`: six voices plus `process()` at 44.1 kHz per block,
every band count and WAVE zone plus WAVE sweeping pulse .. stack at 512 a block, voiced and fricative input, AIR and HOLD on). Packets per block, worst case:

| Bands | Worst block | Unit % (0.478 / 1,000 packets) |
|---|---|---|
| 8 | 45,426 | 21.7 |
| 12 | 52,104 | 24.9 |
| 16 | 58,777 | 28.1 |
| 20 | 65,415 | 31.3 |
| 24 | 72,096 | 34.5 |

The worst WAVE is the sweep (four saws a voice, the shape worked out twice and the pulse offset's division); static, the pulse-to-stack zone (71,042). `plugin.json` declares `"voice": ceil(24-band worst / 6),
"start": 0`. An input engine's `process()` runs once a block, so its share is spread over the six voices, and a note-on
only resets phases. `plugin_cost.py` can't measure VOX: `tier2/exact_guest.c` runs an input engine's `process()`
alone, at 22,050, where VOX passes through. Packets miss the unit's cache and SDRAM stalls, so they are a floor. The
CPU reading on the unit is still open.

## Tests

- `harness/vox_test.c` (tier 1, `make check`): every band of every count and set in fixed point (measured centre
  within 10 cents, 30 at the 8 kHz top band; peak gain; nothing left 1 s after a full-scale burst; SNR at -38 dBFS
  against a float model of the same filters, at least 38 dB, 30 at the top band); carrier pitch in R246 units (128
  samples at 88.2 kHz); followers against their time constants for every band; FORMANT moves the spectrum by its
  bands; voiced and unvoiced; the gate; HOLD on and off; band count and response changes; the 22,050 pass-through; a
  level check. The 2026-11-04 review's cases: HOLD through a loud fricative, a full-scale 30 Hz square and clipped
  vowel through the high-pass (UBSan, no rail jumps), the gate re-opening after digital silence and -60 dBFS hiss
  staying gated, a stale key after a lost note-off and reset, no block-edge steps with WAVE or AIR moving, RESPONSE
  hysteresis (and HOLD kept across it), a click-free BANDS change, and the unset BANDS word. `vox_test --level` is the presets' source-only level pass.
- `vox_kern_cmp.py` (tier 1): `vx_bank` and `vx_saw_add` against `vx_bank_c` and `vx_saw_add_c` on bcore. The bank
  runs 16,000 blocks of random coefficients, states and inputs up to every saturation, the saw 20,000 random blocks;
  every output word and state must match bit for bit. It also checks that no VOX instruction writes M1 (PmSynth's
  frame pointer across the input hook, see `amp.c`).
- Goldens: `engine_vox`, `engine_vox_page2_*`, `engine_vox_tuner_*` (`harness/golden.py`).

## Checked natively, and not

- Native (emulator, 2026-11-04): the carrier route (above), and an end-to-end take with the emulator's audio input
  (OP1-Emulator `run/vox-native-2026-11-04/native`): a spoken sentence into the input, C-E-G held, gave -25 dBFS rms with
  the chord's partials moving with the speech; with the input off the output stayed at -102 dBFS. The screens, page 2
  and the INPUT page (it read the speech as G2, 194 Hz) drew as in the goldens. Exact loaded code was checked.
- Source-only: the band responses, followers, levels and preset trims come from the host model, with a synthetic
  vowel and saw chord, not the OP-1's input path, ADSR or FX.
- Not checked: listening on the unit, CPU on the unit, the gate threshold and AIR thresholds on the real mic, and
  feedback with the built-in speaker.

## Presets

`presets.py` writes nine: Robot Choir, Night Radio, Whisper, Glass Throat, Basement, String Speak, One Vowel (HOLD on;
the design's "Frozen Aah"), Talk Bass (play one key at a time: a patch can't save mono) and Phone Line. Trims come from
the source-only level pass (-18 dBFS rms each).

## Files

`vox.c` (engine, voices, screen), `vox_dsp.h` (the chain and the bank's C reference), `vox_kernel.S` (the bank and
saw kernels), `vox_tables.h` (generated by `gen_tables.py`), `vx_input_page.h` (T2), `vox_pitch.c` (kennel's YIN,
compiled in privately), `vox.svg`, `kern_guest.c` + `vox_kern_cmp.py` (bit-exactness), `cost_guest.c` + `vox_cost.py`
(cost), `presets.py` + `presets/`.
