# R246 tape record path and storage

Read-only reverse engineering of R246 (TE firmware 246, original OP-1) for stereo tape tracks in hundekraft 3.3.2.
Date 2026-12-09. Playback and the mixer are in `docs/stereo/r246-playback-mixer.md` (another run).

Labels on each claim:

- **[verified]** means the disassembly at the address in `op1-patterns/build/r246/code.dis` shows it.
- **[l1]** means the disassembly of an L1 dump taken from a running unit shows it (`l1-dump.md`). Those addresses
  (`0xFFA0xxxx`) are not in `code.dis`, because the LDR carries them encrypted.
- **[hundekraft]** means hundekraft's source states it and this run did not re-check it.
- **[inferred]** means a conclusion from the evidence around it.

The scripts behind the counts are in this run's scratch directory and are not committed. `dis.py` gives
disassembly, callers, callees, and constant references. `consts.py` resolves constants that R246 builds from two
register halves. `scan.py` flags chunk and byte math per function. `dataref.py` finds addresses used as data.
`layout.py` computes the image budget per option. Each one reads `code.dis` or `sdram_01000000.bin` and writes
nothing.

## Summary

- R246 records one mono signal into one track per take. The source is the instrument bus `0xFF800BB4` after the
  instrument's mono FX, plus the selected input folded to one channel.
- The per-sample record write and the 4-track playback gather run in L1 code, which the LDR carries encrypted. An L1
  dump from a running unit (`l1-dump.md`) gives the plaintext, and the sections below are read from it. The record
  routine's only per-track input is the selected track `W[0xFF802964]`, so it can be run once per lane of a stereo
  pair if the seven words and 36 bytes it keeps between calls are put back in between (the table in section 1).
  That is what `kennel/kn_rec.c` does.
- The external input is stereo all the way to R246's own fold, which is a saturating sum of the codec's two
  channels. The bus therefore carries the input's mid, and a stereo take can recover each side by adding plus or
  minus half the difference.
- The tape cache is 24 nodes. Each node holds one chunk of all four tracks, 4 lanes of 64 KiB, so 6 MiB of heap 0.
  No free region of another 6 MiB exists, so a stereo layout must keep 64 KiB lanes.
- File offsets come from the FAT at mount time. The mono frame size lives in 29 shift and byte sites in six cache and
  edit functions, in 38 tape-length constants, and in four AIFC checks that demand one channel.
- Recommendation: linked track pairs first (option a). They change no storage, no cache, and no R246 SDRAM function.
  If true stereo tracks are needed later, use full-length stereo track files (option c) on tapes 2..4 only. Option c
  fits the existing 384 MiB image and keeps every frame position and length constant unchanged. Avoid option b.

## 1. Record path

### What is recorded

- **[hundekraft]** The recorded bus is `mix_bus` `0xFF800BB4`, 64 int16 samples per block
  (`tape/tm.c` `BUS`, `screens/fxroute.c` "synth_mix_bus: recorded after Core_mix_master").
- **[hundekraft]** The chain into the bus is voices, decimator, `core_bus_highpass`, kennel's engine sum block and
  bus insert, then the instrument's mono FX (FX object `0x01AAAD60[pos]`, `kennel/kn_bus.c`). The FX renders in
  place, so the take includes the synth or drum FX.
- **[hundekraft]** `Core_mix_master` adds the bus to tape out L and R (`0xFF800D34`, `0xFF800DB4`) with the
  instrument's pan. `tape_record_block` reads the bus after that, so the pan never reaches the take.
- **[hundekraft]** The selected input (mic, line, radio, USB) is mono in `input_mono_buf` `0xFF800CB4`. It is added
  to what the tape records after the output stage, gated by the has-input local read at `0xFFA0211A`
  (`docs/feature-hooks.md`, `kennel/kn_input.c`).
- **[l1]** That local, `[SP + 0x34]` of `core_block_process`, is not a flag: it is the pointer to this block's
  stereo input frames, or 0 when there is no input. It is written at `0xFFA01A04` (0), `0xFFA01AA4` and
  `0xFFA030CA`. Both record call sites read it, the second one four instructions before the record call.
- **[hundekraft]** The master FX, master EQ, and the metronome are not recorded. `fxroute.c` calls the stereo master
  output "not recorded: stock".
- **[inferred]** The instrument's L and R are never summed to mono for a take, because the record source is mono
  before any stereo signal exists. Stereo exists only in tape out L and R and the master output.

### The external input is stereo until R246 folds it

All **[l1]** except where labelled.

- The codec's receive buffers are two 512-byte halves in L1 data A, `0xFF800370` and `0xFF800570`, written by DMA2
  and handed to the audio callback as its second argument. The layout is 64 frames of two int32 words, left at
  `+0` and right at `+4`, with the sample in the top bits. USB audio in has the same layout in its own buffer
  `0x01AB2E2C`.
- The input source `[0xFF8010B4]` (0 mic, 1 line, 2 radio, 3 USB) picks the buffer: source 3 swaps in the USB one.
  There are two fold loops and both are a plain saturating **sum**, never an average: `0xFFA030E4` for line, radio
  and USB, and `0xFFA01A86` for the mic with the 10 dB preamp step, which first scales each channel by about 3.18
  (`+10 dB`) and then sums. The result is the top 16 bits of the sum, stored to `0xFF800CB4`.
- The mono buffer reaches the recorded bus at two places, both before the record calls. For line, radio and USB
  (and for the mic while `B[0x018B621D]` is set) the monitor add at `0xFFA020E0` adds **half** of it,
  `bus[i] += input_mono[i] >> 1`, so the bus carries the input's mid, `(L + R) / 2`. For the mic with
  `B[0x018B621D]` clear, the add at `0xFFA02140` runs after the output stage and adds it **whole**. Both are gated
  on the input pointer being non-zero and the input mode `[0xFF8010B0]` being 0.
- The output stage does not write the bus, so whatever was added is still there when the record routine reads it.
- There is no high-pass, limiter or filter in R246's input path. `0x01967614` is a meter only. The only gain is the
  mic's, applied per channel before the sum, so splitting the two channels apart cannot double any processing.
- **[inferred]** The mic is one codec channel. In an idle dump with the mic selected, channel 1 sits near DC with
  about a tenth of channel 0's excursion. That is consistent but not proof, and the design does not rely on it: the
  mic is never split (`stereo-pairs.md`).
- The input's own stereo is therefore available at the record call, in the frames the input pointer names, and
  nothing in the audio path overwrites them during the block. `0xFF800CB4` is already folded, and tape out L and R
  (`0xFF800D34`, `0xFF800DB4`) are post-pan and contain tape playback, so neither is a take source.
- **[hundekraft]** The record meter is `W[0xFF801084]`, the block peak of `|bus x tape level W[0x01B4EF6E]|`, added
  to the selected track's meter `W[0xFF802990 + 2t]` (`fxroute.c`).

### The per-block write

`tape_record_block` is L1 `0xFFA06334..0xFFA067A6`; the next routine starts at `0xFFA067A8`. **[l1]** Its one
argument is a pointer to 64 int16 bus samples. Two sites call it, both in `core_block_process` `0xFFA017EC`, each
loading the argument from the same local that holds `0xFF800BB4`: `0xFFA0217A` on the render tail and `0xFFA02DCA`
on the no-render early-out (which fills the bus with a constant instead of rendering). Both sites decode to
`CALL 0xFFA06334`, which confirms the address `tape/tm_on.c` pokes. The bus is loaded from `[SP + 0x38]`, not
`[SP + 0x68]` as this page said before: `[SP + 0x68]` belongs to the gather head in `tape_play_mix`, STEFAN's other
poke. Both sites sit between `CALL 0xFFA00E50` (the output stage) and a cycle-counter pair that only keeps
statistics, with no budget test and no panic.

The routine has five stages. All of this is **[l1]**.

1. **Direction.** The signed rate `[0xFF802968]`, negated when both `B[0xFF802988]` and `B[0xFF802989]` are set, is
   the direction. `[0x018C17E0]` latches `+0x800` forward or `-0x800` in reverse; when it changes, the written
   position `[0xFF80298C]` is reset to the head minus the new latch.
2. **The range.** The head `[0xFF802974]` is a sample position with 6 fractional bits. The block writes the samples
   from `[0xFF80298C] >> 6` to `(head - latch) >> 6`; the count is their difference, negative in reverse. A count of
   zero returns at once. The take-started byte `B[0x018C17D8]` and the run state `[0xFF802960]` pick one of four
   entries: continue, a take's first block (reset the extent with `0x01A54C1C`, seed it with `0x01A54BB4`, gain
   target `W[0xFF8029E0] = 0x7FFF`, record node `[0x018C17EC] = 0`, started = 1), the stop block (gain target 0,
   started = 0, then write one more block as a fade-out), or idle (return).
3. **Gain ramp.** At entry the routine copies `W[0xFF8029E0]` into `W[0xFF8029E2]`, so the pair holds the previous
   and the current gain target. `W[0xFF8029DC]` and `W[0xFF8029DE]` are the same kind of pair for the tape level
   (the transport copies current to previous each tick at `0xFFA06886`). The block's gain goes linearly from
   `W[0xFF8029DC] * W[0xFF8029E2]` to `W[0xFF8029DE] * W[0xFF8029E0]` over the 64 samples, which is what makes a
   take fade in on its first block and out on its stop block. The scaled samples go to a 64-sample buffer at
   `0xFF802A18`. Before writing them, the routine copies the last 18 samples of that buffer (36 bytes from
   `0xFF802A74`) down to `0xFF8029F4`, so the buffer is the tail of an 82-sample window.
4. **Resample.** `0xFFA06248(count, step)` is a 16-tap, 64-phase polyphase FIR. Its window base is `0xFF8029E4` plus
   `(phase >> 6) * 2`, its coefficients are at `0xFF802154` with a row stride of `0x80` (16 rows of 64 phases,
   `coef[tap][63 - frac]`), and it scales by the tape level `W[0x01B4EF6E]`. The phase accumulator is
   `[0x018C17DC]`; the caller first subtracts `0x1000` from it (the window shifted by 64 samples) and asks
   `__divsi3` `0x01AA47AC` for `(0x1280 - phase) / count`, so the phase always ends near `0x1280` and the step is
   `0x1000 / count` in 1/64-sample units. `count` samples go to a 600-int16 scratch buffer at `0x01B5F8F4`.
   `0x01A55260` and `0x01A5529C` register both buffers with their sizes (82 and 600 int16), which **[verified]**
   fixes the window at `0xFF8029F4..0xFF802A97` and the output at `0x01B5F8F4..0x01B5FDA3`. In steady state the
   phase index runs about 10 to 74, so the 16 taps span exactly `0xFF8029F8..0xFF802A96`: the window has no
   headroom. The resampler asserts `0 <= count <= 600` (`tape_c.cpp:428` and `:429` through the assert handler
   `0x01919AA8`, which freezes the unit on the crash screen), so a wrong write position is a hard freeze, not a
   glitch.
5. **The lane write.** For each resampled sample the routine walks the tape position forward (also in reverse: the
   audio is consumed back to front, the positions always rise), wraps it at the loop points `0x01B4EF34` and
   `0x01B4EF38` while `B[0x018C17F4]` is set, keeps the chunk's node in `[0x018C17EC]` (`0x01A54D5C` looks one up
   when it is 0), and adds the sample into lane `W[0xFF802964]` of that node with a saturating 16-bit add at
   `data + (t << 16) + (pos - node[+0xC]) * 2`. It sets the node's flush request (`+2 = 1`) both at entry and when
   the position leaves the chunk, and its lane bit (`W[+4] |= 1 << t`). A node that is not loaded is skipped and its
   part of the block dropped. `0x01A54BB4` widens the take's extent. The epilogue calls `0x01A53F7C(min, max,
   1 << t)`, which only sets seam-rebuild masks (`W[0x018C17F0]`, `W[0x018C17F2]`) and writes no audio, and leaves
   `[0xFF80298C]` at the end of the range.

**[l1]** The selected track `W[0xFF802964]` is the routine's only per-track input. Nothing else in it depends on
which track is recorded. `tape/tm.c` `tm_record` reimplements these rules for STEFAN and writes R246's nodes the
same way.

### State the routine keeps between calls

All **[l1]**, and the reason a second call per block is possible at all. Nothing else that the routine or its
callees write is read on a later call.

| Address | Width | What it holds | Needs putting back before a second call |
|---|---|---|---|
| `[0xFF80298C]` | 32 | the position already written, 1/64-sample units | **yes.** The epilogue leaves it at the end of the range, so a second call computes a count of 0 and writes nothing |
| `B[0x018C17D8]` | 8 | take started | **yes.** It picks the entry, so the take's first and last block would differ between the lanes |
| `W[0xFF8029E0]` | 16 | the gain ramp's end | **yes**, for the same two blocks: the second lane would start at full gain (a click) or lose its fade-out |
| `W[0xFF8029E2]` | 16 | the gain ramp's start | no: `0xFFA06380`..`0xFFA0638C` writes it from `W[0xFF8029E0]` at the entry, before the routine looks at anything else, so putting the end back puts the start back |
| `[0x018C17DC]` | 32 | the resampler phase | **yes.** It ends within `count - 1` of `0x1280`, so without it the two lanes drift up to a sample apart, differently each block |
| `[0x018C17E0]` | 32 | the direction latch | **yes**, so a direction change resets the written position for both lanes |
| `[0x018C17EC]` | 32 | the record node | **for cost, not for correctness.** The per-sample loop checks the offset against the chunk and looks a node up again when it is out of range, so a stale node costs a 24-node walk in the audio ISR and a needless flush request (a 64 KiB write-back of audio that did not change), and writes nothing wrong |
| `0xFF802A74..0xFF802A97` | 36 | the 18 samples the next block's filter window starts from | **yes, per lane.** The first call leaves its own channel there, so the second lane's window would start with the first lane's audio: crosstalk in the first samples of every block |
| `0xFF8029E4`, `0xFF8029E8` | 32 each | the take's extent, through `0x01A54BB4` | no: it only widens a min and a max, so the same range twice is the same result |
| `W[0x018C17F0]`, `W[0x018C17F2]` | 16 each | seam rebuild masks, through `0x01A53F7C` | no: setting a bit twice is the same state |
| node `+2`, `W[node + 4]` | 8, 16 | flush request, dirty lane mask | no: the two lanes set different bits of the same word |
| `0x01B5F8F4` | 600 int16 | the resampler's output | no: write-only scratch, rewritten up to `count` each call |
| the caller's `[SP + 0]..[SP + 0xB]` | 12 | the routine's own three locals live in its caller's argument area | no, but any caller must reserve those 12 bytes, as `core_block_process` does |

- **[l1]** The lane audio itself is an overdub, `sat16(old + new)`. Two calls with the same selected track would
  record the take twice into one lane. `W[0xFF802964]` is the one thing that must change between them.
- **[l1]** `0x01AA47AC` is `__divsi3`: a leaf, no memory access, re-entrant.
- **[l1]** `0xFF802A98` belongs to other code, so the window must never be treated as 83 samples.
- **[l1]** Outside the routine, `[0x018C17E0]` and `[0xFF80298C]` are also written by the transport's locate handler
  (`0xFFA06854`, `0xFFA06870`), which is not in an audio block that records.
- **[verified]** No SDRAM code calls the following functions, and no table holds their addresses (`dataref.py`).
  **[inferred]** L1 calls them.
  - `0x01A54BB4` widens the take's extent.
  - `0x01A54C3C`, `0x01A54C68`, and `0x01A54C94` compare the head with the loop points.
  - `0x01A54D5C` is the chunk lookup.
  - `0x01A54284` builds the loop seams.
  - `0x01915608` is the album's audio block.
- **[verified]** `0x01A54BB4` widens the take's extent only while `B[0xFF8029EC]` is 1. It keeps the minimum in
  `0xFF8029E4` and the maximum in `0xFF8029E8`. `0x01A54C1C` sets them to `0x7FFFFFFF` and `0x80000000`. `set_mode`
  calls `0x01A54C1C`, and **[hundekraft]** L1 calls it too.

### Start, stop, overdub, and punch

`TapeController::set_mode` `0x01A581F4` **[verified]**:

- Tape state `0x018C17D4` 4, 5, 7, or 8 takes the record branch (`0x01A5845C`). If the run is not yet 1, it calls
  `0x01A54C1C` and `0x01A53EC8(1)`, which sets `0xFF8029EC`. Then it sets run `0xFF802960` to 1. Speed comes from `0x01A54F20`, a 37-entry
  semitone table at `0x0106B1B4` indexed by `W[0x01B4EF6C] >>> 10`. The sign comes from direction `0x018C17D0`. The
  result goes to `0xFF8029D0`.
- States 9 and 10 take the play branch (run 2). States 0, 1, 2, 3, and 6 stop.
- Every branch that leaves run 1 sleeps 2 ms (`0x0193E5C0`) and reads the extent (`0x01A53EA8`). If stop is
  greater than start, it builds a clip with `0x0195C078(&clip, track W[0xFF802964], start, stop)` and adds it with
  `tape_clips_add` `0x0195CCEC`. The five add sites are `0x01A5828A`, `0x01A5830C`, `0x01A5838E`, `0x01A58432`,
  and `0x01A5857E`. Then it clears the flag with `0x01A53EC8(0)` and resets the extent.
- One take writes one track, the selected track `0xFF802964`, and makes one clip.
- **[hundekraft]** A take is always an overdub. The new signal adds to what the lane holds (`tape/punch.c`: "OP-1
  recording adds"). R246 has no replace mode. A clean take needs a lift or an erase first.
- **[hundekraft]** A manual punch is REC held while playing: state 10 goes to 5 and back. Each punch-out is a
  `set_mode` record end, so each punch makes its own clip. Count-in and quantized punch are kennel features
  (`tape/countin.c`, `tape/punch.c`) built on the same states and on the record node's gain target `0xFF8029E0`.

## 2. Tape cache

### Structure

`tape_cache_init` `0x01A54168` **[verified]** runs once from `0x019D7BBC` at tape open. That caller then stores the
image descriptor `0x018C180C` into the cache with `tape_set_file_handle` `0x01A5404C`.

| Item | Address | Contents |
|---|---|---|
| Cache control | `0x01B4EF3C` | `+0` head (most recently used), `+4` tail, `+8` file descriptor (`0x01B4EF44`), `+0xC` chunk table (`0x01B4EF48`) |
| Chunk table | malloc `0x794` | 485 words, chunk index to node, cleared at init (`0x01A54220` loop of `0x1E4`) |
| Node | `0x1C` bytes each, 24 nodes (`0x01A541FE` compares with `0x18`) | `+0` loaded, `+1` io_step's argument during a load (nonzero keeps the node unloaded), `+2` flush request, `W[+4]` dirty lane mask, `W[+6]` chunk (`-1` none), `W[+8]` index, `+0xC` first sample (`chunk << 15`), `+0x10` data, `+0x14` next, `+0x18` previous |
| Node data | malloc `0x40000` per node | 4 lanes of `0x10000` bytes, lane `t` at `data + t * 0x10000` |
| Loop seam buffers | `0x01B4EF7C..0x01B4EF88` | 4 x `0x4A4` bytes (`0x01A54124`), seam length `0x129` = 297 samples (`0x01A53F7C`) |
| Zero buffer | `0x01B4EF8C`, 64 KiB, BSS | the source of lift's and erase's zero writes |

- **[verified]** A chunk is 32768 samples, or 64 KiB per lane. A track is 485 chunks (`0x1E5`), `0xF28000` samples.
- **[verified]** `0x01A9F348` is `heap_malloc(0, size)`. It sets `R0 = 0` and calls `0x01AA0318`. All node data
  comes from heap 0. That is 6 MiB, plus 1.9 KiB for the chunk table and 4.6 KiB for the seams.

### Read-ahead

`tape_c` chunk lookup `0x01A54D5C(pos, &dir)` **[verified]**, called from the L1 tape tick:

- The chunk is `pos >> 15`. The lookup walks the list, moves the hit to the head, and returns the node.
- With the loop on (`B[0xFF8029C7]`), it touches the chunks around loop in `0x01B4EF34`, loop out `0x01B4EF38`, and
  the loop position `0xFF8029D4`, each with its neighbours.
- Forward, it touches `c - 1`, then `c + 5` down to `c + 1`. Reverse, it touches `c + 1`, then `c - 5` up to `c - 1`.
  The window is 5 chunks ahead and 1 behind. That is 3.7 s at 1x and 0.46 s at the 8x wind speed.
- `touch_chunk` `0x01A54CD4(c)` refuses `c` outside 0..484. A hit moves to the head. A miss takes the tail node
  (`0x01A53E40`), unmaps its old chunk, and stores `+6 = c` and `+0xC = c << 15`. It clears `+0`, `+1`, `+2`, and
  `W[+4]` without a write. A modified node that reaches the tail loses its unsaved lanes. kennel's tail guard in
  `kennel/kn_tape.c` exists for this.
- `touch_chunk` has 22 SDRAM call sites, all inside the lookup.

### Load and write-back

`tape_cache_io_step` `0x01A54710` **[verified]** runs on the main loop from `CALL 0x019F0A24` (`service(0)`) and, at
power-off, from `CALL 0x019F0BE2` (`service(1)`). It handles one node per call, in most-recently-used order:

- A node with a flush request clears it. For each dirty lane `t` it clears the bit, seeks to
  `0x018C1810[t] + (chunk << 16)`, and writes 64 KiB from `data + t * 0x10000` (`CALL yaffs_write` at `0x01A54842`).
- A node that is not loaded gets 4 reads of 64 KiB, one per lane (`0x01A5477C` seek, `0x01A5478C` read). It is
  marked loaded only if `+6` still names the chunk that was read.
- All four lanes of a chunk always load together. Writes go per dirty lane.
- **[hundekraft]** kennel adds held saves (the record node is saved at most once a second), the tail guard, a stable
  64 KiB copy for each write, `op1_tape_flush`, and the write and drained events (`kennel/kn_tape.c`).

### SDRAM in use and free

These numbers are from `synth_sdk/kn_mem.h` and hundekraft's emulator measurements, not from this run.

| Range | Owner | Free for a stereo cache |
|---|---|---|
| Heap 0, `0x00000100..0x00FFFFFC` | R246 heap, tape cache 6 MiB, kennel arena up to 6 MiB, TE area 512 KiB, FX fast leases 672 KiB, STEFAN 1 or 2 MiB while on | About 2.49 MB free at the main screen with a 5 MiB arena. About 1.3 MB in disk mode with 6 MiB. |
| `0x01000000..0x01E00000` | R246 image and BSS, album ring `0x01B61148` (256 KiB) | none |
| `0x01E00000..0x02000000` | kennel core, `.bss`, `.farbss` | none |
| `0x02040000..0x027FFB03` | R246 BSS, clipboard slots `0x02040000`, samples from `0x02040010` (`0x3C8FE8` samples, 7.6 MiB) | none |
| `0x02800000..0x02980000` | tape undo (`undo.knl`) | none |
| `0x02980000..0x02C00000` | fixed arena or the cold tier | 2.5 MiB, used by cold-tier files |
| `0x02C00000..0x03000000` | pool: 3 FX leases of 1 MiB, 1 MiB declared buffers | none |
| `0x03000000..0x04000000` | R246 DMA page and heap 1 | not mapped by kennel |

**[inferred]** A cache with 128 KiB lanes needs 12 MiB, and no region has the extra 6 MiB. A stereo layout must keep
64 KiB lanes, which hold 16384 stereo frames. The alternative is fewer nodes and a shorter read-ahead.

## 3. Storage

### The image

- **[hundekraft]** `kennel/kn_tapes.c` writes the same image R246 makes: FAT16, 8 KiB clusters, FATs at `0x1000`
  and `0x19000` (`0x18000` bytes each, 49152 entries), data from `0x35000`, image size `0x18000000` (384 MiB).
- **[hundekraft]** `/TAPE/track_1.aif` to `track_4.aif` are mono, `0xF28000` frames, 31,785,072 bytes with the `0x70` byte header.
- **[hundekraft]** `/ALBUM/side_a.aif` and `side_b.aif` are stereo, `0xF23FA0` frames, 63,504,112 bytes.
- **[hundekraft]** The AIFC files are 16-bit little-endian PCM (`sowt`) at 44.1 kHz. The last used cluster is 31031.

### Data offsets

`tape_image_mount_and_index` `0x01996F38` **[verified]**:

- For each track path in the table at `0x018D9EAC` (stride `0x18`), `0x01997C58(path)` returns the byte offset of
  the audio in the image (FatFs open, first cluster, header). The results go to `0x018C1810[0..3]` (`0x019970B6`).
- The album sides go to `0xFF9002C0` and `0xFF9002C4` (`0x019970DA`, `0x019970F0`).
- **[inferred]** No offset is a constant. A different file layout needs no change to offset code, provided each file
  is contiguous. The defragmenter in the same mount check makes the files contiguous.

### Checks that demand mono track files

| Function | What it checks | On mismatch |
|---|---|---|
| `0x019985D4` (mount check, also from recreate `0x01996E04` and `0x019971B0`) | frames `0xF28000` (built as `W[SP + 0x3E] = 0xF2`, `W[SP + 0x3C] = 0x8000`), 16 bits, 1 channel, 44.1 kHz | `tape_clips_remove_channel` `0x0195D688`, then `aifc_create_zero_file` `0x01998228(path, 0xF28000, 1)` |
| `0x0199875C` (album) | `0x01998228(path, 0xF23FA0, 2)` on a bad side | the side is made again |
| `0x01996530` boot sync after disk mode | `0x01997CEC(path, frames, 1)` for tracks at `0x01996A6A` and `0x01996D70`. `(0xF23FA0, 2)` for the album at `0x01996CFA` | a track file the sync cannot update is deleted and its clips removed (`0x01996B46..0x01996B6C`, "Failed to update tape track %d. File deleted.") |
| `0x01A2BC7C` region scan, from the boot sync at `0x01996AE2` | `nChannels == 1` at `0x01A2BC9C` | assert `region_utils.cpp:571`, the crash screen |
| `0x01A2B3D0` region writer, from the boot sync at `0x01996AB6` and `0x01996B3A` | at most `0xF28000` frames | |

All rows are **[verified]**. `0x01998228` sizes the data as `(frames << 1) * channels` (`0x0199823A`, `0x0199824A`), so
the same writer makes stereo files.

### Frame size in each operation

All rows are **[verified]** except the L1 row.

| Operation | Function | Mono assumption |
|---|---|---|
| Cache load and save | `0x01A54710` | Bytes only, `chunk << 16` and `t << 16` lanes |
| Lookup and read-ahead | `0x01A54D5C` | `pos >> 15` at 4 sites |
| Touch | `0x01A54CD4` | bound 485, `+0xC = c << 15` |
| Cache init | `0x01A54168` | 485-word table |
| Clean range after lift and drop | `0x01A540C0`, `0x01A53F7C` | node start `+ 0x8000`, seam window 297 |
| Lift one track | `0x01A5485C(ch, start, stop, slots)` | divide by `0x8000` (`CALL 0x01AA4898`), `base[ch] + (q << 16) + (r << 1)`, length `<< 1`. It reads into the slot, writes zeros from `0x01B4EF8C`, then cleans the range. |
| Lift all | `0x01A54984` | 4 calls of lift |
| Drop one track | `0x01A549B8(src, dst, pos, len, slots)` | same math as lift. It overwrites and does not mix. |
| Drop all | `0x01A54ACC` | 4 calls of drop |
| Erase | `0x01A54B08` | 485 chunks x 4 tracks of 64 KiB zero writes (`pwrite` `0x01A99F9C`), progress `0x018C17C8` |
| Loop seams | `0x01A54284`, called from L1 | `>> 15` at 8 sites, `0x8000`, int16 index `<< 1` at 2 sites |
| Clipboard | slots `0x02040000`, `0x3C8FE8` in 6 functions (`0x0191B560`, `0x0191BBD0`, `0x0191C8E0`, `0x01A57520`, `0x01A57CE4`, `0x01A589A8`) | one track below `0x3C8FE8` samples (90 s). All four tracks at `0xF23F9` each, slots `B + k * 0x1E47F4` bytes. |
| Clips | `db2::Clips`, `0x0195C078`, `0x0195CCEC` | rows `{ch, start, stop}` in samples, `ch < 4` (`0x0195C094`), minimum length `[0x01AA7360]`, `stop <= 0xF23FA0` |
| Tape length | `consts.py --tape` | `0xF23FA0` at 35 sites in 17 functions, `0xF23F90` (loop out, `0x01A55100`), `0xF23F9F` (2 sites in `0x01A57CE4`). 38 sites in 18 functions. The script misses constants stored as two halves in memory, as in `0x019985D4`, so the count is a lower bound. |
| Reverse and tape tricks | `0x01A54F20`, direction `0x018C17D0`, lookup direction | speed and direction only. No storage math. |
| Album stream | `0x01915778` | `side base + (frame << 2)`, blocks of `0x8000` bytes |
| Gather, resampler, record, crossfade | L1, encrypted | **[hundekraft]** int16 mono lanes. Not countable here. |

`tape.db` holds clips as `INSERT INTO clips VALUES (%i,%i,%i,%i)` (id, ch, start, stop) **[verified]** string at
`0x018D2090`.

## 4. Stereo storage options

This section is **[inferred]** from sections 1 to 3, except where a line has its own label.

### Work shared by every option

- **[inferred]** The record call must be hooked. `kennel/kn_rec.c` checks R246's bytes at `0xFFA0217A` and
  `0xFFA02DCA`, then pokes CALLs to an L1 trampoline through DTEST, as STEFAN's `tape/tm_on.c` used to do for those
  two sites. From C, a stereo writer is either R246's own routine run once per lane (the stock take) or
  `tm_record` with two lane stores instead of one (STEFAN's take).
- **[inferred]** A stereo source exists in kennel. `fxroute.c` already rebuilds the instrument's L and R after
  `Core_mix_master` (`fr_snap`, `fr_capture`) and runs a stereo FX on it. The record writer would take that output
  instead of the mono bus.
- **[hundekraft]** kennel already patches every edit site a pair needs: the clipboard service (`0x019F0A2A`), lift
  (`0x0191B89C`), lift all (`0x0191B974`), drop (`0x0191B65A`, `0x0191B730`), erase (`0x0191B9F0`), split
  (`0x01A56F24`, `0x01A57690`, `0x01A5769C`), join (`0x01A577C6`), and the five record clip adds.

### Option a: linked track pairs

T1 and T2 (or T3 and T4) hold L and R in the existing mono files.

- Storage changes: none. Cache changes: none. A node always loads all four lanes of a chunk, so L and R of a pair
  load and evict together.
- R246 SDRAM sites that assume mono frames and must change: 0.
- New code:
  - The record writer stores two lanes.
  - `kn_rec_clip_add` adds the partner clip.
  - The lift, drop, split, and join hooks repeat each edit on the partner track. Lift and drop take a slot table, so
    a pair lift can use two slots of 45 s each at `B` and `B + 0x3C8FE8` bytes.
  - A pair table goes in `tape.db`, beside `kn_tape`. Stock ignores the table.
  - The mixer pans the pair hard left and right. That part is the playback agent's.
- Write cost while recording: two dirty lanes per chunk, 128 KiB per save.
- Capacity: two stereo tracks, or one stereo track and two mono tracks, at the full 6 min.
- Risk to existing tapes: none. Stock R246 and older hundekraft see two mono tracks with the same audio and play
  them. The pairing works on tape 1 too.

### Option b: interleaved stereo in a track file of the same size

- Track length halves to `0x794000` frames (3.0 min). The byte layout, the 485 chunks, cache save and load, erase,
  and the write events stay as they are.
- Every sample-domain site changes, 29 sites in 6 functions:
  - The chunk size goes from 32768 to 16384 frames: lookup (4), touch (1), clean range (1), seams (9), lift (3), and
    drop (3).
  - Sample to byte goes from `<< 1` to `<< 2`: lift (3), drop (3), and seams (2).
  - The tape length goes from `0xF23FA0` to half at 38 sites in 18 functions: clips, locate, loop, the tape keys,
    the screen, the boot sync, and `0x019E31A4`.
  - The clipboard limits change in 6 functions.
  - The four AIFC checks in the table above change.
  - The L1 gather, record, and seams must be replaced.
- Tape 1 stays mono, so each changed site must branch on the current tape. A static patch of a constant breaks tape 1.
- kennel's own code changes too: `kennel/kn_tape.c` (`TRACK_SAMPLES`, `at * 2`), `tape/tm.c` (`CHUNK`, 68 lines that
  match chunk or length patterns), `tape/erase.c` (`TE_CHUNK_SHIFT`), `kennel/kn_tapesvc.c`, `kennel/kn_clips.c`,
  and `kennel/kn_tapes.c`.
- Risk: older hundekraft opens `tape<N>` by number. Its mount check sees 2 channels, zero-fills the file, and
  deletes that track's clips. Keep stereo tapes in a folder name older builds do not open.

### Option c: stereo track files at full length

- **[verified]** by `layout.py` with kn_tapes.c's geometry. Four stereo tracks of `0xF28000` frames and the two
  album sides fit the existing image. The last cluster is 46551 of 49152 FAT entries. The data ends at
  `0x16BE1000`, below `0x18000000`. No bigger image is needed, only a new layout in `kn_tape_image_meta`.
- The cache keeps 64 KiB lanes of 16384 frames, so a track is 970 chunks:
  - The chunk table grows to 3880 bytes (`0x01A54168`, 2 sites).
  - The 485 bounds in touch and erase become 970 (2 sites).
  - Chunk to byte math (`chunk << 16`) stays as it is.
- The 29 shift and byte sites of option b change too. With the 4 chunk-count sites that makes 33 sites in 8
  functions, plus the L1 code.
- The tape length stays `0xF23FA0` frames. The 38 length sites, clips, loops, locate, the screen, and sequencer sync
  do not change.
- The clipboard holds half as many frames unless it moves (6 functions).
- The four AIFC checks change, as in option b. R246's own recovery (`0x01996E04` to `0x01998228`) would rebuild a
  mono file, so the channel and frame arguments must follow the bound tape.
- Read-ahead at 1x drops to 1.86 s. Playback reads double to 705.6 KB/s for four stereo tracks. This run did not
  measure NAND throughput on the unit.
- Flash: a full stereo tape is 381 MB of audio. With tape 1 present, about 199 MB of flash is free (hundekraft's
  FILE view numbers). **[inferred]** A stereo tape can never be filled, and the 32 MB take rule becomes 64 MB.
- Risk to existing tapes: the same as option b, with the same folder-name fix. Tape 1 is never touched.

### Comparison

| | a: linked pairs | b: interleaved, 3 min | c: stereo files, 6 min |
|---|---|---|---|
| R246 SDRAM functions to wrap or replace | 0 | about 28 (cache and edit 6, length 18, AIFC 4) | about 12 (cache and edit 8, AIFC 4) |
| Frame-size sites | 0 | 29 shift and byte sites, 38 length sites, 6 clipboard sites | 33 shift, byte, and chunk-count sites, 6 clipboard sites |
| L1 replaced | record only | record, gather, seams | record, gather, seams |
| Per-tape branching | none | every site | every site |
| Extra cache memory | 0 | 0 | 0 |
| Flash per minute of track | x2 per stereo track | x2 | x2 |
| Stereo tracks per tape | 2 | 4 | 4 |
| Risk to existing tapes | none | old builds wipe the files | old builds wipe the files |

**[inferred]** Estimated size. Option a is about 400 to 700 lines of kennel C and tests, with no new R246 SDRAM
patch site. It also needs the two L1 pokes that STEFAN already uses. Option c is about 1500 to 2500 lines, with 12 to
20 new per-tape patch sites and replacements of the L1 gather and seams. Option b costs more than option c and gives
half the length.

## 5. The album

- **[verified]** The album is a stream with no cache. The audio side `0x01915608` runs from L1. In album state 7
  (record) it interleaves 64 frames into a ring of 8 blocks of `0x8000` bytes at `0x01B61148`. The left samples come
  from the high halves of 64 words at `0xFF800E34`, the right samples from `0xFF800F34`. Each full block (`0x2000`
  frames) increments the pending count `0xFF9002D0`. State 4 (play) does the reverse with `<< 16`.
- **[inferred]** `0xFF800E34` and `0xFF800F34` hold the final stereo output, so the album records the whole master.
- **[verified]** The main loop step `0x01915778` (from `0x019F0A30`) moves one pending block per pass. It seeks to
  `0xFF9002C0` or `0xFF9002C4` (side flag `B[0xFF9002BC]`) plus `frame << 2`, then writes or reads `0x8000` bytes.
  The last block is cut at `0xF23F80` frames.
- **[verified]** Album state `0xFF9002B4`. The main loop step reads in states 3 and 4 and writes in state 7.
  `0x01915590` takes a request in `R0`. A 0 stops (4 goes to 1, 7 goes to 5). An 8 from idle flips the side flag.
  Any other value starts from idle. hundekraft treats 6 and 7 as recording and 2 to 4 as playing (`docs/tapes.md`,
  `kennel/kn_tapes.c`).

What a stereo tape can reuse:

- `aifc_create_zero_file` `0x01998228` and the album check `0x0199875C` already make and check 2-channel files.
- `0x01997C58` finds the data offset of any file. Nothing in it depends on the channel count.
- The interleave loop in `0x01915608` shows the frame format: 16-bit L then R, 4 bytes per frame.

What it cannot give:

- Random access, overdub, punch, clips, or edits. The album writes forward only, through a 256 KiB ring, with no
  cache.
- The album's streaming model does not fit tape tracks. Stereo tracks still need the chunk cache.
