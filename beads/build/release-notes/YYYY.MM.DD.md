**Release candidate 2 “Haar”** — alternative Beads firmware. Standard options default to stock behaviour, except that delay-mode SEED latching now fades instead of popping.

**TL;DR:** a bug-fix release. Settings and options survive a power cut during any save, Spectral plays on while the module saves, and the pitch scale holds notes steady against CV noise. Oliverb tails now die away as in Clouds Parasites, and delay-mode SEED latching fades instead of popping. A module stuck on a white [A] after an update now has a clear way back. **Updating from RC1 with the same profile keeps everything; from Beta 3 or earlier, Drizzlet options, stereo width and diffusion reset to the profile's defaults. Calibration and stock settings carry over.**

Released [PENDING YYYY.MM.DD] · tag `{TAG}`

Feedback welcome in the [RC2 feedback discussion](https://github.com/insolentconstruct/eurorack/discussions/[PENDING]); bugs as an [issue](https://github.com/insolentconstruct/eurorack/issues).

## New since RC1

### Changes

- **Delay SEED latch fade** is now on by default: in delay mode (SIZE fully clockwise), latching or unlatching SEED by hand, or patching it while latched, dips the delay for about 20 ms instead of popping; a clocked latch switches at once, as before. A Hygrostat profile can switch at once, as stock.

### Bug fixes

- **Saves and power cuts:** a power cut during any save no longer resets the settings or the Drizzlet options. The module starts with the values from before the save or the new ones.
- **Spectral** keeps playing while the module erases flash for a save, instead of cutting out for a second or two.
- **Oliverb** always runs at Parasites' 32 kHz, whatever the quality, so maximum-DENSITY tails die away as they do in Parasites. High DENSITY can still self-oscillate where Parasites does; FREEZE is the hold. In Oliverb the quality sets input clipping, and a quality change keeps the tail.
- **Pitch scale:** Plaits, Rings, Spectral and the resonator hold their note through CV noise near the midpoint between two scale notes, as Braids does, instead of warbling.
- **Recent notes** ignores CV noise during glides: a steady glide of 0.13 semitone per second or faster counts only where it stops.
- **Grain panning:** with no randomness, grains from SEED latch Sync or Add edges and from Snap and trigger hits play centred at DENSITY noon, as a regular clock does, instead of panning at random.
- **Startup:** two startup faults no longer leave [A] white with every button dead. A CV converter that never calibrates is given up after three tries, with the CV inputs read as 0 V. A crash after clock setup shows a steady red [A], with one mix LED per startup stage reached.
- **Buttons held at power-up** start no panel gesture until released: holding SEED and [A] still resets the settings, and no longer also turns on monophonic grains.
- **FREEZE** pressed just as an engine, quality or media change finishes fading out now holds the change.
- **Handoffs:** a quality change at the same sample rate, a Processor change, Plate or Bloom, or a mono switch no longer cuts the end of the fade-out.
- **Refused saves:** [A] gestures and [A]+knob amounts that can't be saved blink [A] slowly red, as the options pages do.
- **Small fixes:** [A]+SEED after an [A]+knob edit saves once instead of twice; an [M]+knob change can't be undone by a save at the same moment; presses around the end of the storage warning are neither dropped nor let through; the gain ceiling ramps when changed while playing; the Spectral refusal cue no longer hides the calibration rejection blink; LED cues no longer replay after 49.7 days powered.
- **Long-running safety:** the SEED trigger divider stays in range after hours without an edge, and Plaits Speech no longer reads past its phoneme table. Same sound.

Recording-quality changes between sample rates still click briefly, about 25 dB less than stock. Mutable Instruments found that click unavoidable: it comes from restarting the audio converter.

<details>
<summary>Already included in RC1 and earlier</summary>

### Features

- **Resonator** (Rings' modal resonator for the grains, page 5), **Rings synth** and six-voice **Plaits synth**.
- **Oliverb**, **Abyss** and **Spectral** Processor modes; **Plate**, **Bloom** and **Clouds-style** reverb characters.
- **Recent notes, fifths and octaves** for random pitch, and **pitch scales** with a custom bank in Hygrostat.
- **Attack snapping**, **Snap and trigger**, **evolving frozen feedback**, **grain diffusion** and **stereo width**.
- **SEED latch modes** (Sync is a hard sync), **LED brightness** down to 15% and the **output limiter**.
- **Buffer trimming**, **monophonic grains**, a wider delay-filter detent and manual synth start.

#### In a custom Hygrostat update

- Shortcuts for Spectral and manual delay, more [A] gestures, delay sound on sound, an input gain ceiling, synth output level, a Send mix law, fixed reverb decay, TIME CV at one eighth, an OUT R gate divider, start in quality, options pages 5–7 and an options timeout.

### Bug fixes

- Safer settings, options and recording saves, with calibration better protected; quieter quality-change clicks; live synth changes fade.

</details>

## Controls

Hold [M] for three seconds with the mix knobs still, then release, to open the options. Tap [M] to change pages; turn a knob and wait one second to save.

| Page / LED | FEEDBACK | DRY/WET | REVERB |
|---|---|---|---|
| 1 / FEEDBACK | Pitch scale | Random pitch steps | Attacks |
| 2 / DRY/WET | Frozen feedback | Delay mode | Reverb character |
| 3 / REVERB | Processor | Synth | Synth start |
| 4 / FEEDBACK and DRY/WET | LED brightness | SEED latch | Limiter |
| 5 / FEEDBACK and REVERB | Resonator | Resonator material | Resonator ring time |

The [options guide](https://github.com/insolentconstruct/eurorack/blob/{TAG}/beads/build/docs/OPTIONS.md) explains every option.

## Hygrostat

[Hygrostat](https://hygrostat.insolentconstruct.net/) builds custom firmware and a matching guide in your browser. Select Drizzlet RC2, load or recreate your profile and check your controls and defaults before exporting. Save a copy of your profile first. Profiles are not uploaded.

## Update and recovery

- From RC1 with the same profile, everything carries over. From Beta 3 and earlier, Drizzlet options, width and diffusion reset to the profile's defaults. Calibration and stock settings carry over.
- The update WAV plays for about [PENDING] minutes.
- Disconnect speakers during audio updates: the update audio can harm hearing.
- If an update stops with all LEDs blinking, power on with FREEZE held and play it again from the start.
- **If [A] stays steady white**, with every other LED dark, for more than a minute after the update file ends, the firmware isn't starting, usually because the install didn't take. Reinstall in erase mode: hold FREEZE and [M] while powering on until FREEZE and SEED alternate, then play the file. If [A] still stays white, the module needs an ST-Link ([recovery guide](https://github.com/insolentconstruct/eurorack/blob/{TAG}/beads/build/docs/RECOVERY.md)).
- Never use a full-chip or mass erase: it also wipes calibration and settings. For ST-Link, back up calibration first and erase only the sectors you write.
- If all LEDs blink fast for three seconds at power-on, calibration was lost. Power on holding SEED to repair it, then recalibrate.

### Going back to stock

- Disable monophonic grains first. Stock keeps calibration and its own settings, ignores Drizzlet options and plays trimmed recordings full-length.
- Two rare cases, both after going back to stock, can roll stock's saves back to older values when Drizzlet is reinstalled: saves made after a power cut that Drizzlet hadn't finished handling, and saves after a stock recalibration that measures exactly the old values.

The [README](https://github.com/insolentconstruct/eurorack/blob/{TAG}/beads/build/README.md) covers installation, recovery and downgrading.

## Tested on a module

[PENDING: RC2 module results, TL;DR first, as for RC1.]

All [PENDING] host test programs pass and all [PENDING] deliberate faults are detected.

Thanks to **Jakelake111** for patiently reporting a module stuck on a white [A] after an update, which led to the startup fixes and the erase-mode advice, and to **ryjtyj** for the grain panning report.

[Report problems](https://github.com/insolentconstruct/eurorack/issues) with your settings or profile, steps to reproduce and a recording. Use [Discussions](https://github.com/insolentconstruct/eurorack/discussions) for questions and ideas. Do not contact Mutable Instruments. This firmware uses Mutable Instruments source under the MIT licence.
