# SNAP

Pitch correction for the OP-1's input. Sing into the mic (or line, radio, USB audio) and SNAP pulls your voice onto
the notes of the OP-1's scale. Hold keys and each one adds a copy of your voice at that key's pitch, shaped by the
key's envelope, so one held chord gives a small choir of you.

SNAP is an input engine like Amp: loadable, found by its saved name `snap`, no order number (presets store
`knobs[4] = 0x5300`). Design: OP1-Emulator `docs/vocoder-autotune-design-2026-11-04.md`, sections 3, 4, 5 and the
owner's decisions in 9. The method is textbook YIN plus pitch-synchronous overlap-add (TD-PSOLA). No code is
taken from Autotalent or anything else.

## Knobs

| | Blue | Green | White | Red |
|---|---|---|---|---|
| Page 1 | SPEED: how fast the pitch moves to the target, 0 to 400 ms on a log scale. The left end is the hard snap | HUMAN: on notes held past 150 ms the glide slows down up to 4x, and singing within up to 40 cents of the target is corrected less the closer it is | FORMANT: throat size, -4 to +4 semitones, pitch unchanged | VOICES: left is your corrected voice (the lead) alone, the middle is the lead plus the key voices, right is the key voices alone |
| Page 2 (push blue or green: both switch) | TARGET: AUTO (scale mode's key, chord mode's key, else all 12 notes) / CHROM / KEYS (the lead sings the newest held key and keeps it after release) | RANGE: LOW (down to 70 Hz, 16 ms) / MID (100 Hz, 13 ms, the default) / HIGH (150 Hz, 8 ms) | Push: FORMANT back to 0 | Push: VOICES back to the middle (lead and keys) |

Word 7 is the hidden preset trim. There is no dry knob: VOICES decides how much of the lead you hear.

## How it works

`snap_dsp.h` holds the DSP and `snap.c` the glue, screen and voices.

- The voices render silence. Each voice's render writes its `OP1_PITCH_INC` (88.2 kHz steps), its envelope and its
  velocity into a small table with the block number. `process` runs after the voices of the same block, so it knows
  every held key's exact pitch (bend, glide and vibrato included) and level. A voice that did not render this block
  is gone.
- Detection runs inside `process`, every block. Two 7-tap half-band stages bring the input down to 11,025 Hz, with
  a slow AGC so the samples fit 12 bits. The YIN difference function d(tau), lags 1 to 158, is kept incrementally:
  each new pair of decimated samples adds one squared difference per lag and drops the one leaving the window. Per
  block: the cumulative-mean test by cross-multiplying (no division per lag), the first dip under 0.15 (else 0.25),
  a parabola, then the full-rate difference of a 1 kHz lowpassed copy at three lags, walked down to the minimum,
  over 256 samples centred on the audio being shifted now. An octave jump has to last 3 blocks. A level gate and
  two blocks of hangover decide voiced or not; unvoiced input passes through unshifted, crossfaded over 4 blocks
  while the streams go on at their last period (they used to stop at once, which cut the output to zero).
- Pitch marks are causal. Each new mark is predicted one period after the last and pulled halfway to the lowpassed
  waveform's peak near the last one, once the input is a quarter period past it. At a voiced onset they are seeded
  L plus one period back, so the lead can start at once.
- Output streams (the lead and one per held key). Grain k sits at output time ts_k on analysis mark m_k and reads
  x(m_k + (t - ts_k) rho), where rho is FORMANT's read rate. The next mark is the one nearest ts_k+1 - L. A grain
  reaches at most one input period T either side of its mark (a Hann window 2T wide). When the output period tt is
  at most T (upshifts, ratio 1), grain k crossfades into grain k+1 over the whole interval with a raised cosine, so
  the weights add up to one. When tt is longer (downshifts), grain k fades out over T after its centre and k+1 fades
  in over T before its own: they overlap below 2T (the plain Hann sum, a little under one in the middle) and leave
  silence between them beyond. Longer grains would carry copies of the next input period, and below about 1.7x
  down they brought the sung pitch back. With the correction under one cent and FORMANT at 0 the stream locks: the
  next mark is the next analysis mark and the spacing is copied, so the output is the input exactly L samples late,
  bit for bit.
- Keys outside 21.5 Hz to 1,002 Hz are folded by octaves into that range (one grain a period has to fit the ring's
  past; before, every key above about B5 played 1,002 Hz and keys under about E0 overflowed).
- RANGE changes mid-note keep the note going. The streams take their next mark at the new delay (a jump of whole
  pitch marks, so nothing cancels), the detected pitch is held while the detector's window refills (about 26
  blocks, 38 ms), and the dry input crossfades from the old delay to the new over 4 blocks. A plain crossfade from
  the shifted voice to the dry one comb-filters: two copies of a periodic signal at different delays.
- Mix: the lead and key voices with their gains (each key voice at 0.55 times envelope times velocity), the preset
  trim, and a soft knee above -6 dBFS. Below the knee the path is exact.
- 44.1 kHz only. At 22,050 (the emulator's old pacing) `process` passes the input through unchanged.

Memory: the DSP state (decimated ring, d(tau), marks, streams) is the L1 synth partition's state lease
(`op1_l1_claim_state`, with the crossfade table after it), or `sn_home` when the core gives none. The full-rate input
ring and the lowpassed ring are .bss, each stored twice so every read runs on linearly. No bigbuf.

The screen and the T2 INPUT page (`sn_input_page.h`) read only `sn_pub`, which the audio thread writes. A reset
starts a new epoch. The vocoder (vox) carries its own copy of the INPUT page until the two are unified.

## Screen

Page 1 (the owner's 2026-11-06 UX pass): each knob's value under its label (SPEED as HARD or the glide time in ms,
HUMAN in %, FORMANT in semitones to a tenth, VOICES as a small red marker on a ME .. KEYS slider). The note lanes
(y 28..116) follow the target; the thin white line is the sung pitch, the thick green line the corrected lead, and
each sounding key voice is a blue dashed line at its pitch (the choir). On the left the target note sits over a cents
needle: an arc of +-50 cents with a mark at the top, the needle at the sung pitch minus the target (flat left, sharp
right), grey with no pitch. Page 2's TARGET (AUTO with the scale it follows, CHROM or KEYS) and RANGE (LOW, MID,
HIGH) show small in a strip at the bottom (y 126..131); page 2 is only needed to change them. The formant hump and
the retune bracket are gone (FORMANT shows as a value now).

T2, the INPUT page: the source, INPUT GAIN in blue at the top (turn blue: -12..+24 dB in 1 dB steps), the level meter
with its clip mark, the note, cents and Hz SNAP's detector hears, the delay and VOICED %. The gain is kennel's
(`kennel/kn_input.c`, one value per source, kennel settings `input.gain.<source>`, not saved with the sound): the
detector, the meter and the output all follow it, and at 0 dB the engine gets the input buffer itself.

## Blackfin kernels

`snap_kernel.S` has five kernels, each bit-exact with its C reference in `snap_dsp.h`:

- `sn_dupdate_asm`: the incremental difference function, 5 packets a lag (11 in C);
- `sn_seg_asm`: one run of a stream without formant shift: both grains as 4-tap Catmull-Rom FIRs on the dual MACs,
  the crossfade, the gain;
- `sn_segf_asm`: the same with FORMANT, the weights from a 1/64-sample table because the fraction moves every sample;
- `sn_seg2_asm`, `sn_segf2_asm`: the same two runs with a window per grain (downshift intervals: grain k fading out
  while k+1 fades in, their weights from two phases of the crossfade table), so every output sample is still one
  kernel step whatever the overlap.

`harness/snap_kernel_cmp.py` (tier 1, bcore) runs each against its C on 600 random cases, a third at full scale (the
two-window kernels with each phase rising, falling or silent).
`harness/snap_budget.py --cflags=-DSN_C_KERNEL` builds the all-C engine, and `--compare` checks the output hashes
of every cost regime against it (all equal).

## Measured

Host (`harness/snap_test.c`, source-only):

- Detection on band-limited sines, saws and a voice-like tone (1/k slope through formants at 700 and 1,150 Hz),
  80 to 880 Hz: median 0.03 to 0.19 cents, worst 0.5 cents after the onset. A 110 to 440 Hz glide over 2 s:
  median 0.7 cents, 95th percentile 4.6 cents against the true pitch L back. Vibrato of +-50 cents reads as +-50.
- A 2-block octave blip doesn't move the pitch; a held octave jump is taken after 16 blocks (23 ms: the window
  has to fill with the new period).
- White noise is never voiced and comes out exactly x(t - L).
- Delay at ratio 1 (an on-pitch voice, HUMAN up): output equals input L samples late, 0 samples different, and a
  cross-correlation peaks at the same lag: LOW 705 samples (16.0 ms), MID 573 (13.0 ms), HIGH 353 (8.0 ms). While
  shifting, the grain centres sit 10.7 to 14.2 ms (12.5 on average) behind their marks at MID.
- Hard snap to the nearest semitone, voices at 103 to 620 Hz: output within 0.9 cents of the note. With C major,
  375 Hz goes to G4.
- FORMANT +4 / -4 moves the harmonic centroid by x1.25 / x0.82 (2^(4/12) = 1.26) with the pitch unchanged.
- Key voices in R246 units (`r246_set_pitch`, 88.2 kHz steps): a 220 Hz voice comes out at E4 within 0.1 cent,
  half the envelope gives half the level, two keys give both pitches. TARGET KEYS follows the newest key.
- Key voices far below the voice: 233 Hz sung, keys A2 / D2 / A1 (x0.47 / x0.32 / x0.24), FORMANT 0 and +-4: the
  output within 0.4 cents of the key, the sung 233 Hz at least 30 dB under the key's fundamental (49 to 65 dB with
  FORMANT 0 or -4). Before the window fix a 220 Hz voice on an A2 key came out at 220 Hz, and D2 / A1 at the sung
  pitch or an octave off, worse with FORMANT on.
- Voiced to unvoiced (a vowel turning into noise of the same level): over 256-sample windows the lead dips 2.5 dB at
  most (4.9 dB before), and the drop block starts on the signal (it was a zero sample, then the dry input ramping in
  from nothing). A key voice alone: 1 dB under its own level at most.
- RANGE MID -> LOW -> HIGH while singing: 1.0 dB at most under the steady output, no step bigger than the voice's own
  (before: 7.8 dB and a step twice the voice's). On noise: 2.2 dB (the two delays crossfaded).
- Keys at 8 to 20 Hz and 4 to 12.5 kHz fold by octaves (8.18 Hz plays 32.7 Hz, 4,186 Hz plays C5, 12,543 Hz G5):
  output within 1.1 cents of the folded pitch, FORMANT 0 and +4, no overflow under UBSan.
- No grain read ever leaves the ring's written past (`SN_READ_CHECK`; 16,828 did at extreme keys before the fold),
  and no crossfade or window phase leaves its table (`SN_PH_CHECK`).

Native, on the emulator (OP1-Emulator `run/snap-native-2026-11-04/`: op1emu branch audio-in feeding a WAV into the
OP-1's input, snap.knl pushed onto a copy of the 3.2 all-files fixture, kennel core 403c7fb). The loaded code matches
the build exactly, and SNAP is selected from T1. A 213 Hz vowel in bursts (G#3 + 44 cents) comes out at G#3 (the
output's pitch 0.8 cents from the note, host-side YIN). SNAP's own detector read 5,644 cents (213.0 Hz) and corrected
by -44 cents. The screen and the T2 page draw as on the host. The first native run picked A3 for these bursts: the
target kept over gaps between notes and the 40-cent hysteresis held it. Now a new note picks the nearest note for
its first 16 blocks. The delay could not be measured natively: the dump's frames don't line up with the input
file's (cross-correlations below 0.2), so L rests on the host test and the code. This is emulated audio, not the
unit, and nobody has listened.

Cost on bcore (`harness/snap_budget.py`, packets per block, process plus the six voice renders timed together, at
44.1 kHz; seven regimes x four knob sets, the seventh six keys just under the voice, 205 to 190 Hz over 207 Hz, where
every grain's window overlaps the next): slowest block 66,082 packets, SNAP's share 31.6 % of the unit block
(45.6 % with the OP-1's own 14 %); slot target 35 %, ceiling 40 %. Hard snap at MID: lead alone 30.5k, one key
33.8k, six keys 51.0k, six keys just under the voice 54.4k. FORMANT on: six keys 63.2k (MID), 64.1k (LOW); just under
the voice 66.1k (MID). The slowest blocks are voiced onsets (marks seeded, every stream started). Before the downshift
windows the slowest block was 63,050 (30.1 %); the same windows done as two crossfade runs over the overlap cost
87,103 (41.6 %) in the seventh regime, which is why the two-window kernels exist. `plugin.json` "cost" is
ceil(66,082 / 6) per voice, written by `snap_budget.py --write`: `plugin_cost.py` drives input engines at 22,050 Hz,
where SNAP passes its input through, so it would record the wrong number. Packets miss cache and SDRAM stalls; the
unit's figure is still open. All in C (`--cflags=-DSN_C_KERNEL`) the slowest block is 87,184 packets, 41.7 %, with
the same output in every regime: the kernels are what keeps SNAP near target.

Presets (`presets.py`): Hard Snap, Natural, Choir of One, Keys Only, Duet, Slow Glide, Big Throat, Small Throat. Their
trims come from a source-only level pass. Nobody has listened yet.

## Not verified

- Listening, on the unit or anywhere. All audio above is source-only or emulated.
- The end-to-end delay natively (see above).
- Detection on the OP-1's own mic (key clicks, handling, room noise).
- The OP-1's converter latency on top of L.
- CPU on the unit (packets are a floor).
- The OLED: the screen keeps ink inside y 6..132 by construction (page 1), and acceptance on the panel is open.
