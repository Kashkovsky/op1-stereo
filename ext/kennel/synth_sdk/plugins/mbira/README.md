# MBIRA

Original Hundekraft modal thumb-piano engine for kennel. Four decaying partials, a strike transient and wooden-box resonance form each note; optional Double, Wah and Buzz add processing. The core supplies six voices and the normal T2 amplitude envelope. The engine does not allocate additional voices or extend the stock release.

## Rapid-note setup update (2026-10-19)

Note-on calculates only the tine levels it needs. Ratio interpolation uses an exact 32-bit decomposition instead of a 64-bit helper. A bounded 16-entry audio-thread coefficient history lets different voice slots reuse matching TINE/RING/DOUBLE/pitch-bucket settings; existing voice-local caches remain.

Rendered output, envelope behavior, presets and six-voice allocation are unchanged. The first three-note attack falls from 42,110 to 40,806 instruction packets (~3.1%); steady-state cost is essentially unchanged. These are emulator instruction counts, not hardware deadline acceptance.

The real-key fixture rises from one to six active release tails, stays capped at six, then releases every voice. The owner's dry homemade-patch red-peak/crackle report remains a hardware acceptance item; it is not attributed to Father or an observed note leak.

## Unit budget pass (2026-10-27)

The owner still heard crackle with Father or Reverb as the synth effect, and asked for MBIRA to be tuned down to the
new unit readings (OP1-Emulator `docs/archive/cpu-readings-2026-10-27.md`). Budget, from the model (unit % = 10.1 + 0.478 per
1,000 packets per block, the rc-3.1b base) with Father (41.8k average, 44.3k slowest steady block per call): the
slowest block under 85 % of the unit block is 156.7k packets, so MBIRA may use 112k per block (18.7k per voice call);
the average at or under Oxbow alone (66k per block) is 11.0k per voice call.

All of it is exact: the output is bit-identical to before (exact_check.py 17 regimes, mbira_budget.py 96 regimes,
27 A/B renders). `mbira_dsp.S` holds the hot loops, scheduled by hand: the partial passes (12 packets per sample for a
pair, the loads and the store in parallel slots, gliding increments from a ramp array), the box's input sums and the
output with the box added and saturated in one pass, the wah as two passes (band-pass, then output), the buzz noise.
In C: the coefficient divisions use DIVS/DIVQ and a 15-step long division instead of `__divsi3`; the click's tail skips
the per-sample noise (an LCG jump-ahead). Per voice call, bcore packets (`harness/mbira_budget.py`, mid pitches):

| | average before -> after | slowest block before -> after |
|---|---|---|
| kalimba (default) | 8.7k -> 5.7k | 12.7k -> 9.0k |
| thumb wah | 14.9k -> 10.6k | 19.0k -> 13.9k |
| bottle caps | 10.2k -> 7.0k | 14.3k -> 10.3k |
| all knobs at maximum | 14.8k -> 10.5k | 19.0k -> 13.9k |
| TINE LFO / knob sweep, worst | 18.4k -> 12.0k | 20.7k -> 14.4k |

(Average: the worst of chord re-struck every 64 blocks, a melody every 8 blocks, rapid triads, new chords; slowest
block: usually the block where six notes start.) Predicted with Father, slowest block: thumb wah 85.8 % -> 71.0 %,
kalimba 67.8 % -> 57.0 %. The render's scratch is static (frame 872 bytes). Not measured by bcore: SDRAM and cache
stalls, which the 16 KB sine table may add on the unit.

## Reductions (2026-10-27, the owner: "do the mbira changes")

The target became the unit's own clean point: Supersaw + Father, about 100k packets per block, so MBIRA's slowest
block about 9.3k per voice call with Father. Kept, smallest audible cost first:

- the double tine and the buzz leave out the strike's block and fade in over the next one (they start 2.9 ms after
  the pluck): the first 10 ms of a strike is 0.7..1.4 dB quieter on DOUBLE / BUZZ presets, the attack peak up to 1.4 dB
  lower on glass rain;
- the click reads its noise from `mbira_noise.h` (1024 samples of its own generator, from a place per voice) in
  `mb_burst`: another stretch of the same white noise, still 44.1 kHz with the same low-pass, envelope and level;
- with DOUBLE or WAH on, an upper partial that would start 30 dB or more under the fundamental is not played (thumb
  wah's 4th, 4 kHz at C4, which faded over about 1.7 s; steel duet's): -1.5..1.8 dB at 6..11 kHz in a chord.

Tried and taken back after the A/B renders: the wah at 11.025 kHz (+2 dB at 2..6 kHz, +4..7 dB at 6..11 kHz: images
of its 4-sample steps and more resonance at the top of the sweep) and the click at 22.05 kHz (a one-pole low-pass on
white noise leaves 8..40 % of the click's energy above 11 kHz, so every pluck got duller). The buzz contact moved to
`mb_gz` (bit-exact).

Per voice call, slowest block (+ Father, model): kalimba / muted wood / glass dusk 8.7k (56 %), glass rain 8.8k (56 %),
marimba steps / bottle caps 8.9k (57 %), steel duet 8.1k (55 %), thumb wah 11.3k (64 %), all max 12.4k (67 %). Thumb wah
and all max stay over the clean point: what is left per sample (partials, click, wah) is at its floor, and the cuts
that would close the gap change the sound (see ARCHITECTURE.md). A/B: OP1-Emulator
`run/mbira-budget-2026-10-27/ab2/index.html` (source-only).

`harness/mbira_check.py` covers sanitizer/audio/continuity and exact cached/recomputed behavior. Parent report: `docs/archive/father-mbira-performance-2026-10-19.md` in OP1-Emulator; evidence: `run/father-opt-2026-10-19/`.

## Slot budget (2026-10-28)

The owner's crackle with MBIRA and Father on the synth effect (rc-3.1e) is a cost problem: the core has no voice cap
(the short-lived voice budget is gone, ARCHITECTURE.md "Slot budget, no voice cap"), so MBIRA must fit its slot, six
voices in 40 % of the unit's block. Its declared cost was 14,153 x 6 + 3,523 packets = 42.3 %; after the fast-playing
pass below it is 13,288 x 6 + 2,657 = 82,385 packets, 39.4 %, and MBIRA is off `harness/slot_budget_over.txt`. The
Father numbers in `harness/mbira_budget.py` are only reference points for its report.

Fast playing (2026-10-28, branch `mbira-spike`, bit-exact). The owner's unit read page 5 `pk 151 inst 104 rest 36`
after six notes played fast (AUDIO 38 % average). On bcore a note_on is under 300 packets; a strike costs in its first
renders: every partial still sounds and the click runs for 3..14 blocks (its envelope reaches 8 after 370..1850
samples). The click's burst (`mb_burst`) was 15 packets a sample and is now 8 while click >= 24 (runs of 16 samples
with no test; the bound was checked for every click and cf) and 10 below that, with fractional multiplies for the two
products; the partials' increments no longer call libgcc's 64-bit multiply. Worst blocks (packets, six voices):
knob sweep 84.9k -> 79.7k, six notes struck in one block 52.7k -> 47.4k, six restarts every 4 blocks over six
sounding voices (kalimba) 50.5k -> 45.2k. Packets don't see the unit's cache and SDRAM stalls, so the unit's own
reading after this change is the test (ARCHITECTURE.md "MBIRA fast playing").

## Data cache (2026-10-29, branch `mbira-cache`, bit-exact)

The packets were never the whole story: every partial read the 16 KB sine table at a stride over one cache line, so
each block read all 512 lines of the table through a 16 KB data cache shared with R246 and the effect. Now the partials
read only the table's first quadrant (4 KB, the same values: the unit's table is exactly symmetric), the voices and
the render's scratch sit together in cache sets the quadrant doesn't use, and lines are read before they are written
(the cache doesn't allocate on a write). In the cache model (`harness/mbira_mem.py`) the worst block's stalls drop from
127..224k to 28..42k cycles when the cache starts empty, and from 70..167k to under 6k when it doesn't. The partial
loops cost more packets (18 a sample for a pair, was 12), so the declared cost rises to 15,327 x 6 + 2,874 (45 % of
the slot in packets) and MBIRA is back on `harness/slot_budget_over.txt`. The unit's page 5 decides
(ARCHITECTURE.md "MBIRA data cache").

## L1 pool and code lines (2026-10-30, branch `opt-mbira`, bit-exact)

On the unit the worst block is the one that finds MBIRA's code and data out of the cache, so the number of 32-byte
lines a voice call touches matters more than its packets. With the L1 pool on, the voices, the scratch and now the
click's noise table (2 KB, copied in when the partition is new to MBIRA) live in on-chip memory, and data is down to a
few lines per block. Code is most of what's left. The coefficient and pitch recomputes, the wah and the buzz moved out
of the render's main path, the per-block arrays moved from the stack into the scratch, and the box filter is asm now
(`mb_box`). A voice call touches 67 code lines; it was 94.

`harness/coldlines.py`, chord regime, pool on: the worst block goes from 52.6k packets and 727 cold lines to 50.9k and
515, or 20.7 % to 17.0 % of the unit's block at the yardstick's 93 cycles a line. The 55 % unit reading implies about
367 cycles a line for MBIRA; at that rate the new code would read about 41 %. Pool off: 36.5 % to 34.6 % (C 93). Not
measured on the unit yet. The samples are the same as before in exact_check (pool off, on, poisoned, evicted), in
mbira_budget.py --compare and in the host build.

## Rate (2026-11-03)

On R246 a voice call is 128 samples at 88.2 kHz, 689 calls a second. MBIRA was written and tuned (host renders) for
44.1 kHz and 344 calls a second, so on the unit every partial decayed twice as fast (RING gave 0.8..4 s), high tines
started ringing shorter an octave late, the box sat at 440 Hz and the wah swept an octave high at 10 Hz. Now derived
for 88.2 kHz, toward the design:

- decays: the fraction a block takes off, Q18 (`decay()`), RING 1.6..8 s again, within 1.3 % at 10 s;
- the pitch estimate for "high tines ring shorter" reads the real Hz (`inc0` is 2^32 f / 88,200);
- partials stop at 19.3 kHz (`incmul`'s limit 0x38000000);
- box: the band-pass runs at 11 kHz (groups of 8), f = 1/8, so it is at 220 Hz with the same damping;
- wah: Chamberlin f = 2 sin(pi f / 44,100) on the sample pairs, 400..1,509 Hz, the LFO 4.99 Hz;
- buzz: one noise sample per sample pair, the filter as designed at 44.1 kHz (the same filter per sample at 88.2 kHz
  is 9..10 dB quieter in band);
- click low-pass: the design's 674 Hz .. 12.2 kHz at 88.2 kHz (`CLP_A`, 9 points over STRIKE, within 0.7 %; it sat
  at twice that). The owner's choice (2026-11-03, option a): no cost change.

Not changed, the click's length: its burst keeps the 44.1 kHz envelope constants, so on the unit it lasts 0.5..2.5 ms
(1..5 ms designed). The design's envelope would run the burst (8 packets a sample) for twice the samples: 740..3,700
per strike instead of 370..1,850, about +3k..15k packets per strike on the strike's blocks, the ones that set MBIRA's
worst block. Running the burst on sample pairs with its 44.1 kHz constants would give the design at the same cost
(as the buzz), with a pair variant of `mb_burst`.

Cost: the box +1 packet per group (16 a block), the buzz 8 packets fewer per sample pair. `harness/rate_mbira_test.c`
(in `make check`) checks RING 0 at C4 (tau 1.6 s), C6 (803 ms), the wah LFO (5 Hz) and the click's low-pass corner
over STRIKE in R246 units; on the 44.1 kHz constants it reads 801 ms, 606 ms, 9.97 Hz and twice the corner. `mbira_test.c` / `mbira_check.py` still drive the engine with
44.1 kHz increments and seconds.
