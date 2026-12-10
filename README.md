# op1-stereo

Stereo tape for the original OP-1. op1-stereo is a fork of the [hundekraft](https://github.com/Hundekraft/op1-workshop)
custom firmware (3.3.2, on Teenage Engineering's R246). Tape tracks, track effects and recordings can now be stereo.

The stock OP-1 tape is four mono tracks, and every effect before the master is mono. op1-stereo keeps the tape format
as it is and adds:

- **Stereo tape tracks.** Link tracks 1 + 2 or 3 + 4 into one stereo track: the odd track is left, the even track is
  right. Playback, mute, level, pan, edits (lift, drop, split, join) and tape undo act on the pair as one.
- **Stereo takes.** Record onto a linked pair, and the left and right channels land on their own tracks. This works
  with the stock tape recorder and with hundekraft's STEFAN tape engine.
- **Stereo line input.** Recording line in onto a pair keeps its left and right channels. The mic is one channel, so
  it records centred.
- **Stereo effects in the synth and drum slots.** The firmware's own stereo effects (SISTER, FATHER, PLATE, RACKVERB,
  STEVE, WARBLE, JUNI CHORUS) were stereo only on the master. Now they are stereo in the instrument slots too.
- **WIDTH per tape track.** The channel strip gets a stereo widener for each tape track. Its mono fold-down is the dry
  track, so the level does not jump.

A linked pair is stored as two ordinary mono tracks, so stock firmware and older hundekraft builds play it as two mono
tracks. With nothing linked and no WIDTH set, the tape plays and records as stock.

## Status

Tested on one OP-1, against the hardware checklists in [`docs/stereo/`](docs/stereo/). Every item passed. The host
test suite (`tests/stereo/run.sh`, about 24,000 checks) runs the mix, edit, record and undo logic against models of
R246's code. A stereo take with the stock recorder costs about 3.4 % of the audio block's CPU time, measured on the
unit.

This is unofficial firmware. Back up your tapes before installing it (see below).

## Using it

| What | Where | Keys |
|---|---|---|
| Link or unlink tracks 1 + 2 | tape | hold **T1** for half a second, then press **T2** |
| Link or unlink tracks 3 + 4 | tape | hold **T3** for half a second, then press **T4** |
| Select, mute a pair | tape | **T1** / **Shift + T1** (T2 acts as T1 while linked) |
| Level and pan of a pair | mixer | the odd track's volume and pan (pan is a balance) |
| Record in stereo | tape | select a linked pair and record as usual |
| Undo / redo a take or edit | tape | hold **TAPE**, press **←** / **→** (both tracks of a pair in one step) |
| Channel strip, WIDTH | mixer | **T2**, then **Shift + T2** to step: synth, drum, tape, WIDTH, master |

A toast confirms each link change, and a bracket at the left of the tape screen marks each linked pair. Links are
saved per tape. While the tape records, linking and the STEFAN switch are refused (`stop recording first`).

The full player's guide, with every edge case, is in [`docs/stereo/stereo-pairs.md`](docs/stereo/stereo-pairs.md).

## Install

You build the firmware yourself from your own copy of the original firmware. Teenage Engineering's firmware is not
in this repository and can't be shared, which is why no ready-made `.op1` file is published.

You need:

- `op1_246.op1`, the original OP-1 firmware R246, unmodified (from Teenage Engineering's OP-1 downloads page);
- Python 3.9 or later (on macOS use `/usr/bin/python3`; see [`FORK.md`](FORK.md) for why);
- a Blackfin toolchain, GCC 13.3.0 and binutils. The [arranger](https://github.com/Kashkovsky/arranger) repository
  builds one with `make toolchain`.

Build:

```sh
python3 build.py --firmware /path/to/op1_246.op1 --toolchain /path/to/bfin-gcc/bin --binutils /path/to/binutils/bin
```

The firmware is written to `build/`. Move `build/generated` aside before a fresh rebuild. The build is hundekraft's
own; [`HUNDEKRAFT.md`](HUNDEKRAFT.md) has the details.

Flash:

1. Back up: on the OP-1 hold **Shift** and press **COM**, choose disk mode, and copy the TAPE, ALBUM, DRUM and SYNTH
   folders to your computer.
2. Switch the OP-1 off. Hold **COM** and switch it on, then choose **Upload firmware**.
3. Copy the `.op1` file onto the OP-1 disk and eject. The OP-1 installs it and restarts.

To roll back, flash your previous hundekraft `.op1` or `op1_246.op1` the same way. The update menu is in the boot
loader, so it works even if a build hangs. [`docs/stereo/flash-guide.md`](docs/stereo/flash-guide.md) has the details.

## Compatibility

- **Plugins.** Every hundekraft plugin export and the plugin API are unchanged, so workshop plugins and your own
  `.knl` plugins (for example the [arranger](https://github.com/Kashkovsky/arranger)) keep loading.
- **The hundekraft workshop** recognises only firmware it built. With op1-stereo installed it offers to rebuild
  from `op1_246.op1`. Doing that replaces op1-stereo with plain hundekraft. To change which plugins are in the
  firmware, build op1-stereo again instead.
- **Tapes** stay in the stock format. A pair recorded here plays as two mono tracks anywhere else.

## Documentation

| Document | What it covers |
|---|---|
| [`stereo-pairs.md`](docs/stereo/stereo-pairs.md) | Linked pairs: playing, editing, recording, the hardware checklist |
| [`stereo-instrument.md`](docs/stereo/stereo-instrument.md) | Stereo effects in the synth and drum slots |
| [`stereo-fx.md`](docs/stereo/stereo-fx.md) | Stereo tape tracks in the mix and the WIDTH stage |
| [`r246-playback-mixer.md`](docs/stereo/r246-playback-mixer.md), [`r246-record-storage.md`](docs/stereo/r246-record-storage.md) | How R246 plays and records the tape (reverse-engineering notes) |
| [`l1-dump.md`](docs/stereo/l1-dump.md) | Reading the OP-1's running L1 code over USB, for that work |
| [`FORK.md`](FORK.md) | Branches, updating to a new hundekraft release, build notes |

`git diff hundekraft..main` shows every change made to hundekraft.

## Credits and license

op1-stereo is built on [hundekraft](https://github.com/Hundekraft/op1-workshop), which builds on
[op1r](https://github.com/pcppcp/op1r) (pcppcp) and [co-op](https://github.com/coldsoldr/co-op) (coldsoldr). Their
copyright lines stay in their files.

The license is GPL-3.0-or-later with the additional permission to combine with the OP-1 firmware, the same as
hundekraft ([`LICENSE`](LICENSE), [`NOTICE`](NOTICE)). The OP-1 firmware is Teenage Engineering's and is not
covered.

OP-1 is a trademark of Teenage Engineering. This project is not affiliated with or endorsed by Teenage Engineering or
Hundekraft.
