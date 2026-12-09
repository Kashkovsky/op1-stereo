# What to test in this beta

Thanks for testing. Below is what's new in this beta, what to try and what we'd like to hear about. Anything else that seems off is welcome too.

For every area, tell us about:

- crashes, freezes or a restart, and what you did just before;
- clicks, pops, dropouts or a sound that cuts out;
- a CPU or "late" warning on the OP-1, and what was playing at the time;
- a photo of the resource monitor (Shift + Help, then T1) while it plays, if you can: the CPU row is the useful part;
- anything that looks wrong on the screen;
- how it sounds: good, bad or strange.

Where to send feedback: the [hundekraft feedback thread on op-forums](https://op-forums.com/t/hundekraft-op-1-firmware-feedback-bugs-and-just-a-good-ol-time/32216). Say which beta you're on.

## New in beta 4

**BASSO, a modelled bass.** Fingered, picked, slap and pop, and fretless from one string model, with slides, hammer-ons and ghost notes. Hold a key with GROOVE on (orange push) and it plays one of 24 bass patterns at the OP-1's tempo; [T2] picks the pattern.

- Try: each style low on the keyboard, slides between held keys, POLY chords, a few grooves at different tempos.
- Tell us: how it sounds next to a real bass, clicks at slides or hammer-ons, and the CPU row on the resource monitor with POLY and SLAP.

**HOLD octave lock.** Hold Shift and push green on HOLD. Poly and mono notes then stay at the octave you played them in, so the arrows only change what you record next. OCT LOCK shows while you hold Shift.

- Try: drop the octave, add a low note, go up and add a high one. Turn the lock off and on while a pattern plays.
- Tell us: notes that jump octave when you toggle the lock, and patterns that load at the wrong octave after a restart.

**KASTLE follows castle 1.1.** Less feedback, 25 ratio sets on green (saved sounds may land on another set), and the castle log repeats itself less.

- Try: your KASTLE sounds from beta 3, green across its whole range, the log for a while.
- Tell us: sounds that changed more than you'd like, and whether the new ratios are worth it.

**Drum sample editor: TIME and TUNE.** TIME is a new auto-cut that slices a loop on a beat grid at the OP-1's tempo, or into a number of bars. TUNE (Shift + T4) tunes one pad or every pad in semitones.

- Try: a drum loop cut by TIME at different note values and bar counts, then TUNE on one pad and on all of them. Undo both.
- Tell us: slices off the beat, and anything about TUNE that doesn't feel right.

**Channel strip.** A high-pass, a low-pass, one EQ band, drive and level on the synth and on the drums, before the effect. Press mixer, then T2, then Shift + T2. Both strips start off: Shift + green turns one on. Shift + T2 again shows the other strip, and once more closes the page. Push an encoder to put its control back to flat. You can also open it from the effect page: T3 on the synth or the drums, then Shift + T2. Shift + green push puts the strip after the effect (POST FX) or back before it. The two thin bars at the right edge are the in and out meters.

- Try: shape a synth and a kit with it. Aim a quad LFO, Pond or the master LFO at the strip (HP, LP, FQ, GN, Q, DR, LV).
- Tell us: clicks when you turn it, switch it on or move it after the effect, whether the meters match what you hear, CPU warnings with everything on, and a photo of the resource monitor with the strip on.
- Strip settings from the first beta start over.

**CREMONA** (synth): a bowed violin, viola and cello, modelled without samples. Blue moves the bow, green the vibrato, white picks the articulation (legato, detache, martele, spiccato, tremolo, pizzicato), orange the instrument.

- Try: slow legato lines with overlapping keys, fast detache, pizzicato chords, each instrument, blue from end to end.
- Tell us how it sounds next to a real violin or cello, which notes squeak or whistle, and CPU warnings with six-note chords.

**CHIMERA** (synth): a voice that sings, talks, beatboxes, whistles like a bird and trumpets like an elephant. Push blue and turn it to pick the program; push blue again to go back.

- Try: every program. In SING and SPEAK try a few styles and phrases, and type your own words (blue all the way up).
- Tell us how it sounds. This is the part we most want to hear about: which programs work, which voices sound odd, and what you'd play it for. Also CPU warnings with chords.

## New in beta 3

- Screens fit the smaller panel. Some OP-1s have one, and on those KASTLE, KHORUS, DIMENSION and HIM sat too far left with their labels cut off. Fixed.
- DIMENSION keeps a small gap at both edges of the screen.
- Gin works after a restart, also when its kit is on another drum slot. Edits made after a restart are saved, and it doesn't get stuck on ERROR any more.
- HIM's knobs are quicker: a number goes end to end in about as many clicks as a stock synth knob.
- ELG's blue knob moves smoothly, without jumps in pitch or level.
- A sound with a MATRIX LFO, loaded on a build without MATRIX, gets tremolo switched off, the same as on 3.2.6.

## New in beta 2

- HIM uses about half the CPU it did in beta 1, and sounds the same.
- MATRIX uses about a sixth less CPU.
- DIMENSION's second page is now on the Shift layer. Hold Shift and turn.
- OUTATIME has four drive shapes. Hold Shift and turn orange.

If you saved DIMENSION sounds with accent or slide in beta 1, they come back with other values. Set them again.

## New plugins

These are new in this beta. Saved sounds that use them need the beta: on the stable version they load with a stock engine or effect instead.

**KASTLE** (synth): an FM drone with a castle and its village on the screen.

- Try: hold chords, turn all four knobs and their Shift layer, push orange for drone mode, push white for the castle log, press T2 for its help page.
- Tell us: clicks when a drone crossfades to the next one, CPU warnings with drone mode and long chords, and whether the screen stays smooth.

**KHORUS** (effect): a chorus with one to three voices and its own animated page.

- Try: put it on a synth, the drums and the master. Push white to switch the sweep. Hold Shift for voices, feedback and the low and high cut.
- Tell us: clicks when you change voices or the sweep, and whether the master's stereo sounds right.

**MATRIX** (LFO type): up to eight rows of LFOs and envelopes, each with its own target.

- Try: pick it on the LFO page, add rows, aim them at the engine, the envelope, the effect, volume and pitch. Try tempo sync with the tape running and stopped. Save a sound, restart and load it again.
- Tell us: rows that lose their settings, sync that drifts, and anything the drum page does differently. Also any CPU warning with all eight rows running.

**DIMENSION** (synth): six voices, one morphing oscillator and a thick ensemble. Chords are now compressed together.

- Try: big chords with high resonance. Hold Shift and turn for the filter envelope (env, decay, accent and slide).
- Tell us: how chords sound compared with single notes, any pumping or clipping, and whether the Shift layer is easy to find.

**HIM** (drums): a synthesized kit where every hit throws a solid into a glass box.

- Try: the four HIM kits in the drum preset list, GHOST (hold blue push and turn blue), long decays and busy patterns.
- Tell us: CPU warnings with a full kit, ghost hits that get out of hand, and how the box looks. Try a busy kit with long decays again: HIM is much lighter now.

**OUTATIME** (synth): chords now drive and limit together, as one signal. New in beta 2: four drive shapes (warm, hard, tube and fold). Hold Shift and turn orange.

- Try: chords with the drive up, then single notes. Try each shape, save the sound, restart and load it again.
- Tell us: if the loudness or character changed in a way you don't like, a shape that doesn't come back after a restart, and which shapes you'd keep.

## Sequencers and LFOs

**HOLD**: patterns up to 32 steps, a new MULTI mode with four mono tracks, and new knob places: white is transpose, orange is length.

- Try: MULTI (hold Shift and turn green), record a bass line on track 1 and a melody on track 2, erase one track. On the drum page, change the octave while a pattern plays.
- Tell us: tracks that overwrite each other, wrong pads on the drum page, and patterns saved in 3.2.6 that don't load as before.

**Quad LFO**: the page works like the master LFO now. Orange picks the wave, and Shift gives type, smoothing, polarity and sync. Polarity is new.

- Try: + and - polarity, your older sounds with LFOs.
- Tell us: older sounds that changed, and whether the new layout is clear.

**C64arp RANDOM**: now picks the octave at random too.

- Try: RANDOM with one key and Octaves at 2 or more.
- Tell us: whether it still feels musical.

## Sampling and effects

**Granular**: blue push for PITCH, green push for SHAPE, and a new screen. Grains now stay inside the recording, so saved sounds play a little differently.

- Try: your saved granular sounds, all six shapes, pitch up and down.
- Tell us: sounds that changed too much, and how the new screen looks.

**In a room**: synced loops restart on a shorter part at slow tape speeds, free loops don't dip where they wrap, and FREE loops go up to 7.6 seconds.

- Try: slow tape speeds and low tempos, long free loops, sounds you saved with it.
- Tell us: dips, clicks at the loop point, and saved sounds that changed.

**Lazy chop** in the drum sample editor: play a sample and tap keys to slice it across the pads.

- Try: chop a drum loop and a long recording.
- Tell us: slices in the wrong place and anything confusing about how it works.

**FX list**: scrolling through the effects no longer clicks at each change.

- Try: scroll the FX list with a sound playing, on a synth, the drums and the master.
- Tell us: any click that's left.

## Startup and the workshop

**Faster boot and preset loading.** The resource monitor's pages 7 to 10 show how long each boot stage took.

- Try: restart a few times with many presets saved.
- Tell us: how long it takes compared with 3.2.6, and a photo of those pages if you can.

**Plugin memory bar** on this page: green, orange near the top, and red when your selection won't fit. Red blocks Build and Send.

- Try: tick everything, then untick plugins until it fits. Add your own plugin files if you have any.
- Tell us: a build that the bar says fits but where the OP-1 skips plugins at start.
