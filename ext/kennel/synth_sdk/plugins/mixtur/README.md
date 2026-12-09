# mixtur — subharmonic organ (Mixtur-Trautonium)

Oskar Sala's Mixtur-Trautonium (1952) played the *undertone* series: frequency dividers locked to the
oscillator produced f/2, f/3, f/4 … below the played pitch, and the mixture was coloured by resonant formant
circuits into the dark, vocal, slightly unearthly sound of Hitchcock's *The Birds* (1963). Where the overtone
series gives a major chord, the undertone series gives a minor one. In `mixtur` the key you play is the top note.
Four sawtooth dividers sound its undertones f/n, all derived from one master phase so they never drift, and two
parallel band-passes shape the result into vowels.

## Knobs

| knob | page 1 | page 2 (encoder press) |
|---|---|---|
| blue | divider A undertone n: OFF, 1 … 24 | formant 1: 180 Hz … 4.07 kHz (unset = 392 Hz) |
| green | divider B undertone n | formant 2: 500 Hz … 5.66 kHz (unset = 917 Hz) |
| white | divider C undertone n | resonance Q 0.7 … 22 (unset = 3.2) |
| red | divider D undertone n | (no page 2: white and red share word 7) |

Defaults: A 1, B 2, C 3, D 5. For C4 that gives C4, C3, F2 and Ab1, an F-minor undertone chord under the key.
Duplicate n values are muted, because identical saws would only add up coherently (+6 dB). The level is
normalised to the number of distinct undertones. Changing an n while a note sounds fades that divider out and back
in (~12 ms each way), so there are no clicks. Velocity scales the level.

**Sub-audio undertones fade out.** An undertone below the audible range is not a tone: under a low C, f/5 is 13 Hz,
which is 13 clicks a second, and each one rings the formants. That sounds like crackle. So every undertone's level
follows its own frequency: full above 40 Hz, fading to silence at 25 Hz. On the lowest keys you hear fewer
undertones; from the middle of the keyboard up nothing changes. (Found on hardware: the defaults crackled on the
lowest C. At that time the two thresholds acted at twice their Hz, see Rate.) Undertones fade in over ~12 ms at note on, while the key's own saw (n = 1) starts at once.

Screen: the *undertone ladder*. Twenty-four strings hang from a bridge, and string n has length 1/n, so the ends
trace the hyperbola of the undertone series. The four selected strings are coloured. While keys are held, a slowed
master clock ticks: each divider's bead steps one notch down its string per tick, and the string flashes when the
divider wraps. These are the real divider counters, slowed down to a speed you can follow. Below the hyperbola are
the two formant curves on a log-frequency axis (150 Hz … 6 kHz): grey on page 1, blue and green on page 2. The
bottom row shows n per knob, or F1, F2 and RES on page 2.

## How it works

* Master phase `p` (u32). Each divider counts master wraps in `c_k` (0 … n−1). Its phase is
  `c_k·⌊2³²/n⌋ + (p>>16)·⌊2¹⁶/n⌋`, using table constants, which never exceeds 2³² − 65536/n. The dividers are exact
  and stay locked forever, with no division per sample.
* Between two master wraps every saw is linear in `p`, so the whole mixture is a single ramp `A + (p>>16)·B`. That
  costs one multiply per sample; `A` and `B` are recomputed only at wraps and at gain steps. All saw resets fall on
  master wraps, so one 2-sample polyBLEP (with a lookahead for the sample before the step) band-limits all four
  dividers at once. It removes 15–28 dB of aliasing compared with naive saws.
* The two Chamberlin SVFs run in parallel with Q13 coefficients. The input is scaled by the damping, so the
  band-pass has unity peak gain. A makeup gain over Q keeps the loudness roughly constant, and a soft knee (linear up to 0.7 of full scale,
  rounded above; it replaced a cubic soft clip that distorted at every level) sits
  at the output. The worst-case L1 norms of the filter (over every table point and Q at the 88.2 kHz coefficients: lp 1.5454, bp 1.46, hp 3.57;
  at the former 44.1 kHz ones Q 0.7 at 5.6 kHz gave 1.54, 2.24, 5.06) bound every
  state for the largest possible input. Because of that bound, the sample loop needs no clamps and every multiply
  is a 16 × 16 MAC.
* The voice memory is shared with the other engines. A per-voice signature (static array) tells a voice we left,
  which keeps its phase and filters (continuous on retrigger), from one another engine overwrote, which starts
  clean.

## Verification (host harness, scripts in the build agent's scratch dir)

* **Tuning:** single dividers n = 1 … 24 on C2 … C6 (70 note/n pairs). The FFT peak (4 s window, parabolic
  interpolation) of h1, h2 and h3 matches f/n within **0.29 cents** worst case, which is the FFT resolution at
  20 Hz; typical error is 0.01 cents. For the default mixture on C4, every spectral peak is an exact integer
  multiple of f/30, which shows the phase lock.
* **Level:** peaks −3 … −12 dBFS per voice over notes, mixtures and resonance. The mean RMS stays flat at
  −19.4 … −21.1 dBFS across the whole resonance range, thanks to the makeup curve. `audio.py` default phrase:
  −4.1 dBFS. In steady state, a scan of 864 extreme cases (Q 22, coincident formants, all n = 24 and so on) never
  reaches full scale. Only abrupt jumps of the stored words (for example resonance 0 → max) can briefly drive the
  soft clip.
* **Clicks:** changing n (3→5, off→2, 2→off, all four at once) and retriggering a sounding voice show no
  high-frequency burst above the steady-state level (ratio ≤ 1.0 against the louder side).
* **Robustness:** 80 random trials with 6 voices, notes 0 … 127, knob and page words changed every 5–50 ms
  (including all-0, all-max, negative or garbage words, and garbage voice memory) run with UBSan trapping enabled:
  no trap and no runaway. The longest single-voice run at full scale was 19 samples: a soft-clipped transient
  after an abrupt jump of a stored word.
* All knobs at 0 = all dividers off = silence. This is by design, and the screen shows OFF.
* Output level is +3 dB over the first version (`LEVEL`), so the peaks just reach the knee at velocity 127.

## CPU

Both sample passes run as hand-scheduled Blackfin kernels (`mixtur_dsp.S`, 2026-10-28) with the same samples as the C
loops in `mixtur_dsp.h`, which the host build uses:

* Pass 1 (phase, mixture, polyBLEP): 8 instruction packets per sample. A master wrap costs about 65 more, the sample
  before it about 30.
* Pass 2 (2 SVFs, makeup, soft knee): 42 packets per sample, with no branch.
* Per block: about 1,000 packets of set-up. No library division runs for a held pitch (the polyBLEP reciprocal uses
  the DIVQ primitive).

Measured on bcore (packets, a lower bound for cycles): 8.8k per voice call including the test guest's 1.1k, and
50k per block for 6 voices with random knobs (54.7k in the slowest block). Before the kernels it was 14.8k and 86k
(96.5k). `kern_check.py` compares the kernels with the C loops on random blocks.

## Known limitations

* The polyBLEP reciprocal comes from each block's first pitch increment. Fast pitch bends inside a block make the
  band-limiting slightly less exact, but not out of tune.
* The 2-point polyBLEP is mild. With wide-open formants (F1/F2 at maximum, Q 0.7), the alias energy stays about
  −25 dB below the harmonics at any pitch. At the default formants it is −46 … −51 dB for mixtures; a lone n = 1
  saw reaches −36 dB at G7.
* The fixed-point integrators leave a tiny DC offset (about −61 dBFS per voice).
* The screen's master clock is a fixed visual tempo (140 ms per tick), not the note's pitch.
* Snapping the resonance from minimum to maximum in one step (preset load, not encoder turns) gives a short
  overshoot, which the soft clip limits.

### Faster selectors (2026-10-17)

The four divider selectors repeat OFF, 1..24 in 512-unit bands for quicker selection. The screen uses the same decoded numbers. Default dividers remain 1, 2, 3, 5; formant and resonance pages retain their sensitivity.

## Rate (2026-11-03)

On R246 a voice call is 128 samples at 88.2 kHz (1.451 ms, 689 calls a second), and `OP1_PITCH_INC` is 2^32 f / 88200.
Three things had been derived for 44.1 kHz and 2.9 ms calls, and ran 2x: the formant SVFs (`gen_tables.py` FS 44100:
F1 360 .. 8140 Hz, F2 1.0 .. 11.3 kHz, default 784 / 1834 Hz instead of the labelled ones), the sub-audio fade
(`INC_25HZ`/`INC_40HZ` acted at 50 / 80 Hz) and the divider fade (`FADE` 64 per call: 5.8 ms). Now FS = 88200 (the Q13
coefficients are about half, 105 at 180 Hz; the worst-case L1 norms are lower than at 44.1 kHz except lp, 1.5454 against
1.5417, which the SMAX clamp covers), `INC_25HZ` 1,217,394, `INC_40HZ` 1,947,831, `FADE` 32 (8 calls = 11.6 ms). The
crackle found on hardware was heard with the 50 / 80 Hz effective thresholds; the lowest keys may need a listening check at
the designed 25 / 40 Hz. Pitch and the dividers were right (a per-sample step). Check: `harness/rate_mixtur_test.c`.
