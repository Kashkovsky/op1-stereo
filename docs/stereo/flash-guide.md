# Flashing an op1-stereo test build

A test build is a whole hundekraft 3.3.2 firmware with the stereo changes. You install it the same way as any
hundekraft build: through the OP-1's firmware update menu. The update menu is in the OP-1's boot loader, not in the
firmware, so it is always there, even when a build hangs on the boot screen.

## Before you start

1. **Back up your tapes and sounds.** On the OP-1, hold Shift and press COM, then choose disk mode. Copy the TAPE,
   ALBUM, DRUM and SYNTH folders to your computer, then eject. (The workshop's "How to back up and format" link shows
   the same steps.)
2. **Keep the two rollback files at hand:** your current `~/Downloads/hundekraft-3.3.2.op1` (the workshop build you
   run now) and the original `~/Downloads/op1_246.op1`.
3. **Check the file.** Compare the build's SHA-256 with the value in the message that sent it to you:

   ```sh
   shasum -a 256 op1-stereo-*.op1
   ```

## Install the test build

1. Switch the OP-1 off.
2. Hold COM and switch it on. The firmware update menu appears.
3. Choose **Upload firmware**. The screen asks for USB; plug in the cable and the OP-1 appears as a disk.
4. Copy the test `.op1` file onto that disk and eject it. The OP-1 installs the file and restarts.
5. Check the boot screen says hundekraft 3.3.2 and the OP-1 starts normally.

Your own uploaded plugins (the arranger) live outside the firmware file. If one is missing after the install, add it
again from the workshop's **Your plugins**. Do not use the workshop's **Review changes / Send to OP-1** while a test
build is installed unless you mean to replace it: when the workshop decides a firmware upgrade is needed, it installs
its own core over the test build.

## Test

Follow the hardware checklist for the build: `docs/stereo/stereo-fx.md` (stereo effects per track) or
`docs/stereo/stereo-pairs.md` (linked stereo track pairs). Note the step number and what you heard for anything that
differs from *Expected*.

## Roll back

- **To your previous hundekraft:** hold COM while switching on, Upload firmware, copy
  `~/Downloads/hundekraft-3.3.2.op1`, eject.
- **To stock TE firmware:** the same with `op1_246.op1`.
- **If the OP-1 hangs on the boot screen:** the same. The update menu still works.
- **If a tape plays wrong after a test:** stop using that tape, roll back, and copy the backed-up TAPE folder back in
  disk mode.

Settings written by a test build: the strip's WIDTH settings are saved in a new row format (`4:`) only while a width is
set. Older strips read such a row as defaults. Set every WIDTH back to 0 % before rolling back to keep your strip
settings.
