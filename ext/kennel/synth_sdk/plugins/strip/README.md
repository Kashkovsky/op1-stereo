# strip: the channel strip

A high-pass, a low-pass, one EQ band, tape-style drive and an output level on the synth bus, on the drum bus and (a
stereo third strip) on the master,
after the instrument and before its FX (or after it: POST FX) and the tape. One strip per bus, like a console channel: they stay as
they are when you change sounds or kits, and they are saved in the kennel settings (`strip.syn`, `strip.drm`,
`strip.mst`). At the
defaults every control is neutral. Both strips start OFF (owner 2026-11-12): with no saved row the bus is left alone
until someone switches the strip on; a saved row keeps its own ON / OFF.

## Using it

On the mixer's EQ page (mixer, then T2) press Shift + T2: the page opens on the strip of the instrument that plays.
Shift + T2 again shows the other strip, a third time the tape strips (below), a fourth time the tape strips' WIDTH
(below), a fifth time the MASTER strip, and a sixth time closes the page. Any T key (except on the tape strips) or mode key closes it too. On the synth or drum FX
page (T3) Shift + T2 opens that instrument's strip; there any T key closes it and stays on the FX page (T3 would switch
the FX), and the strip's knobs don't reach the FX. On the mixer's master FX page (mixer, T3) Shift + T2 opens the
MASTER strip, the same way. Shift + T2 cycles through every stop (synth, drum, tape, width, master) from the one it opened
on, then closes.

The MASTER strip ships in 3.4 (owner 2026-11-18) although it and an instrument strip in the same block go over the 6 %
CPU headroom (Cost below; `STRIP_MASTER` 0 in `strip.c` would build it out). It works on the stereo master after the master EQ, before the master FX (PRE) or after it and the FX2
routing (POST), before the metronome's click; it shapes what you hear and resample, not what the tape records (the tape
takes the instrument bus). Its cost: ARCHITECTURE.md "Channel strip", **Cost work**.

| Encoder | Turn | Shift + turn |
|---|---|---|
| blue | HPF 20 Hz .. 12 kHz (left end: off), 128 steps | LEVEL -12 .. +12 dB, half-dB steps |
| green | LPF 20 Hz .. 20 kHz (right end: off), 128 steps | ON / OFF (clockwise on) |
| white | FREQ of the EQ band, 50 Hz .. 12 kHz | Q 0.3 .. 8 |
| red | GAIN of the EQ band, -15 .. +15 dB, half-dB steps | DRIVE 0 .. 100 % (pre-gain up to +36 dB) |

A push puts that encoder's control back to flat: blue HPF off, green LPF off, white FREQ 1 kHz, red GAIN 0 dB; with
Shift, blue LEVEL 0 dB, white Q 0.7, red DRIVE 0. Shift + green push moves the strip after the FX (POST FX, in the
title; the Shift layer's green column reads PRE FX / POST FX) and back: it fades out where it is, moves at rest and
fades in at the new place, so the move doesn't click. Saved with the strip. The knobs set values while the
strip is OFF too (the sound stays dry), and a big OFF sits on the curve. The screen shows the combined response of the HPF, the LPF, the EQ band and the level,
redrawn as you turn and as an LFO moves it. Each control has a handle on the curve in its encoder's colour: blue and
green arrowheads at the HPF and LPF corners, a white ring at the EQ frequency on an orange gain stem, a white bracket
for Q over the band, a blue tick on the right edge for LEVEL. The drive's transfer curve sits top right, and the values
run in four columns along the bottom. Hold Shift and the columns show LEVEL, ON, Q and DRIVE, and their handles light
up. While an LFO moves the strip, the curve of the knobs stays as a dim ghost, and a bar under the plot runs from a
frequency knob to where the sound is. Two thin meters at the right edge: in (left) and out (right), peak per block,
0 dBFS at the plot's top and -48 dB at its bottom, falling about 23 dB a second; the mark above a bar turns orange for
about a second when that side reaches full scale. Only the strip on the page measures (two 64-sample peak scans).

The HPF and LPF knobs give most of their travel to 200 Hz .. 8 kHz (the law below): the first and last few steps move
quickly through the deep lows and the top octave.

LFOs: the quad and pond LFO of a sound and the master LFO can move HPF, LPF, FREQ, GAIN, Q, DRIVE and LEVEL (the
target encoder on their pages: white on quad and the master LFO, where the targets read HP, LP, FQ, GN, Q, DR, LV
with a dot in the strip encoder's colour; orange on pond, which shows the full names). The stock LFOs (tremolo,
value, random, element, MIDI, bend, crank) can't. A per-voice quad LFO (VOIC, GATE, SHOT, RAND) moves the strip with
voice 0's value. The master LFO's strip targets move every strip: synth, drum and master.

## Tape strips

The same strip on each of the four tape tracks: mono, after the tape (R246's resampler or STEFAN's heads) and before
the track's volume, level, mute and pan. USB track outs, FX2 sends and sidechain sources hear the processed track;
bounce copies the recorded tracks without it. On the page's TAPE stop (the third Shift + T2) the title reads TRACK n
and four marks show the tracks (filled: ON; boxed: the one shown). It opens on the track selected on the tape; T1..T4
pick another. The encoders work as above; Shift + green push makes the track follow the master LFO's strip targets
(LFO shows by the marks); no other LFO reaches a tape strip. At most two tape strips are ON at once: a third ON is
refused with "2 tape strips at most". Each tape keeps its own settings (`strip.tp1`..`strip.tp4`: "3:" + per track
seven words in hex + a digit, ON 1 + follow 2; since 3.4, 3.3's "2:" rows read with their DRIVE words moved
onto the new law); a tape switch saves the old tape's row, loads the new one's and starts
the strips afresh. With every tape strip OFF, or ON and flat with no LFO, R246's tape mix runs untouched; with one
running, all four tracks play through kennel's own mix (a few LSB from R246's rounding). Details: kennel
ARCHITECTURE.md "Tape strips".

**WIDTH** (op1-stereo): the stop after TAPE makes the shown track stereo after its strip (`tw_dsp.h`, a complementary
comb: L = x + w d, R = x - w d, d the track 1..40 ms ago, so L + R stays the dry track). Blue: WIDTH 0..100 % (0 is mono),
green: TIME 1.0..39.6 ms (20.6 ms by default), Shift + green: the same ON as the TAPE stop (and its cap of two). Pushes:
blue back to 0 %, green back to 20.6 ms. T1..T4 pick the track as on the TAPE stop. Saved in the tape's row ("4:" while
any track has a WIDTH or TIME, else "3:"). How to test it on the unit: `docs/stereo/stereo-fx.md` at the repository root.

## How it works

- **Hook.** The core's bus insert (`op1_bus.h`, `kennel/kn_bus.c`): `kn_input_bus` calls it after R246's bus
  high-pass on the synth caller (pos 0) and the drum caller (pos 1) of `core_bus_highpass`; R246 renders the
  instrument's FX after that call. R246 renders one instrument a block, so a block runs one strip. No L1 patch.
- **DSP** (`cs_dsp.h`, `cs_chain.S`): trapezoidal state-variable filters (Zavalishin / Cytomic form) in 32-bit fixed
  point; HPF, LPF and the EQ band run in one assembly pass per sample (Q8 above the 16-bit bus in between, one
  rounding at the end), drive and level in a second short loop. HPF and LPF at Q 0.707 take a1, a2 and g straight
  from tables (no division); the EQ band is the SVF bell (`y = v0 + k (A^2 - 1) v1`, `k = 1 / (Q A)`) with one seeded
  reciprocal, both in assembly (`cs_eq1_asm`, `cs_eq2_asm`, bit-exact with their C). The words glide a quarter of the way per block. When they move, one filter (or the post stage's gains)
  gets new targets per block, in turn (the EQ in two turns), and glides to them over two blocks in steps of 16
  samples; the EQ's output mix ramps per sample. A block where nothing starts or stops takes a short path
  (`cs_block_common`); starts, ends and ON / OFF take the full one. Switching the strip on spends one block setting
  up (the bus untouched) and fades in on the next. A stage at its neutral word costs nothing; a filter or the drive
  that starts or stops fades over one block. The drive is a soft knee (linear to half scale, then a cubic that flattens
  out at 1.25 x full scale) after a pre-gain of 0 .. +36 dB (+12 dB at half way; the top half climbs faster, to push it hard), compensated so a
  -15 dBFS sine keeps its level; the level
  folds into the drive's compensation when both run. The control code is compiled for size (it runs once a block, so
  its cache lines cost more than its instructions).
- **Ranges and formats** (strip-fixes, 2026-11-14): HPF 20 Hz .. 12 kHz (`20 x 600^u(x)`), LPF 20 Hz .. 20 kHz
  (`20 x 1000^u(x)`), the ends off as before, 128 knob steps. The knob law u (owner 2026-11-14: more travel for the
  middle) is three log segments with soft corners: slope 1 in the middle, L below the corner a and H above the corner
  b, joined by logistic steps of width 0.04; u is the slope's integral (softplus terms) scaled to 0 .. 1. HPF a 0.17,
  b 0.93, L 3.4, H 1.4; LPF a 0.13, b 0.87, L 4, H 1.5. It lives only in the tables (`gen_tables.py`): the DSP reads
  a1, a2 and g by the word as before, and the page places the HPF / LPF handles from `cs_x_hp` / `cs_x_lp`.

  | Share of the travel | below 200 Hz | 200 Hz .. 8 kHz | above 8 kHz | landmark |
  |---|---|---|---|---|
  | HPF, bent | 17 % | 76 % | 7 % | 2 kHz at 63 % |
  | HPF, pure log (`20 x 600^x`, before) | 36 % | 58 % | 6 % | 2 kHz at 72 % |
  | LPF, bent | 15 % | 71 % | 14 % | 1 kHz at 43 % |
  | LPF, pure log (`20 x 1000^x`, before) | 33 % | 53 % | 13 % | 1 kHz at 57 % |

  A knob step is 3.5 .. 12 % (HPF) and 3.8 .. 15 % (LPF) in frequency; one step differs from the next by at most 7 %,
  and a table cell's slope (what an LFO sweeps through) from its neighbour's by at most 3.3 %. The first steps: HPF
  22.5, 25.3, 28.4 Hz; LPF 23, 27, 31 Hz. The law and the bar changed no audio code; `strip_check` against fc4d17f8:
  steady and HPF alone the same, the rest the same or lower (all five moving 9,512 -> 9,347 packets, 20.2k -> 20.0k
  cold worst), only because the scenarios' words now mean other corners. Above 11,025 Hz (fs / 4) g = tan(pi f / 44100) passes 1, so no g may sit
  in Q31: the HP and LP keep g in Q28 and multiply it by 8 v1 (Q31's step: a 20 Hz corner parks within a few LSBs, its
  rest window 2,048), the EQ keeps g in Q30 and takes a2 = 2 cs_mul(a1, g Q30). Until then the EQ's a2 used g in Q31,
  which wrapped above 11,025 Hz: FREQ over 11 kHz with any GAIN ran the band to the rails (noise). The Cost table
  below is from before; after: packets the same or lower, cold up 0.2..0.4k (all five moving 20.2k worst / 17.9k mean).
- **Rate.** The bus is 64 samples at 44.1 kHz (R246's decimated block); the tables are made for 44,100 Hz. The fake
  core's 128-sample render doesn't reach this code; `strip_dsp_test.c` checks the response at 44.1 kHz directly.
- **Modulation.** LFOs publish Q15 offsets per control (`op1_bus_mod_set`), the core sums the sources that published
  in the last two blocks and the strip adds them to its knob words for that block. The saved words are the knobs.

## Tests

- `harness/strip_dsp_test.c` (CORE_TESTS): coefficients against doubles, the HPF / LPF law read back from the
  coefficients over every word (rising, on the law, the travel shares, smooth steps and cells), response against the
  analog prototypes (within 0.25 dB), level, drive compensation, flat = untouched, stability with full-scale noise under sweeps faster
  than 20 Hz, exact zeros after silence, the largest step while stages and ON switch; DRIVE at 100 % (no wrap).
- `harness/strip_check.py` (tier 1, bcore): `cs_chain.S` and `cs_post_asm` against their C, the scenarios bit-exact with the host,
  the cost of a block.
- `harness/strip_fc_test.c` (FC_TESTS): the page, the controls, settings, LFO modulation, PRE / POST (the fade, the move at rest,
  the post sites), the meters (clip hold, fall), the FX pages, the MASTER strip, 3.3's rows (DRIVE moved), the TAPE stop (track keys, the cap, the follow bit, per-tape rows, tape switches); frames for
  `golden/strip_*.png`.
- `harness/usbtrack_test.c`, `stefan_test.c`: the core's tape-track insert (R246's path while no strip runs, the fast
  mix of the processed tracks, the master LFO's follow bit; the STEFAN split).
- `harness/quadlfo_test.c`, `mlfo_test.c`: the strip targets on the white encoder and their publishing.

## Cost

`strip_check.py` on bcore, the strip's own share of the 580,499-cycle block: packets, and modelled cycles with both
caches flushed every block ("cold", the calibrated variant; the unit estimate is cold x 0.98):

| Scenario | Packets worst / mean | Cold worst / mean |
|---|---|---|
| all five stages, still | 8.6k / 7.5k | 16.9k (2.92 %) / 14.6k |
| all five stages, every word moving each block | 8.8k / 7.8k | 19.5k (3.35 %) / 17.0k (2.94 %) |
| words moving through their off ends (stages starting and stopping) | 11.8k / 7.8k | 29.8k / 17.1k |
| HPF alone, still | 3.7k / 2.7k | 9.3k / 6.9k |
| EQ band alone, moving | 4.1k / 3.1k | 13.2k / 11.1k |
| master (L and R), still / all five moving | 17.1k / 15.6k | 26.4k (4.55 %) / 29.3k (5.05 %) |
| master + synth strip in one block (flushed between), still | 25.6k / 22.6k | 44.6k (7.68 %) / 39.0k |
| the same, all five moving | 26.5k / 23.3k | 50.0k (8.62 %) / 44.2k |

Every strip OFF: the core's idle gate (`op1_bus_gate`) keeps the bus sites from calling the insert, about 0.06 % over
the sites' own 0.35 % (bcore model of `kn_bus.c`; it was 2.6 %). Most of a strip block's cold cost is code fetch (~48
lines); with the strip's code in L1 the master + synth pair would fit (27.2k still), but R246 leaves 452 B of L1 code
free, and the hot path needs ~1.5 KB. So the MASTER strip ON next to an ON instrument strip costs 6.7 % (still) to
7.9 % (every word moving) at worst from block 4, 7.7 to 10.7 % on blocks where stages start (unit estimate, cold
model); the master alone 3.9 to 4.6 %. It is OFF by default and costs nothing then.

The worst blocks with every word moving are the ones that compute the EQ's targets; the worst overall are blocks where
a stage starts or stops (the full path).
