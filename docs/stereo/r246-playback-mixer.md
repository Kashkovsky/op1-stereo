# R246 tape playback and mixer path

Goal of the run: a flashable hundekraft 3.3.2 firmware for the original OP-1 (TE R246, Blackfin) with stereo tape
tracks and a stereo effect per tape track. This page maps R246's playback and mixer audio path far enough to choose
the hooks. It is read-only reverse engineering of R246 plus a read of hundekraft 3.3.2 (`ext/kennel`).

Labels: **verified** means checked in R246's bytes at the address given (SDRAM listing, or the readable part of the
L1 image). **Inferred** means taken from hundekraft's source or comments, or reasoned from partial code, and not
checked byte for byte here. Hundekraft had a fully decrypted L1 and an emulator. Many of its claims are corroborated
below, and none was contradicted.

## 0. Sources and method

- SDRAM code: `op1-patterns/build/r246/code.dis` (objdump of `sdram_01000000.bin`).
- L1 code is not in that listing. R246's L1 instruction image is the LDR block at file offset 0x206214 (header),
  data at 0x206224, destination 0xFFA00000, count 0xBFB4, flags CALLBACK|INDIRECT (verified with a block lister).
  The boot callback decrypts it. Extract the 0xBFB4 bytes and run
  `bfin-elf-objdump -D -b binary -m bfin --adjust-vma=0xFFA00000`.
- **The L1 image is only partly encrypted** (verified). The unit is the 8-byte block, and roughly 40 % of blocks are
  ciphertext. 1,992 of 6,134 blocks hold at least one ILLEGAL decode (32 %). The rate per routine is about the same:
  the callback 33 %, core_block_process 33 %, tape_play_mix 35 %, the resampler 50 %. The rest is plain Blackfin code
  at its final address. Identical plaintext blocks give identical ciphertext at different addresses (the
  CYCLES-stamp idiom at 0xFFA01D70, 0xFFA02790 and 0xFFA02DD8), so the cipher has no address tweak. This page does not
  try to break the cipher.
  To read a full routine, use what kennel already does at runtime. `kennel/kn_l1rt.c` reads and writes L1 through the
  DTEST registers. A dev build could dump 0xFFA00000..0xFFA0C000 from a running unit.
- Scratch scripts (not committed): an LDR block lister, a call/xref extractor (direct CALL/JUMP.L and
  `Pn.L/Pn.H` + `CALL (Pn)`), and a segment printer that marks lines in ciphertext blocks.

## 1. Audio interrupt and block chain

| Step | Address | What | Label |
|---|---|---|---|
| Install | 0x0191AB52 | `audio::init` (0x0191AB40): `R1 = 0xFFA04804; [0xFF80036C] = R1`. This sets the DMA callback | verified |
| Callback | 0xFFA04804 | Audio DMA callback (ISR side). kennel wraps it as `sm_audio_cb` through IMM_PATCHES 0x0191AB52 | verified (entry), inferred (ISR) |
| Block loop | 0xFFA0488A..0xFFA04A0C | Reads `[0xFF907860]`, runs one block per pass and jumps back to 0xFFA04886. `[P4+4] += 1` at 0xFFA04A06 is the block counter | verified (partly ciphertext) |
| Block | 0xFFA049E8 | `CALL 0xFFA017EC` core_block_process | verified |
| USB push | 0xFFA049EC..0xFFA04A04 | `R1 = 0xFF800F34`, `R0.L = 0x0E34`, `P1.H = 0x019E`, `CALL (P1)`. The target is `usb_audio::push_lr` 0x019E1B3C(l, r) | verified (P1.L in ciphertext; hundekraft L1_IMM_PATCHES 0xFFA049FC) |
| Muted push | 0xFFA04884 | `CALL (P1)` to push_interleaved 0x019E1A88 | inferred (hundekraft) |

**core_block_process 0xFFA017EC.** One instrument renders per block: synth or drums, chosen by play mode
`0xFF801038`. Game mode is dead code at 0xFFA01D60..0xFFA020A8, which STEFAN reuses. Order on the synth path:

1. **Tape playback.** `CALL 0xFFA067A8` (tape_play_mix, `LINK 0xBC`) at 0xFFA01ACA. Verified. It writes tape L / R
   into 0xFF800D34 / 0xFF800DB4 (int16[64]). Section 2 covers it.
2. **LFO / sequencer tick** 0x019C9D04. Its stock body is `P1 = 0x01DD591E; B[P1] = 0; RTS`, verified. Hundekraft
   says core_block_process calls it right after the tape playback and hooks it as `fr_snap` → `tp_decide`. Inferred
   (the L1 call site is in ciphertext).
3. **Synth render.** `CALL 0xFFA009A0` (voice loop, `LINK 0x44`) at 0xFFA02798. Verified. The loop calls engine
   vtable methods indirectly (`CALL (P2)` at 0xFFA00B04 / 0xFFA00CA0, `this` adjusted by `W[vt+0x10]`) and the T2
   envelope 0x01912128 at 0xFFA00B82. Verified. The iter engine's render slot is `vt+0x14` = 0x019B99D4 (vtable
   0x019103CC dump), verified.
4. **Decimate 2:1.** `CALL 0xFFA005D4` (core_decimate_2to1) at 0xFFA02888. Verified. The drum path calls it at
   0xFFA02456 and the game path at 0xFFA01EB4.
5. **Bus high-pass.** `P1 = 0x019674F8; CALL (P1)` at 0xFFA0288C..0xFFA02894, returning to 0xFFA02896. Verified.
   `core_bus_highpass` reads `0xFF801E50` and writes **mix_bus 0xFF800BB4, int16[64], mono** (verified at
   0x0196757C). kennel owns its 6-byte prologue (HOOKS 0x019674F8 → `kn_input_bus`, which runs the bus insert).
6. **Instrument FX (positions 0/1), mono.** `P0 = [obj]; P2 = [P0+0x14]; R0 = this + W[P0+0x10]; R1 = [SP+0x38]`
   (the bus); `CALL (P2)` at 0xFFA02B34, returning to 0xFFA02B36. Verified. The render slot is `vt+0x14` (8-byte
   vtable entries: mono filter vtable 0x01910C94 has 0x019E7934 at +0x14, verified). The FX-on byte test is at
   0xFFA02A3C..52 (synth) and 0xFFA02618..2E (drum), inferred from hundekraft.
7. **core_master_mix_stage** `CALL 0xFFA00E50` (`LINK 0x1C`) at 0xFFA02DB2. Verified. It covers:
   - loop 1 (LSETUP at 0xFFA00F2C). The mono mix_bus goes into tape L / R, scaled by the **selected** track's level
     `W[0xFF8018B4 + 2t]`, volume and pan (`0xFF801928`, `+8` = `0xFF801930`), and by the input level
     `W[0x01B4EF6E]`. It also keeps the record meter (`B[0xFF80103C]`, `W[0xFF802990 + 2t]`, selected track
     `[0xFF802964]` at 0xFFA00FE6). Verified addresses at 0xFFA00E68..0xFFA00EFC.
   - the metronome vector `P1 = 0x019DE548` at 0xFFA01018. Verified; kennel moves it to `l1v_metro`.
   - the master EQ, then 0xFFA01202: kennel's `l1_tramp_mfx` site, where R246 tests the master FX pointer
     0x01AAAD68 and on flag 0x01AAAC40 (`P0 = 0x01AAAC40` at 0xFFA01210). The 0xFFA01200 block is ciphertext, so
     this is inferred.
   - **master FX (position 2), stereo, in place on out_l16 / out_r16 = 0xFF800D34 / 0xFF800DB4.** The call is
     `P0 = [P1+0x14]; R1 = 0xFF800D34; R0 = this + W[P1+0x10]; CALL (P0)` at 0xFFA017C6..0xFFA017E6. Verified.
     Hundekraft's stereo wrapper vtable 0x01910CB4 holds the stock filter's stereo render 0x019E7EE4 at +0x14,
     verified by vtable dump.
   - master dynamics and the int32 output **0xFF800E34 (L) / 0xFF800F34 (R)**, 64 words each.
     core_block_process zeroes them at its start: a 128-count clear with `P0 = 0xFF800E34` and `P1.L = 0x0F34` at
     0xFFA01872..0xFFA01898. The output stage then works on them through I0 / I1 = 0xFF800E34 (32-bit loads at
     0xFFA013A0, setups at 0xFFA01394, 0xFFA0143A, 0xFFA01600 and 0xFFA016A2). Those addresses are verified. That the
     stage accumulates the final mix in place is inferred: the store targets are partly in ciphertext. push_lr reads
     both buffers as 32-bit words into the USB ring 0x01AAEB60 (512 frames × 8 bytes), verified at
     0x019E1B5A..0x019E1BDC. The codec DMA copy is inferred.
   - In Ear mode, (L+R)/2 overwrites mix_bus after the output stage for the sampler and the tape record. Inferred
     (`kn_input_ear.h`).
8. **Tape record.** `CALL 0xFFA06334` (tape_record_block, R0 = the bus `[SP+0x38]`) at 0xFFA02DCA. Verified. The
   second site 0xFFA0217A is ciphertext here; hundekraft lists its bytes `00e3dd20`.

Every stage is bracketed by R246's own profiler stamps: `CLI; R2 = CYCLES; R1 = CYCLES2; STI; [Px] = R2; [Px+4] = R1`.
There are 31 sites, for example 0xFFA01AC0 before tape_play_mix and 0xFFA02DBE / 0xFFA02DD6 around the master stage
and the record. Accumulators add the delta and bump a count at 0xFFA012D6..0xFFA012EA. Verified. Where the totals
live (a struct off `[FP+0x10]`) is inferred.

## 2. Tape track playback

- **Storage.** Each track is mono int16 (AIFC mono, `tapes.md`). The tape cache has 24 nodes × 4 tracks × 32768
  samples (one 64 KiB chunk per track per node). The node list is at 0x01B4EF3C. Chunks are loaded and written back
  only on the main loop: `tape_cache_io_step` 0x01A54710 (verified entry), with `yaffs_read` at 0x01A5478C and
  `yaffs_write` at 0x01A54842. The audio thread reads RAM only. Inferred, except the entry.
- **Per block, inside tape_play_mix 0xFFA067A8:**
  - **Track gains.** The loop at 0xFFA06D2E..0xFFA06D70 reads pan `I1 = 0xFF801930` and volume `I0 = 0xFF801928`,
    then does `R3.H = R3.H << 1 (S)` and `R2.H = R1.H - R3.L (NS)`. Verified. Hundekraft's formula:
    `L = vol × level × sat(2·sat(0x4000 − pan)) × W[0xFF802998 + 2t]`, R the same with `pan + 0x4000`. Muting
    ramps the level ×0x5000 per block (`0xFF8018B4 / BC / C4`). The level inputs `I1 = 0xFF802998`,
    `0xFF8018B4` and `I1 = 0xFF8018C4` are read at 0xFFA06968..0xFFA069A4, verified. The results sit in the frame:
    L[4] at FP−0x48 and R[4] at FP−0x40 (`tape/tm_l1.S`), inferred.
  - **Gather.** The loop head is at 0xFFA06E04 (`R0 = [SP + 0x68]`) and the exit at 0xFFA071DC (`R0 = [SP + 0x68]`).
    Both verified. Per track the code finds the cache node and the span (two spans at a loop wrap, plus a
    loop-crossfade pass, flag 0x018C17F4). N = `[SP + 0x38]` samples are read per block.
  - **Two MAC loops** add every track into **two int16 buffers at tape rate, 600 samples each: 0x01B5EF84 (feeds
    tape L) and 0x01B5F434 (feeds tape R).** The 600 samples follow from the buffers being 0x4B0 bytes apart. The
    L / R roles come from `usbtrack.c`.
    - Loop 1: `LSETUP … LC1 = P4 (= 4 tracks)` at 0xFFA07076. Per track there is a peak MAX at 0xFFA0709C (hooked by
      kennel), then gains `R0 = W[P1]; R2 = W[P1 + 8]; R3 = PACK(R0.L, R2.L)` at 0xFFA070A4..A8, then the MAC
      `R0.L = R2.H + R0.L (S) || W[I1++] = R0.H; W[I0++] = R0.L` at 0xFFA070D0..D8. Verified.
    - Loop 2: `LSETUP … LC0 = P2` at 0xFFA07148 and the same pattern through 0xFFA0716C. Its MAX is at 0xFFA0712C.
      Verified.
  - **Resample (varispeed and reverse).** `CALL 0xFFA06194` (tape_resample_read) at 0xFFA07250. Verified. Inside:
    coefficients `P2 = 0xFF802154` (16 taps × 64 phases), output `I2 = 0xFF800DB4`, source `P3.L = 0xEF84`, an outer
    `LSETUP LC1 = 64` and `A0 += R2.H * R6.L (W32)`. Verified at 0xFFA061A2..0xFFA06206. Position and increment are
    in 1/64 samples, and 64 is normal speed. A non-64 increment gives varispeed and a negative one gives reverse,
    over a buffer gathered forward (`usbtrack.c` TR_SPAN and the tp_check coverage counters). There is a gain ramp
    from `W[0xFF8029DC]`. Inferred, except the addresses.
- **Format.** Everything is int16 with Q15 saturating arithmetic; no float anywhere on this path. **R246 has no
  per-track buffer after resampling.** Tracks exist one at a time only inside the gather loops, at tape rate, already
  multiplied by their L / R gains. Kennel's takeover creates per-track buffers: `tr_pair` (tape rate) and
  `tr_out[4][64]` (44.1 kHz, pre-fader). Verified by reading the code.

## 3. Mixer

- **Per track.** Volume 0xFF801928[4], pan 0xFF801930[4], level 0xFF8018B4[4], mute fade 0xFF8018C4[4]
  (`Core::update_mutes` 0x01967ED0), and the factor `0xFF802998[4]`. All read in tape_play_mix, verified (section 2).
  **There is no per-track EQ.** The only EQ is the master EQ in the output stage. This is inferred from kennel's
  naming and from the absence of any per-track filter in the readable gain and MAC code.
- **Where 4 mono tracks become L/R.** In the MAC loops, before resampling. Each track is multiplied by gL and gR and
  summed into the two 600-sample buffers (0xFFA0707A..0xFFA0716C). The pan law is balance, not constant power: at
  centre both gains clamp to 0x7FFF, so a centred track is full in both channels. Inferred from the formula.
- **Live input.**
  - The instrument (synth or drum) is the mono mix_bus 0xFF800BB4. core_master_mix_stage loop 1 adds it to tape L / R
    at the **selected track's** volume, level and pan × `0x01B4EF6E`. That is how the take is monitored as if it were
    already on the armed track. Verified addresses (section 1, step 7). tape_record_block then records the bus
    (mono) into the selected track's cache node. It skips unloaded nodes at 0xFFA0657E (inferred).
  - External input (mic / line / USB) is `input_mono_buf 0xFF800CB4`. When `[SP+0x34]` (has-input) is set, it is
    added halved into the dry monitor at 0xFFA020C2..0xFFA02112, and added again after the output stage into what
    the tape records at 0xFFA02122..0xFFA02158. Verified: `I0 = 0xFF800CB4`, `R0 = R0 >>> 1 (V)`,
    `R0 = R0 +|+ R1 (S)`.
- **Hook range for a per-track insert (mono in, stereo out).**
  - In R246's own code the only per-track signal is inside the gather MAC, 0xFFA0707A..0xFFA070E0 and
    0xFFA07148..0xFFA0716C. That point is **unsuitable**. It runs at tape rate with a variable N (about
    64 × speed + 16), splits a track into two spans at loop wraps and crossfades, and resampling follows it. Insert
    state would see speed changes and seams.
  - **Best hook: kennel's tape-mix takeover, after the per-track resampler.** The function is `tp_resample()` in
    `ext/kennel/synth_sdk/screens/usbtrack.c`, fast path (`tp_fast`), between `tp_gather(...)` and
    `tp_mix(TP_L, TP_R)`. That is where `kn_tape_run(tr_out, tm_g, 0)` runs the mono tape strips today. At that point
    the tracks are `tr_out[t][64]`, int16, 44.1 kHz, post-varispeed and pre-fader, with gains `tm_g` (L 0..3,
    R 4..7). A stereo insert writes `trL[t][64]` and `trR[t][64]`, and a stereo `tp_mix` sums
    `L += gL[t]·trL[t]` and `R += gR[t]·trR[t]` into 0xFF800D34 / 0xFF800DB4.
  - The R246 entry points stay the same, so no new patch site is needed:
    - L1_CALLS 0xFFA0619A: the resampler prologue → `_l1_rs_probe` → `_tp_probe` → `tp_resample`, then R246's
      epilogue. Plaintext tail `80ff0ae154214ae180ff` at 0xFFA061A0, verified.
    - L1_PCCALLS 0xFFA0709C / 0xFFA0712C: the per-track MAX, now a trampoline that logs `{src, dest, track, N}` and
      sets CC so R246's MAC is skipped.
    - `tp_decide` from `fr_snap` (hook 0x019C9D04) chooses the path for the next block.
  - The STEFAN path (`tape/tm.c` `tm_block`) calls the same insert on its own heads and needs the same change.
- **Gap to close.** Live monitoring of the armed track bypasses any track insert, because it enters L / R in
  core_master_mix_stage loop 1, not through `tr_out`. Hearing the track's effect while recording needs a second
  site: kennel's existing bus insert (mono, positions 0/1) or a new hook around 0xFFA00F2C..0xFFA00F86. Inferred.

## 4. CPU budget

- **Block.** 64 frames at 44.1 kHz = 1.451 ms = **580,499 cycles at 400 MHz** (`kennel/kn_input.c`
  `kn_audio_block_cycles`; `dispatcher.c` comment; `slot-calibration.md` says 580,525).
- **Owner's slots** for the worst block on sysmon page 7: REST 35 %, synth 35 %, each FX 12 % (three positions),
  **headroom 6 %** (`docs/slot-calibration.md`). No slot exists for tape-track effects.
- **Enforcement.** `dispatcher.c` `cycles_now()` times every plugin render. BUDGET_SYNTH 387,000 and BUDGET_FX
  193,000 cycles; 64 consecutive overruns mute the plugin. `kn_audio_end` → `kn_shed` (soft shedding) →
  `kn_bypass_tick` (whole-block overload).
- **Measuring tools.**
  - `screens/sysmon_core.c` `sm_audio_cb` gives busy cycles per block and the worst block's split (`sm_cy[SMC_*]`).
    `sm_fx_calls` counts FX renders.
  - `usbtrack.c` probes the tape mix (`tp_cyc / tp_nblk`) and the tape insert (`kn_tape_cyc`, `kn_tape_cy_max`).
  - Emulator and model tools: `tools/firmware/perf_calls.py` (emulator packets, relative only), `perf_mem.py`
    (cache-stall model), `perf_run.py`, `perf_scan.py` (static helper scan). `harness/slot_budget.py` and bcore
    `*_check.py` are referenced but not in this tree.
- **Known costs.**

  | Item | Cost | Source |
  |---|---|---|
  | Mono 5-stage strip, one bus | 2.9–3.4 % cold | `plugins/strip` README |
  | Stereo master strip | 4.6–5.1 % | same |
  | Master + synth strips together | 7.7–8.6 % | same |
  | Tape strips | capped at 2 ON at once | same |
  | Father reverb (mono) | about 19 % of a unit block; target ≤ 8 % | `father-redesign.md` |
  | R246 resampler | about 50 instructions per output pair | `tr_rs.S` |
  | R246 mix | 5 instructions per sample | `tr_rs.S` |
  | kennel `tr_rs_pair` | 16 + about 12 cycles per output pair (2 tracks) | `tr_rs.S` |

  On the unit, cold SDRAM data traffic dominates. The D-cache does not allocate on a write miss (`father-redesign.md`).
- **Headroom (inferred estimate, not measured).**
  - Resampling 4 tracks one by one costs about 3.6k cycles (0.6 %). Stereo tracks double that, about 7.2k (1.2 %).
  - Four stereo strip-class inserts would cost about 18–20 %, against 6 % headroom. Four delay or reverb-class
    stereo effects cannot fit next to a full synth and three FX.
  - Per-track stereo effects need a hard cap (as the tape strips have), light DSP, or a budget taken from the idle
    FX and synth slots.
  - A unit reading of `tp_cyc` with all four tracks playing is the first measurement to take.

## 5. How hundekraft hooks R246

- **SDRAM code (plain LDR blocks).**
  - `make_firmware.py` HOOKS maps `addr → (label, original bytes)`.
  - `hook.S` puts one instruction (`CALL` / `JUMP.L`, plus `NOP` padding) in `.section .hook_<label>`. `link.ld`
    places that section at the R246 address (`.hook_x ADDR : { KEEP(*(.hook_x)) }`), so the linker encodes the
    pc-relative target.
  - The build asserts the same length and checks the original bytes before `ldr_poke` writes them. `ldr_poke` skips
    FILL, IGNORE and CALLBACK blocks.
  - Reach: CALL / JUMP.L pcrel24 is ±16 MiB. R246 SDRAM code (0x01900000..0x01B00000) reaches the core window
    0x01E00000..0x01EC0000. Plugins in heap 0 are further away and go through call stubs (`kn_load.h`).
  - Other kinds: vtable SLOTS (data pokes) and IMM_PATCHES (a 32-bit `Rx.L / Rx.H` pair).
- **L1 code (encrypted in the LDR).**
  - `KN_L1_RUNTIME` (the default) leaves the LDR as TE built it. `kennel/kn_l1rt.c` writes the pokes at boot through
    DTEST, from the hooked `CALL db2::open` at 0x019F02E0, before `audio::init` starts the callback.
  - It is all or nothing. The original bytes of every 8-byte block are compared first. Nothing is written once R246's
    block counter has moved, and every written block is read back.
  - Kinds:
    - `CALL`: up to 16 bytes replaced by `P1.L / P1.H = sym; CALL (P1); NOP…`. The target must redo the replaced
      instructions and keep the registers R246 needs.
    - `PCCALL`: a 4-byte `CALL pcrel24` to a trampoline in the free end of L1.
    - `IMM_LO / IMM_HI`.
  - The old LDR-mode path replays encrypted byte differences from `l1_patches.json` and needs a private tool.
- **Limits.**
  - L1 code space: the free end 0xFFA0BFB4..0xFFA0C000 is 76 B and holds the three trampolines. The game-mode range
    0xFFA01D60..0xFFA020A8 is 840 B, used by STEFAN only while it is on. The decimator room at 0xFFA005D4 is 176 B
    and is replaced by `kn_dec_l1.S`. The strip README counts 452 B of L1 code free.
  - Hot code therefore runs from SDRAM. The new per-track stereo code belongs in the core's `.text.kn_audio`
    (`kn_mem.h`).
  - A poke written while audio runs must sit inside one 8-byte DTEST block. A pcrel24 CALL from L1 cannot reach SDRAM
    and needs a trampoline or a `P1` load.
  - The L1 data pool for plugins: synth 8,192 B, FX 8,320 B, master FX 4,160 B, drum 512 B (`PLUGIN_GUIDE.md`).
  - `check_collisions()` rejects overlapping patch ranges.
- **For this project.** The per-track stereo insert needs no new R246 patch. It extends the takeover and STEFAN
  mixing in kennel C (`usbtrack.c` `tp_resample` / `tp_mix` / `kn_tape_run`, `op1_bus.h` `op1_tape_blk`, `tape/tm.c`).
  New L1 sites (stereo record, monitor insert) need original bytes from a decrypted view. Get them with a DTEST dump
  on a unit; the LDR copy is about 40 % ciphertext.
