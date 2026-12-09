@@ before: # What's new {#whats-new}
# This beta {#beta}

You're reading the manual of a beta: a test build for beta testers, not a release. It has everything in the stable version, plus the new plugins below. Some of it may change before the release, and some of it may break.

- New synths: [AHU](#ahu), [BASSO](#basso), [CHIMERA](#chimera), [CREMONA](#cremona), [PLATTER](#platter) and [SPOOL](#spool), a tape keyboard with a tape behind every key.

Back up your tapes and sounds before you install it. If something goes wrong, tell us what you did and what the OP-1 showed.

## Go back to the stable version {#beta-back}

Open the stable workshop at [hundekraft.github.io/op1-workshop](https://hundekraft.github.io/op1-workshop/) and update your OP-1 there, over USB or with a file. Over USB it can't patch the beta's firmware, so it asks for your `op1_246.op1` once and sends the whole update. The beta-only plugins are removed from the OP-1.

Sounds you made with AHU, BASSO, CHIMERA, CREMONA or PLATTER need the beta. On the stable version they load with a stock engine or effect instead, and they sound right again when you go back to the beta.

@@ before: ## VOX {#vox}
## CREMONA {#cremona}

!tag A bowed violin, viola and cello.

CREMONA plays a violin, a viola or a cello with a bow. There are no samples: each note is a string that the bow drags and lets go of hundreds of times a second, as a real bow does, and the instrument's wooden body colours it. The body was tuned to recordings of a real violin and cello.

!fig synth-cremona-native | CREMONA's violin while a note plays: the bow in blue across the strings, the finger in green, and the string bending as the bow pulls it.

| Encoder | Turn | Push, then turn | [Shift] + turn |
|---|---|---|---|
| {blue} | Bow: left plays light and far from the bridge, right plays firm and close to it | Attack: from a slow swell to a hard bite | |
| {green} | Vibrato: none at the left, the natural one in the middle, wider and faster to the right | Glide: how a slur of a fourth or more slides | |
| {white} | Articulation: legato, detache, martele, spiccato, tremolo, pizzicato | | Swell: held notes grow louder |
| {orange} | Instrument: violin, viola, cello | | Wolf: the cello's wolf note (0 is off) |

In legato, a key you play while another is still held slurs on the same string without a new bow stroke. Let go of it and the string goes back to the note you're still holding, so trills work. The other articulations play chords, and detache changes bow direction on every note.

How hard you play sets the bow's speed. CREMONA shapes its own level, so [T2]'s envelope doesn't change it. Hold a note long enough and the bow runs out and turns around by itself.

## BASSO {#basso}

!tag An electric bass, played by a physical model, with grooves.

BASSO models a bass string instead of playing samples: where you pluck it, the pickups, the frets it slaps against and how it rings. One model plays four styles: fingered, picked, slap and pop, and fretless. Hold a key with GROOVE on and BASSO plays a bass line in time with the OP-1.

!fig synth-basso-native | BASSO: the neck and body from above, the string that sounds, your plucking hand in green and the pickups lit by TONE.

| Encoder | Turn | [Shift] + turn |
|---|---|---|
| {blue} | Style: FINGER, PICK, SLAP, FRETLESS | Play mode: SLIDE, HAMMER, MONO, POLY, then the same four in drop D |
| {green} | Touch: where and how hard you pluck. SLAP: thumb weight and pop. FRETLESS: the "mwah" | Slide time, 40 to 400 ms |
| {white} | Tone: neck pickup with the tone rolled off, neck, both pickups, bridge | Amp: clean DI, then compressed, then driven |
| {orange} | Mute to sustain: foam mute, normal, long and bright | Action: standard, then lower for more fret clank and buzz |

BASSO plays one note at a time in SLIDE (the default) and HAMMER. Press a key while you hold another and it slides there fret by fret, or hammers on. FRETLESS glides instead. Let go of the upper key and it goes back to the one you hold. MONO plucks every note. POLY lets up to four strings ring, for double stops and chords.

The OP-1's keys don't send velocity, so Touch sets how hard you play. Play the same note twice quickly and the second one is a ghost note, a muted thud. Over MIDI, velocity works as on a real bass, and very soft notes are ghost notes.

### Grooves {#basso-groove}

Push {orange} to turn GROOVE on. Hold a key and BASSO plays a pattern in 16ths at the OP-1's tempo, in the key you hold. Press another key to move it there. Let go of all keys and it stops. The style knob plays the pattern too: in SLAP the octaves are popped.

[T2] is the groove page:

| Encoder | Turn |
|---|---|
| {blue} | Pattern, 24 of them: root 8ths, pump 16ths, octaves, disco, gallop, Motown walk, soul, funk, slap, one drop, dub, bossa, country, house, new wave, boogie, hip-hop, fretless slides, tumbao, gospel, techno, motorik |
| {green} | Swing |
| {white} | Feel: how much the accents and ghost notes stand out |
| {orange} | Spice: plain, or with the fills and extra notes |

!fig synth-basso-groove-native | The groove page: the pattern's steps, tall for accents and small for ghost notes, with slides and hammer-ons marked in green.

## SSSNAKE {#sssnake}

!tag A snake charmer's pipes: a reed melody over two drones that keep going.

SSSNAKE is a model of the pungi, the snake charmer's pipe: reed pipes blown through a gourd. One pipe plays the melody. Two more hold drones that keep sounding after you let go, as the player's circular breathing keeps the real one going. Each pipe is a physical model of a reed on a cylindrical tube, so like a clarinet it gets brighter and buzzier the harder you blow. The screen is drawn by Rackes: three cobras rise from their baskets, the right one with the melody, the other two with the drones.

!fig synth-sssnake-native | SSSNAKE playing a phrase over its drones: all three cobras up out of their baskets.

| Encoder | Turn | [Shift] + turn |
|---|---|---|
| {blue} | Breath: from an airy, soft tone to a hard, bright one | Rate of the vibrato and the gamak swing |
| {green} | Reed: soft like a clarinet, then nasal, then buzzy | Gourd: the pitch of the body's resonance |
| {white} | Drone: off at 0, then the tonic, then a second drone, then a low octave | Tonic: KEY (the first key you play sets it) or a fixed C to B |
| {orange} | Charm, the ornaments: slides between notes, grace notes, a turn on big leaps, vibrato on long notes, and past about half a wide swing up from the note | Interval of the second drone: fifth, fourth, octave or unison |

The melody pipe plays one note at a time, the newest key. Let go and it drops back to a key you still hold, so you can trill by holding one key and tapping another. Legato notes slide into each other. Fast notes get short slides, and long notes grow vibrato.

The drones start with the first key, an octave below it, and carry on with no key held. Push {white} to let them breathe out; the next key or another push starts them again, and in KEY mode they take the new key's note. Push {orange} to overblow: the melody pipe jumps to its twelfth for a moment.

[T2] shapes the breath, not the volume: attack is how the breath starts, decay and sustain how it settles, release how it stops. Higher velocity blows a little harder.

## AHU {#ahu}

!tag A string-machine choir, sung by three stone heads.

AHU is a choir in the style of the late-70s string machines: warm "aah" and "ooh" voices like a Roland VP-330's, thickened by an ensemble like a Solina's, with a Mellotron-style tape on the orange knob. Each of the three moai is a section of the choir. A head lights up when its section is in the mix, glows brighter while it sings, and its mouth takes the shape of the vowel. The cassette's reels turn while you play. The screen is drawn by Rackes.

!fig synth-ahu-native | AHU singing "ah" with the mixed choir: all three heads lit, mouths open.

| Encoder | Turn | [Shift] + turn |
|---|---|---|
| {blue} | Vowel: mm (a hum), oo, oh, ah, eh, ee, with real vowels all the way between | Bloom: how slowly the vowel opens when a note starts, and how slowly it closes a little after you let go |
| {green} | Sections: low men, men, mixed (men with women an octave up), full choir, women only | Bright: more presence and air |
| {white} | Ensemble: from one clean voice to a wide, moving choir | Vibrato, which comes in a moment after each note starts, as singers do |
| {orange} | Tape: 0 is clean. Turn it up for the tape's slow start, wow and flutter, a duller top, saturation and a little hiss | Breath, up to a whisper |

Push {orange} for the tape runout. A held note then stops after about 8 seconds, as a real Mellotron tape runs out, and the reels stop with the tape hanging slack. Play the key again for a fresh tape. A new sound starts with the runout off.

The [Shift] layer starts at 0, the default feel. The knob marks show it while you hold [Shift]. [T2] is the amp envelope as usual, and velocity sets the level. A long attack on [T2] with a slow Bloom gives the classic swelling pad.

AHU has its own ensemble, so a chorus effect after it (KHORUS, JUNI chorus) doubles up. Try it with the chorus off first.

## PLATTER {#platter}

!tag Dusty electric keys, played off a record.

PLATTER plays a Rhodes, a Wurlitzer, a Clavinet or a Pianet as if someone had sampled it off an old record. There are no samples. Each instrument is a model of its tine, reed or string and of the pickup that hears it, and the turntable is modelled as well. The turntable sits on the output, so every note of a chord warps together, as it would on a real record. The screen is drawn by Rackes.

!fig synth-platter-native | PLATTER's Rhodes while a chord plays: the record turning, the tonearm down on it and the red marks flashing with the crackle.

| Encoder | Turn | [Shift] + turn | Push |
|---|---|---|---|
| {blue} | Instrument: RHODES, WURLI, CLAV or PIANET. A note you hold keeps its instrument | Tremolo: off at 0, then faster and deeper. The Wurlitzer keeps its own speed and you set the depth | Sustain pedal, on or off |
| {green} | Bark: how hard the hammer is and how close the tine sits to the pickup. Soft and round, then bell-like, then barking, then the amp pushed | Tone: brighter. On the Clavinet it is the pickup switch: bridge, both, neck, both out of phase | Phaser on or off |
| {white} | Wow: how warped the record is. A little sounds sampled, a lot sounds seasick | Damper: how quickly a note stops after you let go. At the top there is no damper | Record speed: 33, 45 or 78 |
| {orange} | Dust: crackle, hiss, rumble and an older, duller record | Brake: how long the record takes to stop | Brake: the record slows to a stop. Push again to start it |

The instruments fade by themselves, and the dampers stop them when you let go, so [T2] does nothing here. Velocity (from MIDI) sets how hard a note is struck: louder and brighter, with more bark on the Rhodes and the Wurlitzer. The record's noise plays only while notes do and fades after them, so it doesn't run on your tape. If you leave the screen with the record stopped, it starts again by itself.

@@ before: ## VOX {#vox}
## CHIMERA {#chimera}

!tag A voice that sings, talks and beatboxes.

CHIMERA is a model of a human voice: a throat, a mouth and a nose that air flows through. Its vowel shapes come from Jameson Hodge's CHIMERA vocal synth (MIT licence). It can hold a vowel, sing words, speak a phrase, beatbox, whistle like a bird or trumpet like an elephant. The screen shows a cut-away head, with the tongue, lips and air moving as it plays.

Push {blue} and turn it to pick the program: PLAY, SING and SPEAK with a man's, a woman's or a child's voice (the third SPEAK voice is a robot), then BEATBOX, BIRD and ELEPHANT. Push {blue} again to go back to its first job. In the same way, push {green} for the nose and {white} for grit, from a pressed voice to vocal fry.

!fig chimera-play | CHIMERA in PLAY MAN while a chord plays: the tongue in red and the air in green dots.

| Program | {blue} | {green} | {white} | {orange} |
|---|---|---|---|---|
| PLAY | Vowel, u to i | Mouth | Breath | Vibrato |
| SING | Style; at the top, your own words | Phrase | Breath | Vibrato |
| SPEAK | Style; at the top, your own words | Phrase | Speed | Melody |
| BEATBOX | Size | Punch | Noise | Tune |
| BIRD | Trill | Beak | Breath | Chirp |
| ELEPHANT | Vowel | Mouth | Breath | Trumpet swoop |

!fig chimera-page2 | Push {blue} and turn it to pick the program, here SING WOMAN. The next word and the phrase show on the right. | small

In SING each key sings the next syllable of the phrase at its pitch, and the vowel lasts as long as you hold the key. SING is one voice: a key you play while another is still held carries on from it and slides to the new pitch. In SPEAK each key says the whole phrase. There are 16 styles, each with 128 phrases. Turn {blue} to the top to type your own words; the OP-1 keeps them for every CHIMERA sound. In BEATBOX the twelve keys of an octave are twelve mouth drums.

CHIMERA shapes its own level, so the OP-1's envelope and velocity don't change it. A sung word or a spoken phrase finishes after you let go.

