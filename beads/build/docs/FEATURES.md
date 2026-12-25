# Drizzlet features

Everything Drizzlet adds to Beads, in the order you meet it on the panel. Letters in brackets are those of the [Beads manual](https://pichenettes.github.io/mutable-instruments-documentation/modules/beads/manual/).

Features marked **Hygrostat** have no control on the standard release: you choose them in [Hygrostat](https://hygrostat.insolentconstruct.net/) when you make your own firmware file. Unless noted, they start out as on a stock Beads.

- **Looking for a knob or an LED colour?** See the [options guide](OPTIONS.md).
- **Looking for every limit and exception?** See the [feature details](DETAILS.md).
- **Looking for exact numbers, saved data or flash use?** See [INTERNALS.md](INTERNALS.md).

| | |
|---|---|
| **Grains** | [Pitch scale](#pitch-scale) · [Random pitch steps](#random-pitch-steps) · [Attacks](#attacks) · [Stereo width](#stereo-width) · [Diffusion](#diffusion) · [Monophonic grains](#monophonic-grains) · [Buffer trim](#buffer-trim) · [Frozen feedback](#frozen-feedback) |
| **Triggers and CV** | [SEED latch](#seed-latch) · [SEED at power-on](#seed-at-power-on) · [TIME modulation](#time-modulation) · [TIME CV range](#time-cv-range) · [PITCH knob](#pitch-knob) · [Grain trigger output](#grain-trigger-output) |
| **Delay** | [Delay mode](#delay-mode) · [Delay time](#delay-time) · [Delay feedback](#delay-feedback) · [SEED latch fade](#delay-seed-latch-fade) |
| **Other engines** | [Processor](#processor) · [Synth](#synth) · [Plaits banks](#plaits-bank) · [Rings](#rings) |
| **Resonator and reverb** | [Resonator](#resonator) · [Reverb character](#reverb-character) · [Reverb decay](#reverb-decay) · [Reverb full wet](#reverb-full-wet) · [Reverb input](#reverb-input) |
| **Levels** | [Mix law](#mix-law) · [Limiter](#limiter) · [Input gain](#input-gain) · [Synth output level](#synth-output-level) |
| **Panel** | [Options pages](#options-pages) · [[A] gestures](#a-gestures-in-profiles) · [Start in quality](#start-in-quality) · [LEDs](#leds) |

* * *

<a name="drizzlet-options"></a><a name="buttons-and-startup"></a>

## Options pages

Hold **[M]** for three seconds, then release it. The three mix knobs **[J]**, **[K]** and **[L]** now set options, and **[A]** shows the value of the last one you turned. Tap **[M]** for the next page. Hold **[M]** again, or press another button, to close (with a scale selected on page 1, **SEED** steps through the scales instead).

Your choices are saved about a second after you stop turning.

### Options page preview

When a page opens, **[A]** shows the stored value of each knob in turn, about two seconds each, with that knob's mix LED lit steady. The pulsing LEDs name the page; if in doubt, wait for the steady one to go out. **Hygrostat** can skip this and show only the first one.

### Options page on opening

Until you power off, the pages reopen on the last one you used. **Hygrostat** can make them always open on the first.

### Options page idle timeout

The pages stay open until you close them. **Hygrostat** can close them after 5, 10, 20 or 30 seconds without a button press or a knob turn.

* * *

## Grains

### Pitch scale

*Page 1, FEEDBACK*

Snaps the pitch of each new grain to a scale, after **PITCH**, its CV and any randomness have been added up. Choose **Off**, **Chromatic**, or **Scale** and tap **SEED** to step through eight of them.

Plaits, Rings, Spectral and the resonator follow the scale too. The wavetable synth's continuous oscillator and the delay don't. **Hygrostat** lets you write your own scales.

### Random pitch steps

*Page 1, DRY/WET*

Changes what the **PITCH** attenurandomizer does when turned CCW.

* **Fifths and octaves** picks random pitches from the fifths and octaves around the **PITCH** setting.
* **Recent notes** picks from the last notes sent to the **PITCH** CV input: just the newest near 12 o'clock, up to the last eight fully CCW. The list empties when you leave Recent notes, unplug **PITCH** or the synth starts. While Oliverb is active the list is kept, even if you unplug **PITCH** and plug it back before leaving.

> Patch a slow sequence into **PITCH** and choose Recent notes: the grains play chords made of the notes you've just heard.

Turned CW, the attenurandomizer works as usual.

### Attacks

*Page 1, REVERB*

Beads listens for hits while it records.

* **Snap** moves the start of each new grain back to the hit just before it, if there is one, so grains start on a drum stroke rather than in the middle of one.
* **Snap and trigger** also plays a grain at each hit.

Turn it on before you engage **FREEZE**: Snap can only use hits heard while recording.

### Attack sensitivity

**Hygrostat.** How strong a hit must be for Attacks. **Low** ignores softer notes. **High** catches ghost notes, along with more false hits on noisy material.

### Stereo width

*Hold [A] and turn DRY/WET*

Spreads the grains at random between left and right. Fully CCW is stock. Once width is on, the assignable CV input can control it: tap **[M]** until all three mix LEDs pulse.

**Hygrostat.** For centred grains (no random panning), set Stereo width to **Always use this value** with value **1**. Stereo recordings keep their left and right. It also centres the Rings synth before reverb.

### Diffusion

*Hold [A] and turn REVERB*

Smears the grains into a softer cloud before they reach the reverb, like the top of the TEXTURE knob on Clouds. Fully CCW is none. Once you've set an amount, the assignable CV input can control it too: tap **[M]** until the REVERB LED pulses.

### Monophonic grains

*Hold [A] and press SEED*

Plays one grain at a time. It works best with the sharp envelopes on the left of **SHAPE**. **[A]** is dimmed while it's on.

### Buffer trim

*Hold [A] and press FREEZE*

Forgets what was recorded and starts again from now. Press **FREEZE** a moment later and the grains stay within what you've just played, rather than the whole buffer. Granular only.

### Frozen feedback

*Page 2, FEEDBACK*

While **FREEZE** is engaged, stock Beads has nothing to feed back into. **Evolving** sends the frozen grains through a slowly moving loop instead, and **FEEDBACK** sets how far they drift. The recording itself isn't changed.

### Grain stealing

**Hygrostat.** When all the grains are busy, a new one has to take the place of an old one. **2021/2024** does this as on the modules Mutable Instruments shipped. **2026** follows the source code published later. The difference is small, and only there in very dense patches.

* * *

<a name="small-beta-2-profile-options"></a>

## Triggers and CV

### SEED latch

*Page 4, DRY/WET*

What a cable in the **SEED** input does while **SEED** is latched.

* **Off** works as on a stock Beads: **DENSITY** divides the clock when turned CCW, or sets the chance of a grain at each pulse when turned CW.
* **Ignore** lets **DENSITY** run freely and ignores the cable.
* **Sync** plays a grain at each pulse, and restarts the grain clock from there.
* **Add** runs freely, plus one extra grain at each pulse.

In delay mode there are no grains: **Off**, **Sync** and **Add** all take the delay time from the clock, with **DENSITY** dividing or multiplying it. Only **Ignore** leaves the delay time on **DENSITY**.

With OUT R set to gates, in Granular, Spectral and the synths, a gate for a grain added by Sync or Add that passes the OUT R divider lasts at least 1 ms, unless a mode change cuts it short.

### SEED at power-on

**Hygrostat.** **Unlatched** starts with **SEED** off, so grains wait for a press, a gate or a hit (see [Attacks](#attacks)).

### TIME modulation

**Hygrostat.** With nothing patched in the **TIME** CV input, **Scan** turns its attenurandomizer into a speed control that moves the grains through the recording. 12 o'clock stands still, CW moves forwards, CCW backwards. At full speed it crosses the whole buffer in four seconds. Granular only.

### TIME CV range

**Hygrostat.** **Fine** makes the **TIME** CV input eight times less sensitive, for small, precise moves.

### Bandwidth

**Hygrostat.** Granular only, also while frozen ([#413](https://github.com/insolentconstruct/eurorack/issues/413)). **Grains too** brings delay mode's bandwidth control to the grains: with nothing patched into **SIZE** CV, the **SIZE** attenurandomizer is a filter on them: a low-pass to the left (down to 184 Hz), a high-pass to the right (up to 2.9 kHz), off from about 27% to 73% of the knob's travel. There is no resonance. With it, the knob no longer randomizes SIZE, nor the pan that goes with it. Delay mode keeps its own filter; on the way into it and back, the filter on the grains opens and closes with the mode fade. The stock choice is **Delay only**.

**The tradeoff:** while nothing is patched into **SIZE** CV, the **SIZE** attenurandomizer is only the filter and stops randomizing **SIZE** and pan. Patch a cable into **SIZE** CV and the knob does its usual job again (CV amount one way, CV-controlled randomness the other), with no filter.

### PITCH knob

**Hygrostat.** **Smooth** removes the notches from the **PITCH** knob. The intervals stay in the same places.

### Grain trigger output

**Hygrostat.** When the R output carries grain triggers, let through the first, then one in every 2, 4, 8 or 16. Granular only.

* * *

## Delay

### Delay mode

*Page 2, DRY/WET*

* **Auto** turns Beads into a delay when **SIZE** is fully CW, as on a stock Beads.
* **Disabled** keeps playing grains there.
* **Wide/smooth filter** is Auto with a gentler delay filter, and a wide neutral zone around 12 o'clock on the **SIZE** attenurandomizer.

### Delay time

**Hygrostat.** Moving **DENSITY** normally bends the pitch of the repeats, like changing the speed of a tape. **Crossfade** waits for the knob to stop, then fades to the new delay time with no change of pitch. It applies when the delay time is set by the knob, not by a clock or by tapping.

### Delay feedback

**Hygrostat.** **Unity notch** adds a spot near 3 o'clock on **FEEDBACK** where each repeat comes back as loud as it went in. Use it to layer sound on sound, like a looper. Below it the repeats fade; above it they build up. Keep **DENSITY** below 12 o'clock: the extra tap on the other side makes the layers slowly fade.

### Delay SEED latch fade

With no clock patched, latching or unlatching **SEED** in delay mode makes a quick fade instead of a pop. **Hygrostat** can bring back the stock switch.

* * *

<a name="decisions"></a><a name="exact-option-values"></a>

## Processor

*Page 3, FEEDBACK*

Replaces the grains with another effect. The change happens when you close the page, with **FREEZE** released.

* **Granular** is Beads.
* **Spectral** is the spectral mode of Clouds: **FREEZE** holds a spectrum, and **SIZE**, **SHAPE** and **PITCH** bend it.
* **Oliverb** is the pitch-shifting reverb from the Parasites firmware for Clouds.
* **Abyss** is a deep, shimmering reverb. It has [its own page](ABYSS.md).
* **Resonestor** is the tuned resonator from the Parasites firmware for Clouds. It has [its own section](#resonestor).

Switching to Abyss or Resonestor, or between Granular and Spectral, clears the recording. Returning from Oliverb with a different quality or channel count can clear the recording, and so can leaving Oliverb for a different processor than the one you entered it from.

| Control | Spectral | Oliverb |
|---|---|---|
| **TIME** | Which stored spectrum plays | Pre-delay |
| **SIZE** | Warps the spectrum | Size of the space |
| **PITCH** | Shifts it | Shifts each repeat, up to two octaves either way |
| **SHAPE** | Quantizes it | Damping, from low-pass to high-pass |
| **DENSITY** | How often it's renewed | Decay. High settings can ring on by themselves |
| **FEEDBACK** | Feedback. While frozen, more reverb | Modulation rate |
| **REVERB** | Reverb | Modulation depth |
| **SEED** | Hold it, or send a gate, for glitches | Nothing |
| **FREEZE** | Holds the spectrum | Holds the reverb |

* * *

## Resonestor

*Page 3, FEEDBACK, Processor fully clockwise*

Two voices of four tuned comb filters, from Matthias Puech's Parasites firmware for Clouds. Play it from outside, or pluck it with **SEED**.

Each pulse in the **SEED** input, or press of the button, plays a burst of noise into the combs and moves to the other voice, so the last chord rings on under the new one. The voice it moves to fades out over 2.5 ms and starts clean, keeping nothing of its old note. Plucks under 2.5 ms apart cut the previous tail short, without a click. The audio inputs, summed to mono, ring the voice that is playing.

| Control | Effect |
|---|---|
| **PITCH** | The note. 1 V/oct with its attenurandomizer fully clockwise |
| **SIZE** | The chord: from unison, through detunings, to wide chords |
| **DENSITY** | How long it rings. From about 86% up it holds |
| **SHAPE** | Damping: darker counterclockwise of noon, more resonant clockwise |
| **TIME** | The pluck: dark and long counterclockwise, bright and short clockwise |
| **FEEDBACK** | Detunes the combs' second reading, for inharmonic tones |
| **REVERB** | Spreads the voices across the two outputs |
| **DRY/WET** | Crossfades input and resonance |
| **FREEZE** | Holds the last voice and plays the other. A pluck then restarts that one voice every time |
| **[M]** | Sends the assignable CV to **FEEDBACK**, **DRY/WET** or **REVERB** |

The **TIME**, **SIZE**, **SHAPE** and **PITCH** attenurandomizers draw once at each pluck, and the voice keeps that draw until it is plucked again. They work as on the grains: with no CV patched, either side of noon moves the setting at random; with CV patched, clockwise sets how far the CV moves it and counterclockwise lets the CV set how far the draw can go. Sounds played in from the inputs draw nothing. With **SHAPE** far counterclockwise the sound is a muted thud with little pitch.

The **SEED** input is read 2.5 ms late, so that a pitch CV sent with it arrives first; meanwhile the ringing voice keeps its pitch and chord. The button is heard 2.5 ms late too. The button and the input pluck independently, so holding one does not silence the other.

The combs do not saturate. A loud input on a note that is ringing long is turned down for as long as it would overload the combs, so it sits at a steady level instead of growing or distorting. **DRY/WET** and the other controls glide; the burst's tone and the scatter that **REVERB** adds are set at each pluck. A large jump in **PITCH** without a pluck is heard as a short chirp.

A held note keeps its level at 48 kHz. At the 32 and 24 kHz qualities, high notes fade slowly instead of holding.

* * *

## Synth

*Page 3, DRY/WET and REVERB*

With nothing patched in the audio inputs, and the processor on Granular, Beads becomes a synth. Drizzlet adds two more to choose from:

* **Beads**, the stock granular wavetable synth.
* **Plaits**, with eight of its models at a time.
* **Rings**, the resonator.

**Synth start** decides when it plays. **Automatic** starts after ten seconds, as on a stock Beads. With **Manual**, and **FREEZE** released, hold **[A]** for a second and a half and release it to start or stop.

### Plaits bank

While Plaits plays, **FEEDBACK** picks one of eight models. Hold **[A]** and press **FREEZE** for the next bank: green, red, then yellow.

| Knob | Controls |
|---|---|
| **TIME** | HARMONICS |
| **SIZE** | TIMBRE |
| **SHAPE** | MORPH |
| **DRY/WET** | Decay |

**FREEZE** sustains the notes. The drums and a few other models keep their own decay. From fully CCW to fully CW, **FEEDBACK** selects:

* **Green:** virtual analog, waveshaping, FM, granular formant, additive, wavetable, chords, speech.
* **Red:** swarm, filtered noise, particle noise, inharmonic string, modal resonator, bass drum, snare drum, hi-hat.
* **Yellow:** filtered waveforms, phase distortion, three six-operator FM banks, wave terrain, string machine, square-wave chords and arpeggios.

The [Plaits manual](https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/manual/) describes the green and red banks, and the [Plaits 1.2 notes](https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/firmware/) the yellow one.

**Hygrostat** lets you build your own banks, with extra models, and choose the one it starts with.

### Rings

While Rings plays, **FEEDBACK** picks one of twelve models. Triggers strum it. With nothing patched in **SEED** and a cable in the **PITCH** CV input, pitch steps strum it too. Small pitch steps and very fast triggers may not strum.

| Knob | Controls |
|---|---|
| **TIME** | STRUCTURE |
| **SIZE** | BRIGHTNESS |
| **SHAPE** | POSITION |
| **DRY/WET** | DAMPING |
| **PITCH** | The note; C3 at noon with no CV |

The attenurandomizer of **PITCH** draws a new random pitch with each strum, and every voice keeps its own. Those of **TIME**, **SIZE** and **SHAPE** move their settings slowly and at random; with a CV patched, only counter-clockwise.

**FREEZE** holds the longest decay. In the string synth, notes keep sounding while FREEZE is held, and after release they keep sounding if **DRY/WET** is near fully CW. You can still strum. From fully CCW to fully CW, **FEEDBACK** selects:

* **Resonator:** modal, sympathetic strings, inharmonic string, FM voice, quantized sympathetic strings, string and reverb.
* **String synth,** with its effect: formant, chorus, reverb, second formant, ensemble, second reverb.

The [Rings manual](https://pichenettes.github.io/mutable-instruments-documentation/modules/rings/manual/) describes the controls. The number of voices is saved.

### Synth and Rings polyphony

While Rings plays, hold **[A]** and press **FREEZE** to choose one, two or four voices: green, yellow or red.

### Synth reverb tail

**Hygrostat.** When you leave the synth, its reverb tail rings on. **Clear** cuts it.

### Synth output level

**Hygrostat.** Turns the synths down to a half, a quarter or an eighth, to match the rest of your patch.

* * *

### Voice into grains

A prototype, off unless a Hygrostat profile turns it on; its CPU use has not been measured on a module yet. With **Synth** on Plaits and no input, one Plaits voice (waveshaping) is normalled into the input, and the grains record and play it in mono Sunny tape (21 s). The six voices do not play.

* **SHAPE** (knob, CV, attenurandomizer) is the voice's **TIMBRE**. With nothing at SHAPE CV, the attenurandomizer lets it wander. The grains keep one smooth envelope.
* **PITCH** (knob and CV, 1 V/octave) is the voice's root. Its attenurandomizer scatters the grains' pitch. At the very top, from 12 kHz, the pitch holds, as on Plaits.
* **TIME**, **SIZE**, **DENSITY**, **FEEDBACK**, **DRY/WET**, **REVERB**, **SEED** and **FREEZE** work as for the grains. The dry signal is the voice, which plays on whatever SEED does.
* Tapping **[A]** flashes red: your quality returns with the input. Nothing is autosaved, and the tape is cleared when the voice stops.
* Holding **[A]** and turning **FEEDBACK** still sets the [input gain](#input-gain), heard once an input is patched.
* The input level LED breathes and **[A]** shows Sunny tape's colour.
* [Attacks](#attacks) finds no hits in the voice: **Snap** and **Snap and trigger** do nothing. [Recent notes](#random-pitch-steps) keeps no notes while it plays, so counter-clockwise **PITCH** scatters freely, as with no PITCH CV patched.

## Resonator

*Page 5*

Adds the resonator from Rings to the grains or the delay. **PITCH** tunes it, and each pulse in the **SEED** input strikes it. So does the button, once **SEED** is unlatched. In delay mode **SEED** is the clock and doesn't strike it.

**FEEDBACK** chooses where it goes:

* **After the grains:** the grains ring it. The recording stays dry.
* **Before the buffer:** the input rings it, and the result is recorded.
* **In the feedback:** the grains ring it, and part of the feedback passes through it again.
* **Chord:** grains play it as three voices, each tuned to a grain's pitch. A voice takes a new pitch once it has nearly died away.

**DRY/WET** chooses the material: **Wood**, **String**, **Glass**, **Bell**, **Marimba**, **Drum**, **Bowl** or **Gong**.

**REVERB** sets how long it rings, from about half a second to over half a minute.

The assignable CV input can control the ring time: tap **[M]** until the FEEDBACK and REVERB LEDs pulse together. This choice isn't saved: it is gone after power-off. **Hygrostat** can also set the resonator's structure, brightness, damping, position and amount to exact values.

* * *

## Reverb

### Reverb character

*Page 2, REVERB*

* **Stock** is the Beads reverb.
* **Clouds-style** has the delays and movement of the Clouds reverb, and softens the grains a little before it.
* **Plate** is a dense plate reverb.
* **Bloom** swells after each new sound.

Changing it clears the reverb tail.

### Reverb decay

**Hygrostat.** **REVERB** normally sets both the amount and the length of the reverb. **Short**, **Medium** and **Long** fix the length, so you can have a long tail at a low level, or the reverse.

### Reverb full wet

**Hygrostat.** At maximum, **REVERB** normally leaves a little of the dry signal. **Full wet** removes it, in every reverb character and in the synths. The decay doesn't change. It has no effect in [Oliverb, Abyss or Resonestor](#processor), which don't use this reverb mix. **Full wet** doesn't remove the dry signal where it joins after the reverb. With [Reverb input](#reverb-input) on **Grains**, **DRY/WET** sets how much of it you hear. With [Mix law](#mix-law) on **Send** (granular only), it stays at full level, and **DRY/WET** sets how loud each new grain is.

### Reverb input

**Hygrostat.** The reverb normally gets the whole mix. With **Grains**, only the grains go through it, as on Clouds, and the dry signal stays dry. With **DRY/WET** fully dry there's no reverb at all.

* * *

## Levels

### Mix law

**Hygrostat.** On a stock Beads, the grains are already almost as loud as the dry signal with **DRY/WET** at 9 o'clock.

* **Gentle** brings them in more slowly.
* **Send** leaves the dry signal at full level, and **DRY/WET** sets how loud each new grain is. Granular only.

### Limiter

*Page 4, REVERB*

**Fast release** recovers faster after a loud peak. **Off** lets loud peaks clip.

### Input gain

Hold **[A]** and turn **FEEDBACK** to set the gain by hand, as on a stock Beads. With a cable in an audio input, hold **[A]** alone for a second and a half and release it to go back to automatic. A shorter press changes the quality.

**Hygrostat** can let the manual gain go below unity, down to silence. **[A]** is green at unity.

### Input gain at power-on

**Hygrostat.** **Manual** starts with the gain at unity instead of setting it automatically. A gain you've saved always wins.

### Gain ceiling

**Hygrostat.** Automatic gain can add up to 32 dB, which also brings up the noise of a quiet input. Limit it to 24, 18 or 12 dB. This setting can also go on an options page.

* * *

## Panel

### [A] gestures in profiles

**Hygrostat.** Choose what the gestures on **[A]** do. **[A]**+**SEED** and **[A]**+**FREEZE** can switch things such as the processor, the reverb or the delay. **[A]** with a mix knob can set the manual gain, stereo width, diffusion or nothing.

### Start in quality

**Hygrostat.** The recording quality Beads starts in after you install your firmware. Once you change and save anything on the module, it remembers its own quality as usual.

### LEDs

**LED brightness** (*page 4, FEEDBACK*) dims the whole panel to 66%, 33% or 15%.

**Hygrostat** can also:

* flash **[A]** when Beads enters or leaves delay mode;
* light **[A]** blue when **PITCH** is at unison or an octave;
* show the strength of the assignable CV on the mix LEDs;
* keep **FREEZE** fully lit while the recording is backed up;
* flash **[A]** light blue at start-up, so you can tell Drizzlet is installed.
