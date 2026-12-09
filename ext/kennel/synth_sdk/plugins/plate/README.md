# Plate

Independent loadable kennel effect, canonical name `plate`, with no legacy order. Two plates in one effect
(2026-11-12, owner request): the new plate, the default, and CLASSIC, the Maiko #250 reconstruction that PLATE has been
since 3.0. Push white to switch.

## Modes and words

| Word | Page 1 (both modes) | Shift layer (the new plate) |
|---|---|---|
| 0 blue | decay: 0.3 s to 20 s (the new plate's 32-step time table) | Shift + blue: size, room to hall (word 5) |
| 1 green | tone | Shift + green: modulation depth (word 6) |
| 2 white | pre-delay, square law: 0 to 200 ms, 22 ms at the default 33 | push: CLASSIC on / off (word 7 bit 7) |
| 3 orange | mix: dry at 0, wet at 99, the sine law in between | |

Word 7 bit 7 set is the new plate. A fresh pick gets it from `page2_defaults` (`[19660, 9830, 128]`: size 60, mod 30,
the new plate), which kennel writes into the effect's `fx_types` row at boot (`kn_boot.c` row_ensure). PLATE never
had page-2 words, so every sound saved before this change has 0 in words 5..7 and loads in CLASSIC, sounding exactly as
it did. That includes the eight shipped presets that use PLATE (saw pluck, glass bell, fm keys, fat brass,
snowfield, steel duet, brass stab, saw lead): they stay as voiced. The push is `op1_fx_push_bit` (kennel cores from 2026-11-11); the core saves the words with the sound. The
shift layer is `op1_fx_shift` (fine turns). A size or modulation word of 0 (never set) plays as the default, and the
screen writes the defaults into the live words when it shows the new plate, so the first Shift + turn starts from
them. The screen shows a small "classic" (size 8) between PRE's value and MIX while CLASSIC is on, and SIZE / MOD in place of
DECAY / TONE while Shift is held in the new plate. Shift turns in CLASSIC change words 5 and 6, which CLASSIC ignores.

Only the white push switches the mode (owner, 2026-11-12). A MIDI CC map writing the FX's word 7 (`kn_mx.c`) keeps the
push-owned bit as it was (`kn_fx_keep_push_bits` in `kennel/kn_fxshift.h`, through dispatcher.c's `kn_mx_fx_word7`:
any FX's bits registered with `op1_fx_push_bit`); MATRIX's Shift-layer rows write only word 7's 7-bit fields and the
stock / quad / pond LFOs only words 0..3, so none of them reaches bit 7. Size and modulation stay open to modulation.
Checked by `harness/fx_shift_test.c` (every CC value against both states, the push still flips) and
`test/wrapper_test.c` (a CC sweep over word 7 while the new plate plays: the same output as without it).

Switching clears the other mode's state. To the new plate: at once (its rings need no clearing, below). To CLASSIC:
its ring is cleared 1,024 words a call with the input passed dry (41 calls, about 60 ms), as Father's switch does; a
select still clears it in one call, as before. `plate.c` holds the switch, `plate.h` the word map.

## The new plate

Ported from another creator's plate reverb with the author's permission (owner, 2026-11-12; GPL, PROVENANCE.md). The
arithmetic is the original's, sample for sample. A pre-delay (up to 8,820 samples, low-passed by tone), four input
diffusers (allpasses 0.75 / 0.625 in a 2,048-sample ring), a tank of two cross-coupled halves (a modulated allpass,
a damped delay, a half allpass and a delay each; the two modulators a quarter turn apart), seven output taps a
channel, and an equal-power mix. The line lengths are Dattorro's plate lengths (in samples) scaled by size (0.4 to 2.0), slewed
128 size units a block, with a moving length read through interpolation. Decay sets the tank feedback from size and
the time table (`2^(-q)` from a 65-entry table; one 32-bit divide per change). The input's DC is taken off before the
tank. The plate sleeps once its input has stayed within +/-16 for twice the decay time plus 0.74 s plus the
pre-delay, and then passes the dry at its mix gain; any louder sample wakes it with empty rings.

Rate: the network runs at R246's FX rate, 64 samples a call at 44.1 kHz, as the original assumed. Measured on the
host: the pre-delay's top is exactly 200.0 ms at 44,100 Hz. The master calls `render_stereo` with independent left /
right inputs (summed to the tank) and seven taps per side; synth and drum are mono (the left taps).

No ring is cleared: `count`, the samples written since a start, makes every line read as 0 before it has been
written (`nvalid`, the SILENCE row), so a select or a switch costs nothing and leftover scratch contents never reach
the output (`test/orc_check.py` runs every case again with the rings full of noise).

Files: `newplate_dsp.c` / `.h` (the network), `newplate_kern.S` (the nine block kernels in Blackfin assembly, taken
over with the network), `newplate_kernc.c` (the same kernels in C: the host build, and the reference on bcore).
Integers only; the divisions run once a block or once a run of a modulated read, never per sample. The kernels use
I0..I2 without circular buffers, so `plate.c` zeroes L0..L3 around the block and restores them.

Memory: the instance, the 65,536-sample ring and the 2,048-sample ring take 135,224 bytes of the position's scratch
(CLASSIC's state, 166,444 bytes, shares it: a union in `plate.c`, within the 176,460-byte scratch). The 1,288-byte
working set (line lengths, coefficients, rows) sits in the L1 pool (`op1_l1_claim_state`, the FX or master
partition) with its home in `plate.c`'s `work[3]` (3,864 bytes of bss).

CPU (bcore, `plugin_cost.py --stalls`, the cold memory model; unit about cold x 0.98 of 580,525): the new plate at
the synth position 14.6k packets / 55.8k cycles a call (9.6 %), at the master (stereo) 16.4k / 60.2k (10.4 %). Before
every block it reads one word per 32-byte line of each ring run it will write (the data cache fetches no line on a
write miss: about 1,200 single SDRAM stores a block otherwise); no output changes, 70.6k -> 55.8k cycles. The
packet gate's worst is the stress regime with every word random every block (56.6k packets, 90.8k cycles, 15.6 %):
a moving size re-reads every line through the interpolated path, as the original's own sweep does (50.6k packets).
Size is on the shift layer, so a hand moves it only with Shift + blue; a MATRIX row or a MIDI CC aimed at the
Shift layer can move it every block. CLASSIC: 24.3k packets, about 69.6k cycles
(12.0 %), as before. Listed in `harness/slot_budget_over.txt`. Not measured on the unit.

Native (emulator, 2026-11-12, OP1-Emulator `run/plate-port-2026-11-12/`): a fresh pick through the FX menu gets
words 5..7 = 19660, 9830, 128 (the new plate); the white push clears and sets bit 7 and the screen follows; the loaded
plugin text equals the package. `preset_audio.py` takes of an Iter pluck and pad (separate silent forks, full and dry,
chords) in both modes: 71 checks pass (exact saved FX words, processing flags, one held note). Not heard on the unit.

Checks:

- `test/orc_check.py`: the new plate against the original's own output: eleven cases (defaults, max, min, a sweep of
  every knob, stereo, stereo max, pre-delay and modulation at their ends, 2,000 blocks so it falls asleep) give the
  original's SHA-256, with zeroed and with noise-filled rings.
- `test/kern_check.py`: every kernel of `newplate_kern.S` against `newplate_kernc.c` on bcore (random and extreme
  inputs), then a 3,000-block run of the whole Blackfin build against the host build (one hash).
- `test/classic_check.py` + `test/classic_run.h`: CLASSIC through the FX entry against kennel efbc3591's PLATE (3.3
  beta 4): the same hash (synth and master, every knob, words 5..7 moving, a switch to the new plate and back).
- `test/wrapper_test.c` (from `check.py`): a fresh pick plays the new plate, an old sound CLASSIC, the push both ways
  (41 dry calls to CLASSIC), the words saved and loaded, Shift + turn from the defaults.

## CLASSIC (the Maiko #250 plate)

The owner authorized the Maiko #250 algorithm and custom artwork port on 2026-10-16.
This is a source reconstruction, not a binary-identical build. No TE firmware,
font, generic screen, keys or NAND data is included.

Controls follow the [Maiko #250 Plate guide](https://maikopruett.com/op-1/guide/plate):
blue decay, green tone, white pre-delay, orange mix. The guide describes approximately
0.1–12 seconds of decay and 0–186 ms pre-delay. Values on screen are the original
normalized 00–99 controls, not measured seconds. The original saved raw defaults
7296/14746/7389/15565 normalize to approximately 50/60/33/30 percent. The plugin
uses that normalized default. Synth/drum process mono; master receives independent
left/right dry inputs and a stereo reverb tank. Center mix has both dry and wet
at full gain; the endpoints are dry and wet respectively.

The integer network follows the recovered original Plate DSP (Jon Dattorro topology):
four input diffusers, two cross-coupled modulated delay/allpass branches, separate
low-pass damping states, and seven output taps per channel. The 65,536-sample ring
and state use 131,116 bytes, within each position's 176,460-byte scratch allowance.
Every position owns its state. There is no allocation or per-sample division.
Pre-delay is squared and slews by at most 16 samples per block; dry/wet gains ramp
over each 64-sample block. The sine table is regenerated mathematically. The native
master call operates at the firmware output block rate; the same integer delay
lengths are retained rather than silently retuning the original network.

Private reference: local `firmware/op1_250.op1`, decoded region SHA256
`09c22c233dc9a84b6e9674f0a1670f5c8f0ca8331dc819d97d4133fd58681c7a`.
Plate init/render addresses are 0x01e501ec/0x01e5021c, parameter normalization
0x01e4f648, shared screen 0x01e51566 branch 2. Static artwork comes only from
Maiko's six custom shape descriptors at 0x01ea0df0 + 0x4bc; the shared
`../warble/gen_svg.py` extractor with index 2 reproduces coordinates and RGB565
alpha composition on black, using the firmware-supported absolute M/L/Z subset. Disjoint final-color pixel runs are coalesced into 657 maximal rectangles in
`plate_art.svg`. `gen_art.py` writes the same rectangle bounds and colors to
`plate_art.h`; the runtime SVG is empty. The screen draws those rectangles with
the firmware's shared filled quad, so it does not allocate a separate
SVG raster path for every rectangle. It uses the same transform, Q5 vertices and
fill routine as the firmware raster. The original artwork remains the source.

The owner reported a native heap failure entering Plate on synth (2026-10-17).
The photographed stack allocates a 2 KB raster chunk; the second exception is the
panic stack printer following a misaligned frame pointer. A bounded exact-rc-3.0x
all-50-file emulator census measured an 8,517,688-byte heap high-water mark while
entering Plate, out of the stock 8,650,752-byte pool. Repeated entry and dwell did
not show a sustained leak. This fixes the art's temporary heap pressure; audio
watchdog muting and hardware CPU acceptance are separate gates.

The private all-50-file package with only Plate replaced passed the bounded native
regression: exact relocated plugin text, 480 display frames and five T1/T3
reentries, with normal exit. Entry high-water fell to 7,036,672 bytes; the entire
run peaked at 7,039,872 bytes and steady Plate use remained 6,827,648 bytes.
A 16,685-pixel static frame/spring mask matches the original native capture
exactly; this does not claim equality of animated content or the whole frame.
The 120-frame dwell intervals took roughly 3.6–3.9 host seconds after the first
interval, versus roughly 7.8–8.2 seconds before, so this run shows no large GUI
cost regression. These host timings are not hardware CPU measurements.

The plate ripples, felt hatch and coiling cable are redrawn as vectors. Native
runtime text uses the firmware font without including its bytes.

Known differences: portable C arithmetic and saturation, eager ring clearing,
vector raster antialiasing and clipped procedural primitives, standard kennel
screen/parameter handling. Peak-driven ripple brightness and the felt erasure are reproduced through the vector raster. Exact original-firmware audio
identity and hardware CPU load remain unverified; no original #250 reference boot
has been accepted.

Focused host verification:

```sh
cc -O2 -fsanitize=undefined plate_test.c plate_dsp.c -o /tmp/plate-test
/tmp/plate-test
```

This checks dry bit identity, silence, independent instance memory, stereo
asymmetry, short/long/dark impulse response and maximum-feedback sustained-DC
recovery. Maximum-feedback arithmetic limit cycles remain below 100 PCM units
in this bounded test; it does not assert a mathematically zero infinite tail.

## Screen placement (2026-10-17)

Owner hardware polish raises the static art, live geometry and native readouts twelve
logical pixels, plus another four pixels for lower labels/readouts (40px values now y98). The full-screen bypass veil keeps its canvas
bounds.
