# Stereo tape tracks as linked pairs

Goal of the run: a flashable hundekraft 3.3.2 firmware for the original OP-1 (R246) with stereo tape tracks and a
stereo effect per tape track. This unit adds the stereo tracks. Tracks 1 + 2 and tracks 3 + 4 can each be linked into
one stereo track. The odd track holds the left channel and the even track holds the right. The tape format does not
change. A linked pair is two mono track files, so stock R246 and older hundekraft builds play it as two mono tracks.
The storage choice is option a in `r246-record-storage.md`.

Status: playback (stage A), edits (stage B) and stereo recording (stage C) are done. A take on a linked pair writes
both tracks with STEFAN on (STEFAN's own writer) and with STEFAN off (R246's own recorder, run once per lane). Every
item of the hardware checklist at the end of this page passed on the owner's OP-1 on 2026-12-10 (test build 4).

## What a player does

| Action | Where | Keys |
|---|---|---|
| Link or unlink tracks 1 + 2 | tape screen | hold **T1** for 400 ms, then press **T2** (or hold T2, press T1) |
| Link or unlink tracks 3 + 4 | tape screen | hold **T3** for 400 ms, then press **T4** (or the reverse) |
| Select the pair | tape screen | **T1** or **T2** (T2 acts as T1 while 1 + 2 are linked) |
| Mute the pair | tape screen | **Shift + T1** or **Shift + T2** |
| Level and pan of the pair | mixer | track 1's volume and pan (track 3's for 3 + 4) |

- A toast confirms each change: `tracks 1+2 linked: stereo` or `tracks 1+2 unlinked`.
- The first key of the chord must be held 400 ms before the second. A quicker overlap of two track keys goes to R246
  as in stock, so two keys pressed together by accident never link or unlink a pair.
- A white bracket at the left edge of the tape screen joins the two lanes of each linked pair.
- The link is saved per tape (`pairs.link1` .. `pairs.link4` in the core settings) and comes back after a tape switch
  and a power cycle. With no saved row, nothing is linked, which is stock behaviour.
- Linking while the even track is selected moves the selection to the odd track.
- STEFAN's screen keeps its own track keys. The chord still links there, and T2 / T4 select their own track.
- While the tape or the album records, the chord does nothing and a toast says `stop recording first`. A take keeps
  the link it started with: its tracks, its undo step and its clip rows.

## Playback

- A linked pair plays through kennel's fast tape mix (the takeover in `screens/usbtrack.c`). The odd track goes to L
  with the odd track's L gain. The even track goes to R with the odd track's R gain. The pair adds nothing else to
  either side.
- The odd track's volume, pan and mute rule the pair. Pan works as a balance, R246's own law: centred, both sides are
  full. The even track's volume, pan and mute knobs do nothing while the pair is linked.
- The fast path rounds a few LSB differently from R246's own mix. This applies to every track of the tape while any
  pair is linked, as it does while a tape strip runs. With nothing linked, R246's path runs bit for bit as on
  stereo-fx.
- A tape strip still runs on each track of a pair with that track's own settings. A WIDTH stage on a linked track is
  folded back to mono, (L + R) / 2, before the pair mix. The pair is already stereo, and for the strip's WIDTH the fold
  gives the dry track.
- STEFAN mixes a linked pair the same way. STEFAN's own per-track speed, loop, direction and stop stay per track, so
  set both tracks of a pair alike. Muting the odd track in STEFAN mutes the pair.
- USB track outs, FX2 aux sends and sidechain sources read each track as before: the odd track carries L and the even
  track carries R.

## Edits

Every edit on one track of a linked pair is made on the other track with the same range, in the same command. Each
track gets its own before and after edit events, so tape undo keeps both tracks in one undo step and undoes them
together.

| Edit | On the other track |
|---|---|
| Lift | R246's own lift of the same range, into the second half of the clipboard buffer. Its clips are cut to the range: a clip inside goes, and a clip across an end keeps its outside part when that part is at least R246's minimum clip length (0xDC8 samples). |
| Drop | A clip row as R246 built the dropped one, and the pair lift's other side written over the same range. A lift of a track that is not linked is written to both tracks, so it plays in the centre. One side of a linked pair (see the 45 s limit) is written to the selected track only. |
| Split, join (scissors, Shift + scissors) | R246's own call at the same position. Both tracks' before events come ahead of either after event, so the edit is one undo step. |
| Lift all, drop all, erase | Already on all four tracks. Nothing more. |
| Tape undo's paste (tape + drop), merge (Shift + drop) | The drop's rule. A pair lift gives each track the side of its parity, left on the odd track, onto either pair. A lift of all four merged onto a pair puts the sum of the four on both tracks. |
| Tape undo's bounce (tape + Shift + drop) | The sum of the four tracks, as they were before the bounce, on both tracks. The pair plays it in the centre. |
| Reverse, varispeed, tape tricks | R246 has no reverse edit: direction and speed are the transport's, the same for every track. |

- A pair lift holds less than 45 s a side: half of the 90 s clipboard, and R246's lift takes one sample more than the
  clip. The lift key refuses a clip of 45 s or more on a linked pair.
- R246's clip slide queues its own lift and drop, so the lift key never sees the slide. A slide of 45 s or more on a
  linked pair lifts the selected track only. Its drop writes that track only, and the other track stays as it is.
- A pair lift dropped on the other side of the pair (STEFAN can select the even track) swaps its halves first, so the
  left side always lands on the odd track.
- Tape safety: the other track's file is written only by R246's lift (zeros over the range and the sample at its end,
  as a stock lift of that range writes) and by `op1_tape_restore` over the dropped range (the samples a stock drop of
  that side writes). Undo's bounce, paste and merge write each track over the edit's range only. Clip rows go through
  R246's own pool calls. `pairs_edit_test.c` and `pairs_undo_test.c` check that no sample outside the edit's ranges
  changes.

### Toasts on a linked pair

| Toast | When | Result |
|---|---|---|
| `linked lift: 45 s at most` | The lift key, on a clip of 45 s or more | Nothing is lifted. |
| `linked lift over 45 s: one side only` | A lift of 45 s or more reaches the clipboard (R246's clip slide) | The selected track is lifted and dropped. The other track stays as it is. |
| `linked lift: track 2 clips kept` (or the track concerned) | The other track's clip across the range could not be cut: R246's pool has no free row for its two parts, or the tape is recording | Both tracks' audio is lifted. The named track keeps its clip row over the lifted (silent) range. Undo puts the audio back. |
| `linked drop failed on track 2` (or the track concerned) | R246's pool has no row for the other track's clip, or the file write of its audio is refused | The selected track is dropped, the named track is not. Undo takes back what was written. |

## Recording

### With STEFAN on: stereo takes

Turn STEFAN on: clock mode, **T3** (the settings page), core page 1, turn **white** until the `STEFAN` row reads ON.
STEFAN's tape screen then replaces the stock one. It stays on across power cycles until turned off there.

- A take on either track of a linked pair records both tracks: the odd track the left side, the even track the right
  side, at the same positions and in the same tape cache nodes. Both get their clip row, and tape undo takes the take
  back on both in one step.
- The stereo source is the instrument with its slot FX (`stereo-instrument.md`): the left track records the bus plus the
  FX's left difference, the right track the bus plus its right one. With no stereo FX in the slot both tracks get the
  bus, so the take plays centred. The external input (mic, line, USB) is in the bus, so it lands centred too. In Ear
  (input mode 1) the bus is R246's mono master: both tracks get it.
- Each lane gets exactly what a mono STEFAN take of its side would write: the same level, fade-in, positions,
  interpolation, slow-speed box filter, overdub saturation, skip of unloaded nodes and chunk queue. Nothing outside the
  take's range is written.
- While linked, the pair's tracks run as one track in STEFAN: the track that is not active follows the active one (or
  the left one) in speed, direction, own loop, stop and head position. Mute stays per track (the pair's mute is the left
  track's, as in playback).
- The follower's copied settings are saved as its own, so after unlinking it keeps the pair's speed and loop.
- CPU: the writer runs once per lane, so a pair take costs about twice a mono STEFAN take's writer (`tm_cyc` counts
  both, with STEFAN's mix). Inferred, not measured.
- Undo: tape undo stages the old copy of each 64 KiB chunk a take rewrites, one per track. A pair take rewrites two
  tracks, so it stages twice the chunks of a mono take over the same stretch of tape. When the main loop cannot write
  them out fast enough (a fast STEFAN speed, a slow flash), the staging overruns sooner than on one track:
  `too long to undo` can show after a shorter pair take than a mono one. The take is kept; its undo step and the undo
  history are dropped, as for any take too long to undo.
- The audio callback's stack is deeper during a pair take (the writer's two lanes). Page 7's `stk` line (test build,
  `KN_DIAG=1`) shows it.

### With STEFAN off: stereo takes too

A take on either track of a linked pair records both tracks, through R246's own recorder run once per lane (below).
REC with the even track selected records the pair and closes the take onto the odd track, so the clip rows, the
extent and the undo step are the pair's.

- The stereo source is the instrument with its slot FX and, for the line, radio or USB input, that input's own two
  channels. With neither, both tracks get the bus and the take plays centred. The mic is mono and lands centred. In
  Ear (input mode 1) the bus is R246's mono master: both tracks get it.
- Each lane gets exactly what a stock mono take of its side would write: the same level, fade in and out,
  positions under varispeed, reverse and loops, resampling, overdub saturation, skipped nodes and extent. Nothing
  outside the take's range is written.
- Both tracks get their clip row and tape undo takes the take back on both in one step.
- A take keeps the lanes it started with. Linking or unlinking during a take is not possible (the chord does
  nothing while recording).

Live monitoring is unchanged. R246 adds the live instrument to tape L / R with the selected (odd) track's pan, and a
stereo slot FX adds its stereo part (`stereo-instrument.md`).

### How the stock take writes both tracks

The recorder is `tape_record_block` at L1 `0xFFA06334`. The LDR carries it encrypted, so until an L1 dump from a
running unit gave its plaintext (`l1-dump.md`) a stereo stock take was not safe to attempt. The dump settled it:
the routine's only per-track input is the selected track `W[0xFF802964]`, and between calls it keeps six words and
36 bytes, all of them now named (`r246-record-storage.md`, section 1, "State the routine keeps between calls").

**The design: run R246's own routine once per lane.** `kennel/kn_rec.c` hooks the two call sites, and for a take on
a linked pair it

1. reads the six state words into a snapshot,
2. puts the odd lane's own 18-sample filter history into the window's tail, sets the selected track to the odd
   track, and calls `0xFFA06334` with the left bus,
3. keeps the window tail the call left as the odd lane's history for the next block,
4. puts the snapshot and the even lane's history back, sets the selected track to the even track, and calls
   `0xFFA06334` again with the right bus,
5. keeps that window tail as the even lane's history, and sets the selected track back to the odd track.

One of the six, the cache node under the head `[0x018C17EC]`, is a cache rather than state the audio depends on:
R246 checks the node's offset against the chunk and looks a node up again when it is out of range, so a stale node
would cost a 24-node walk in the audio ISR and a needless flush request, not wrong samples. The other five and the
window tail decide what gets written, and `pairs_rec_test.c` shows that of each. The gain ramp's start
`W[0xFF8029E2]` is not in the snapshot: the routine writes it from the gain target at its entry, before it looks at
anything else (`0xFFA06380`..`0xFFA0638C`), so putting the target back puts the ramp's start back too.

Each lane therefore sees exactly the state a mono take of that lane would see, and R246 does the work: the
positions under varispeed, reverse and loop wraps, the fade in and out through the gain target `0xFF8029E0` that
quantized punch drives, the 16-tap resampler, the overdub saturation, the skip of unloaded nodes, the node's dirty
lane bit and flush request, and the take's extent. Nothing of it is reimplemented, so nothing of it can drift. The
two lanes of a pair are two lanes of the same cache nodes, so the second call finds every chunk the first one
touched already at the head of the cache's list and evicts nothing.

With nothing linked the hook is not installed at all: R246's own `CALL` stands and a take is stock, byte for byte.

### What was rejected

- **A C port of the record routine for R246's transport,** the way STEFAN's `tm_record` is a port for STEFAN's own
  heads. It is 200-odd lines that must match the routine at every loop wrap, tape end, punch-out ramp and unloaded
  node, and every one of those is a path where a difference writes frames a stock take would not. The whole point
  of having the plaintext is that the port is no longer needed.
- **Patching the lane index inside the routine** so one call writes two lanes. It would halve the cost of the gain
  ramp and the resampler, which is 0.5% of a block either way, in exchange for editing TE code in the middle of a
  per-sample loop. Not worth it.
- **Recording a second lane from a kennel per-block hook after the record call.** The resampled samples live in a
  scratch buffer the routine overwrites, and the routine consumes its own write position, so the hook would have to
  recompute both: the C port again, with the state already spent.
- **Installing the hook at boot and leaving it in.** Every take on every tape would then run through kennel's
  dispatcher even with nothing linked. Installing it only while a pair is linked or STEFAN is on keeps the stock
  path exactly stock, which is what every other part of this unit does.
- **Recording the master output or the FX2 "instrument" source.** The master holds the tape playback, so it feeds
  the tape into itself. The FX2 instrument source does not, but the slot FX's stereo (`stereo-instrument.md`) is
  already in place before the take and is what STEFAN's take uses; using it here too keeps one rule for both
  writers.
- **Splitting the mic.** See below.

### The stereo sources

A lane's bus is the mono bus plus that side's difference, saturated to 16 bits, which is the same shape
`kennel/kn_side.h` already uses for the slot FX. Two producers add to it:

| Source | Difference added to the odd / even bus | When |
|---|---|---|
| A stereo FX in the synth or drum slot (`stereo-instrument.md`) | `kn_side.dl[i]` / `kn_side.dr[i]` | a stereo slot FX rendered this block and the input mode is not Ear |
| The external input, line / radio / USB | `+d[i]` / `-d[i]`, with `d[i] = (L - R) / 2` of the input frames | there is an input, the input mode is 0 and the source is not the mic |

R246 folds the input's two codec channels with a saturating **sum** and adds half of it to the bus, so the bus
already carries the input's mid `(L + R) / 2`. Adding plus and minus half the difference therefore gives the odd
track L and the even track R, and gives a centred input nothing at all: a mono source records the same signal to
both tracks, bit for bit as it does today. A fully panned input lands on one track and leaves the other silent.

The mic is never split. It is one codec channel (`r246-record-storage.md`), and R246 adds it to the bus whole
rather than halved on its usual path, so the half-difference rule does not describe it. A mic take on a pair is
centred, as it is today. The radio and USB are split by the same rule as the line input; if either carries the same
signal on both channels, the difference is zero and nothing changes, so the rule needs no knowledge of what is
plugged in.

When neither producer has a difference this block, both calls get the same bus pointer R246 would have passed, so
the odd lane's take is bit for bit a stock take and the even lane's is the same audio.

Each lane is saturated to 16 bits on its own, before R246's routine sees it. Two consequences, both of them the
same as on STEFAN's writer and on the stereo tape bus (`stereo-fx.md`):

- A source already near full scale clips on whichever side the difference pushes out, while the other side gets
  the full swing. A bus at 32000 with a difference of 2000 records 32767 on one track and 30000 on the other. The
  mono take of the same source would have recorded 32000 on one track. So a loud, wide source is 1 dB or so from
  clipping where a mono take of it was not; the fix on the unit is the same as for any hot take, which is to turn
  the record level down.
- The difference is a halved integer subtraction, so a side that should be exactly half a bit lands on the even
  value: the recovered L and R can each be 1 LSB off the input's own samples. That is -90 dBFS, below the codec's
  own noise, and it cannot accumulate, because every block's difference is computed from that block's frames and
  not from the last one.

### Where the hook lives

- `hook.S` gets a 10-byte trampoline in `.l1tramp` (the free end of L1 instruction SRAM, `0xFFA0BFB4`, which had
  12 of its 76 bytes left; 2 are left now, and `make_firmware.py` fails the build if the section overflows) that
  tail-jumps to an SDRAM stub. The stub reads `core_block_process`'s input-frames local at
  `[SP + 0x34]` before it builds a frame, then tail-jumps to the C writer. A tail jump keeps `RETS` and the
  caller's 12-byte argument area exactly as R246's routine would find them, which the routine needs because its own
  three locals live there.
- `kennel/kn_rec.c` owns the two pokes. It checks R246's bytes first, writes each 4-byte `CALL` inside one 8-byte
  DTEST block with interrupts off (so the audio interrupt sees the old or the new instruction, never half of one),
  and reads it back, as `kennel/kn_l1rt.c` and `tape/tm_on.c` do. Two owners ask for it: STEFAN while it is on, and
  the pair link while any pair is linked. `tape/tm_on.c` no longer pokes those two sites itself, so the two writers
  cannot fight over them; it still owns the gather-head poke.
- Neither owner can change its mind during a take: the link chord already does nothing while the tape or the album
  records, and the STEFAN switch now refuses the same way (`kn_stefan_set` returns `KN_STEFAN_EREC`, the row toasts
  `stop recording first`). Both read the transport through `op1_tape_transport()`, which calls the punch-quantize
  fade-out window recording too (tape state 4 or 5 while the run state already reads 2), so a toggle cannot slip in
  between a punch-out and the block that finishes the take. Without that guard a toggle mid-take would hand the
  rest of the take to the other writer, and a pair take would finish on one track.
- The two owners ask from different threads: the link from the KeyHandler, STEFAN from the main loop. `kn_rec_hook`
  does the owner's byte and the install that follows it with interrupts off, so a key that arrives inside the main
  loop's call cannot leave the pokes and the "in L1" flag disagreeing. The section is eight DTEST accesses: a read
  of each site's 8-byte block, then the read, write and read-back `kn_l1rt_write` does at each site. `kennel/kn_l1rt.c`
  already masks interrupts for every one of them, so this joins eight short windows into one of a few microseconds
  against the block's 1.45 ms (taking the hook out skips the first loop, so it is six). Deferring the
  link's install to the main loop was the alternative; it would need a request byte, a second path for the refused
  toast, and would leave a window where the pair plays stereo but a take started in it is still mono.
- The dispatcher picks the writer per block: STEFAN's `tm_rec_entry` while STEFAN is live, else the pair writer for
  a take whose lanes were latched at its start, else R246's own routine.

### Cost and limits

- Two calls instead of one doubles the gain ramp, the resampler and the lane walk. **Measured** on the unit
  (2026-12-10, test build 4, a 1 + 2 pair, STEFAN off, 5,291 blocks): 19,864 cycles a block of the block's 580,499,
  3.4%. That is about seven times the 2,700 first inferred from the instruction counts; that estimate counted
  instructions only, not stalls or the state snapshot, and the gap is not broken down yet. STEFAN's writer measured 15,727 a block (2.7%) on the same
  unit, with no samples dropped. `kn_rec_cyc / kn_rec_blocks` is the number, read as below, and
  `cpu_shed_test.c` keeps the shed's own budget honest.
- Between the two calls the selected track `0xFF802964` briefly names the even track. Nothing else in an audio
  block reads it in that window (the monitor gains are taken earlier in the block, in `ci_metro_render`), but an
  interrupt that fired there and read it would see the even track.
- Undo stages the old copy of each 64 KiB chunk a take rewrites, one per track, so a pair take stages twice the
  chunks of a mono take, exactly as a STEFAN pair take does. `too long to undo` can show after a shorter pair take
  than a mono one.
- A take writes two dirty lanes per chunk, so write-back is 128 KiB per save instead of 64 KiB.
- The resampler asserts its sample count is 0..600 and R246's assert handler freezes the unit on the crash screen.
  The count is a pure function of the restored write position, so both calls compute the same one: either both pass
  or the stock take would have crashed too. A wrong restore of `[0xFF80298C]` is the one way this design could
  freeze the unit rather than glitch, which is why `pairs_rec_test.c` drives a take with every one of the six words
  left out of the restore in turn and says what each one does.

### Reading the counters

There is no resource-monitor page for these. They are read over USB MIDI with devupd's `STATS` command (17), which
reads the counters the firmware already keeps and writes nothing, so it is safe at any time, the tape recording
included. Open `tools/stereo/l1dump_fetch.html` in Chrome or Edge (the same page that fetches an L1 dump), connect
the OP-1 by USB, press **Connect**, pick it in both lists and press **Read stereo-rec stats**. The page prints the
twelve words with their names and the two cycles-a-block figures.

| Word | What it is |
|---|---|
| 0 | the hook's owners as bits: 1 the pair link, 2 STEFAN |
| 1 | 1 while the two `CALL`s are in L1 |
| 2 | the last `kn_rec_hook` result, as an unsigned word: 0 ok, 4294967295 (-1) R246's bytes differ, 4294967294 (-2) a write did not read back |
| 3, 4 | the pair writer's cycles and blocks; 3 / 4 is cycles a block, against 580,499 |
| 5 | blocks whose input-frames pointer was none of R246's three buffers (should stay 0) |
| 6 | `kn_rec_lanes` \| link mask << 8 \| STEFAN << 16 |
| 7, 8, 9 | STEFAN's cycles, blocks and chunk loads |
| 10, 11 | samples a STEFAN take wrote and dropped |

The command is the firmware's, not the page's: any SysEx tool can send `F0 00 20 76 7D 11 01 00 00 00 F7` (command
0x11, sequence 1, the one group byte 0 packed as `00 00`) and read the reply, whose payload unpacks to a status
byte, a u32 word count and that many u32 words (`devupd/du.h`, `DU_STATS`). A core without the command answers
status 1.

## Hardware test checklist

Prepare a tape with a drum loop recorded on track 1 and a different sound (a chord) on track 2, both centred, and
something on track 3. Listen on headphones.

1. **Stock when unlinked.** Flash the build and play the tape.
   - *Expected:* every track centred and as on stereo-fx. No bracket on the tape screen.
2. **Link 1 + 2.** Tape screen: hold T1 for about half a second, then press T2.
   - *Expected:* toast `tracks 1+2 linked: stereo`, a bracket at the left of lanes 1 and 2. The drum loop is hard left,
     the chord hard right. Track 3 stays centred.
   - Then unlink and press T1 and T2 together quickly. *Expected:* no toast, no link change. Link again.
3. **Odd track rules the pair.** Mixer: turn track 1's volume, then its pan. Then turn track 2's volume and pan.
   - *Expected:* track 1's volume changes both sides. Its pan moves the balance (hard left silences the chord). Track
     2's knobs change nothing.
4. **Select and mute.** Tape screen: press T2. Then Shift + T2.
   - *Expected:* track 1 is selected. Shift + T2 mutes the pair (both sides silent). Shift + T2 again unmutes.
5. **Lift and drop.** Put the playhead in the drum clip, press lift. Move the playhead to empty tape, press drop.
   - *Expected:* both tracks' clips disappear at the old place and appear at the new one, drums left, chord right.
6. **Undo.** Hold tape and press left once.
   - *Expected:* the drop is undone on both tracks in one step. Press left again: the lift is undone on both.
7. **Split and join.** Scissors in the middle of the pair's clip, then Shift + scissors at the same place.
   - *Expected:* both lanes split, then both join.
8. **Long lift refused.** Make a clip of 45 s or more on the linked pair and press lift on it.
   - *Expected:* toast `linked lift: 45 s at most`, nothing lifted.
   - Slide the same clip with R246's clip slide. *Expected:* toast `linked lift over 45 s: one side only`. Track 1's
     clip moves. Track 2's clip and audio stay where they were. Undo puts track 1 back.
   - Slide a short clip of the pair. *Expected:* both tracks move together.
9. **Mono drop on a pair.** Unlink 3 + 4, lift a clip on track 3, then drop it on the linked pair 1 + 2.
   - *Expected:* the clip plays centred on the pair (both tracks).
   - Link 3 + 4. Lift a short clip on the pair 1 + 2, select 3 + 4, press tape + drop (paste).
     *Expected:* drums left, chord right on 3 + 4. Undo.
   - Set a loop over the pair's clip, select 1 + 2, press tape + Shift + drop (bounce).
     *Expected:* the mix of all tracks plays centred on the pair, with no crackle. Undo restores both tracks.
10. **Recording, STEFAN off.** STEFAN off, 1 + 2 linked. Put SISTER (or another stereo FX) in the synth FX slot,
    select the pair with T1, and record a few bars of the keyboard.
    - *Expected:* no toast. Clips appear on both lanes at the same place and the same length. Playback has SISTER's
      stereo image, left on track 1 and right on track 2, aligned (no flam, no comb filtering, no echo between the
      sides). Hold tape and press left once: the take goes from both tracks in one step.
    - Turn the FX off and record again. *Expected:* a centred take. It should sound exactly like a mono take: if one
      side is late or quieter, the per-lane filter history or the state restore is wrong.
    - Press T2 and record again. *Expected:* track 1 becomes selected when REC starts, and the take still lands on
      both tracks.
    - Unlink 1 + 2 and record on track 1. *Expected:* a plain mono take, no change from stereo-fx.
10r. **Recording the input, STEFAN off.** 1 + 2 linked, STEFAN off, no slot FX. Plug a stereo source into line in
    (a phone playing something with a wide image is enough), set the input source to line, and record a few bars.
    - *Expected:* the take's two tracks hold the source's left and right. Pan the odd track hard left: only the
      source's left channel is heard. Compare with the live input before the take: the image should match.
    - Record with a mono source, or with the same cable in both channels. *Expected:* a centred take, both tracks
      the same.
    - Switch the input to the mic and record. *Expected:* a centred take (the mic is one channel).
    - Set the input mode to Ear and record. *Expected:* a centred take of the master, as on one track today.
10v. **Varispeed and reverse, STEFAN off.** 1 + 2 linked, a stereo slot FX, STEFAN off. Record one take at the
    slowest tape speed, one at the fastest, and one in reverse. Then record a punch-in: start a take, stop, and
    start again inside the same run without leaving record.
    - *Expected:* every take lands on both tracks with the same extent and no clicks at its start or end. Both
      sides fade in and out together. Undo takes each one back on both tracks in one step. No crash screen.
10t. **Track full and tape end, STEFAN off.** 1 + 2 linked. Record up to the tape's end, and (if a track is nearly
    full of clips) record one more take on the pair.
    - *Expected:* whatever a mono take does there, both tracks do together: the take stops at the same place on
      both, or the same toast shows and neither track is written.
10a. **Recording, STEFAN on.** Turn STEFAN on (clock T3, core page 1, white). Put SISTER in the synth FX slot. Select
    track 1 (then, for a second take, track 2) on STEFAN's screen and record a few bars on the linked pair 1 + 2.
    - *Expected:* no toast. Clips appear on both lanes at the same place. Playback has SISTER's stereo tail, left on
      track 1 and right on track 2, aligned (no flam). Hold tape and press left once: the take goes from both tracks.
    - Turn the FX off and record again. *Expected:* a centred take (the same audio on both tracks).
    - Set a speed of 0.5x on track 2 in STEFAN while linked. *Expected:* track 1 follows it; both play at half speed.
10b. **One fast STEFAN pair take.** STEFAN on, 1 + 2 linked, SISTER in the synth FX slot. Set the pair's speed to the
    fastest STEFAN allows and record one take of about 30 seconds of tape. Then hold tape and press left.
    - *Expected:* the take plays on both tracks with no clicks. Undo takes it back on both tracks in one step, or the
      toast `too long to undo` shows when the take ends (a pair take stages twice the undo chunks). Note which, with the
      speed and the take's length. No other toast, no crash screen.
10c. **Stack during a stereo take.** Needs the test build (`KN_DIAG=1`; the release build has no page 7). Before 10a or
    10b: open the resource monitor's page 7, turn white to `stk`, turn orange right to switch it on (it is off at every
    boot). Make the stereo take, then look at page 7 again.
    - *Expected:* the line still reads `stk on`, never `stk trip guard hit`. Note `used N of M`: N stays clearly under M.
      Note the number with a mono take on one track too, for comparison.
10s. **Counters.** After the takes above, read them (see "Reading the counters"): open
    `tools/stereo/l1dump_fetch.html`, **Connect**, then **Read stereo-rec stats**.
    - *Expected:* word 1 is 1 while a pair is linked and 0 with nothing linked and STEFAN off; word 2 is 0; word 5
      stays 0. Note `pair-writer cycles a block`: the unit measured 19,864 of 580,499 (3.4%); much more than that is a regression. Note it for a mono take
      too (nothing linked, STEFAN off): then word 4 stops counting, because the stock path is not hooked.
10g. **The switch during a take.** Start recording on the tape, and while it records turn STEFAN on from the
    settings row (core page 1, white). Then stop, turn STEFAN on, start a STEFAN take and turn STEFAN off during it.
    - *Expected:* both times a toast `stop recording first` and no change: the row snaps back to where it was and
      the take carries on to its end on the writer it started with. Then with the tape stopped the switch works
      as usual.
11. **Per tape and power.** Switch to tape 2, then back to tape 1, then power-cycle.
    - *Expected:* tape 2 shows no link. Tape 1's link and bracket return each time.
12. **Width on a linked track.** Turn on a tape strip WIDTH on track 1 (stereo-fx's WIDTH stop) while 1 + 2 are linked.
    - *Expected:* no change in the image: the width folds back to the dry track. Unlink: the width returns.
13. **STEFAN.** Turn STEFAN on with 1 + 2 linked and play.
    - *Expected:* drums left, chord right, as in step 2.
14. **Stock firmware.** Flash stock or older hundekraft and play the tape.
    - *Expected:* tracks 1 and 2 play as two centred mono tracks with the same audio as before.

## What to listen for if it fails

- **Linked, but both tracks still centred.** The fast path is not taken: `tp_link` stays 0 or `tp_on` / `tp_fast` stay
  off. Read `tp_link` and `kn_tape_sblk` (it counts taken-over blocks).
- **One side silent with the odd track's pan centred.** The even track's samples are not reaching R. Check
  `kn_pair_gains` and the even track's clip (a lift may have left it without one).
- **The pair jumps in level when linking.** Expected if the two tracks had different volumes: the odd track's volume
  now rules both.
- **After a drop the sides are swapped.** The pair lift's side bookkeeping (`pc_side` in `kennel/kn_tape.c`) is wrong.
- **A lift or drop changed only one track of a linked pair.** The hook did not see the link (`kn_pair_link`) or the
  clipboard was rewritten in between (a sampler copy shares the buffer). Check the toasts.
- **Undo needs two presses for one pair edit.** The partner's before event came after the step closed.
- **Track 2 holds track 1's audio after a slide or drop.** A lift of one side was taken for a mono clip. Check
  `kn_pair_link` at the drop: the rule writes the partner from a mono lift only when its source track is not linked.
- **A crash screen on lift or drop.** A clip row R246 refused. Note the clip ranges and report them: every row goes
  through R246's own add, which panics on a range it does not accept.
- **Clicks while linked, none unlinked.** The fast path's rounding is not the cause (LSB only). Check CPU with
  `tp_cyc / tp_nblk`.
- **A STEFAN-off pair take lands on one track only.** The record hook is not in L1: the link toast would have said
  `stereo takes off: no L1 hook`. Read the counters (above): word 0 says which owners asked, word 1 whether the
  pokes are in L1, word 2 what the last write returned.
- **A STEFAN-off pair take sounds hollow, flammed or doubled on one side.** The second call is not getting the
  first call's state back. The per-lane filter history (the window tail) and the resampler phase are the two that
  colour the sound rather than move the take; `pairs_rec_test.c` covers both, so suspect a changed R246 address
  first. Note the tape speed: the phase only drifts at speeds whose resampling does not divide evenly.
- **A pair take's two tracks have different lengths or one has no clip.** The write position or the take-started
  byte is not being put back. Report the take's length and the speed.
- **The input is not split, but a slot FX still is.** The input-frames local is not where the hook expects it:
  word 5 of the counters counts those blocks. Report it with the input source and mode.
- **A crash screen during a pair take.** The resampler's sample-count assert. Report the tape speed, whether the
  take had just started or stopped, and word 4 of the counters: it is the one failure this design can turn into a
  freeze.

## Tests

`tests/stereo/run.sh` builds and runs the host tests with the address and UB sanitizers. It first checks that no
source writes R246's clipboard header words through a pointer: `op1_clipboard_write` is the one writer, and it
forgets a pair lift. The pair tests:

- `pairs_mix_test.c`: the pair mix against the 3.3.2 C mix with gains built from the rule above (every link mask,
  random and edge gains, through `tp_resample` with a stereo insert), the even track's knobs ignored, the odd track's
  mute, the keys (chord, redirect, Shift, off-screen, STEFAN, the chord while recording) and the per-tape setting.
- `pairs_edit_test.c`: a model of R246's clipboard service, clip pool and tape file. Its lift takes one sample more
  than the range, as R246's does. Lift, drop (both sides, mono on a pair), R246's clip slide (short, and 50 s on one
  side), split, join (each one undo step), the loop splits, the clip cut and a cut that has to leave a clip, a short
  drop at the tape end, the 45 s limit at exactly 45 s and its key,
  a failed drop on the partner, the clipboard sides, and REC on a pair. Unlinked edits leave the other track byte for
  byte, and no edit writes outside its ranges.
- `stefan_rec_test.c`: a model of R246's tape cache under STEFAN's writer. A pair take against two mono takes of its
  sides (each speed from 0.5x to 3.7x, reverse, own loops, the tape's start, an unloaded chunk, either track active),
  tracks 3 and 4 untouched, nothing outside the take's range, the dirty lanes and the extent; no side and Ear (the bus
  on both); an unlinked take against 3.3.2's writer bit for bit (`ref_tm_record_332.h`); the pair following its active
  track. `pairs_edit_test.c` adds the take's start and clip rows with STEFAN on and off.
- `stefan_guard_test.c`: `kennel/kn_rec.c`'s install over `kennel/kn_l1rt.c`'s host L1 image, and the STEFAN
  switch's guard. Either owner alone keeps the two `CALL`s in and both letting go takes them out; bytes that are
  not R246's write nothing at all; a write that does not read back puts both sites back, the failed one included,
  and leaves no owner wanting a hook that is not there. The failed write is run twice: once dropping its data and
  once leaving the wrong bytes behind (`kn_l1rt_host_fail_mode`), which is the case a rollback that skipped the
  site it failed on would not mend. Then the switch refused while the tape records, the album records, the album
  mixes down and inside the punch-quantize fade-out window, in both directions, with nothing attached or poked; a
  request for the state it is already in never refused; `stefan_on` from end to end with the tape playing, and
  `stefan_on` with the record hook refusing it, which must give back the gather head, R246's range and the STEFAN
  wish, so that a later unlink still takes the hook out of L1. `run.sh` greps `screens/tfscreen.c` for the row's
  toast text.
- `pairs_rec_test.c`: a model of R246's own recorder (`model_r246_rec.h`: the five stages of `0xFFA06334` and the
  state it keeps between calls, with our own interpolation kernel) under `kennel/kn_rec.c`'s pair writer. A pair
  take against two mono takes of its sides, from either track of either pair, with the slot FX's side and the
  input's on and off (each speed from 0.25x to 2x, reverse mid-take, a chunk boundary, an own loop, an unloaded
  chunk), the other pair's tracks untouched, the extent, dirty lanes, flush requests, seam mask and write position
  equal to the mono takes'; punch-in; an unlinked take through one stock call; a centred source giving the odd lane
  a stock take; the input split for line and not for the mic or Ear; STEFAN live routing the block to
  `tm_rec_entry` with R246's own bus (STEFAN's writer takes no frames, so a STEFAN take of the input stays centred)
  and leaving R246's state alone; each of the six state words left out of the restore in turn; a hand-computed
  fixture pinning the odd lane to L, the even lane to R, the sign of both sides and each lane's own clipping; the
  input read only from R246's three buffers, with anything else counted; the twelve `STATS` words; and the hook's
  two owners over the real L1 path. `pairs_mix_test.c` adds the link asking for the hook and the toast when it is
  refused.
- `l1dump_test.c` and `l1dump_fetch_test.mjs`: among the SysEx commands, `STATS` (group 0) - a core without it,
  an unknown group, a payload that is not one byte, a group too wide for the reply, every word back whole including
  one with all 32 bits set, a full group of `DU_STATS_MAX` words (every reply checked against `DU_USB_MAX_MSG`, the
  length the OP-1's USB-MIDI input stops above; `devupd/du.h` asserts the same bound, and that the words fit a wide
  reply's chunk, at compile time), and no flash written; then the fetch page's **Read stereo-rec stats** against the
  reply the firmware gave.
- `pairs_undo_test.c`: a model of the core's tape and clipboard API, with undo's edits asked for on its keys and run by
  its main-loop service. Bounce on a pair (below and past full scale), merge of a lift of all four, a pair lift merged
  and pasted onto either pair, one side of a pair, and a mono lift.

The stereo-fx tests run unchanged and still pass, so nothing linked stays bit-identical to stereo-fx.
