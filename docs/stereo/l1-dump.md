# Dump the OP-1's L1 code to a computer

Goal of the run: a flashable hundekraft 3.3.2 firmware for the original OP-1 (R246) with stereo tape tracks. Stereo
recording needs R246's tape record routine `tape_record_block` (`0xFFA06334`, called at `0xFFA0217A` and
`0xFFA02DCA`). That routine is in L1 instruction memory, and its bytes in the firmware file are encrypted. The `l1-dump`
build copies the decrypted L1 code from a running OP-1 into one file, `kn_l1dump.bin`. This page shows how to make the
file, copy it to a computer and check it.

The dump and every file made from it are TE code. Never commit them. `.gitignore` ignores `kn_l1dump*.bin`,
`*.ffa00000.bin` and `*.ff800000.bin`.

## Make a dump on the OP-1

You need the firmware built from the `l1-dump` branch on the OP-1.

Never press the combo on a crash-test build (built with `KN_CRASHTEST=1`). There Shift + HELP hangs the OP-1 with
interrupts off before T4 is read, and HELP alone crashes it. The release build leaves `KN_CRASHTEST` at its default, 0,
which has neither.

1. Stop the tape. Do not record, and do not use disk mode.
2. Press **TAPE**.
3. Hold **Shift** and **HELP**.
4. Press **T4**.
5. Release all keys.

After about half a second, the toast `L1 dump saved` shows. The OP-1 wrote `/yaffs2/user/kn_l1dump.bin` (64 KiB plus
a 48-byte header). A new dump replaces the old file.

The OP-1 refuses with a toast and writes nothing when:

| Toast | Cause |
|---|---|
| `L1 dump: stop the tape first` | The tape plays, records or winds, or the album records. |
| `L1 dump: not in disk mode` | Disk mode is on. |
| `L1 dump: flash full` | Less than 8 MiB of the flash is free. |
| `L1 dump failed` | A file write failed. |

If you start the tape or disk mode during the dump, the OP-1 stops the dump, removes the file and shows the toast for
that cause.

The key combo is taken only in tape mode with Shift and HELP both held. Shift + T4 alone still mutes track 4.

## Copy the dump to a computer

The OP-1's USB disk mode does not show the file. Disk mode shows the FAT image `/yaffs2/user/tape_c.raw` (the tape
tracks and the album) and the presets that R246 copies from `op1.db` rows. A file under `/yaffs2/user/` is not part of
either. The dump goes over USB MIDI instead, with the SysEx command `15 L1DUMP` (`ext/kennel/docs/inventory.md`).

1. Connect the OP-1 by USB. Leave it out of disk mode.
2. Close the hundekraft workshop page, if it is open.
3. Open `tools/stereo/l1dump_fetch.html` in Chrome or Edge.
4. Click **Connect**. Allow MIDI with SysEx when the browser asks.
5. Select the OP-1 in both lists. The page selects it when its name contains `OP-1`.
6. Click **Fetch dump**.

The page saves `kn_l1dump.bin` to your Downloads folder. A fetch takes about 1025 SysEx messages of 64 bytes each.

If the page says `this firmware has no L1 dump command`, the OP-1 runs a build without this branch. If it says
`no dump on the OP-1`, make a dump first.

## Check the dump and split it

Run the check script from the repository root:

	python3 tools/stereo/l1dump_check.py ~/Downloads/kn_l1dump.bin

The script checks the magic, the version, the header CRC-32, the length and each section's CRC-32. On success it
prints `OK` and writes one raw file per section next to the dump:

- `kn_l1dump.ffa00000.bin` holds the L1 code, `0xFFA00000..0xFFA0C000` (48 KiB). Load it at `0xFFA00000`.
- `kn_l1dump.ff800000.bin` holds L1 data A, `0xFF800000..0xFF804000` (16 KiB).

On any mismatch the script prints `BAD` with the cause, writes nothing and exits with status 1. Fetch the dump again.
Use `--check` to check without writing the split files.

## What the file holds

The file is little-endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | `KNL1DUMP` |
| 8 | 4 | format version, 1 |
| 12 | 4 | section count, 2 |
| 16 | 4 | notes: `kn_l1rt` state, `kn_dec` state << 8, STEFAN on << 16 |
| 20 | 24 | per section: address, length, CRC-32 of its bytes |
| 44 | 4 | CRC-32 of bytes 0..43 |
| 48 | 48 KiB | L1 code, `0xFFA00000..0xFFA0C000`, read through DTEST |
| 48 + 48 KiB | 16 KiB | L1 data A, `0xFF800000..0xFF804000`, read with plain loads |

CRC-32 is zlib's. The OP-1 writes the header last, so a dump cut short has no magic.

The L1 code is the code as it runs, not as TE shipped it. Use the notes to tell kennel's bytes from R246's:

- `kn_l1rt` state 1 means kennel's boot pokes are in place. The build's `build/generated/synth_sdk/build/kn_l1rt_table.c`
  lists each poke's address and R246's original bytes.
- `kn_dec` state 1 means kennel's decimator replaced R246's routine at `0xFFA005D4` (176 bytes).
- STEFAN on means STEFAN's CALLs replaced R246's `CALL 0xFFA06334` at `0xFFA0217A` and `0xFFA02DCA`, and STEFAN's own
  L1 code is in place (`tape/tm_on.c`). Switch STEFAN off before a dump to see R246's CALLs.
- `0xFFA0BFB4..0xFFA0C000` is kennel's `.l1tramp` (`link.ld`).

L1 data A holds the tape record state (`r246-record-storage.md`): the run state `0xFF802960`, the selected track
`0xFF802964`, the speed `0xFF8029D0`, the take's extent `0xFF8029E4` and `0xFF8029E8`, the extent flag `0xFF8029EC`,
the recorded bus `0xFF800BB4` and the record meter `0xFF801084`. The tape is stopped during a dump, so these hold idle
values. L1 data A's upper half and L1 data B are not in the dump.

## How the OP-1 makes the dump

- `kennel/kn_l1dump.c` takes the key combo on the KeyHandler thread and only sets a flag.
- The main loop (`kn_core_service`) writes the file in 2 KiB steps, one step a pass, 32 passes in all. The audio
  interrupt does no dump work.
- The L1 code is read with `kn_l1rt_read`. Like kennel's boot pokes, it turns interrupts off around each 8-byte DTEST
  read.
- The dump opens one file, `/yaffs2/user/kn_l1dump.bin`, through `op1_file_*`. It does not touch the tape files,
  `tape.db`, `op1.db` or the settings.

## Tests

`tests/stereo/run.sh` runs these checks:

- `tests/stereo/l1dump_test.c` covers the keys, the refusals, the chunked writes, the header and CRCs, a dump cut short
  and the SysEx read. Fakes stand in for DTEST, L1 data and the file system.
- `tools/stereo/l1dump_check.py` runs on the dump that test wrote, and on a copy with one changed byte, which must fail.
- `tests/stereo/l1dump_fetch_test.mjs` runs the fetch page's code under node against the replies that `devupd/du.c`
  gave in the C test. The test needs node and is skipped without it.

Not checked on the OP-1 yet: the key combo with R246's HELP flag (`0xFF9077F4`), the dump's own DTEST reads, and
Chrome's MIDI access to the OP-1. DTEST access while audio runs is what STEFAN's switch already does on the unit
(`tape/tm_on.c`).
