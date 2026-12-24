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
| **Delay** | [Delay mode](#delay-mode) · [Manual delay](#manual-delay-toggle) · [Delay time](#delay-time) · [Delay feedback](#delay-feedback) · [SEED latch fade](#delay-seed-latch-fade) |
| **Other engines** | [Processor](#processor) · [Synth](#synth) · [Plaits banks](#plaits-bank) · [Rings](#synth-and-rings-polyphony) |
| **Resonator and reverb** | [Resonator](#resonator) · [Reverb character](#reverb-character) · [Reverb decay](#reverb-decay) · [Reverb input](#reverb-input) |
| **Levels** | [Mix law](#mix-law) · [Limiter](#limiter) · [Input gain](#input-gain) · [Synth output level](#synth-output-level) |
| **Panel** | [Options pages](#options-pages) · [[A] gestures](#a-gestures-in-profiles) · [Start in quality](#start-in-quality) · [LEDs](#leds) |

* * *

<a name="drizzlet-options"></a><a name="buttons-and-startup"></a>

## Options pages

Hold **[M]** for three seconds, then release it. The three mix knobs **[J]**, **[K]** and **[L]** now set options, and **[A]** shows the value of the last one you turned. Tap **[M]** for the next page. Hold **[M]** again, or press another button, to close (with a scale selected on page 1, **SEED** steps through the scales instead).

Your choices are saved about a second after you stop turning.

### Options page preview

When a page opens, **[A]** shows the stored value of each knob in turn. **Hygrostat** can skip this and show only the first one.

### Options page on opening

Until you power off, the pages reopen on the last one you used. **Hygrostat** can make them always open on the first.

### Options page idle timeout

The pages stay open until you close them. **Hygrostat** can close them after 5, 10, 20 or 30 seconds without a button press or a knob turn.

* * *

## Grains

### Pitch scale

*Page 1, FEEDBACK*

Snaps the pitch of each new grain to a scale, after **PITCH**, its CV and any randomness have been added up. Choose **Chromatic**, or **Scale** and tap **SEED** to step through eight of them.

Plaits, Rings, Spectral and the resonator follow the scale too. The wavetable synth's continuous oscillator and the delay don't. **Hygrostat** lets you write your own scales.

### Random pitch steps

*Page 1, DRY/WET*

Changes what the **PITCH** attenurandomizer does when turned CCW.

* **Fifths and octaves** picks random pitches from the fifths and octaves around the **PITCH** setting.
* **Recent notes** picks from the last notes sent to the **PITCH** CV input: just the newest near 12 o'clock, up to the last eight fully CCW.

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

### SEED at power-on

**Hygrostat.** **Unlatched** starts with **SEED** off, so grains wait for a press, a gate or a hit (see [Attacks](#attacks)).

### TIME modulation

**Hygrostat.** With nothing patched in the **TIME** CV input, **Scan** turns its attenurandomizer into a speed control that moves the grains through the recording. 12 o'clock stands still, CW moves forwards, CCW backwards. At full speed it crosses the whole buffer in four seconds. Granular only.

### TIME CV range

**Hygrostat.** **Fine** makes the **TIME** CV input eight times less sensitive, for small, precise moves.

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

### Manual delay toggle

**Hygrostat.** Switches between grains and delay with a button gesture instead of the **SIZE** knob, which then only sets the grain size. Beads always starts with grains.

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

Switching between Granular and Spectral, Abyss or Resonestor clears the recording.

| Control | Spectral | Oliverb |
|---|---|---|
| **TIME** | Which stored spectrum plays | Pre-delay |
| **SIZE** | Warps the spectrum | Size of the space |
| **PITCH** | Shifts it | Shifts each repeat, up to two octaves either way |
| **SHAPE** | Quantizes it | Damping, from low-pass to high-pass |
| **DENSITY** | How often it's renewed | Decay. High settings can ring on by themselves |
| **FEEDBACK** | Feedback | Modulation rate |
| **REVERB** | Reverb | Modulation depth |
| **SEED** | Hold it for glitches | Nothing |
| **FREEZE** | Holds the spectrum | Holds the reverb |

* * *

## Resonestor

*Page 3, FEEDBACK, Processor fully clockwise*

Two voices of four tuned comb filters, from Matthias Puech's Parasites firmware for Clouds. Play it from outside, or pluck it with **SEED**.

Each pulse in the **SEED** input, or press of the button, plays a burst of noise into the combs and moves to the other voice, so the last chord rings on under the new one. The voice it moves to fades out over 2.5 ms and starts clean, keeping nothing of its old note. The audio inputs, summed to mono, ring the voice that is playing.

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

The attenurandomizers add no randomness here: with a CV patched they set how far it moves the knob, and only clockwise. With **SHAPE** far counterclockwise the sound is a muted thud with little pitch.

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

### Synth and Rings polyphony

While Rings plays, hold **[A]** and press **FREEZE** to choose one, two or four voices: green, yellow or red.

### Synth reverb tail

**Hygrostat.** When you leave the synth, its reverb tail rings on. **Clear** cuts it.

### Synth output level

**Hygrostat.** Turns the synths down to a half, a quarter or an eighth, to match the rest of your patch.

* * *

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

The assignable CV input can control the ring time: tap **[M]** until the FEEDBACK and REVERB LEDs pulse together. **Hygrostat** can also set the resonator's structure, brightness, damping, position and amount to exact values.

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

Hold **[A]** and turn **FEEDBACK** to set the gain by hand, as on a stock Beads. With a cable in an audio input, hold **[A]** alone to go back to automatic.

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
