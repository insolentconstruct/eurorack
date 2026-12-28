# Feature details

The full description of each feature, with its limits and exceptions. Start with [FEATURES.md](FEATURES.md); come here when it doesn't answer your question. Numbers, saved data and flash use are in [INTERNALS.md](INTERNALS.md).

## Options page

[A] is the quality button; [M] is CV assign. Hold [M] alone for three seconds with the mix knobs still, then release. Tap [M] to change pages. All three mix LEDs pulse while the entry hold continues; after release, the indicated page LEDs pulse. Reopening remembers the page until power-off; startup selects page 1. Custom layouts can add pages 6-7 (DRY/WET and REVERB, then all three); taps skip empty pages.

[A] previews each stored value in turn for about two seconds, with its knob LED steady. Turn a knob or tap SEED to end preview. While it runs, the steady LED can sit on the page's own LED, which then does not pulse. Move a knob more than a tenth of its travel to take over; [A] shows its setting. Unused knobs do nothing.

Page / pulsing LED  FEEDBACK      DRY/WET           REVERB
1 / FEEDBACK        Pitch scale   Random pitch steps  Attacks
2 / DRY/WET         Frozen feedback  Delay mode      Reverb character
3 / REVERB          Processor     Synth             Synth start
4 / FEEDBACK and DRY/WET  LED brightness  SEED latch    Limiter
5 / FEEDBACK and REVERB  Resonator  Resonator material  Resonator ring time

Changes save about a second after turning stops. Wait before power-off. Hold [M] for three seconds or press another button to close; mix controls catch up smoothly. On page 1 with Scale selected, SEED taps step the scale instead of closing. The exit press does nothing else until the button is released. The page LED flashes on entry, close and a confirmed save. If a save is refused, [A] blinks slowly red and the edits stay active. Beads retries once when power and storage allow. First values are steady green; later values use yellow, red and blinking colours. See [OPTIONS.md](OPTIONS.md) for every value.

Output limiter: REVERB on page 4 selects Stock, Fast release or Off in thirds, indicated by steady green, yellow or red respectively. Off can hard-clip loud peaks.

Pitch scale. Three zones: Off, Chromatic and Scale. The factory bank cycles through Fifths (steady coral), Major (steady amber), Minor (steady blue), Major pentatonic (slow amber), Minor pentatonic (slow blue), Pelog (steady teal), Raag Bhairav (steady violet) and Raag Shri (two pink pulses). Tap SEED in Scale to step; holds do nothing, and taps neither trigger nor latch. Pelog and the raags are microtonal. Pitch scale snaps each new grain's final pitch after combining PITCH, CV and randomness, including Beads wavetable grains. Plaits, Rings, Spectral and the resonator also follow Pitch scale. Grains already playing, the continuous wavetable oscillator and delay pitch keep their pitch. Hygrostat can replace and reorder this bank, including each scale definition, colour and flash pattern. Use the guide generated for your profile.

Random pitch steps selects Free, Fifths and octaves or Recent notes in thirds (steady green / yellow / red). Fifths and octaves snaps counter-clockwise PITCH randomness relative to the PITCH setting. For a C note, this gives C/G across octaves; G below C is a downward fourth. Recent notes, with PITCH patched, gives each new grain one of the last notes sent to PITCH, relative to the PITCH setting (a negative CV plays below it); turning the attenurandomizer further counter-clockwise chooses from more of them (up to eight); a steady glide of 0.13 semitone per second or faster counts where it stops. The list empties when you leave Recent notes, unplug PITCH or the synth starts. While Oliverb is active the list is kept, even if you unplug PITCH and plug it back before leaving. Unpatched it plays as Free. Free and clockwise stay continuous before Pitch scale, which applies afterward and can change the interval. This affects granular playback and Beads wavetable grains, not the delay pitch, the continuous oscillator, Plaits or Spectral; in the wavetable synth Recent notes plays as Free.

Attacks selects Off, Snap or Snap and trigger in thirds. Hits are detected relative to the recent input level, before the input gain. Snap uses the last 64 hits recorded: each new grain's start moves back to the nearest earlier hit within a tenth of a second, if there is one. TIME still scans continuously, so Snap does not slice the buffer. Turn Attacks on before freezing; an already frozen recording is not analysed. Snap and trigger also starts a grain on each hit, on top of DENSITY's grains (at noon, hits only) and while frozen too. Only granular playback uses hits: not delay, Spectral or the synths. SEED and its cable work as usual.

Reverb character selects Stock, Clouds-style, Plate or Bloom in quarters. Clouds-style adds diffusion until manually set. Switching fades sound and clears the tail.

Frozen feedback selects Stock or Evolving. Evolving fades in to soften and drift frozen grains, or frozen delay slices in delay mode, controlled by FEEDBACK; it stops with FREEZE off.

Processor selects Granular (green), Spectral (yellow), Oliverb (red) or Abyss (pulsing red) in quarters. Spectral uses Mutable Instruments Clouds. TIME selects a spectrum, SIZE warps it, SHAPE quantizes it, PITCH shifts it and DENSITY controls renewal and phase scrambling. SEED glitches; FREEZE holds, and FEEDBACK then raises the reverb, as on Clouds. That extra reverb comes and goes with the freeze envelope, a two-second time constant: a second after release about six tenths of it is left, after eight seconds almost none. REVERB plus the extra stops at maximum, so with REVERB high the fade is heard later. In Spectral the reverb's decay ramps sample by sample when REVERB or that extra moves. Random controls update per spectrum. Mixing, quality and assignable CV work normally; the R gate follows the grain clock that DENSITY would set, not the spectrum renewal. Unavailable: diffusion, stereo width, monophonic grains, Evolving, Attacks, Random pitch steps, TIME Scan, delay, buffer trim, FREEZE autosave and the wavetable synth. Switching to Abyss, or between Granular and Spectral, resets the recording. A saved frozen buffer returns with Granular. Processor changes fade and wait for FREEZE to be released.

With PITCH modulation at zero, Abyss PITCH is off near noon. Either side adds subtle detune in both directions. Farther out, the fifth and octave shift up clockwise and down counterclockwise. PITCH CV follows the same sweep. Upward shimmer rolls off near the quality's upper frequency limit. ASSIGN cycles Gravity, Mix and Tone.

Oliverb is Parasites' Oliverb adapted for Beads, a modulated pitch-shifting reverb. It always runs at Parasites' 32 kHz; the quality sets input clipping and the quality to return to. TIME sets pre-delay, SIZE sets tank size, PITCH shifts feedback, DENSITY sets decay and SHAPE sweeps the damping filters. DRY/WET crossfades, FEEDBACK controls modulation rate and REVERB controls modulation depth. FREEZE holds the loop while pitch shift and modulation continue. As in Parasites, high DENSITY can self-oscillate after the input stops; FREEZE is the deliberate hold.

Synth selects Beads (Stock), Plaits or Rings. Plaits has six voices. Triggers advance voices. TIME, SIZE and SHAPE with their CVs act on every sounding voice (older notes of a few costly models hold theirs) and PITCH on the newest (except 6-op FM patch selection, the TIME of Speech, LPC Words and Shakers notes, the PITCH of Scanned, Lockstep, Buzz, Plucked, Fluted, Saw Comb, Shakers and Brass notes and the SIZE of Wave Scan notes, set when the note starts); each note keeps its model, its random offsets and, once the next one starts, its pitch. FEEDBACK selects one of eight models in the current bank; TIME controls HARMONICS, SIZE controls TIMBRE and SHAPE controls MORPH. DRY/WET sets decay, not the oscillator/grain balance it sets in the stock synth; FREEZE sustains. Other grain controls remain. On page 3, DRY/WET selects playable synths from left to right in Beads, Plaits, Rings order (green, yellow, red). It uses thirds with three, halves with two, and any position with one. While Rings plays, hold [A] and press FREEZE to step its polyphony: one, two or four voices ([A] flashes green, yellow or red).

Synth start selects Automatic (Stock), starting after ten seconds with both inputs unpatched, or Manual. On Manual with both audio inputs unplugged, hold [A] for about a second and a half and release it. In Granular with FREEZE off, this starts or stops the synth; otherwise [A] flashes red twice and the input gain stays as it was. Patching an input stops it once FREEZE is off. With an input patched, the same hold restarts automatic gain. The hold acts on release, and not at all if a knob or button was used while [A] was down. A start commits just after its short fade out; a FREEZE that arrives later acts on the running synth if it is still on when audio resumes, and otherwise has no effect.

Resonator, on page 5 with FEEDBACK, places Rings' modal resonator: Off (Stock), After the grains, Before the buffer, In the feedback or Chord, in fifths. In the feedback is After the grains whose resonance is also recorded: FEEDBACK sends half its loop through the resonator, so each pass rings the modes again, while the level stays near After the grains'. Where After the grains dies away, so does it. With Bloom at 48 kHz, it rings the signal going into Bloom instead and the recording bypasses it. In Chord, each new grain strikes one of three voices at the grain's pitch. DRY/WET picks its Material in eighths: Wood, String, Glass, Bell, Marimba, Drum, Bowl or Gong (a Drum strike starts sharp and bends down, a Gong strike starts flat and bends up; Bowl and Gong beat between left and right); REVERB its Ring time: Short, Medium, Long or Very long, each about four times longer. String and Medium are the defaults; page 5 saves like the other pages. PITCH tunes it and Pitch scale snaps it. Attacks hits strike it, and so does SEED: each press, and each rising gate; latched, each gate. In delay mode SEED stays the clock. Before the buffer, a strike while frozen is not heard. With the resonator on, tapping [M] after REVERB, width and diffusion makes the CV input move its damping, until power-off (not saved).

## Plaits synth

Drizzlet can play six Mutable Instruments Plaits voices in place of the wavetable synth. Open the options page and tap [M] until the REVERB LED pulses (page 3). Turn DRY/WET until [A] shows steady yellow, then close the page. It plays when the wavetable synth would: with Synth start on Automatic (Stock), ten seconds after both audio inputs are unpatched; on Manual with both audio inputs unplugged, hold [A] for about a second and a half and release it. In Granular with FREEZE off, this starts or stops the synth; otherwise [A] flashes red twice and the input gain stays as it was. Patching an audio input stops it once FREEZE is off.

- FEEDBACK selects one of eight models in the current bank.
- TIME, SIZE and SHAPE are Plaits' HARMONICS, TIMBRE and MORPH.
- DRY/WET sets decay and FREEZE sustains, through Plaits' low-pass gate. As on Plaits, models with their own envelope bypass it: string, modal, drums, six-operator FM, square-wave chords and speech words.
- The knobs and CVs of TIME, SIZE and SHAPE act on notes while they sound, as on Plaits, and each note keeps the random offsets its attenurandomizers gave it. The table below lists what each model reads live. The newest note follows at once; older notes take turns and follow almost at once. Older Chords, Question Mark, Analog Percussion, BubbleTime, ZxPhase48k and ZxPulse48k notes keep the values they had when the next note started. A very small move does nothing until the knob moves further.
- PITCH and its CV move the newest note while it sounds; earlier notes keep their pitch. The PITCH attenurandomizer offsets each note. Pitch scale applies; Random pitch steps does not.
- SEED, SEED gates and DENSITY play notes as they play grains; each note takes the next of six voices. As in the wavetable synth's grains, DENSITY at noon with SEED unpatched plays no new notes; a SEED press still plays one (after power-on, the first press only releases the SEED latch). Square-wave chords have no decay: each note sounds until its voice takes another, at noon too.
- REVERB, quality and stereo width work as usual.

While the Plaits synth plays, hold [A] and press FREEZE to step the bank. The factory banks cycle green, red, yellow, then back to green. [A] flashes the new bank's colour, FREEZE stays as it was and the bank is saved. Factory models from FEEDBACK fully counter-clockwise to fully clockwise:

- Green: virtual analog, waveshaping, FM, granular formant, additive, wavetable, chords, speech.
- Red: swarm, filtered noise, particle noise, inharmonic string, modal resonator, bass drum, snare drum, hi-hat.
- Yellow: filtered waveforms, phase distortion, three six-operator FM preset banks, wave terrain, string machine, square-wave chords and arpeggios.

Green and red are Plaits' two original banks, described in the [Plaits manual](https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/manual/); yellow holds the eight models added in [Plaits 1.2](https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/firmware/).

### Controls on a sounding note

What each model does when a knob or CV moves. **live**: the sounding note changes. **note**: read when a note starts, so the next note takes it. **none**: no effect. Models 0-23 read their controls as stock Plaits does with TRIG patched; 28-99 are not in stock Plaits and read them as their own code does. Drizzlet differs for Speech, LPC Words and Shakers, whose notes keep TIME so a word is not cut off and the instrument is not cleared while it rings, for Scanned, Lockstep, Buzz, Plucked, Fluted, Saw Comb, Shakers and Brass, whose newest note also keeps its pitch, for Wave Scan, whose notes keep SIZE (see the steps below the table), and for the models marked older notes hold, to save processing time.

After **live**, a setting that switches instead of gliding is named, with (h) where it has hysteresis. Switches do not crossfade, apart from Speech's three synths, though a few glide briefly.

| ID | Model | TIME | SIZE | SHAPE | Drizzlet differs |
|---:|---|---|---|---|---|
| 0 | VA + VCF | live | live | live |  |
| 1 | Phase Distortion | live | live | live |  |
| 2 | 6-Op FM Bank A | note | live | live |  |
| 3 | 6-Op FM Bank B | note | live | live |  |
| 4 | 6-Op FM Bank C | note | live | live |  |
| 5 | Wave Terrain | live | live | live |  |
| 6 | String Machine | live: chord (h) | live: chorus taps step | live |  |
| 7 | Chiptune | note | note | live |  |
| 8 | Virtual Analog | live | live | live |  |
| 9 | Waveshaping | live | live | live |  |
| 10 | Two-op FM | live | live | live |  |
| 11 | Granular Formant | live | live | live |  |
| 12 | Harmonic Oscillator | live | live | live |  |
| 13 | Wavetable | live | live | live |  |
| 14 | Chords | live: chord (h) | live | live | older notes hold |
| 15 | Speech | live: synth crossfade, then word bank (h) | live | live | TIME: note |
| 16 | Swarm | live | live | live: grain pitch law |  |
| 17 | Filtered Noise | live | live | live |  |
| 18 | Particle Noise | live | live | live |  |
| 19 | Inharmonic String | live: feedback tap | live | live |  |
| 20 | Modal Resonator | live | live | live |  |
| 21 | Analog Bass Drum | live | live | live |  |
| 22 | Analog Snare | live | live | live |  |
| 23 | Analog Hi-hat | live | live | live |  |
| 28 | Natural Speech | note | live | note |  |
| 29 | Glisson | live | live: grain count | live |  |
| 30 | GENDY | live: breakpoint count | live | live |  |
| 31 | Scanned | live | live | live | PITCH: note |
| 32 | Pulsar | live | live | live |  |
| 33 | Loopback | live | live | live |  |
| 34 | Lockstep | live: PLL ratio | live | live | PITCH: note |
| 35 | Tapfield | live: register length | live | live |  |
| 36 | Phase Weave | live | live | live |  |
| 37 | Sideband Bank | live: partial count | live | live: partial count |  |
| 38 | Attractor | live | live | live |  |
| 39 | Undertow | live | live | live |  |
| 40 | Reed Pipe | live | live | live |  |
| 41 | Phase Flock | live | live | live |  |
| 42 | Rulefield | live: automaton rule | live | live |  |
| 43 | Spectral Spiral | live | none | live |  |
| 44 | Z Filter | live: filter type (h) | live | live |  |
| 45 | Toy | live: bit pattern | live | live |  |
| 46 | CSaw | live | live | live |  |
| 47 | Ring Mod | live | live | live |  |
| 48 | Fold | live | live | live |  |
| 49 | Buzz | live | live | live | PITCH: note |
| 50 | Dual Sync | live | live | live |  |
| 51 | Granular Cloud | live | live | live |  |
| 52 | Morph | live | live | live |  |
| 53 | Noise Bank | live: algorithm (h) | live | live: quantize levels |  |
| 54 | Particle Burst | live | live | live |  |
| 55 | Saw Square | live | live | live |  |
| 56 | Saw Swarm | live | live | live |  |
| 57 | Vowel | live | live | live |  |
| 58 | Harmonics | live | live | live |  |
| 59 | VOSIM | live | live | live |  |
| 60 | Plucked | note | live | note | PITCH: note |
| 61 | Blown | live | live | live |  |
| 62 | Struck Bell | live | live | note |  |
| 63 | Struck Drum | live | live | live |  |
| 64 | Kick | live | live | live: attack only |  |
| 65 | Snare | note | live | live |  |
| 66 | Cymbal | live | live | live |  |
| 67 | Wave Scan | live: wave mode (h) | note | live: wave bank (h) | SIZE: note |
| 68 | Wave Paraphonic | live: chord (h) | live | live |  |
| 69 | Fluted | live: delay ratio steps | live | live | PITCH: note |
| 70 | Question Mark | live | live | live | older notes hold |
| 71 | Virtual Analog Variant | live | live | live |  |
| 72 | Bowed | live: bow position steps | live | live |  |
| 73 | Sub Osc | live | live | live |  |
| 74 | Digital Modulation | live: frame, at the next symbol | live | live |  |
| 75 | Saw Comb | live | live | live | PITCH: note |
| 76 | Vowel FOF | live | live | live |  |
| 77 | Raw FM | live | live | live |  |
| 78 | Triple | live | live | live |  |
| 79 | Bytebeat | live: formula value | live: formula value | live: formula |  |
| 80 | Diatonic Chord | live: chord, voices | live | live |  |
| 81 | Scale Stack | live: degree span | live | live |  |
| 82 | Wavetable Diatonic Chord | live: chord, voices | live | live |  |
| 83 | Wavetable Scale Stack | live: degree span | live | live |  |
| 84 | Shakers | note | live: ratchets start | live | TIME: note, PITCH: note |
| 85 | Brass | live: lip partial | live | live | PITCH: note |
| 86 | Helix | live: chord (h) | live | live |  |
| 87 | Skins | live | live | live |  |
| 88 | Circuit Zaps | live | live | live |  |
| 89 | Metalwork | note | live | live |  |
| 90 | Analog Clap | live | live | live |  |
| 91 | Analog Percussion | live | live | live | older notes hold |
| 92 | Freshets Formant | live | live | live |  |
| 93 | BubbleTime | live: timing zone (h) | live | live: chord or interval (h) | older notes hold |
| 94 | ZxPhase48k | live: logic zone (h), feedback tap | live: PWM sweep and rate | live: noise mode (h), detune | older notes hold |
| 95 | ZxPulse48k | live: chord (h) | live | live: arp mode (h), clock divider | older notes hold |
| 96 | Acid | live | live | live |  |
| 97 | Supersaw Chords | live: chord (h) | live | live |  |
| 98 | Speech Sounds | live | live | live |  |
| 99 | LPC Words | live: word bank (h), restarting the word | live | note | TIME: note |
#### Steps when a control moves

A model keeps a sounding note's value where a change steps its output much more than the signal itself moves. The figure is the largest sample-to-sample step just after the change, divided by the largest with either value held, for each engine alone on a computer (not on the module). A model reading more than 2 at a PITCH change keeps its note's pitch.

| ID | Model | Control held | Figure |
|---:|---|---|---:|
| 31 | Scanned | PITCH, a semitone step | 3.4 |
| 34 | Lockstep | PITCH | 2.2 |
| 49 | Buzz | PITCH | 3.0 |
| 60 | Plucked | PITCH | 6.1 |
| 69 | Fluted | PITCH | 3.5 |
| 75 | Saw Comb | PITCH | 2.4 |
| 85 | Brass | PITCH | 4.2 |
| 67 | Wave Scan | SIZE | 14.2 |

Shakers (84) also keeps its pitch, though it reads 1.0: since #640 was fixed its resonators stay bounded when retuned in host tests, so it is held by choice. Every other model from 28 up follows PITCH with a figure under 2. Models 0-23 follow PITCH as stock Plaits does; the highest there is 3.0 (Inharmonic String, on a very quiet step). Only Wave Scan is held for SIZE. Other models also read more than 2 at a SIZE change and are not held, among them Glisson, Sideband Bank, Scanned, Saw Comb, Raw FM and Freshets Formant.


## Rings synth

Drizzlet can play Mutable Instruments Rings in place of the wavetable synth. Open the options page and tap [M] until the REVERB LED pulses (page 3). Turn DRY/WET until [A] shows steady red, then close the page. It plays when the wavetable synth would, as the Plaits synth does.

- FEEDBACK selects one of twelve equal zones: Rings' modal resonator, sympathetic strings, inharmonic string, FM voice, quantized sympathetic strings, and string and reverb, then Disastrous peace with its formant filter, chorus, reverb, second formant filter, ensemble and second reverb. A new zone applies, after a short fade, once FEEDBACK has stayed in it for 30 ms.
- TIME, SIZE, SHAPE and DRY/WET are Rings' STRUCTURE, BRIGHTNESS, POSITION and DAMPING. TIME also picks one of eleven chords for the quantized sympathetic strings and Disastrous peace.
- In Disastrous peace, SIZE mixes the harmonics, SHAPE sets the effect (the vowel in the two formant modes, its strength in the others) and DRY/WET the envelope: decay below noon, attack too above it, and a drone fully clockwise.
- SEED, SEED gates and DENSITY strum notes as they play grains. At DENSITY noon with SEED latched and unpatched and no DENSITY CV, DENSITY strums nothing; PITCH CV steps still do.
- With PITCH CV patched and SEED unpatched, a quick change of more than 0.4 semitone also strums, as Rings does with no STRUM cable. With Pitch scale on, the change is between the snapped notes. A new random pitch does not count, and CV moving beyond the range strums only if the note moves. Strums are at least 10 ms apart.
- PITCH and its CV set the note, 1 V/octave; PITCH at noon with 0 V is C3. Pitch scale applies; Random pitch steps does not.
- Each strum draws a new random pitch from PITCH's attenurandomizer, held until the next strum, whether or not CV is patched. Every voice keeps its own pitch. Knobs and CV still move the sound between strums.
- The TIME, SIZE and SHAPE attenurandomizers move their settings slowly and at random, not once per strum. They follow the usual rule: unpatched on either side, patched only counter-clockwise, where the CV sets how far.
- Known limit: with the PITCH attenurandomizer up, a strum can retune a voice that is still ringing, as stock Rings does on a V/oct change. With one voice any strum can; with two or four, one that comes back to a ringing voice. Long damping makes it easiest to hear.
- Known limit: as stock Rings, Disastrous peace starts a new note's attack at the voice's previous pitch for 0.75 ms (`rings/dsp/string_synth_part.cc`, `acquisition_delay_`).
- Known limit: high up, some Rings models fall silent, as in Mutable Instruments' Rings (#620), and at the very top the FM voice can alias. A note that the scale puts past Rings' range plays the end of the range, which can be off the scale: slightly with a built-in scale, possibly by much more with a wide-stepped custom one.
- FREEZE holds the longest damping; strums still play.
- Rings excites itself: the synth plays only with both audio inputs unpatched.
- REVERB, quality and stereo width work as usual. Until width is enabled, L and R carry Rings' two outputs; minimum width mixes them to mono. In gate output mode, L carries the summed audio and R the gates.

While the Rings synth plays, hold [A] and press FREEZE to step its polyphony: one, two or four voices. [A] flashes green, yellow or red, FREEZE stays as it was and the polyphony is saved. Each strum takes the next voice.

The models and their controls are those of the [Rings manual](https://pichenettes.github.io/mutable-instruments-documentation/modules/rings/manual/).

## Voice into grains

The voice starts and stops as the synth does (after 10 s without input, or a **[A]** hold with Manual start) and follows the same rules:

* It never starts while FREEZE is held, and FREEZE during the fade cancels the start; the wait begins again. The start commits after that fade, just before the tape is cleared. A FREEZE that arrives later and is still on when audio resumes, a quarter of a second or so afterwards, works as on a running voice: the old recording is already gone, the voice is heard in the dry signal, and the tape records nothing until release. Recording then resumes with the usual crossfade of up to 256 samples, which can include the voice. One that ends before audio resumes has no effect. A frozen recording saved before loads into the grains at power-on, and the voice waits until FREEZE is released.
* While FREEZE is held, patching an input, changing Synth or Processor, or a manual stop waits or is dropped, as for the synth. A manual start or stop pressed then is not run later.
* Choosing another **Synth** while it plays, or Plaits while another synth plays, takes effect the next time Beads starts playing itself. Changing Processor leaves the voice.
* Autosave is off. A thaw that could not be saved (low supply) is still retried while FREEZE is released; once saved, the old recording no longer restores. Until then a power cycle restores it, as without the voice.
* **[A]** + **FREEZE** and **[A]** + **SEED** do what they do for the grains; there is no bank step. As after any **[A]** chord, the knobs turned before **[A]** is released set their usual values.
* The resonator does not follow the voice's root. In Chord it follows each grain's pitch, including the **PITCH** attenurandomizer's scatter; in the other placements it stays at its base pitch while the voice plays, whatever **PITCH** and its CV do.
* A custom image without the waveshaping model has no voice: the assignment LEDs blink fast. The six voices play only if no configured bank needs that model; otherwise the Beads synth plays, and an image without it is silent.

## Delay mode

Delay mode: Auto (Stock) enters delay at SIZE fully clockwise. Disabled keeps granular playback there. Wide/smooth filter retains delay with a neutral middle and no resonant boost at either end. SIZE CV and its attenurandomizer control the filter. DRY/WET on page 2 selects these values in thirds; [A] shows steady green / yellow / red respectively. The saved default is Auto (Stock). This does not affect wavetable synth mode.

With the Manual delay toggle (Hygrostat), [A]+SEED or [A]+FREEZE switches between grains and delay, and SIZE no longer does. While the chord holds the delay, [A] breathes its quality colour, as a latched SEED breathes its LED. Other [A] cues show over it and it returns after them.

## Stereo width

Hold [A] and turn DRY/WET to set grain width; release to save. At the bottom of the knob it is Stock; turn upwards to enable width, reaching full random spread clockwise. Minimum width preserves stereo position and centres mono. Each grain retains its pan, even at maximum DENSITY. Rings' stereo spread follows width changes while it sounds. [A] meters green through yellow to red; tapping [A] alone changes quality. Once width is enabled, tap [M] past the three stock destinations to WIDTH, with all mix LEDs pulsing; CV input 7 then adds width. Custom assignments work. Stock retains routing and pan rounding.

## Grain diffusion

Hold [A] and turn REVERB; [A] meters the amount. Fully counter-clockwise removes the grains' diffusion. Until set, Stock has none and Clouds-style uses its own amount. Setting a nonzero amount adds DIFFUSION after REVERB and WIDTH in the [M] cycle: tap [M] until REVERB pulses alone, and CV input 7 then drives diffusion. The amount is saved. Diffusion affects the grains and Oliverb. Oliverb keeps some diffusion fully counter-clockwise, and uses a middle amount until one is set.

## Monophonic grains

Hold [A], then press SEED to toggle this saved setting, initially off. [A] dims when enabled; new grains fade earlier grains. Square and decay shapes suit it; slower shapes can become nearly silent. Recover by changing shape, reducing triggers, shortening SIZE or disabling it. Disable before downgrading.

## Buffer trim

In Granular, hold [A] and press FREEZE to restart the recording window at zero length and clear the FREEZE latch. Release both, record, then freeze: the buffer holds only what came after, so TIME scans just that bar or sound. Mutable Instruments included this gesture and monophonic grains, switched off, in the source published in 2026; neither was enabled in the 2021 or 2024 firmware. A FREEZE gate holds the window empty until low. Existing grains finish on old audio; new grains use the new window. Saved buffers keep trimmed lengths; stock loads them full-length. In Spectral, Oliverb and Abyss, FREEZE stays as it was and [A] flashes red twice.

## Recording and switching

Releasing FREEZE resumes recording with a crossfade. Quality changes outside Oliverb, input changes between mono and stereo, leaving wavetable synth, and power-up without a saved buffer start an empty recording. Switching without changing sample rate is pop-free, including synth switching at 48 kHz. Quality changes that switch the codec rate still briefly silence the output and stop synth reverb. Oliverb stays at 32 kHz, so its quality changes keep playing.

SEED starts latched by default. Latching it in stock delay can pop (#183); the factory profile fades it instead, and a Hygrostat profile can switch at once (below). The unresponsive-module report (#112) is unresolved; this release is not a demonstrated cure.

## Frozen-buffer autosave

When enabled, autosave runs outside the synth, [Voice into grains](#voice-into-grains), Spectral, Oliverb and Abyss. While the voice plays, the autosave setting and its cue still work, but no recording is saved. The first backup starts after ten seconds of FREEZE. Writing the buffer and saving the frozen flag each get up to three retries after 10, 20 and 40 seconds while FREEZE stays on. A backup that fails its read-back check looks the same on the LEDs as one that passes.

Releasing FREEZE after a backup, finished or cut short, doubles the wait for the next freeze, up to 320 seconds. The wait returns to ten seconds after FREEZE has been off for a minute, or after a power cycle. It also returns to ten seconds on switching to Spectral or Abyss.

## Hygrostat

https://hygrostat.insolentconstruct.net/ builds updates and guides locally. Choose features, controls and defaults, using templates or custom Off, Fixed and Adjustable settings. It shows no CPU estimate; not every combination of options has been measured on a module.

A Hygrostat profile can assign these [A] gestures.

- Hold [A] for Synth start.
- [A]+SEED or [A]+FREEZE can take Synth start, Monophonic grains, Buffer trim, Manual delay, Processor, Reverb character, Frozen feedback or TIME modulation. Manual delay requires Fixed On. Synth uses [A]+SEED only. Synth start can use [A]+FREEZE only if the profile cannot select Plaits or Rings.
- [A]+FEEDBACK, [A]+DRY/WET and [A]+REVERB can take Manual gain, Stereo width or Diffusion.

The Processor chord switches to Spectral and back to the previous engine, or to Granular after booting into Spectral. The other settings go on options pages.

A custom Hygrostat profile was checked on a module: its audio install and the Spectral shortcut's [A] colours. Custom scales and tail choices are checked by host tests only. Page 4 provides LED brightness and SEED latch with stock starting values. Seven additional options are off in standard firmware:

- Version at boot flashes light-blue, then three times (Beta 3, RC1 and RC2), without delaying startup.
- Delay indication flashes [A] red entering or leaving delay.
- Pitch notch indication lights [A] blue at unison and octave knob plateaus, including both ends, independently of CV and randomness. These cues yield to warnings and meters.
- Live assignment LEDs follow CV magnitude, retaining assignment patterns and stock weighting.
- FREEZE during saves keeps its LED fully lit.
- Input attenuation extends [A]+FEEDBACK to silence, with unity near noon, marked green, and gain above. Saved gain immediately uses this range. Automatic gain never attenuates; hold [A] to restart.
- TIME modulation selects Random below noon or Scan above. With TIME CV unpatched, its attenurandomizer scans backwards or forwards, stopping at noon, taking four seconds per buffer at either end. TIME offsets the wrapping position. Patching CV restores normal control and pauses scanning, as do delay, spectral and synth. Position is not saved.

Page 4 controls:

- Limiter selects Stock, Fast release or Off in thirds with REVERB on page 4.
- LED brightness selects 100%, 66%, 33% or 15%, fixed or adjustable in quarters with preview; warnings dim too. The default is 100%; select it with FEEDBACK on page 4. There is no power-on gesture.
- SEED latch selects Off (Stock), Ignore, Sync or Add in quarters with DRY/WET on page 4. With a cable patched and SEED latched, Off retains the divider; Ignore free-runs without cable triggers or flashes; Sync starts a grain and restarts the grain clock at each edge; Add adds a grain per edge. Synth clocks follow these modes. In delay mode, Off, Sync and Add follow the clock, with DENSITY dividing or multiplying it; only Ignore runs on DENSITY's own time. After the clock stops, is unplugged or leaves delay mode and comes back, Ignore included, the first edge can measure from the last edge or tap before it, if under 4 s, as tap tempo does in the original firmware; the next edge corrects it. Time on Ignore or in grain playback is not counted, so that first time can come out short. With the SEED latch fade on, an edge during its 10 ms fade is dropped, so leaving Ignore can need a third edge. In grain playback, not in delay mode, Snap and trigger hits add grains in every SEED latch mode. With OUT R set to gates, in Granular, Spectral and the synths, a gate for a grain added by Sync or Add that passes the OUT R divider lasts at least 1 ms, unless a mode change cuts it short.

The factory layout is a starting point. Customize it with Hygrostat and share
feedback to help shape later releases.

Hygrostat can replace the complete scale bank with up to 14 scales, each with 1–24 notes including its root and a repeat interval from 0.01 to 128 semitones. Edit notes in semitones or cents, import Scala tuning files within these limits, include or remove scales, reorder them and choose RGB colours with steady, slow, fast or two-pulse indications. Factory reset restores the starting bank. Off and Chromatic remain direct choices. Reordering preserves saved identity; removing the selected scale falls back to Off. Shared links and generated guides include the chosen bank. Custom-bank CPU costs still need final module measurements.

Synth reverb tail is a separate profile choice: Keep is the stock default; Fixed Clear clears the tail when leaving either synth by manual stop, input patching or processor changes. It adds no panel gesture or options-page slot. Sample-rate changes still restart the converter and briefly interrupt audio.

Delay SEED latch fade is a separate profile choice: the factory profile fades; Off switches at once, as stock. Fixed Fade briefly dips the delay around a delay-mode SEED latch or unlatch by hand, or SEED plugged or unplugged while latched, instead of popping; a clocked latch switches at once. It adds no panel gesture or options-page slot.

Options page idle timeout is a separate profile choice: Off, the default, keeps the pages open until you close them; 5, 10, 20 or 30 s closes them after that long without a button press, page change or turn of an option knob on the page, keeping your changes.

Two options-page choices keep today's behaviour by default and add no panel gesture or options-page slot. Options page preview: First setting only skips the walk through the stored values when a page opens, so [A] shows the page's first setting at once. Options page on opening: First page always opens on the first page in use instead of the last one used.

Start in quality is a separate profile choice: Keep current, the default, never changes the saved quality. Any other quality is where the module starts after you install the profile, and after a settings reset. Until something is saved, every start-up begins in that quality; once anything is saved, such as a new quality on [A], your choice wins.

Four more profile choices keep stock or Beta 2 behaviour by default and add no panel gesture or options-page slot. Input gain at power-on: Manual starts at unity manual gain when no gain is saved; a saved gain wins. Attack sensitivity: Normal, Low or High. SEED at power-on: Unlatched waits for SEED presses, gates or, with Snap and trigger, detected attacks. PITCH knob: Smooth glides between the intervals without notches; PITCH CV is unchanged.

Two mix choices keep stock behaviour by default and add no panel gesture or options-page slot. Mix law: Gentle brings the grains in more slowly on DRY/WET (7.6 dB under the dry at 9 o'clock instead of 2.5 dB); the dry and both ends of the knob stay stock. Reverb input: Grains sends only the grains to the reverb, before the dry/wet mix as on Clouds, so fully dry has no reverb. Both synths are unchanged.

Grain stealing: by default Drizzlet chooses which playing grain a new one replaces as the 2021 and 2024 firmware did; Betas 1 to 3 used the 2026 source's way. A profile can choose 2026, which changes dense, irregular textures slightly, is a little quieter and uses about 3.5 points less CPU at peak.

Two delay choices keep stock behaviour by default and add no panel gesture or options-page slot. Delay feedback: Unity notch gives FEEDBACK a notch near 3 o'clock where repeats neither fade nor grow, for sound on sound, and keeps the bass in the loop; both ends of the knob stay stock. Delay time: Crossfade keeps the delay time while DENSITY turns, then fades to the new one instead of bending the pitch; very short delays still glide, for flanging. Granular and the synths are unchanged.

A resonator choice keeps stock behaviour by default. Its placement, Material and Ring time are on options page 5. Hygrostat can also set exact structure, brightness, damping, pickup position and amount, which replace the page's values for that control. Spectral and the synths are unchanged.

FEEDBACK selects one of eight models in the current Plaits bank. The factory banks are green (Plaits' first bank), red (noise and drums) and yellow (Plaits 1.2). In Hygrostat, choose eight models per custom bank and pick the starting bank. The [model catalogue](../profile-features.json) includes Palette additions such as ZxPulse48k, ZxPhase48k, Virtual Analog Variant, Vowel FOF, Granular Cloud, Natural Speech, Wave Scan and VOSIM.

Hold [A] and press FREEZE while Plaits plays to step banks or while Rings plays to step polyphony. [A] shows the new bank or voice-count colour and FREEZE stays as it was. Otherwise the chord runs the profile's action. With the default Buffer trim action, Granular starts a fresh recording window and clears the FREEZE latch. Spectral, Oliverb and Abyss leave FREEZE as it was and flash [A] red twice.

## Saved data

Stock settings and calibration carry over, and so do RC1's Drizzlet options, except settings the new profile fixes, turns off or doesn't offer; Drizzlet options, width and diffusion from Beta 3 and earlier reset to profile defaults. A frozen recording saved by stock firmware is not restored after upgrading, even one an earlier Drizzlet restored but never froze again; record it elsewhere first to keep it. Drizzlet's frozen buffers still load in stock. Disable monophonic grains before downgrading. Stock ignores Drizzlet options and loads trimmed buffers full-length; Beta 3 and earlier read new settings as stock. After a return to stock, two rare cases can roll stock saves back to older values when Drizzlet is reinstalled: saves made after a power cut that Drizzlet hadn't finished handling, and saves after a stock recalibration that measures exactly the old values.

Known limits:

- If power is cut, or a save is refused for low voltage, while an ASSIGN destination change is being saved, ASSIGN can come back routed to FEEDBACK at full amount. Reselect the destination with steady power ([#511](https://github.com/insolentconstruct/eurorack/issues/511)).
- Switching to stock or Tuneup and back: Drizzlet's options can reset or revert to an older copy, and an ASSIGN destination chosen in the other firmware can be replaced by your earlier Drizzlet choice. Calibration is not at risk.

## Reset and recovery

Hold SEED at power-on only to reset settings; valid calibration is kept.

A recalibration more than 25% from the factory values, or one made while an invalid profile keeps settings from being saved, is not saved: all LEDs blink for about a second, as for a rejected step, and the stored calibration stays in use. A rejected or abandoned calibration run leaves the stored calibration in use.

Damaged calibration restores automatically from its copy; damaged frozen buffers are skipped. If both calibration copies are lost, all LEDs blink fast for three seconds. It then uses factory calibration and defaults, saves nothing and restores no buffer.

Power on holding SEED to repair. Blinking green [A] with mix LEDs lit means success; recalibrate. Fast red and mix blinking means failure; retry.

The updater lights [A] white at power-on and the firmware clears it once its interface starts. If [A] stays steady white with every other LED dark for more than a minute after the file ends, the install usually didn't take. Don't just play the file again: reinstall in erase mode. Hold FREEZE and [M] while powering on, and keep holding for two seconds after FREEZE and SEED start alternating. Then release and wait 15 seconds before playing the file; the erase runs with no sign of its own. If [A] still stays white, ST-Link recovery is needed (below).

Outside the options page, a steady red [A] with every button dead means the firmware crashed; the lit mix LEDs show how far start-up got (none: hardware, one: settings, two: sounds or frozen buffer, three: running). Power on holding SEED, then reinstall.

If reinstalling doesn't clear a crash, consult https://github.com/insolentconstruct/eurorack/releases/tag/storage-recovery-2026.10.27 and its warnings.

Back up calibration before ST-Link recovery. Erase only written sectors; a full-chip or mass erase loses calibration and settings. See [RECOVERY.md](RECOVERY.md) for backup, restore and ST-Link commands. Use backups only on their original module.

## Downloads and installation

Download audio updates and guides in `<tag>-wav.zip` from https://github.com/insolentconstruct/eurorack/releases. For ST-Link, the combo ZIP includes bootloader and application images. HEX carries its address; BIN uses 0x08000000.

Updating is not a remedy for unexplained module behaviour. Disconnect speakers: update audio can harm hearing. Unplug all CV connections, connect your audio output to IN L, set TIME near noon and power on holding FREEZE. Silence other computer sounds and disable effects. Play the update WAV, adjusting TIME or the source volume until [A] shows yellow. It restarts when finished. If only [A] is lit, white, after the file ends, wait a minute; if it stays that way, use erase mode (above). If anything else went wrong (the file stopped early, all LEDs blinked, it didn't restart), power off, power on holding FREEZE and play it from the start, louder if the LEDs blinked. If that fails too, try 44.1 kHz or another computer or interface. Power off before every new try. A complete audio update doesn't touch the bootloader or the calibration. Replaying an interrupted one without powering off can erase the calibration's backup copy and Drizzlet's options ([#547](https://github.com/insolentconstruct/eurorack/issues/547)).

## Options in detail

Hold the CV-assign button [M] for three seconds, with the mix knobs still, then release; all three mix LEDs pulse while held. Tap [M] to move between the pages; Beads remembers the last page until it is powered off. Hold [M] again, or press another button, to close. That press does nothing else until the button is released.

When a page opens, the quality LED [A] shows each stored value in turn, left to right, for about two seconds each, with that knob's mix LED lit. Turning a knob, or tapping SEED to step the scale, ends this.

A Hygrostat profile can skip the stored values, so [A] shows the page's first setting at once ([preview](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#options-page-preview)), and always open on the first page instead of the last one used ([opening page](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#options-page-on-opening)).

Move a knob more than a tenth of its travel to take it over; smaller bumps are ignored. Pitch scale, Random pitch steps, Delay mode, Attacks and Limiter use thirds. LED brightness, Processor, Reverb character, SEED latch and Resonator ring time use quarters; Resonator uses fifths and Resonator material eighths. Synth uses thirds with three playable synths, halves with two, and any position with one, in Beads, Plaits, Rings order. The remaining settings use two halves. Near a boundary, turn a little past it to switch.

Settings save by themselves about a second after you stop turning. Closing also attempts a save. A Hygrostat profile can also close the pages after a chosen time without interaction ([idle timeout](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#options-page-idle-timeout)). By default the pages stay open. The page LED flashes on open and close, even if a save fails when closing. A successful save also flashes the page LED.

After the stored values, [A] shows the page's first setting, then the last knob you took over. The first value of every setting is steady green. Other values use yellow and red, with a slow red blink for 15% brightness. The factory scale bank uses warm major and cool minor colours, with slow blinks for pentatonics. Raag Shri is two pink pulses and a pause. Unused knobs leave the LED alone.

Scale: on page 1, tap SEED [C] to step through the eight scales instead of closing; a long press does not step, and the taps do not play grains. Pitch scale snaps each new grain's final pitch after combining PITCH, CV and randomness, including Beads wavetable grains. Plaits, Rings, Spectral and the resonator also follow Pitch scale. Grains already playing, the continuous wavetable oscillator and delay pitch keep their pitch. The root is the unshifted pitch, and +1 V is still one octave. Pelog and the raags are microtonal.

Hygrostat can replace the factory scale bank, change its order and choose each scale's colour and blink pattern. Use the guide made with that profile; this guide lists the factory bank.

Random pitch steps: Fifths and octaves snaps counter-clockwise PITCH randomness relative to the PITCH setting. For a C note, this gives C/G across octaves; G below C is a downward fourth. Recent notes, with PITCH patched, gives each new grain one of the last notes sent to PITCH, relative to the PITCH setting (a negative CV plays below it); turn further counter-clockwise to choose from more of them (up to eight). Unpatched it plays as Free. Free and clockwise stay continuous before Pitch scale, which applies afterward and can change the interval. This affects granular playback and Beads wavetable grains, not the delay pitch, the continuous oscillator, Plaits or Spectral; in the wavetable synth Recent notes plays as Free.

Attacks: Snap moves each new grain's start back to the nearest earlier recorded hit within a tenth of a second, if there is one; TIME still scans, so it does not slice the buffer. Hits are found while recording, so turn Attacks on before freezing. Snap and trigger also starts a grain on each hit, on top of DENSITY's grains, frozen or not. Granular playback only.

Delay mode: Auto (Stock) switches to delay with SIZE fully CW; Disabled stays granular. Wide/smooth filter keeps the switch and adds a neutral, unfiltered zone around the middle of the delay filter (SIZE attenurandomizer plus SIZE CV), with no resonant boost. The wavetable synth is unaffected.

Clouds-style changes the reverb character and, until a diffusion amount is set with [A]+REVERB, adds grain diffusion. Switching briefly fades the sound and clears the tail.

A Hygrostat profile can make DRY/WET bring the grains in more gently ([Mix law](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#mix-law)) and reverb only the grains, before DRY/WET, as on Clouds ([Reverb input](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#reverb-input)); fully dry then has no reverb.

Hygrostat can divide OUT R's grain gates by 2, 4, 8 or 16, keeping the first gate and the original pulse width, apart from the 1 ms hold on added grains ([Grain trigger output](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#grain-trigger-output)). Grain timing and audio stay unchanged; the divider does not apply to delay, spectral or synths.

Hygrostat's Mix law Send keeps dry at its fully dry level. DRY/WET sets each new grain's level; at zero no new grains start, while existing grains and reverb finish. Recording continues. Granular only ([Mix law](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#mix-law)).

A Hygrostat profile can trim synth audio to half, quarter or eighth level, keeping input gain and OUT R triggers unchanged ([Synth output level](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#synth-output-level)). There is no panel gesture.

Grain stealing follows the 2021 and 2024 firmware by default; a Hygrostat profile can choose the 2026 source's instead ([Grain stealing](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#grain-stealing)).

In delay, a Hygrostat profile can give FEEDBACK a unity notch for sound on sound ([Delay feedback](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#delay-feedback)) and make DENSITY crossfade to a new delay time instead of bending the pitch ([Delay time](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#delay-time)).

On page 5, choose where the resonator sits in the signal path. Material and Ring time can be set with the resonator Off or in an engine without one; they take effect once a resonator plays. In Chord, each new grain strikes one of three voices at its own pitch ([Resonator](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#resonator)).

Frozen feedback Evolving runs frozen grains, or frozen delay slices in delay mode, through a slowly moving all-pass loop; FEEDBACK sets how far they drift. Its timing is set in samples for 48 kHz, so at 32 and 24 kHz the drift, the fade-in and the loop's echoes are 1.5 and 2 times slower.

Processor Spectral: Clouds' spectral processing replaces the grains. TIME picks the stored spectrum, SIZE warps it, SHAPE quantizes it and PITCH shifts it (following the pitch scale). DENSITY sets how quickly the spectrum is renewed, and scrambles its phases towards either end. Holding SEED glitches it; FREEZE holds it, and FEEDBACK then raises the reverb. There is no grain diffusion, stereo width, monophonic grains, Evolving, Attacks, Random pitch steps, TIME Scan, delay mode, buffer trim, FREEZE autosave or wavetable synth; the R gate follows the grain clock DENSITY would set. The new processor takes over when the page closes and FREEZE is off. A frozen buffer saved to flash comes back with Granular.

Processor Oliverb is Parasites' Oliverb adapted for Beads, a pitch-shifting reverb. As in Parasites, high DENSITY can self-oscillate; FREEZE is the hold. TIME sets pre-delay, SIZE sets tank size, PITCH shifts the feedback by up to two octaves each way. DENSITY and DENSITY CV set decay. SHAPE sweeps from low-pass to high-pass through noon. The Diffusion setting and assigned Diffusion CV set diffusion, with noon as the default. TIME, SIZE, PITCH and SHAPE attenuverters set signed CV depth. Unpatched, the controls stay steady.

In Oliverb, DRY/WET crossfades, FEEDBACK sets modulation rate and REVERB sets modulation depth. Assign CV can still reach those knobs. FREEZE mutes the reverb input, sets loop gain to one and opens the damping filters. Pitch shift and modulation continue. SEED has no audio effect, and OUT R is silent in gate mode.

Oliverb and Abyss keep the Granular settings for when Granular returns: Reverb character, Pitch scale, Synth and Synth start, Frozen feedback, Delay mode, Random pitch steps, Attacks, SEED latch and the page-5 resonator settings can still be edited there but have no effect in them. The resonator settings also do nothing in Spectral and the synths.

Oliverb always runs at Parasites' 32 kHz. In Oliverb the quality sets input clipping and the quality to return to, and its LED shows the selected quality; changing it keeps the tail. Release FREEZE to change Processor or quality. The shared reverb tail resets at handoff. Returning from Oliverb keeps a suspended recording when its engine, quality and input channel count still match. See [Abyss](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/ABYSS.md) for its controls.

If a Hygrostat profile assigns Processor to [A]+SEED or [A]+FREEZE, hold [A] and press the assigned button to switch to Spectral. Repeat to return to the previous engine. After booting into Spectral, the shortcut returns to Granular. Each selection saves. Once the new engine is ready, [A] shows its Processor colour, then returns to quality. Two red flashes signal a refused switch, for example while FREEZE is held or an engine is switching. During Plaits or Rings play, [A]+FREEZE still steps the bank or polyphony. While [A] stays held, SEED and FREEZE can be pressed again without re-holding [A]; a new action's colour replaces a red warning that is still flashing.

Synth Plaits plays six Plaits voices instead of the wavetable synth: FEEDBACK picks one of the eight models in the current bank, TIME, SIZE and SHAPE set HARMONICS, TIMBRE and MORPH, DRY/WET sets the decay and FREEZE sustains, except for models with their own envelope. The models in each bank are listed in "Plaits synth" above.

Synth Rings, with the Rings synth installed, plays Rings' resonator. While it plays, hold [A] and press FREEZE to step its polyphony: one, two or four voices ([A] flashes green, yellow or red). Its knobs and twelve models are listed under [Rings](FEATURES.md#rings). With nothing patched into their CV inputs, the TIME, SIZE and SHAPE attenurandomizers move these settings slowly and at random: slowest CCW, faster CW. All three are smoothed as Rings smooths its controls (about 50 ms), knob, CV and random movement together, so patching a cable glides to the new setting. Rings takes each new position once per audio block, as when you turn its own POSITION: in the String + Reverb crossmix, the chorus, ensemble and reverb, and the formant modes, it applies from the first sample of the block.

Synth start Manual: the synth never starts by itself. It needs both audio inputs unpatched and FREEZE off: hold the quality button [A] for about a second and a half and release it to start or stop it. Patching an input stops it once FREEZE is off.

Limiter Off lets loud peaks clip.

Stereo width is not on the pages: hold [A] and turn DRY/WET, then release [A] to save. Fully CCW is Stock; turn clockwise to spread the grains wider, up to a full random spread fully CW. New grains take the new width; Rings follows it while it sounds. When width is on, short presses of [M] add WIDTH after the three mix destinations of the assignable CV input (7); all three mix LEDs pulse together for WIDTH.

## Reporting an options problem

Report the pulsing page LED, knob moved, [A] colour and pulse, and expected
setting. Use the [guide](OPTIONS.md).
Wait about a second after the last change before closing or powering off.
A slow red [A] blink after a save attempt means the edit is only in memory
(15% LED brightness also blinks slow red). The module can retry
once when the supply and storage allow. Unused knobs do nothing.

Check green/yellow/red on your module. Listen for interruptions during saves,
including when settings memory fills and is rewritten. Desktop tests cannot
check perceived colour or physical flash timing.
