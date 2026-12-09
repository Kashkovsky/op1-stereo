# juni chorus (FX)

A stereo ensemble chorus in the voicing of FM-106's chorus (the 106's BBD ensemble), with its three modes I, II and
I+II. It pairs with the JUNI engine, which only has a mono chorus per voice. Put this one at the master
position for the real stereo version. It also runs at the synth and drum positions (mono).

## Knobs

| knob | name | what it does |
|---|---|---|
| blue | MODE | I (slow, about 0-28 %), II (a little faster, 41-59 %), I+II (fast and shallow, 72-100 %). Between the bands the rate, depth and shape glide linearly (12 % wide ramps), so turning it never clicks. |
| green | DEPTH | Size of the delay sweep, 20 % to 100 % of the mode's range. It never goes fully static. At full depth in I the delay sweeps 1.66 to 5.35 ms, in II 1.79 to 5.19 ms. |
| white | TONE | The corner of the wet path's last pole, from 17.5 kHz (left, FM-106's line driver) down to 1.3 kHz (right), as an old, tired BBD. |
| red | MIX | The dry falls from 1 to 0.647 as the wet rises from 0 to 0.943: at 100 % FM-106's dry : wet of 0.863 : 1.257 (the wet louder than the dry). 0 is the dry signal bit for bit. |

Defaults (unchanged): MODE I (14 %), DEPTH 85 %, TONE 18 %, MIX 40 %. MIX moves the dry as well as the wet now, and its top
is a much wetter sound than the old 0.7 on top of a whole dry: the same position is wetter than before (at 40 %: dry
0.86, wet 0.38; the old one had dry 1, wet 0.28). Saved settings keep their knob words and meanings.

## FM-106 voicing (2026-11-15, branch juni-106)

The chorus is FM-106's (PatttF/fm-106 48ca1b6, `firmware/src/fm106_chorus.h`, itself adapted from Ultramaster KR-106 by
Karl LaRocca, bc15cae), imported with the authors' permission (PROVENANCE.md), in fixed point. Matches the JUNI engine's own
chorus (`plugins/juni/juni_106.h`).

- Stereo: two delays in opposite phase (L centre + lfo, R centre - lfo) in I and II; into I+II the right side's sign
  glides to the left's (FM-106 runs its fast mode with both taps together). One triangle LFO, each side reads its own
  input (mono positions: the left side alone, one tap and the dry, bit for bit the stereo left side).
- Centre 3.5 ms (154 samples). I 0.514 Hz +-81 samples, II 0.863 Hz +-75, I+II 9.75 Hz +-9 with the triangle rounded
  towards a sine (1.5 x - 0.5 x^3) as the mode goes to I+II. LFO increments are FM-106's (50098, 84114, 950112 at 44.1 kHz).
- 4-point Hermite reads (the old linear ones are gone). A 2nd-order Butterworth at 9.66 kHz (FM-106's g, a1, a2) in
  front of the delay line and another after it, both in TPT form in quarter scale (sample >> 2) so no state leaves 16
  bits; the last wet pole is TONE's. No wet high-pass and no cubic saturation any more: the full band goes through
  the delay as on FM-106 (the 143 Hz comb notch of a 3.5 ms delay, which the 250 Hz high-pass was added against on
  2026-10-27, is back; it is the 106's sound and the dry is the louder of the two only up to MIX 77 %).
- Output: FM-106's rational soft limiter (linear to 24576, then 24576 + 7424 e / (7424 + e)) as a 257-entry table.
  MIX 0 skips it, so the dry stays bit for bit.
- Rates (R246 units): the plugin is called with 64 samples at 44.1 kHz and every constant is at that rate.
  `harness/rate_juni_chorus_test.c` checks I 0.514 Hz, I+II 9.75 Hz and the centre delay.
- Cost (bcore, `plugin_cost.py`): stereo call 10,922 -> 22,978 packets, select block 11,490 -> 23,319; mono about 6.0k -> 12.6k
  (`cost_check.py --bursts`). That is 10.98 % of the audio block in the slot gate's packet model against the owner's FX budget of 12 %,
  so there is almost no room left. Where it went: two Butterworth biquads and a Hermite read per sample and side.
- Not changed: knob layout, config IDs and defaults, the screen (only its full-sweep constant: 20,480 -> 20,736 Q8 samples, the
  new I sweep).
- Host A/B renders (old against new, JUNI phrases with its chorus off, matched to -20 LUFS): OP1-Emulator
  `run/juni-106-2026-11-15/demos-chorus/index.html`. Host only, not the OP-1; not a listen on the unit.

## Design (before 2026-11-15: superseded above where they differ)

- One modulated delay per side, one triangle LFO, the two sides 180 degrees apart:
  - master (stereo): `L = dry + delay(L, centre + lfo)`, `R = dry + delay(R, centre - lfo)`.
  - synth/drum (mono): `dry + delay(x, centre + lfo)`: one tap and the dry, the stereo left side alone, as the
    original's mono output used one chorus side. Until 2026-10-28 the mono path summed both opposite taps; their
    pitch movements cancel (for a sine the sum is the centre tap times cos(w x sweep): level, no pitch), which left a
    faint comb sweep and, in I+II, almost nothing.
- Rate note (2026-11-03): R246 calls an FX with 64 samples at 44.1 kHz; the chorus was written for 22.05 kHz, so before
  that the LFOs ran at twice their rates and the delays at half. Every constant is at 44.1 kHz now. The read pass runs
  before the write pass, so the 256-sample rings hold the longest delay (235 plus two Hermite neighbours).
- Not included: a hiss knob (there are only four knobs, the hiss would be inaudible at honest levels), BBD clock
  aliasing and companding.
- Integers only, Q15. 16 x 16 products use one Blackfin fractional multiply (`fmul`, with a host fallback). Each
  block of 64 samples runs in small passes (LFO, read, write with the first filter, the second filter and TONE, mix and
  limit). No division, no 64-bit math, no libc in the audio path. The state is two 256-sample rings and a few words per
  position (about 1.1 KB in `.bss`, three positions); the scratch buffer is not used. `init` clears it. After a block
  with a zero last input, filter states of a few LSB are set to zero (rounded integer poles otherwise sit in a limit cycle).

## Depth (host measure, 2026-10-28; of the old voicing, not re-run)

`./a.out measure [dir]` (see Checks) runs steady sources through the plugin's C and follows each partial
with a 45 ms sliding DFT. The figures below are of the pre-FM-106 voicing (the table's rows are the old defaults and
MIX values) and are kept for the method; the measure itself still runs.

| | wet vibrato | moving energy | level wobble |
|---|---|---|---|
| old default (II, DEPTH 73, MIX 64), mono, two taps | AM only (taps cancel) | -17.2 / -15.4 dB | 0.41 / 0.92 dB |
| old default, stereo (each side) | 7.6 c | -13.0 / -11.4 dB | 1.56 / 1.68 dB |
| 2026-10-28 default (I, DEPTH 85, MIX 75), mono = stereo side | 5.4 c | -11.3 / -9.8 dB | 1.88 / 2.07 dB |

## Screen

After the owner's mockup C, "swaying birches" (`juni_chorus-art.png`, a 1536 x 1024 image-generator PNG picked
2026-10-28; no vector exists). Five birches stand at the water line in front of a blue moon with a dashed halo,
between green cliffs and navy ranges, with red reflections on the water.

- The fit: one uniform scale, `x = 40 + art_x * 5/32`, `y = art_y * 5/32 - 4`. The art's height fills the screen, its
  3:2 width lands at x 40..280; the 4-row lift keeps the lowest reflection dash (art y 890) inside the OLED's lower
  target (y 135.1 with the stroke; it would reach 139.6 unlifted). The art's labels are blanked; the screen's are
  native text in the corners as on the other FX screens: `mode` (blue) with the mode (`1`, `2`, `1+2`; the font's
  capitals are icons, so not `I` / `II`) top left, `depth` (green) top right, `tone` (white) bottom left, `mix` (red)
  with its bar bottom right.
- `gen_svg.py` writes `juni_chorus.svg` (the static part: ranges, cliffs, horizon, clouds, stars, the marks under the
  feet; drawn through the static-prefix cache, the whole SVG static) and `juni_chorus_geom.h` (the moon, the trees,
  the reflections). Its header lists how each part comes from the PNG and every forced change.
- Movement (`juni_chorus_screen.c`, which only reads what `juni_chorus.c` writes after each block: the LFO phase and
  increment, the ramped sweep, the input peak):
  - **Sway**: every tree point moves sideways by its tree's lean x (height above the foot / tree height)^2; the foot
    stays put, leaves ride their branches. The lean is a sine of the plugin's LFO phase (the audio uses a triangle;
    the sine of the same phase reads as wind, the triangle as a metronome). Trees 1, 3, 5 and 2, 4 are 180 degrees
    apart, like the two chorus taps, with a small extra spread (14 degrees per tree) so they don't move as one.
    The lean reaches 8 px at the full sweep (DEPTH 99 in I or II), 1.6 px at DEPTH 0 (the plugin's 20 % floor), and
    a quarter in I+II (its shallow sweep), times MIX (full from MIX 50 %).
  - **Rate**: the shown sway runs at half the chorus LFO in every mode, so the trees move calmer than the sound
    (tester feedback 2026-10-28): locked to half the plugin's phase in I (0.25 Hz) and II (0.4 Hz). I+II's 9 Hz would
    alias at the screen's frame rate into a slow wave, so above 2.5 Hz of LFO the screen runs its own phase at half
    of 2.5 Hz, 1.25 Hz (fast and small, still clearly faster than II). The reflections' ripple keeps the LFO's
    own rate.
  - **Reflections**: each tree's column of dashes follows its lean, mirrored (deeper dashes follow higher up the
    tree), and every dash ripples (three waves per LFO cycle, travelling down the column) and stretches, up to 3 px
    at MIX 99 with a loud input, 0.6 px in silence; the free dashes on the water drift with it. The input level is
    read in octaves (log2 of the block peak above 16, full at 5 octaves, a peak of 512): the FX input is quiet in
    practice (a held Wavetable note peaks near 75 of 32767 in op1emu, about 600 on the attack), so a linear scale
    would never move; a held note reads as about half.
  - **TONE**: above its default (18 %) the moon dims to 40 % and its dashed halo dims to 30 % and closes in to 3 px
    off the ring at TONE 99, a darker, nearer night. Below the default the moon is as drawn.
  - **MIX 0**: no sway, no ripple: the scene is the mockup. When the effect stops running (bypass, another FX) the
    scene stops too; the stock overlay draws the bypass dimming.
- Draw cost (op1emu, executed packets per screen update, OP1-Emulator `run/juni-chorus-art-2026-10-28/profile.py`):
  silent 3.37M, playing 3.68M; entering the page, first update 4.30M (switch gap 15.7M, of which about 11.4M is the
  same for a stock FX page). Stock spring 1.40M / 1.51M, JUNI 1.85M / 1.94M, SISTER about 6.1M (its own run). At
  most 593 raster lines a frame: 80 leaves are 320 of them.
  - What it costs: every primitive, about 4-5k packets, a `raster_line` call or a segment of a live SVG element
    alike (AGG's per-path set-up), so the frame cost is the number of primitives. Tried and dropped (2026-10-28):
    the crowns as sheared SVG groups (one element per leaf: steady -9 %, entering +6 %; with diamonds: the same
    steady cost as raster lines, entering worse) and as one multi-subpath path per group (10 % slower: AGG's cost
    follows the bounding box).
  - Cut from the first version (4.02M / 4.44M, entering 4.93M): leaves as 4-line diamonds (tips and widest point)
    instead of 6-point almonds, the moon ring in 24 pieces, two chords per halo dash, trunks sampled every 5 rows,
    branches within 0.3 px, the static traced lines within 0.25 px (958 -> 587 points), 32-bit math.
- Forced changes: trunks are white lines of the measured width (cubic centre line, linear taper; the art's filled
  shapes can't bend), bark marks short black lines on them, leaves 4-line diamonds from each leaf's principal axes
  (6-point almonds read the same at 1x and cost half as much again);
  the moon's ring leaves out the pieces the art hides behind the crowns (they stay hidden as the crowns sway a few
  pixels). The clouds are measured primitives (the tracer doubles their soft outline). The reflection dashes are
  1.25 px wide, not the art's 0.9: at 0.9 the native raster draws them as a dim, broken red (seen in the first
  emulator captures), and the owner has asked for a visible red reflection.

## Checks

`juni_chorus_test.c` (host, address and undefined-behaviour sanitizers):
`cc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I.. juni_chorus_test.c juni_chorus.c -lm`
then `./a.out check`, `./a.out render <dir>` (44.1 kHz stereo WAVs) or `./a.out measure [dir]` (the depth figures as
JSON, and short WAVs when a folder is given). It checks all 3^4 knob corners at full-scale
input for UB, silence in/out at all three positions, a tail that ends, mix 0 equal to the dry signal, and a MODE
sweep for clicks, and that mono equals the stereo left side bit for bit through a knob sweep.
`python3 harness/audio.py juni_chorus` runs the mono path only.

Cost (bcore `cost_check.py`, packets per 64-sample call, worst-case knobs, 2026-11-15): stereo 10,922 -> 22,978, mono about 6.0k -> 12.6k;
the declared `cost` in `plugin.json` is the stereo master call (22,978, init 23,319), 10.98 % of the audio block in the slot
gate's packet model against the FX slot's 12 %. The screen's telemetry is about 1 % of the older call. The earlier
figures (mono 7.7k, stereo 10.2k, "10 points as master FX") are of the pre-FM-106 voicing.

`screen_check.py` (in `make check`): the real DSP under the screen (`juni_chorus_screen_test.c`): every state and
every sway phase inside x 0..320, y 0..139 (strokes and glyphs), MIX 0 still, the sway follows DEPTH and MODE (sign
changes in 10 s: I 5, II 8, I+II 25), the ripple the input, TONE only the moon; previews.

Emulator (OP1-Emulator `run/juni-chorus-art-2026-10-28/`, op1emu display, not the OLED): the pushed file's relocated
text equals the package's; captures of every state, an 8-frame strip while a note plays (the trees sway, the
reflections ripple), `compare.png` (the mockup at the fit beside the native frame at TONE 0, MIX 0). With a held
Wavetable note the free reflection dashes move about twice as much as in silence (pixels changing frame to frame
62 against 34, `ripple-diff.json`).

Not verified: listening on the OP-1, loading the file through the firmware and sysmon load, and the character
against a real unit. Renders in `run/juni-chorus/` are host-only and from before the rate note (made at 22.05 kHz,
the rate the plugin was then written for).
