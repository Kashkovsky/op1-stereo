# JUNI

A six-voice polysynth in the manner of the early-80s one-DCO polys, cut down to fit the OP-1. Each knob is a macro,
and every position of every knob should sound good.

## Knobs

| Knob | Main page | Page 2 (press; 0 is neutral) |
|---|---|---|
| blue | TONE: cutoff, with 60 % key tracking. The cutoff never closes more than 10 semitones below the note; the last eighth of the knob opens on to 16.7 kHz | RESONANCE, added to SWEEP's share. The top self-oscillates (above MIDI 48) |
| green | SHAPE: saw + sub, saw, saw + pulse, PWM strings, saw + PWM + sub. All five are level-matched within about 2 dB | HPF: flat, then a one-pole up to about 800 Hz |
| white | SWEEP: how far the T2 envelope moves the cutoff (0 to 60 semitones, squared), plus up to 35 % resonance | PWM RATE: 0.9 to 7 Hz |
| red | CHORUS: off, then I (slow and deep), II (faster), I+II (fast and shallow) | (none: white and red share a word) |

T2 is the only envelope, as on the originals: it sets the amp after render, and the filter reads it through
`OP1_VOICE_ENV`.

## Design

- One DCO per voice. A half-rate phase gives the sub-octave square in bit 31. Saw and pulse read `phase << 1`,
  and the pulse is `saw(ph) - saw(ph + pw)`. polyBLEP corrects every edge.
- The filter (2026-11-15) is FM-106's zero-delay ladder (FM-106 by PatttF, adapted from Ultramaster KR-106 by Karl
  LaRocca; `juni_106.h`, PROVENANCE.md): four TPT stages, the feedback solved with a linear predictor, one OTA curve
  (x (27 + x^2) / (27 + 9 x^2), from FM-106's table) on the feedback difference, and a direct input path beside it,
  with FM-106's measured resonance, OTA scale and peak-pull tables per resonance step. The cutoff keeps JUNI's
  semitone law (`gen_tables.py` turns each MIDI note into the TPT stage gain) and now runs to MIDI 132; resonance is
  faded near Nyquist as FM-106 does. RESONANCE's top self-oscillates; SWEEP's share and RESONANCE below its top stop
  short of it (x 0.885 at RESONANCE 0). The 55 % taper below MIDI 48 stays. Fixed point: states 32 bits in
  1.0 = 2^29, every product a 16 x 16 fractional multiply of a high half (the resolution of the old 16-bit ladder),
  coefficients per 8-sample step, 1 / (1 + kG) from a table. `juni_ladder.S` runs it on the Blackfin (46 packets a
  sample), bit for bit with the C (`kern_check.py`, in `make check`). The output level falls with the square of
  resonance (up to 10.9 dB at the top) so the singing ladder stays under -2 dBFS.
- The chorus (2026-11-15) runs after the filter, inside each voice, at half the internal rate (22.05 kHz): a
  120-sample history, one linearly interpolated tap per voice (even voices +LFO, odd -LFO: the stereo chorus's two
  sides, as a voice is mono), a ~60 Hz high-pass on the wet, then back up to 44.1 kHz. Rates, depths and centre are
  FM-106's figures (I 0.514 Hz +-1.84 ms, II 0.863 Hz +-1.70 ms, I+II 9.75 Hz +-0.2 ms rounded to a sine, centre
  3.5 ms) and the top of the fade-in mixes dry : wet 0.863 : 1.257, scaled by 0.875 so the level holds within about
  0.6 dB. Each voice's LFO starts at its own phase. Until 2026-11-15 two antiphase taps were summed before the filter,
  so their pitch movements cancelled. The screen still draws from the old `chorus_map` (its goldens unchanged).
- Synthesis runs 64 internal samples a call at 44.1 kHz with 8-sample control steps, as Oxbow does, and four-point
  interpolation makes the 128 voice samples (88.2 kHz).

## Rate (2026-11-03, branch `rate-juni`)

R246's voice call is 128 samples at 88.2 kHz (689 calls/s), so JUNI's internal rate is 44.1 kHz, not the 22.05 kHz it
was designed for. On the unit the ladder and HPF sat an octave high, the PWM and chorus LFOs ran twice as fast
(chorus 1.0 / 1.66 / 16 Hz, PWM RATE 1.8 to 14 Hz) and key tracking read the note 12 semitones low (the cutoff floor
was right in Hz: the two errors cancelled). `FS_INC` and `gen_tables.py` now use 44,100 (`NOTE_OFF_Q8` 88.2 kHz
steps), the HPF and the wet high-pass coefficients are re-derived, and the screen's LFOs step 735 samples a frame, so
they follow the audio. The chorus delays are 3.5 ms +- 1.8 ms at 44.1 kHz again (they had been 1.75 +- 0.9): the
history is 120 half-rate samples (dline32 1,152 -> 1,824 bytes; the owner approved it), +16 packets per voice call
(cost_check default 13,775 -> 13,791). Check: `harness/rate_juni_test.c`.

## Screen

The owner picked mockup A (2026-10-27): a midsummer night on a fjord. It is an image-model PNG with no vector file,
kept unchanged as `juni-art.png`, and `gen_svg.py` traces it with `display/art_trace.py` (docs/screen-art.md).

The fit fills the screen (2026-10-28, as TAFFY and WAVETABLE got). One uniform scale first: the 2:1 window
X -67..1603, Y 126..961 of the 1536 x 1024 mockup (black beyond its edges) is the screen, scale 0.192 (1.065 times the
first fit's 0.180). The height limits it: the top star sits at y 3.5 and the shore's bottom at 137.8, inside the OLED's
bottom margin. Then the two side groups move out sideways, whole, so the art spans x 2.2..317.8: the left shore with
the trees, the left mountain, the bonfire, the left cloud and star 18.4 px left; the right cliffs with the navy range
behind them, the right cloud and stars 18.1 px right. The middle cliff, the sun and its horizon stay. The green
waterlines run on to the fire and back to the horizon's end, and the reflection's outer dashes move out on a ramp, as
far as their slide and stretch allow at the right edge. Live sizes (the sun's travel, the ridges' waveform) scale with
the fit. `gen_svg.py` refuses art outside x 2..318, y 3..138, every moving part at its extremes included. Host renders
at the default and at each knob's ends: still ink x 2.2..317.8, y 3.5..137.8; live lines x 2.2..317.8, y 5.1..134.3
(was x 29..297, y 11..137); with the page-2 visuals, over every knob's ends: live x 2.2..317.8, y 4.1..134.3.
The still art is cached. The left mountain's ridge now follows its real outline over the peak (the first fit's piece
search took an inner line and drew a stray connector).
Colours are traced as measured and written as the nearest stock or encoder colour.

`juni.svg` holds the still parts, traced 1:1: the far ranges, the rocky shore with the fire's stones, the clouds,
the pines, grass, the cliffs' inner lines and the blue horizon. The stars are measured in the PNG and
drawn as small crosses and dots. It is drawn through the static-art cache (`op1_screen_draw_cached`, the whole
SVG is still). `juni.c` draws the moving parts from the same trace (`juni_geom.h`):

- blue, TONE: the sun (fitted disc, nine rays, the two broken halo arcs) sits where the mockup has it at the
  default TONE. At 0 it has sunk wholly into the fjord (16.7 px down) and is drawn dim; at the top it stands 8.2 px
  higher, as high as the halo allows under the top edge, and a third of the way to white. The halo grows from 0.75 to
  1.04 of the mockup's size over the knob and the rays grow a little.
- green, SHAPE: the three cliffs' ridge lines carry the DCO's waveform. Each ridge point is pushed out along its
  normal by the live wave (saw, pulse with the PWM, the sub an octave down), 0 to 5.9 px, a saw cycle every 12.8 px,
  faded out over 8.5 px at the ridge ends, so the outline keeps the mockup's shape and the waveform shows as its
  teeth: ramps with a step for saw + sub, a sawtooth for saw, crenellations that move with the PWM for the pulse
  shapes. The teeth breathe 0.8 to 1.2 of their depth with the PWM LFO.
- white, SWEEP: the bonfire (white tongues, red heart) is the mockup's size at the default SWEEP, 0.55 of it at 0 and
  1.3 at the top, and flares up to 18 % more with the voices' envelope. It flickers and sways as one flame, the
  sparks rise and start again, faster while notes sound.
- red, CHORUS: each traced reflection dash slides (up to 8 px with chorus I or II, 2 px of fast shimmer for I+II) and
  stretches (up to 45 %), rows in opposite phase, at the chorus LFO's rate; the voices' envelope adds up to 6 px at
  1.1 Hz, so the water moves whenever notes sound, chorus or not. Chorus off draws it darker.
- Page 2 (2026-10-28, after tester feedback that page 2 changed nothing): RESONANCE widens the halo's stroke up to
  1.6 times, whitens it up to 45 % and grows it 6 %; above three quarters it rings (the radius wobbles), the filter
  near self-oscillation. HPF thins the green waterlines to 0.55 of their width and dims them: the bottom loses its
  weight. The waterlines are drawn live for this (three short lines). PWM RATE is the rate of the screen's PWM LFO,
  the same law as the audio (0.9 to 7 Hz): the teeth's pulse width and breathing follow it.

Host check of every knob (OP1-Emulator `run/juni-fill-2026-10-28/sweep.py`, a held note, frame 40, 2x render):
pixels that differ between 0 and 99 are TONE 4977, SHAPE 1910, SWEEP 3926, CHORUS 5915, RESONANCE 4507, HPF 981,
PWM RATE 603 (was 0 for the three page-2 knobs). Live lines a frame 353 (357 before the fill), 21 % longer in total.

Preview: `juni_preview.png` (`harness/render.py juni`).

## FM-106 voicing (2026-11-15, branch `juni-106`)

Cost on bcore (`cost_check.py`, packets per voice call; old -> new): default 14,311 -> 14,200, all min 11,026 ->
10,996, all max 14,739 -> 15,377 (+4.3 %). plugin.json "cost" voice 13,166 -> 13,742 (`plugin_cost.py`), slot
39.68 % of the 40 % gate. The C ladder alone cost about 9k packets a call on the Blackfin; the kernel brings it to
about 3k.

Host A/B (OP1-Emulator `run/juni-106-2026-11-15/`: `harness/ab.c` renders old and new JUNI in R246 units with a T2
envelope modelled from R246's rate tables; `harness/ref.c` is a host build of FM-106's own voice code). Before the
change, against FM-106: an open saw's spectral centroid 1,397 Hz in JUNI against 2,971 Hz in FM-106 (JUNI stopped at
8.4 kHz); FM-106's chorus is stereo, side 2 dB under mid, wet louder than dry; at the resonance top FM-106 sings 8
dB over the dry note, JUNI fell 8 dB under it. FM-106's VCA law table is nearly linear (half input gives 0.51), so
it brings nothing on top of T2 and was not taken; its envelope is the voice CPU's and T2 owns JUNI's, so it was not
taken either. After the change the open saw's centroid is 2,318 Hz (chorus II 2,730 Hz).

Every preset loads with the same knob words; what changed (loudness before matching, centroid of the first 1.5 s):
pads brighter and wetter (juni pad, glass, dream +0.4 to +1 LU), poly brass 483 -> 653 Hz, sub bass and deep bass
+2 to +3 LU with more bite, pluck keys and stab brighter (stab +2.4 LU), ensemble's I+II faster (9.75 Hz), reso
sweep rings harder but stays short of self-oscillation (+1.7 LU), organ's I+II vibrato shallower and 1.8 LU quieter,
big lead much more open (994 -> 1,418 Hz, +2.7 LU).

## Measured (2026-10-27)

Instruction packets per 6-voice block on bcore: JUNI 53.4k dry and 71.9k with the chorus, against Oxbow's 67.7k
in the same fixture. Oxbow reads 47 % AUDIO on the owner's unit, with red peaks. Packets don't count multi-cycle
32-bit multiplies, and JUNI uses fewer of them than Oxbow, so the real gap is probably smaller. Evidence:
OP1-Emulator `run/juni-load-2026-10-27/` (profile.py, profile.json).

Host checks (`juni_test.c`, sanitizers on): no clipped samples with six voices at all-max or all-zero; noise floor
between harmonics -132 dB dry; the four chorus modes measure as distinct (wobble depth 0 / 0.36 / 0.41 / 0.07 at
3.4 / 5.0 / 16 Hz). Renders go to OP1-Emulator `run/juni-host/`. These are source-only renders, without the stock
voice allocator, decimator or FX.

Release words (2026-11-15): R246 reads the T2 release word inverted (rate table index 0x7F - (v >> 7)), so a high word is a short release (stock basses 14000..16320, stock pads 3600..6700). The presets used it the other way round; now pads 4800..6000 (2..3 s to -60 dB), organ and stab 15400 (0.14 s), basses 14800..15000, pluck 14000, brass 13500, leads 10400..12800. Attack and decay words are not inverted.

Not done yet: an emulator boot and listen, the CPU reading on the unit, OLED fit, and presets.
