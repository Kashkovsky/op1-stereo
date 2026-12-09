# WAVETABLE

### Rate (2026-11-03)

A voice call is 128 samples at 88.2 kHz. The ladder's cutoff table (`wt_cutoff`, Q15 one-pole coefficients for 30 Hz ..
16 kHz) was built with fs = 44.1 kHz, so the white knob ran 60 Hz .. 32 kHz (the top end saturated, and a resonance
peak sat an octave up). `gen_tables.py` now uses fs = 88200; only the 64 cutoff values changed (140 .. 29414 became
70 .. 22285), the waves and pairs are byte-identical. The kernel and the filter code are untouched. One side effect of the
real rate: the one-pole state is 16 bits and `g * (u - y) >> 15` rounds down, so a stage cannot settle closer than
32768 / g to a rising input; at the darkest cutoffs (g 70 instead of 140) that dead band is 468 instead of 234 steps.
Check: `harness/rate_wavetable_test.c`.

### Output polish (2026-10-17)

Bounded static level compensation across wave/cutoff/resonance, ramped after the waveshaper; no automatic gain detector. Current kennel only; historical2.x engine sources and preset controls remain unchanged. Method, calibration and native emulator evidence: parent `docs/archive/engine-level-polish-2026-10-17.md`. Physical CPU/listening acceptance remains separate.

### Blackfin kernels (2026-10-27)

On the Blackfin the sample loop runs in `wavetable_dsp.S`, bit for bit the same as `wavetable_dsp.h`'s C loop (which
the host builds still use; the file assembles empty there). `wt_block` renders n samples in 61 packets each: the table
reads come from `wavetable_pairs.h` (each point with the step to the next in one word, written by `gen_tables.py`),
the per-sample constants from a ring of 13 words, and the C's floors are rebuilt from 16 x 16 products (the header of
`wavetable_dsp.S` shows why each one is exact). Held controls: one call with a fixed ring. Knob ramp: `wt_prep` writes
each sample's words for 64 samples (a 3.3 KB static ring), then `wt_block` runs them, twice per block. Checked with
`harness/exact_check.py` (37 regimes, bit-exact). Per voice call 21.6k -> 8.4k packets held, 32.6k -> 13.4k with the
knobs moving.

### Screen: the oscilloscope stack (2026-10-31)

The owner's concept A "oscilloscope stack" with the owner's additions of the same day (OP1-Emulator
`docs/design/wavetable-v2/`: `build_a.py` the approved concept, `build_a2.py` the concept with the additions, drawn from
this folder's `gen_svg.py`). It replaces the lighthouse (2026-10-28, mockup C; `wavetable-art.png` and its trace are
gone, git history keeps them). The concept is native vector art at 320 x 160 written as code, so nothing is traced:
`gen_svg.py` writes `wavetable.svg` (the still parts) and `wavetable_geom.h` (the moving parts' numbers) from the
concept's own coordinates. Changes from the concept, each forced or asked for:

- Lifted 15 px, everything at once: the concept's axis (y 152) and curve floor (151) lie under the OLED bottom margin
  (`docs/screen-art.md`). Lifted, the still ink is x 9.5..310.5, y 9.2..137.4 and the moving parts at every knob and
  level extreme x 9.3..310.7, y 5.0..136.7 (`gen_svg.py` refuses anything outside x 2..318, y 3..138).
- The stack is the engine's own wavetable: frame k (0..9) is the morph the voices play at WAVE k / 9
  (`wavetable_dsp_shape`'s integer arithmetic, 64 samples a period), not the concept's sine-to-square stand-in. Eight
  tables under ten frames, so frames between table rows are morphs; the vocal and digital tables are busy shapes and
  the square's ripple shows.
- R246 draws no dash arrays, opacity or arcs: dotted lines are 1.5 px dashes 3 px apart (one `<line>` each), the
  fainter green copy is #00ED95 at 60 % over black (#008E59), the red arcs are polylines.
- Live line widths are the concept's x 1.25 (`RPX` in `gen_svg.py`): `op1_raster_line` takes its width in display
  pixels (400 x 200), not in screen units as SVG strokes are (native, 2026-10-31: a 1.4 width drew about 1.4 px
  where a 0.8 SVG stroke drew 1.0 px). `harness/oprender.py` draws raster lines in units, so host frames and the
  golden show the live lines 25 % heavier than the device does.
- The green frame slides continuously with WAVE (between two grey frames it shows the morph there), where the concept
  snapped to the nearest frame. The arcs sit over the curve's lowest point when RESONANCE > 2 % and over the knee
  below that (at RESONANCE 0 the 2-pole curve has no peak).

Still (`wavetable.svg`, drawn whole through the static-art cache, `first_live` 0): the floor grid (navy dotted
cross-lines under each frame, three lengthwise lines), the grey dotted rails, ten lavender marks on the front rail,
the ten frames back to front (navy 6..9, plum 3..5, grey 0..2), the grey axis with nine ticks, the navy ghost of the
filter curve at CUTOFF half, RESONANCE 0. 59.4 KB, 480 elements (every dot is its own `<line>`: one stroked
path of many subpaths hung R246's GUI thread on entering the screen, native 2026-10-31), parsed at boot.

Moving (`wavetable_screen.c`), per knob:

- blue WAVE: the bracket at the green frame's left edge, the tick on the front rail; the playhead dot runs along the
  green frame while notes play (about once a second at full activity) and rests at its left end in silence.
- green DETUNE: the green frame (1.6 px, `wavetable_shape` at the knob, simplified within 0.2 px) and its fainter copy
  1.5 px right, ahead by 0.04 + 0.12 x DETUNE turns plus the two oscillators' phase difference of the loudest
  sounding voice (`wavetable_drift`, relative to the note-on offset): at DETUNE 0 the copy stands, higher DETUNE makes
  it drift at the beat rate. Both swell up to 15 % with the level. The fundamental's bar of the harmonics readout.
- white CUTOFF: the concept's 2-pole low-pass response (0.9 px a dB, x = log frequency over 2.2 decades, knee at
  x 46 + 240 x CUTOFF, Q = 0.7 + 7 x RESONANCE^1.5), clamped to the panel (y 91..136). Computed in integers on a 1 px
  grid round the knee (`curve_shape`: exp2/log2 polynomials in Q16, within 0.005 px of the concept's floating point)
  only when RESONANCE changes; CUTOFF only moves it. Four ticks hang under it at -48, -24, 0, +12 px from the knee
  (6 px or down to the floor, widths 1.0 .. 0.6).
- red RESONANCE: 1 + 3 x RESONANCE arcs (radius 5 + 4i px) over the peak; the peak rises with it.
- lavender: drop lines from the green frame's ends to the floor; the harmonics readout at x 238..306, y 7..21: bars
  1..10 are the harmonics of the morph at WAVE (`WT_HARM`, 64 positions from the table's FFT, 40 dB range,
  interpolated), the first in green; they grow up to 10 % with the level. The green frames are drawn after the bars:
  near WAVE max the drifting copy can cross them.

The level: `wavetable.c` keeps per voice the block's peak (every 8th sample) times the stock envelope at the block's
end (`OP1_VOICE_ENV`); the samples are unchanged (exact_check bit-exact). The screen sums the voices that rendered
lately, maps the sum on a log scale (8 .. 23000 of 32767 to 0..1) and follows it fast up, slowly down. All eases stop
at zero, so in silence nothing moves.

Draw cost: 56..192 raster lines a frame (host frames, OP1-Emulator `run/wavetable-a-2026-10-31/host/line_parts.json`),
most of them the two green frames (17 lines each for a sine, up to 64 for the rippled saw/square morphs); the owner's
additions add 7..17 (bars, drop lines, playhead, curve ticks).

Native evidence (op1emu display, not OLED acceptance): OP1-Emulator `run/wavetable-a-2026-10-31/` (captures,
colour/animation table `colours.md`, part sheets).
