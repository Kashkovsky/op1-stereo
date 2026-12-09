# Oxbow

## Rate (2026-11-03, branch `rate-oxbow`)

R246's voice call is 128 samples at 88.2 kHz (689 calls/s); Oxbow renders 64 internal samples at 44.1 kHz and
interpolates. The tables were made for 22.05 kHz until now, so on the unit the filter sat an octave high, the filter
envelope, cutoff glide and drift ran twice as fast and the PWM LFO ran at 1.7 Hz; key tracking read the note an
octave low. `gen_tables.py` now uses FS = 44100 (SVF_G in Q13), INC_C9 is in 88.2 kHz steps, the slew and drift keep
their design times (23 ms, one drift step per 0.36 ms), the PWM LFO is 0.84 Hz. Pitch was right. Check:
`harness/rate_oxbow_test.c`.

## Macro controls (2026-10-28, branch `oxbow-macro`, awaiting the owner's ear)

The four knobs are macros in the JUNI / MONOLIT manner: each moves several OberVave settings along curves chosen so
that every position from 0 to 99 is a usable OB sound. The DSP (`obv_dsp.h` oscillators, the SVF, the filter envelope,
the drift) is unchanged; `macros()` in `oxbow.c` only sets its inputs once per block. `-DOXBOW_LEGACY_MAP` builds the
old raw controls and is bit-exact with the pre-macro code (exact_check, 54 regimes).

| Knob | Moves | Curve |
|---|---|---|
| blue TONE (horns) | cutoff, key tracking | cutoff 48 -> 118 semitones over MIDI 8 at C4, linear in semitones; tracking 75 % -> 50 % |
| green SHAPE (bell) | oscillator waves, OSC 2 interval / level, sync, X-MOD, pulse width, PWM, levels | six zones of 1/6, each level-matched (within 2.4 dB on a chord): PULSE (width 50 -> 30 %, 0.8 Hz PWM +-7 %, each voice card an eighth of a turn apart), SAW+PULSE (OSC 1 saw, OSC 2 pulse, the same width law), SAW+SAW (OSC 2 level 56 -> 100 %), FIFTH (OSC 2 +7, level 56 -> 100 %), SYNC (OSC 2 synced, +7 -> +19 semitones, the filter envelope sweeps it 4 -> 12 semitones), X-MOD (OSC 2 into OSC 1 at +12, depth 24 -> 96) |
| white CONTOUR (breath) | filter envelope amount, attack, decay, release, sustain, velocity to cutoff, resonance | amount 0 -> 56 (squared: fine control near 0; 85 semitones at the top); attack 54 ms -> 0.6 ms, decay 1.2 s -> 190 ms, release a little shorter than decay (log-time indices 60 -> 2, 100 -> 76); sustain 55 % -> 4 %; velocity to cutoff 20 -> 60; resonance +0 -> +12 |
| orange WARMTH (birds) | OSC 2 detune, the vintage drift, the voice cards' tune / cutoff / envelope spread | detune 1.2 -> 15.6 cents (squared); vintage 10 -> 80 |

Page 2 (press; 0 is the macros' own voicing): blue RESONANCE (word 5: +0 -> +92 on a base of 16, CONTOUR's share on top,
capped at 120 of 127, short of self-oscillation), green FILTER (word 6, unchanged: LP 12, HP 12, BP 12, notch, LP 24,
SEM in 512-unit bands), white DRIVE (word 7, unchanged).

Defaults (plugin.json): TONE 52, SHAPE 42 (SAW+SAW), CONTOUR 58, WARMTH 37, page 2 at 0 (LP 12, resonance 16, no
drive): two slightly detuned saws through the 12 dB filter with a 4 ms / 400 ms brass-like filter contour.

OB character: two detuned saws through the multimode 12 dB SVF stay the middle of SHAPE and the default; sync and X-MOD
are SHAPE's top zones with their classic moves (the sync interval and the envelope sweep, the X-MOD depth); the RC
filter envelope keeps its curves; the voice-card offsets and drift stay, now on WARMTH.

Saved sounds made with the raw controls play differently: words 0..3 change meaning (CUTOFF/RES/ENV/DETUNE ->
TONE/SHAPE/CONTOUR/WARMTH) and word 5 (WAVE) is now RESONANCE, so an old X-MOD or FIFTH wave reads as high resonance.
Words 6 (FILTER) and 7 (DRIVE) keep their meaning. The 16 presets are re-authored (`presets.py`).

The screen: the horns follow TONE, the bell swings wider towards the hard shapes and with page-2 RESONANCE, the breath
grows with CONTOUR (and puffs with the filter envelope), the birds walk out with WARMTH. Four corner arc gauges name
every knob and show its value (direction H, below).

Steadiness: the per-voice cache (`vblk_t`) lives in `voice_t` (one contiguous record per voice), rebuilt only when a
cache input moves (`prog_gen`); TANH_Q15 is gone (one soft-clip table, the same values); the saw+pulse-in-one-oscillator
and silent-oscillator loop variants are left out of the macro build. Measurements: ARCHITECTURE.md "Oxbow macros".

Design of 2026-10-18 (its controls are superseded by the macros above): no internal program bank. T2 is the only amplitude
envelope; the former hidden program amp envelope could end before T2 Sustain or
Release and mask those controls. The neutral two-oscillator voice retains its
filter envelope and vintage drift. Page-2 blue selects Wave (saw, pulse, both,
sync, cross-mod, fifth), green Filter, white Drive. Normal OP-1 patch files store
these controls; 16 bundled presets have explicit T2 envelopes and oscillator/filter
choices. Their FX/LFO additions remain in the parent workshop generator.

`obv_params.h` contains parameter definitions/defaults, with no program lists.
`presets.py` emits explicit metadata instead of parsing a bank. The source header
and historical performance notes below describe the earlier voice implementation;
they are not measurements of this revision. No tests/audio renders were run for
this change. Hardware envelope, sound variation and six-voice/FX load remain open.

### CPU: L1 lease and asm passes (2026-10-30, branch `opt-oxbow`)

Same samples as before (exact_check with the pool off, on, poisoned and evicted; `kern_check.py`).
- The voices and the instrument state live in the L1 synth partition when the core gives it
  (`op1_l1_claim_state`, home `obv_home`); render and note_on claim first. The tables and the per-call
  scratch follow the state. The key gate is its own array (`obv_gate`), so note_off never writes the voices.
- `obv_dsp.S` holds the sample passes in Blackfin asm: both oscillators (saw, pulse), the drive, the LP / BP
  filter and LP 24's second stage, and the output stage. The C passes stay for host builds,
  `-DOXBOW_LEGACY_MAP`, HP and notch, and as the reference (`-DOXBOW_C_LOOP`).
- The control code exists once (out of line, -Os), and the macros run only when a knob word moves.
- `python3 synth_sdk/plugins/oxbow/kern_check.py` runs each asm pass against its C pass on random inputs,
  then the whole engine against the C build, on bcore.

### Oxbow OLED fit and repeated-chord work (2026-10-17)

The owner reported lower-screen clipping and crackles during fast successive triads.
The owner rejected the uniform 80% fit as too small. Oxbow now restores its
broad horizontal composition with SX=160/852 (about288px of reference width),
while SY=132/852 maps reference y89..941 to y6..138 for the earlier FX's lower
clearance. Circles and star rays retain equal-axis proportions about their new
centres. Static art, horns/birds, bell/breath pivots and bird travel paths all
regenerate with these axis maps. Preserve readable strokes and compact SVG
serialization. Do not restore S=128/852 or add the FX's12px translation.

The engine reuses program-only derived values until PROGRAM changes, including its
LFO fade division. Per-card envelope coefficients and other fixed voice values cache
by exact program, DETUNE, note and velocity; changing any key rebuilds them. Fresh
attacks use a binary search over the same monotone note thresholds, at most seven
probes rather than a descending scan from MIDI127. Envelope, filter, oscillator,
random sequence and control rates retain their formulas. Cache storage costs 456
bytes of BSS plus a one-byte program-dirty flag. This removes work but has no measured hardware speed-up
or crackle-resolution claim. Fast triads can overlap release tails and use all six
voices; effect choice and the actual overload/discontinuity cause remain unknown.

The earlier uniform fit was installed as `a8a235320ffe50ae` and is superseded
by the wider layout above. Other plugins and core overlays are preserved. No tests, audio comparison or emulator runs. Physical fit,
sound and CPU benefit need the owner's confirmation.

### Faster selectors (2026-10-17)

Press-blue PROGRAM now repeats the 32 programs in 512-unit bands (twice the former speed); press-green FILTER repeats its seven choices in the same band width (about nine times faster). Main-page controls are unchanged. The bundled 32 program presets use the new encoding; no saved-patch migration is required.

### Width follow-up (2026-10-17)

The full reference span is now25% wider than the rejected fit, with a slightly
taller132px vertical composition and the essential bottom held near y138.
The same generator writes SVG coordinates and Q10 animation geometry. Horn
roots, bell/breath pivots and both components of the bird travel paths use
the new axes. Stars and circles retain their shape; mapped strokes use the
shared native-safe join helper after rounding. This avoids sharp joins that
R246 can turn into spikes. No new art layer or extra SVG complexity is added.

The preview is regenerated from the SVG. Repacked and updated only Oxbow in
the local webapp, without tests or emulator runs. The DSP, fast selectors,
setup caching and preset pack stay unchanged. Physical OLED fit and maximum
animation travel remain for owner acceptance.

### Curated preset bundle (2026-10-17)

`presets.py` now emits16 factory files selected for contrasting bass, lead, keys, brass, pad, pluck and X-MOD roles. It preserves original program IDs and all32 selectable engine programs, and removes only known omitted factory filenames. The parent workshop adds selected missing FX/LFO in its current kennel bundle. Selection/rationale and dry source/mono-FX evidence: parent `docs/archive/preset-review-2026-10-17.md`. No conclusion about the reported hardware crackle follows from this review.

### Screen direction H: geometric head, corner arcs (2026-11-15)

The owner picked direction H (OP1-Emulator `docs/design/oxbow-v2/spec.md`, concept `concepts/H-arcs-geo.png`): G's
corner arc gauges with B's geometric front head. `gen_svg.py` no longer traces `oxbow-reference.png`; it places every
stroke by hand (the concept's pixels, left half mirrored) on the 376 x 188 panels' pixel grid: 35 head strokes (head,
muzzle, horns), 79 SVG elements in all (the traced screen had 531). Moving parts as before, except the breath: two round
many-lobed puffs (`breathl`, `breathr`, about 30 units wide), each scaled from its muzzle corner. Nostrils are two small
upright ovals low in the muzzle; the head sits 6 px below the arcs' frame (bell bottom y 136.9; owner fixes 2026-11-15). The arcs: one grey track each (static),
the fill drawn by `ox_corners` from the arc's outer end towards the middle, the value 0..99 (SHAPE continuous; six
notches at its zone centres). Page 2 active: that knob's page-2 line in its colour, page 1 dim, and the arc shows RES /
DRIVE 0..99 or FILTER filled to its type's notch. Text: name, value, page-2 line in each corner (rows and sizes in
`docs/screen-art.md`'s Oxbow row). `oxbow_check.py` holds all ink in x 2..318, y 3..138. Native and OLED acceptance
open. `oxbow-reference.png` is no longer read by the generator (kept for provenance).

### Oxbow v2 screen: raised ox, readout strip (2026-11-01, superseded by direction H)

The owner wanted the knobs readable again, the double-function ones above all, and kept the ox (design: OP1-Emulator
`docs/design/oxbow-v2/`, direction A). `gen_svg.py` is back at the 3.0.3 raised fit: SX=160/852 (the whole-scene
width), reference y89..941 to y2..114 (SY=112/852); oxbow.svg and oxbow_geom.h are the same as at kennel b65af68.
Static ink ends at y112.3 (the grass); `oxbow_check.py` holds every moving part within y 2..112 at every knob extreme.
Below it, `ox_controls` draws four 80 px columns (x = 8 + 80 i) in the stroke font (`seq_text.h`): page 1's name at y113
(1.15 px per grid unit, 0.95 px lines) and value at y122 (1.45, 1.15), page 2's "NAME VALUE" line at y136 (1.0, 0.9;
ink to about y142.5). The page the knob is on (`op1_eng_page`) is in its encoder colour, the other dim grey (120, 120,
128); WARMTH has no page 2. Values: 0..99; SHAPE its zone (PULSE, SAW+PULSE, SAW+SAW, FIFTH, SYNC, X-MOD); RES and
DRIVE 0..99 of words 5 and 7; FILTER LP12 / HP12 / BP12 / NOTCH / LP24 / SEM. The page-2 line reaches below the y138
that other screens keep to; the approved mockup puts it there and OLED acceptance is open. Golden and preview regenerated.

### Hardware readout size (2026-10-19, superseded)

Current layout supersedes the earlier y6..138 composition: horizontal scale stays160/852, vertical scale is112/852 and top is y2 (art bottom114). Active control names and values use separate rows at y118/y130, with1.25/1.5px per stroke-font grid unit, and thicker1/1.125px lines. The generator regenerates static geometry and animation pivots/travel together. This keeps the width and reserves space for legible control text. DSP and controls are unchanged; primary/secondary host previews were inspected and a standalone plugin built. Native/OLED acceptance and local webapp activation are not claimed.
