# PINBOARD

A three-oscillator voice after the EMS VCS3: osc 1 a bent sine, osc 2 a triangle that narrows to a pulse, osc 3 as a
modulator (0.025 to 500 Hz), coloured noise, a ring modulator, the VCS3 diode ladder that squeals, and a looping
trapezoid envelope on T2. A pin board of 8 sources by 8 destinations routes the modulation. Unreleased (post-3.3 beta).

## Controls (T1)

| Encoder | Turn | Shift + turn | Push |
|---|---|---|---|
| blue | SHAPE | OSC 2 TUNE (8 intervals) | in edit mode: nothing |
| green | FREQUENCY (half key tracking) | NOISE (level and colour) | in edit mode: nothing |
| white | RESPONSE (the last fifth squeals) | RING | in edit mode: nothing |
| orange | PATCH: 64 patterns, then CUSTOM | OSC 3 RATE | the pin editor, in and out |

T2 is the trapezoid: ATTACK, ON, DECAY, OFF (at the top MANUAL: no repeat, hold while the key is down).

## The pin board

Sources (rows): osc 3, the envelope (trapezoid), tilt X, tilt Y, noise, osc 2, the key, a random value a note.
Destinations (columns): osc 1 pitch, osc 2 pitch, filter, response, shape, ring, noise level, level. A pin is full
(a white dot), gentle (a green ring with a dot) or inverted (a red dot with a bar). Two crossings do nothing: osc 2
into its own pitch, and a full or gentle envelope pin into the level (the level is at its top already).

## The pin editor

PATCH's last step, after the 64 patterns, is CUSTOM: the sound's own board, saved with it (16 bytes of engine data).
Turning PATCH never changes it, so you can try patterns and turn back to CUSTOM. A sound without one starts empty.

Push orange on CUSTOM and the screen becomes the big board. Push it on a pattern and that pattern is copied into
CUSTOM first (replacing what was there) and PATCH moves to CUSTOM. Blue picks the source, green the destination, white
sets the pin there: off, full, gentle, invert. Every change is heard at once and saved. Push orange again to go back.
A T key, the T2 page or another sound also ends edit mode.

## The 64 patterns

Pitch: direct, vibrato, chorus, siren, dive. Level and shape: tremolo, pwm, gate, bloom, throb. Filter: sweep, wah,
acid, reverse, res sweep, breathe, whistle. Tilt: tilt bend, tilt filter, tilt wah, tilt morph, tilt ring, joystick.
Ring and FM: ring sweep, ring pluck, bell, growl, snarl, fm wide, cross. Noise: wind, surf, breath, steam, rain, rasp,
crackle. Random: random, scatter, dice, accent, detuned, rand ring, lottery. Drums: zap, kick, tom, snare, hat, clap,
cowbell, laser. Gentle: drift, air, glow, shimmer, haze. Chaos: tangle, storm, machine, swarm, glitch, meltdown, chaos.

## Files and checks

- `pinboard.c` the voice and the C passes, `pinboard_kern.S` the Blackfin passes (`kern_check.py`: bit-exact on bcore)
- `pinboard_pins.h` the board, the 64 patterns and their names; `pinboard_edit.c` the editor and the board in use
- `pinboard_screen.c` the screens (main, Shift, edit mode, T2), drawn in code
- `presets.py` the 13 presets (`presets/*.aif`); `harness/pinboard_test.c` and `harness/pinboard_presets.py` on the host
- goldens: `harness/golden/engine_pinboard*.png` (`engine_pinboard_edit*` the editor, `_shapes` the pin shapes)
- ARCHITECTURE.md "PINBOARD" has the details.
