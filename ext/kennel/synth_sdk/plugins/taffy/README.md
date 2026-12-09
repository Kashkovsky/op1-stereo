# TAFFY

### Screen: bubblegum (2026-10-28)

Drawn after the owner's chosen mockup A (OP1-Emulator `run/screen-mockups-2026-10-28/tf_A_bubblegum.png`, a 1536 x
1024 image-generator mockup; no vector exists), traced and measured as `docs/screen-art.md` says. One uniform fit,
chosen once, around the mockup's ink (x 48..1517, y 163..834) rather than its 3:2 canvas: screen = (mockup -
(-19.17, 143.58)) x 0.19946. The ink is as tall as the screen allows: y 4.0..137.9 with the strokes (the OLED's lower
target y <= 138), the width centred. The trace (`taffy_art.json`) and the measurements in `gen_svg.py` stay in the
first fit's frame, (mockup x + 106, mockup y - 77) x 20/111, which fitted the whole canvas and left the art in x
27.7..292.4, y 15.5..136.4 (empty bands); `gen_svg.py` scales that frame by 1.107 once. The one sideways move: the
outer stars, clouds and dots (left of the girl's face, right of the bubble) move out 11.5 px a side, so the ink spans
x 2..318 as the mockup's art spans its canvas; the girl, lips, strands, bubble and inner star and dots keep the
uniform placement. Every live size scales with the fit (`taffy_geom.h` TF_RSIL .. TF_RIPPLE). `gen_svg.py` writes
`taffy.svg` and `taffy_geom.h` together from `taffy_art.json` (the cleaned trace; `gen_svg.py --trace PNG` makes it
again) and the measurements in its header.

A girl in profile (lavender line art: hair, closed eye with lashes, ear, profile, white lips) blows a bubblegum
bubble; stars, curled clouds and white dots around. All of that is the SVG, drawn through the static-prefix cache
(`taffy_plugin.c`: no iter bars any more, so no iter on_load / draw; the whole SVG is static, `first_live` NULL).
`screen.c` draws the rest live:
Each knob owns the part drawn in its colour, with a clear change from 0 to 99 (branch `taffy-motion`, 2026-10-28;
before it the four CZ shapes drew within 1 px of each other at the default distortion, so WAVE barely showed):
- **Bubble outline (blue, WAVE):** each CZ shape wraps around the bubble its own number of times: saw 3 leaning
  lobes, square the mockup's 6 with flat shoulders, pulse 12 narrow notches, saw-pulse 6 (half of each held).
  `taffy_wave_cycle` computes the two neighbouring shapes alone (32 points each, mean removed, peak to peak 2) and
  the 132-point outline mixes them as the voices do; the counts are harmonics (3/6, 6/12), so the morph stays
  symmetric instead of beating. They are drawn at the voices' distortion mapped onto 60 .. 80 % of the CZ bend, so
  each shape's character reads from DISTORTION 0 (80 % keeps the pulse's notch 2.5 outline points wide). WAVE and
  the distortion are shown eased, a quarter of the way a frame, so a turn morphs.
- **Lobe depth and strands (green, DISTORTION):** the lobes' depth runs from 4 % of the radius at 0 to 17 % at
  full, following the voices' distortion (the knob plus the ENVELOPE knob's share of the bend envelope); near
  62 px the depth scales down rather than the outline flattening. The gum strands (quadratic curves from the lips
  to the live outline, two branches) are slack and sag at 0 (by up to 0.4 of their width), keep the mockup's bows
  at the default 25 % and pull straight toward full.
- **Size (the level):** the loudest sounding voice's stock ADSR level x velocity (`OP1_VOICE_ENV` at the block's
  end, written per voice by `taffy.c`), in octaves (0 at -36 dB, 1 at full scale), followed fast up (half a frame)
  and slowly down (~0.5 s): 33.2 px silent, the mockup's 50.7 at a held note of velocity 100. The bubble moves right
  as it grows (1.25 px per px), so the strands stretch. While notes sound the lobes turn slowly (up to ~30 degrees
  a second).
- **Sparkles (white, ENVELOPE):** at 0 the mockup's four around the bubble and four by the lips; turning the knob
  lengthens them (to twice at full, the lip ones by 0.4; each stops at rows 4.5 / 136 instead of
  being cut by the clip) and brings out four more (to 80 % of their reach), also in
  silence. Each note's bend envelope (~0.19 s, as the voices hear it) swells the bubble by up to 4.4 px, deepens
  the lobes, and shoots the sparkles out (up to 3.3 px further, 75 % longer, the four extra at full reach). A small
  kick on every note, most of it with the knob.
- **Highlights (red, RESONANCE):** red glossy arcs and two white glints on a round path inside the outline (0.8 of
  the radius, kept 4 px plus the ripple inside the deepest notch, so they don't take the outline's shape); none at 0, the mockup's
  set at the default 25 %, longer and two more toward 100 %; above 25 % they ripple (to 3.6 px) at a frequency
  that follows the CZ resonance's ratio (it rises with the distortion), moving gently while notes sound.

Per-knob host sweep (OP1-Emulator `run/taffy-motion-2026-10-28/`, `sweep.py`: 0 vs 99 with the others at the
defaults, pixels differing in a 2x render, held note / silent): WAVE 5706 / 3197 -> 5388 / 3685 (the old count was
mostly the saw-pulse's DC moving the whole outline out, so the shapes below are the measure); DISTORTION 6208 / 3741 -> 7658 / 4999;
ENVELOPE 2019 / 0 -> 2488 / 689 (on a kick 8450 -> 8832); RESONANCE 986 / 751 -> 1550 / 1275. The four shapes at
the default distortion, outline distance RMS (mean removed): 0.36..2.65 px (saw/square/pulse within 1 px) ->
2.9..4.0 px. Host draw cost at the defaults with a held note: 193 -> 229 lines, 599 -> 620 px total length; every
knob at 99 on a kick 235 -> 300 lines, 916 -> 1158 px. Lines cut by the clip: none in any state (before: two
sparkles on an ENVELOPE 99 kick). Not measured natively yet.

Differs from the mockup: the bubble's lobes are the live wave's, not the drawn ones (at the defaults six lobes with
the pulse's notches mixed in, 7.3 % lobe depth against the mockup's 6.7 %); the four knob-driven parts use the encoder colours (#698EFF,
#00ED95, white, #FF3A5D; the mockup's blue is #3287F8); lavender lines are drawn 1.3 px (measured 1.05, too thin to show
evenly on the OLED); trace specks under 2.2 px are dropped; the lips (a 3 px pucker) and dots are primitives. The lips are all white (owner, 2026-10-28): the traced pucker line
inside them is drawn white and the lavender profile stops 1.4 px before them and resumes after. At
full DISTORTION with a kick the outline reaches 62 px (its lobes scale down there; y 7.7..133.2 with the stroke); at
that extreme its right edge (x <= 286) can reach the right-hand clouds' inner ends (x 281). Every live line is
clipped to rows 3.7..137 (ink y >= 3.05); the sparkles stop growing at rows 4.5 and 136, so none is cut. The
screen counts notes as sounding while `taffy_blocks` advances, so knobs turned in silence show at once.
Measured (art_compare, the girl x 20..142 against the trace of the mockup, lavender): placement median 0.10 px, 95 %
within 0.26 px, 99.1 % within 1 px (in the trace frame; at the screen fit 1.107 times that).

Native at the screen fit (op1emu, OP1-Emulator `run/taffy-fill-2026-10-28/`, kennel main 7f02bc2 -> taffy-fill, the
same fixture): ink in every capture (silent, held, chord, kicks, each knob's ends, every knob at maximum with a
kick) spans x 2.4..317.6, y 4.0..137.6, before x 28.0..292.8, y 15.2..136.8. The bubble's outline reached y
16.8..124.0 in the captures (before 27.2..124.0), the sparkles 11.2..133.6; nothing is drawn below row 137. Cost in
packets per screen update, before -> after: steady silent 1.24M -> 1.30M, a held note 1.40M -> 1.47M (median; max
1.53M -> 1.62M); entering the screen 4.89M -> 5.06M on the first visit, 1.74..1.79M -> 1.79..1.84M later (longer
lines, 343 SVG points instead of 330, 11.8 KB). Audio bit-identical (`exact_check.py`, 45 regimes).

Native at the first fit (op1emu, OP1-Emulator `run/taffy-art-2026-10-28/`): a held C4 at the defaults differs from the silent frame
in ~1860 pixels (by more than 30 of 255), a C-E-G chord in ~2340; held frames 3 apart differ in 700..860 pixels;
two silent frames are identical; turning RESONANCE to 0 in silence after playing removes the red arcs at once. All
drawn ink stays in rows 15..136 (kick and all-max frames). The core's cache serves the static art: over the last
200 profiled frames the stock base draw never ran (200 cached calls). Cost in packets per screen update (stock
update entry to end), old -> new: steady silent 1.88M -> 1.24M, a held note 3.34M -> 1.40M (median; max 3.42M ->
1.55M), both at the default knobs (full RESONANCE's ripple adds about 100 short lines). Entering the screen (the
first frame after tape -> synth): 5.52M -> 4.89M on the first visit (SVG parse and cache capture), 5.53..5.57M ->
1.73M on every later visit (the old screen re-drew its SVG uncached; the new one replays the cached pixels). The
traced lines are thinned within 0.25 px (11.7 KB SVG, the old one 10.6 KB). The audio is bit-identical
(`exact_check.py`, 45 regimes): `taffy.c` only gained the per-voice screen values (`taffy_vblk`, `taffy_venv`,
`taffy_vlev`) and `taffy_wave_cycle` for the screen.

The screen, `taffy.c` and the SVG are no longer the OP1-Emulator 2.x copies: kennel's are their source
(`tools/kennel/import_hk_engines.py` would overwrite them, as it would `taffy_dsp.S`; don't run it for taffy).

### Rate (2026-11-03)

A voice call is 128 samples at 88.2 kHz, 689 calls a second. The note-start bend envelope (one step of `env >> 6` a call)
fell with a 0.093 s time constant instead of the designed 0.19 s, and the per-voice DC rejection (a 1024-sample pole)
had its corner at 13.7 Hz instead of 6.86 Hz. The envelope now steps every other call (same steps, same Q15 resolution)
and the DC pole is 2048 samples with one more fractional bit (`dc_q11`, in `taffy.c` and `taffy_dsp.S`'s `tf_out` /
`tf_out_fade`). Pitch, the bend maths and the crossfade were right. Check: `harness/rate_taffy_test.c`;
`exact_check.py taffy`: the kernels equal the C output stage run on the Blackfin.

### Output polish (2026-10-17)

Per-voice mean removal (~6.86Hz) precedes gain and native voice mixing; native bus high-pass is unchanged. Current kennel only; historical2.x engine sources and preset controls remain unchanged. Method, calibration and native emulator evidence: parent `docs/archive/engine-level-polish-2026-10-17.md`. Physical CPU/listening acceptance remains separate.

### Blackfin kernels (2026-10-28)

On the Blackfin the block runs in `taffy_dsp.S`, bit for bit the same as `taffy.c`'s C loop (which the host builds
still use; the file assembles empty there). `tf_eval_*` renders sample() for one setup, one loop per shape pair
(43 packets per sample for square / pulse with resonance); `tf_out` and `tf_out_fade` do the knob crossfade, DC
rejection and gain. The cosine reads use `taffy_pairs.h` (each point with the step to the next in one word, written by
`gen_tables.py`); the header of `taffy_dsp.S` shows why each step is exact. Each voice keeps its last setup, so held
controls skip setup()'s divisions and a change computes only the new one. Checked with `harness/exact_check.py`
(45 regimes, bit-exact). Per voice call 15.2k -> 6.7k packets held, about 29k -> 13k with the knobs or the envelope
knob's decay moving.
