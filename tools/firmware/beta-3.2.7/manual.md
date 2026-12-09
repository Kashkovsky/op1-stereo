@@ before: # What's new {#whats-new}
# This beta {#beta}

You're reading the manual of a beta: a test build for beta testers, not a release. It has everything in the stable version plus what's listed below. Some of it may change before the release, and some of it may break.

- New synth: [CHIMERA](#chimera), a voice that sings, talks and beatboxes.
- New on the mixer: the [channel strip](#strip) for the synth and the drums.
- [HOLD](#hold): 32 steps, four-track MULTI and the octave lock.
- [Quad LFO](#quad): the master LFO's layout and a polarity setting.
- [C64arp](#c64arp): RANDOM picks the octave too.
- [Drum sample editor](#sampedit): lazy chop, chop by time and tune.
- [Elg](#elg): blue moves one interval a click, and the new one fades in.
- [In a room](#in-a-room) and [Granular](#granular): updates from op1r.
- Fixes: Gin after a restart, and no click when you scroll the FX list.

Back up your tapes and sounds before you install it. If something goes wrong, tell us what you did and what the OP-1 showed.

## Go back to the stable version {#beta-back}

Open the stable workshop at [hundekraft.github.io/op1-workshop](https://hundekraft.github.io/op1-workshop/) and update your OP-1 there, over USB or with a file. Over USB it can't patch the beta's firmware, so it asks for your `op1_246.op1` once and sends the whole update. CHIMERA and the channel strip are removed from the OP-1.

Sounds you made with CHIMERA need the beta. On the stable version they load with a stock engine instead, and they sound right again when you go back to the beta. An LFO aimed at the channel strip moves LFO 4's phase offset on the stable version instead, and a quad LFO set to + or - plays as a random value per note.
