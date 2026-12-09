# What to test in this beta

Thanks for testing. Below is what's new in 3.2.7 beta 1, what to try and what we'd like to hear about. Anything else that seems off is welcome too.

For every area, tell us about:

- crashes, freezes or a restart, and what you did just before;
- clicks, pops, dropouts or a sound that cuts out;
- a CPU or "late" warning on the OP-1, and what was playing at the time;
- a photo of the resource monitor (Shift + Help, then T1) while it plays, if you can: the CPU row is the useful part;
- anything that looks wrong on the screen;
- how it sounds: good, bad or strange.

Where to send feedback: the [hundekraft feedback thread on op-forums](https://op-forums.com/t/hundekraft-op-1-firmware-feedback-bugs-and-just-a-good-ol-time/32216). Say which beta you're on.

## New in 3.2.7 beta 1

**Gin fixes.** Gin works after a restart, also when its kit sits on another drum slot, and edits made after a restart are saved. It no longer gets stuck on ERROR. The crash when you changed an effect on a Gin kit after a restart (db2.cpp, "unrecognized token") is fixed. A sound too big to save now says so instead of crashing.

- Try: pick Gin on the drum page, play and edit it, restart the OP-1, then switch the effect on and off and pick another one. Restart again and check your edits are still there.
- Tell us: any crash, ERROR or "too big to save" message, and what the kit was.

**HOLD.** Patterns can be up to 32 steps. White now sets the transpose and orange the length. Hold Shift and turn green for MULTI: four mono tracks, each kept at the octave you recorded it in. Push green or white to pick a track. Hold Shift and push green for the octave lock, which keeps poly and mono notes at the octave you played them in.

- Try: a 32-step pattern, a bass line and a melody on two MULTI tracks at different octaves, and the octave lock while a pattern plays.
- Tell us: notes that jump octave, tracks that wipe each other, and patterns that come back wrong after a restart.

**Quad LFO.** The page works like the master LFO now: orange picks the wave, and with Shift held you get type, smoothing, polarity and sync. The new polarity setting lets an LFO swing both ways, only up (+) or only down (-).

- Try: your saved quad LFO sounds, then + and - on a filter or a volume.
- Tell us: saved sounds that move differently than before.

**C64arp.** RANDOM now picks the octave at random too, so a single held key jumps between its octaves.

- Try: RANDOM with one key and with a chord, at a few octave settings.
- Tell us: whether it still feels musical, and any note that sticks.

**FX list.** Scrolling through the effects no longer clicks each time the effect changes.

- Try: scroll the FX list while a chord plays, on the synth, the drums and the master effect.
- Tell us: any click, pop or gap that's left.

**Drum sample editor: lazy chop, TIME and TUNE.** In auto-cut (Shift + T3), press T2 for the new modes. TAP plays the sample and you tap keys where the slices should start. TIME cuts the sample on a beat grid at the OP-1's tempo, or into a number of bars. Shift + T4 opens TUNE: one pad, or all 24 at once in semitones.

- Try: chop a drum loop by tapping, then the same loop by TIME at a few note values. Tune one pad, then all of them. Undo each.
- Tell us: slices that land late or early, and anything that feels awkward.

**Channel strip.** A high-pass, a low-pass, one EQ band, drive and level on the synth and on the drums, before the effect. Press mixer, then T2, then Shift + T2. Both strips start off: hold Shift and turn green right to switch one on. Shift + T2 again shows the other strip, and once more closes the page. Push an encoder to put its control back to flat.

- Try: shape a synth and a kit with it. Aim a quad LFO, Pond or the master LFO at the strip (HP, LP, FQ, GN, Q, DR, LV).
- Tell us: clicks when you turn it or switch it on, CPU warnings with every stage on, and what you think of the screen.

**CHIMERA** (synth): a voice that sings, talks, beatboxes, whistles like a bird and trumpets like an elephant. Push blue and turn it to pick the program, then push blue again to go back.

- Try: every program. In SING and SPEAK try a few styles and phrases, and type your own words (blue all the way up).
- Tell us how it sounds. This is the part we most want to hear about: which programs work, which voices sound odd, and what you'd use it for. Also CPU warnings with chords.

**ELG.** Blue moves one interval a click, in order, and the new interval fades in instead of sliding up or down to it. Every knob now moves its part of the moose smoothly.

- Try: turn blue slowly and quickly while you hold a chord.
- Tell us: any step, click or jump in level.

**In a room.** A synced loop keeps going at a slower tape speed or tempo instead of going quiet until the next bar. Free loops can be up to 7.6 s (past 3.8 s they're recorded lo-fi) and no longer dip in level where they wrap. The LOOP page says LO-FI where it said 11K.

- Try: a synced loop with the tape slowed down, and a long free loop.
- Tell us: gaps, clicks at the wrap, or a loop that drifts off the beat.

**Granular.** Push blue for PITCH (-24 to +24 semitones) and green for SHAPE, the grain's envelope. Grains are centred on the position, so saved granular sounds play a little differently. The screen is new too.

- Try: your saved granular sounds, every SHAPE, and PITCH on a held chord.
- Tell us: saved sounds that changed too much, and how the new screen reads.

**Faster boot.** Presets load faster when the OP-1 starts. Pages 8 to 11 of the resource monitor (Shift + Help, T1) show how long each part of the boot took.

- Try: restart a few times, with and without a lot of saved presets.
- Tell us: a photo of those pages if the boot feels slow.
