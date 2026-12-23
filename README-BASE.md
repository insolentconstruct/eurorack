# Beads base for firmware modders

This branch starts at the vanilla source in `origin/master` (`f4cfa76`).
It carries bug fixes, flash and start-up protections, short output fades,
a reproducible compiler kit and six audio-preserving CPU optimizations.
Controls, gestures, settings layout and default sound follow that source,
except grain stealing, which follows the 2021 and 2024 firmware, and a knob
held again before it has caught up, which keeps the value being played; a
copy of the calibration and the settings is also kept in bank 2 sector 6, which
stock firmware leaves unused. Options that master compiles out stay compiled out.

The beads-tuneup-2026.11.20 build was tested on one 2021 module: installing by audio, playback, the quality button,
delay mode and the one-frame output delay (clean audio up to about 97% of the
block, no clicks in the historical crackle patch, rate-change clicks about as
frequent as in beads-tuneup-2026.11.09). Input-patching checks reuse the
previous build's results for unchanged code. Storage repair is covered by host
tests, not a module test of this build. beads-tuneup-2026.11.24 was installed by
audio and read back on a module. beads-tuneup-2026.12.18 passed its module
checks, except one that could only partly decide and three that have not been run;
[TESTING.md](https://github.com/insolentconstruct/eurorack/blob/beads-tuneup-2026.12.18/beads/build/docs/TESTING.md) lists them all.

CPU, peak audio-callback load on that module (timing builds, heavy test
patches):

| Patch | Vanilla source | This branch |
|---|---:|---:|
| Granular | 91% | 76% |
| Wavetable synth | 85–86% | 81–82% |

CPU, busiest stock audio block on a development board (same die and clock as
Beads, DSP only; audio and buffer hashes match in all 24 scenarios):

| Build | Cycles of 120,000 | Budget |
|---|---:|---:|
| Vanilla source (GCC 4.9.3) | 99,511 | 82.9% |
| GCC 9 and the first three optimizations | 90,529 | 75.4% |
| beads-tuneup-2026.11.09 (with the integer Hermite read) | 82,911 | 69.1% |

The reverb change in beads-tuneup-2026.11.20 saves a further 1,238 cycles on
the same case (82,838 to 81,600 in its own run). The 2021/2024 grain stealing
adds load when grains arrive 5 ms to just under 25 ms apart: in the historical
crackle patch a test build peaked at 81.7 to 82.7% instead of 78.1 to 78.8%.

Changes from master, one line per change:

- Bound frozen delay slices to the recording: negative FM cannot read outside the buffer ([#33](https://github.com/insolentconstruct/eurorack/issues/33)).
- Compute a frozen slice's envelope phase from its sample count: on slices longer than about a second, the summed phase no longer overshoots and inverts the envelope, or lags and ends above zero gain, near full SHAPE ([#515](https://github.com/insolentconstruct/eurorack/issues/515), [#520](https://github.com/insolentconstruct/eurorack/issues/520)).
- Keep frozen slices at least one sample long: very fast SEED clocks cannot cause a zero-length slice (division by zero / undefined slice); audible output is not guaranteed ([#33](https://github.com/insolentconstruct/eurorack/issues/33)).
- Saturate the delay clock's idle counter: the first clock after a long idle keeps the correct tempo ([#57](https://github.com/insolentconstruct/eurorack/issues/57)).
- Abort backup writes after flash failure: a failed save cannot become a valid frozen recording ([#36](https://github.com/insolentconstruct/eurorack/issues/36)).
- Erase the header sector first and write the header last: interrupted saves cannot restore partial audio ([#36](https://github.com/insolentconstruct/eurorack/issues/36)).
- Clear stale saved FREEZE before erasure: a backup skipped at startup cannot be restored after an interrupted replacement ([#36](https://github.com/insolentconstruct/eurorack/issues/36)).
- Unlock flash before each backup block: saving a setting during a backup no longer breaks the recording save ([#36](https://github.com/insolentconstruct/eurorack/issues/36)).
- Validate backup ranges and CRC: malformed tagged recordings are rejected; stock recordings still load ([#36](https://github.com/insolentconstruct/eurorack/issues/36)).
- Save the last two bytes of a 12-bit recording (clean tape, vintage digital), which end past the 768,000 saved, in the backup header, and rebuild the four-frame copy past the buffer's end after a restore: reads across the end of a recording backed up by this version no longer glitch once it is restored ([#514](https://github.com/insolentconstruct/eurorack/issues/514)).
- Bound the SEED clock divider's counters: hours without an edge no longer overflow them; shorter gaps are unchanged ([#451](https://github.com/insolentconstruct/eurorack/issues/451)).
- End audio-rate SEED clock tracking 83 ms (four periods at 48 Hz) after the clock stops, or when SEED is unlatched or delay mode runs: grains no longer fire on indefinitely ([#469](https://github.com/insolentconstruct/eurorack/issues/469)).
- Clear the SEED event delay when the jack is unplugged: a replug no longer fires a grain from a stale gate ([#475](https://github.com/insolentconstruct/eurorack/issues/475)).
- **Behaviour fix:** a knob held again (with [A] or [M]) and turned before it has caught up keeps the value being played; it then catches up from the knob's new position instead of jumping to where the knob was when held ([#586](https://github.com/insolentconstruct/eurorack/issues/586)).
- **Behaviour fix:** releasing knobs (calibration, button chords) changes only the held ones: a knob still catching up no longer jumps to its position or resumes from an old value.
- **Behaviour fix:** a knob held with [A] or [M] stays with that button when the two overlap: pressing [M] as [A] is released no longer writes the gain knob into the CV amount or drops the [M] edit ([#605](https://github.com/insolentconstruct/eurorack/issues/605)).
- Initialize dummy grain triggers: background CPU padding no longer reads undefined fields ([#34](https://github.com/insolentconstruct/eurorack/issues/34)).
- **Behaviour change:** steal grains as the 2021 and 2024 firmware does: from 5 ms between grains the list is re-sorted and the grains closest to their end are taken; the vanilla source takes the next one in turn below 25 ms. With grains 5 ms to just under 25 ms apart, desktop renders of dense random patches are 0.3 to 1.1 dB louder than with the vanilla source; the sort costs CPU there ([#237](https://github.com/insolentconstruct/eurorack/issues/237)).
- Hold the grain interval at 2^30 samples (6.2 h at 48 kHz) once per audio block: after about 12 hours without a grain it no longer overflows, so the next grain no longer steals as if grains were arriving fast, with a negative fade; shorter pauses are unchanged ([#504](https://github.com/insolentconstruct/eurorack/issues/504)).
- Pad the wavetable with a duplicate final row: interpolation at the last wave stays within the table ([#35](https://github.com/insolentconstruct/eurorack/issues/35)).
- **Behaviour fix:** each FREEZE save, interrupted or completed, doubles the next wait from 10 s up to 320 s, reducing flash wear; one minute unfrozen or reboot resets the wait, so stock timing changes only when FREEZE is re-engaged within a minute of a release ([#56](https://github.com/insolentconstruct/eurorack/issues/56), [#476](https://github.com/insolentconstruct/eurorack/issues/476)).
- **Behaviour fix:** settings saves check every flash operation and only write onto erased flash. A corrected ECC error left over from an earlier read made the HAL skip the sector erase, and the records were then written over the old ones, leaving a module that crashes at every start ([#149](https://github.com/insolentconstruct/eurorack/issues/149)).
- **Behaviour fix:** bank 2 (settings and frozen buffer) is read with faults masked, so an uncorrectable ECC word no longer crashes the module at every start; a damaged frozen buffer is skipped ([#148](https://github.com/insolentconstruct/eurorack/issues/148)).
- **Behaviour fix:** the calibration is copied to bank 2 sector 6 before each settings erase and restored from it when the stored one is lost or implausible, so a save interrupted by a power cut keeps the calibration; at worst the settings return to their defaults. Master instead resets the calibration to factory values and starts the factory test on a damaged calibration record, and resets everything when no settings follow it ([#148](https://github.com/insolentconstruct/eurorack/issues/148)).
- **Behaviour fix:** the settings are copied to free slots of bank 2 sector 6, after the calibration's copy, before a settings rewrite, unless it is full, keeps Drizzlet's copy or can't be written (if the calibration has to be put back in the settings sector first, that erase comes before the copy); after a power cut during the erase or rewrite, power-up can restore them instead of the defaults. Stock firmware never reads that sector ([#453](https://github.com/insolentconstruct/eurorack/issues/453)).
- **Behaviour fix:** power-up rewrites a settings sector whose calibration is in range and whose saved settings end at an unreadable word, as a power cut during a save can leave it, if sector 6 can take a copy of the settings first or holds Drizzlet's copy; in other cases it can wait for the next save. Stock firmware reads that word and crashes at every start ([#482](https://github.com/insolentconstruct/eurorack/issues/482)).
- **Behaviour fix:** a usable calibration copy in bank 2 is erased only while the settings sector holds a usable calibration, read back; otherwise the copy is first written to the settings sector, and left alone if that fails. Before, once a failed restore at power-up had left the settings sector blank, a recalibration erased the only copy, and a power cut during that save lost the calibration ([#317](https://github.com/insolentconstruct/eurorack/issues/317)).
- **Behaviour fix:** a settings sector holding exactly the factory calibration gives way, at power-up, to a different usable calibration in the bank 2 copy, with the settings that loaded. Stock firmware writes the factory values when an interrupted save leaves the calibration record blank or invalid; the next settings rewrite here then replaced the copy, the module's own calibration, with them. A module's own calibration is never exactly the factory values ([#370](https://github.com/insolentconstruct/eurorack/issues/370)).
- **Behaviour fix:** a recalibration more than 25% from the factory values is refused: the stored calibration stays in use, in flash and in its copy, and all LEDs blink for about a second, as master does for a rejected calibration step. Master saves and uses it.
- A stored calibration more than 25% from the factory values, such as a stock one from a unit with an out-of-tolerance part, loads and saves as on stock instead of locking storage, when bank 2 sector 6 holds no valid calibration record or a matching one, including Drizzlet's marked copy. If the settings sector's record is lost, the one in sector 6 is restored, if it is usable: finite, with no scale that is zero or subnormal. Settings still readable in the settings sector win over the copy's, as for a calibration in range. Beside any other record in sector 6, or with values that aren't usable, power-up does as before: it takes a copy in range, or locks storage. A new recalibration out of range is still refused ([#531](https://github.com/insolentconstruct/eurorack/issues/531)).
- A settings rewrite preserves Drizzlet's options journal when sector 6 holds a valid calibration matching the one in use. A different calibration in the settings sector, for example after recalibrating in stock, can cause a later settings rewrite to erase that journal. A power cut during a Tuneup rewrite can reset settings. Booting Drizzlet after the cut can also replay a copy left by its last settings rewrite, even if that rewrite completed. A recalibration on beads-tuneup that measures exactly the same values leaves sector 6 alone and can have the same effect without a cut ([#532](https://github.com/insolentconstruct/eurorack/issues/532)).
- If stock boots after an interrupted erase and writes factory calibration, later settings rewrites keep a valid, sane out-of-range calibration recoverable in sector 6. Tuneup continues to use the factory values while the factory record is readable. A plain Tuneup mirror with room still gets a settings copy before the rewrite. A factory reset through SEED repair still writes both sectors.
- With such a calibration in the settings sector, an ordinary power-up never erases it: settings that end at an unreadable word ([#482](https://github.com/insolentconstruct/eurorack/issues/482)), or that are missing from the settings sector, wait for the next save to be rewritten. Until then stock firmware still crashes on that word, or resets everything if it finds no settings. Where sector 6 holds no valid calibration record, an old settings copy can also stay there until then; it is ignored, and the next rewrite erases it. Holding SEED at power-up resets the settings and keeps the calibration, except in the known limit below; if storage is locked, it writes the factory calibration instead. After a power cut during a save, the calibration is kept, except in that known limit. The settings are then the current ones, ones saved earlier or the defaults, as for a calibration in range ([#534](https://github.com/insolentconstruct/eurorack/issues/534), open). Storage can also lock, with the calibration still stored. If the settings sector's calibration is lost and the sector never programs again, each power-up erases it once, as for a calibration in range ([#533](https://github.com/insolentconstruct/eurorack/issues/533)) ([#531](https://github.com/insolentconstruct/eurorack/issues/531)).
- **Behaviour fix:** a settings sector or calibration copy (sector 6) whose erase or rewrite fails, up to three erases, isn't erased again until the next power-up, instead of stalling the main loop for seconds at every save and wearing the flash: in a simulated hour it took 12 erases with FREEZE held, and up to 372 with a slow gate on FREEZE. The settings stay usable in RAM. A save refused for a low supply is still tried again at the next one. A dip detected just after three refused erases also counts as low supply. With the settings sector failed, sector 6 isn't erased again in that session. A Tuneup mirror with room and the calibration in use still takes a copy of each save, used if power-up finds no settings in the settings sector; otherwise changes made since are lost at power-off. A refused recalibration can leave sector 6 holding different values from the calibration in use until a settings rewrite after power-up. With sector 6 failed, a recalibration that needs it erased is refused, and settings are still saved until the settings sector needs a rewrite, usually when it is full. It is then rewritten only if sector 6 still holds the calibration in use. A matching Tuneup mirror can still take a verified settings copy before that erase. Each power-up tries again ([#533](https://github.com/insolentconstruct/eurorack/issues/533)).
- Known limit: an interrupted erase can make an older, damaged calibration record readable again, in either sector; it can then replace the newer calibration. This takes two interrupted erases, or one on top of existing damage. A recalibration in range replaces the older one; one out of range is refused. If the older record is itself out of range, storage can lock instead, with the calibration still stored. Found by replaying what Drizzlet RC2 and the November releases leave in flash, not seen on a module ([#531](https://github.com/insolentconstruct/eurorack/issues/531)).
- **Behaviour fix:** a recalibration whose save fails puts the whole stored record back in RAM, its unused bytes included. Before, the save had zeroed those bytes, so the next rewrite also replaced the copy in sector 6. One refused before its save already put the whole record back; beside a stored calibration out of range it now does so without rewriting the sector ([#531](https://github.com/insolentconstruct/eurorack/issues/531)).
- **Behaviour fix:** the calibrator measures into its own copy and only a completed run replaces the calibration in use. Master writes each step into the calibration in use, so a rejected step, or leaving calibration with [M]+FREEZE, kept a partial calibration that the next settings rewrite saved ([#346](https://github.com/insolentconstruct/eurorack/issues/346)).
- Save the factory test's calibration from the main loop, not from the SysTick interrupt that receives the request, and hold the reply until it is saved: it can no longer cut into a settings or buffer save ([#464](https://github.com/insolentconstruct/eurorack/issues/464)).
- Check a calibration before the CVs use it, and copy an accepted one in with interrupts masked: a refused one no longer reaches the audio for a block ([#481](https://github.com/insolentconstruct/eurorack/issues/481)).
- **Behaviour fix:** a failed calibration save blinks all LEDs and keeps the calibration selected at reboot, or the prior calibration in RAM if neither flash copy is usable.
- Read flash records with a byte copy, so a record needs no word alignment and the reads follow C++ aliasing rules ([#315](https://github.com/insolentconstruct/eurorack/pull/315)).
- **Behaviour fix:** with both copies of the calibration lost, the module plays on factory calibration and default settings, blinks all LEDs for 3 s at each power-up and writes nothing. SEED held at power-up repairs it (the [A] LED blinks green slowly with the three [M] LEDs lit: repaired, recalibrate; it blinks red fast: failed) and erases damaged frozen-buffer sectors. On a healthy module SEED at power-up resets the settings as in master ([#148](https://github.com/insolentconstruct/eurorack/issues/148)).
- **Behaviour fix:** the CV converter's calibration gives up after three failed attempts instead of retrying forever, which left [A] steady white (the updater's power-on frame) with the module dead; the CV inputs then read 0 V. A crash once the firmware has started (after its clock setup) shows [A] steady red with one [M] LED per start-up stage reached (none: hardware, one: settings, two: frozen buffer, three: running), held until the watchdog restarts the module (indefinitely for a crash before the watchdog starts), instead of the white frame. A working module is unchanged; the bootloader image is unchanged ([#112](https://github.com/insolentconstruct/eurorack/issues/112)).
- **Behaviour fix:** the knob converters' calibration also gives up after three failed attempts instead of hanging start-up; that converter's knobs then read as centred. The bootloader keeps its own loops and image ([#516](https://github.com/insolentconstruct/eurorack/issues/516)).
- Keep a thaw's settings save pending while the supply is low and try it again once it recovers, up to three times while FREEZE is released: the discarded frozen recording normally no longer returns at the next power-up ([#483](https://github.com/insolentconstruct/eurorack/issues/483)).
- **Behaviour fix:** no flash erase or write starts while the 3.3 V supply is below the programmable voltage detector's level 6 (about 2.8 V); a save cut short is handled like a power cut. No option bytes change ([#175](https://github.com/insolentconstruct/eurorack/pull/175)).
- Refuse to link an application that reaches bank 2 ([#155](https://github.com/insolentconstruct/eurorack/issues/155)).
- Add `beads/build/tools/settings_sector.py`: restore the calibration, the settings or both from a settings-sector backup.
- **Behaviour fix:** quality, mono/stereo and synth changes that keep the sample rate leave the converter running on silence instead of stopping it, which removes the pop it made; changes to or from vintage digital (32 kHz) and dirty tape (24 kHz) still restart it ([#53](https://github.com/insolentconstruct/eurorack/issues/53)).
- **Behaviour fix:** a sample rate change holds the converter in reset with the old clocks running for 2048 frames, changes clocks while it is powered down and releases reset once the new clocks run, as the PCM3060 datasheet specifies. The same change cut the click by about 25 dB in Drizzlet Beta 2; a small click remains ([#53](https://github.com/insolentconstruct/eurorack/issues/53)).
- **Behaviour fix:** quality, mono/stereo and synth changes fade the output out over 10 ms before the converter pauses or restarts, then fade it back in ([#53](https://github.com/insolentconstruct/eurorack/issues/53)). A pause at the same rate lets the fade's last two queued blocks play out ([#456](https://github.com/insolentconstruct/eurorack/issues/456)).
- Hold a quality, mono/stereo or synth change for FREEZE pressed or gated since the last audio block, not only for the FREEZE the last block saw: a press at the end of the fade no longer lets the change clear the recording. The first codec start at power-up is not held ([#432](https://github.com/insolentconstruct/eurorack/issues/432), [#467](https://github.com/insolentconstruct/eurorack/issues/467)).
- Compile the app with pinned GCC 9 and the bootloader with pinned GCC 4.9.3; explicit `fmaf` preserves random-pan rounding.
- Round pan, shape and speed explicitly: sound is identical to the previous build in 20 emulated scenarios, and GCC 9-16 now match as measured on Drizzlet.
- Select mono/stereo processing once per block with a template, sum grains locally and use unsigned read-index modulo; audio stays bit-identical.
- Interpolate grain reads on the stored integers and scale once, as Clouds' `ReadHermite` does; audio stays bit-identical.
- Compute the synth's playing grains in pairs, mixed in index order: 5.7 points of headroom in its busiest case; audio stays bit-identical.
- Load the reverb's delay-line reads before its writes: 1.0 point of headroom in the synth's busiest case and in the stock granular peak; audio stays bit-identical.
- Compute the delay taps' SHAPE envelope (pulse width and both slopes) once per sample, not once per tap; audio stays bit-identical.
- **Behaviour fix:** audio output is one frame later (21 µs at 48 kHz, 31 µs at 32 kHz, 42 µs at 24 kHz) than in the vanilla source. It addresses the likely cause of the historical left-channel click, a first left word stored after the output DMA has read it ([#1](https://github.com/insolentconstruct/eurorack/issues/1)): the audio callback can now run to about the full block instead of stopping a frame short. About 0.1% of the CPU. In uninterrupted playback it is otherwise identical; a quality, mono/stereo or synth change drops the one pending frame, inside the fade. Feedback loops through OUT and IN gain one frame of delay, and audio moves one frame against gates or triggers. The bootloader is unchanged. On one module the audio stays clean up to 96.9%, 97.3% and 97.7% of the block at 48, 32 and 24 kHz (90.8%, 86.6% and 82.7% without the delay); see [OPTIMIZATIONS.md](https://github.com/insolentconstruct/eurorack/blob/beads-tuneup-2026.12.18/beads/build/docs/OPTIMIZATIONS.md#one-frame-output-delay).
- Add pinned firmware/WAV hashes, deterministic WAV encoding, licence collection, host tests and build/test CI.
- Pin the Python 3 audio encoder; the DSP support library remains at master's revision.

## Install by audio

Use the WAV from the release's WAV ZIP. Keep the file at its supplied level;
do not normalize it or add EQ, effects or automatic gain control. These steps
follow the [Mutable Instruments manual](https://pichenettes.github.io/mutable-instruments-documentation/modules/beads/manual/#firmware).

**First check that Beads starts.** With nothing patched, power it off and on
and make sure it works normally. If it doesn't, don't update yet: read
[Recovery](#recovery) first.

1. Power off. Disconnect every CV input/output and disconnect speakers or
   monitors from the playback interface. Disable notification sounds and other
   audio playback: the update signal is loud and can damage hearing.
2. Connect the playback interface to IN L and put TIME near its middle position.
   Power on while holding FREEZE.
3. Play the complete WAV. Adjust TIME for a yellow recording-quality LED, which
   indicates the right input level. A consumer line output may need maximum gain.
4. Beads restarts automatically at the end. If it does not, the file stops
   early or all LEDs blink, don't just play it again: power off, power on
   holding FREEZE and play it from the start, setting the level again by the
   recording-quality LED as in step 3. Power off before every new try. If it
   still fails, try another computer or audio interface with no effects in the
   signal path.

The combo ZIP is for an external programmer and includes the bootloader. Its
HEX carries the load address; its BIN goes at 0x08000000. Erase only sectors
being written: a full-chip erase also removes calibration and settings.

A complete update writes only the firmware: the bootloader, the calibration, the
settings and the backed-up recording aren't touched. Replaying an interrupted
one without powering off can write firmware to the wrong place. In the worst case
simulated, with the longer Drizzlet RC2 WAV, that erased the backed-up recording,
the calibration's second copy and the Drizzlet options ([#547](https://github.com/insolentconstruct/eurorack/issues/547)).

## Recovery

[A] is the quality button, [M] the CV assign button.

**An update failed, or Beads doesn't start after it**

1. Power off and follow the numbered steps in [Install by audio](#install-by-audio),
   which connect the playback interface and set the level. Beads needn't start
   normally: powering on with FREEZE held opens the updater.
   If all LEDs keep blinking, or FREEZE and SEED still alternate after the WAV ends, the
   update didn't complete: fix the playback as in [Install by audio](#install-by-audio)
   and repeat this step, powering off each time. Don't erase the firmware until a WAV gets through.
2. If Beads left the updater by itself when the WAV ended but still doesn't start,
   erase the firmware: power on holding FREEZE and [M], and let go two seconds
   after FREEZE and SEED start alternating. Don't switch off before step 3.
3. Wait 15 seconds, then play the WAV.

The erase itself loses nothing saved, but Beads won't start until an update
completes. That start can replace the calibration: see [Details](#details).

**All LEDs blink fast for three seconds at power-on**

Beads found no calibration it can safely use, and saves nothing until repaired.
Yours may still be intact in one of the two copies.
**The repair puts the factory calibration over both copies and loses the
settings and the backed-up recording.**

1. If you have an ST-Link, [back up both sectors](#back-up-the-settings-sector)
   first: this is the only way to keep that calibration.
2. Power on holding SEED. A slow green [A] means repaired, a fast red one failed:
   try again.
3. When the blinking ends, recalibrate with accurate 1 V and 3 V references.

**[A] turns red and every button is dead**

The firmware crashed; it may restart and crash again every two seconds. Install
it again. If it still crashes, reset the settings.

### Resetting the settings

Power on holding SEED. You lose the settings and the backed-up recording; the
calibration is kept, unless all LEDs blinked fast at power-on or the second copy
replaces it (see [Details](#details)).

### Nothing helps, but the updater works

Use the [storage recovery tool](https://github.com/insolentconstruct/eurorack/releases/tag/storage-recovery-2026.11.24).
It erases the settings and the backed-up recording, and can replace the
calibration with the factory one. Read its page first, and install the firmware
WAV again afterwards.

## Going back to stock

Stock reads the calibration, settings and recordings saved here. Record the
current recording elsewhere first: these steps can clear it.

1. Start this firmware without holding a button. If all LEDs blink fast, see
   [Recovery](#recovery). If a backed-up recording should have come back and
   didn't, [reset the settings](#resetting-the-settings): stock can crash on a damaged one
   ([#537](https://github.com/insolentconstruct/eurorack/issues/537)).
2. Press [A] briefly four times to save the settings and return to the same
   quality. Keep the power on during this step: a cut can reset the settings.
   Wait a few seconds, then power off.
3. Install the stock firmware [by audio](#install-by-audio), for example
   [beads-2026.10.11](https://github.com/insolentconstruct/eurorack/releases/tag/beads-2026.10.11),
   built from the unmodified vanilla source.

If stock then crashes at every start, install this firmware again from the
numbered steps in [Install by audio](#install-by-audio): powering on with FREEZE
held opens the updater before the crashing firmware starts. Then reset the
settings (you lose them and the backed-up recording) and repeat step 3.

### Details

- **Crash cue:** the lit [M] LEDs show how far start-up got (none: hardware, one:
  settings, two: frozen buffer, three: running). The earliest crashes show
  nothing.
- **Why stock can crash:** it can't read past a setting that a power cut damaged,
  or a damaged backed-up recording, which this firmware skips. Steps 1 and 2
  repair the setting, not the recording; a settings reset stops stock loading it.
- **Stock's own bugs return:** a power cut during a save can lose the calibration or
  the settings there.
- **No cue for a failed save, settings reset or erase:** each can fail on a low supply or
  faulty flash. If the old settings come back, try again. After a flash fault,
  changes can last only until power-off. An update can also seem to finish after
  a flash error.
- **From Drizzlet and back:** Drizzlet's options are kept unless the calibration
  changes in between or an interrupted update is replayed without powering off (see
  [Install by audio](#install-by-audio)). Rare exceptions are in the change list above
  ([#532](https://github.com/insolentconstruct/eurorack/issues/532)).
- **Calibration limits:** a new calibration more than 25% from the factory values
  is refused. A stored one that is that far out, or exactly the factory values, can be
  replaced by this firmware's second copy at power-up or by a settings reset.
  That includes one made under stock.
- **After an ST-Link restore:** the second copy can replace the restored
  calibration in the same way. To see which one is stored, read the sector again
  into a new folder.

## Build and verify

Initialize the two required submodules, then run from the repository root:

```sh
git submodule update --init stmlib stm_audio_bootloader
docker pull ghcr.io/insolentconstruct/mi-toolchain@sha256:06d243bb94bb7d714cd3a5a79f8de48745f0f99c0ce95011cbafdd89041156fd
docker tag ghcr.io/insolentconstruct/mi-toolchain@sha256:06d243bb94bb7d714cd3a5a79f8de48745f0f99c0ce95011cbafdd89041156fd beads-tuneup
beads/build/build.sh "$PWD/beads-base-build" --wav
```

The published image is built by CI on the `drizzlet` branch from its
`beads/build/Dockerfile`, with the same pinned toolchains. To build it yourself,
replace the pull and tag with
`docker build --platform linux/amd64 -t beads-tuneup beads/build`.
That first build downloads two pinned toolchains (GCC 9 for the firmware,
GCC 4.9 to reproduce Mutable Instruments' bootloader exactly) and pinned Debian
packages, so it can take a while; later builds reuse the cached image. The
build runs entirely in Docker with Python 3: running the older Python 2
makefiles on the host is not supported.

The output directory must be empty. Named releases check every firmware hash
against `beads/build/expected-hashes.sha256`, check the encoded WAV against
`expected-wav.sha256`, decode the WAV through the bootloader decoder and
collect source and compiler-runtime notices. It produces WAV and combo ZIPs.
The combo ZIP holds bootloader + app as `.hex`, which needs no address, and
`.bin`, which goes at 0x08000000. Erase only the sectors being written: a
full-chip or mass erase also wipes calibration and settings.
`DOCKER_CONTEXT` works with remote contexts: source and outputs travel through
Docker's copy API. Compiler archive hashes and the base image digest are in
`beads/build/Dockerfile`; local verified archives can be supplied with its
`TC_LOCAL` and `GCC9_LOCAL` build arguments.

Use build.sh. Plain `make` may try to regenerate the resource tables with
`python`; if you use it, add `-o beads/resources.cc -o beads/resources.h`.

With `RELEASE_NAME` unset or `beads-base-dev`, hash mismatches warn and the
build continues. Other release names fail on a mismatch. To accept intentional
firmware and WAV changes, use `UPDATE_HASHES=1 beads/build/build.sh
"$PWD/beads-base-update" --wav` and commit both updated hash files. Re-pin after
cherry-picking an optimization if its expected hashes conflict.

### Back up the settings sector

With ST-Link and OpenOCD, this reads the settings sector (calibration and
settings) and the sector with its copy. The reads write nothing,
but Beads restarts afterwards, and its start-up can repair these sectors. Run it
in a new folder, as it overwrites earlier dumps:

```sh
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
    -c "init; halt; dump_image beads-settings.bin 0x081E0000 0x20000; dump_image beads-copy.bin 0x081C0000 0x20000; reset run; shutdown"
```

Check that both files are 131,072 bytes. A damaged sector can stop the command
early; if so, run it again with only the `dump_image` for the other sector.

### Restore the settings sector

On the same unit only. This erases and rewrites the settings sector. Older
settings can stop the backed-up recording from being restored, so record it
elsewhere first if you want to keep it:

```sh
python3 beads/build/tools/settings_sector.py --calibration beads-settings.bin \
    --settings beads-settings.bin beads-restore.bin && \
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
    -c "init; halt; flash write_image erase beads-restore.bin 0x081E0000; verify_image beads-restore.bin 0x081E0000; reset run; shutdown"
```

Give `--calibration` or `--settings` a dump of the sector as it is now to
restore only the other one. Supply a full-sized sector dump for each input.
The settings input needs a valid settings record. Without
`--calibration-copy`, the utility warns about calibration outside Tuneup’s range.
For a settings-only restore, use the live settings sector as `--calibration`. You
can also pass its live mirror dump from `0x081C0000` (128 KB) as
`--calibration-copy` to use measured calibration when the live primary is
damaged or contains factory values. The image holds just the two records, so later saves land on erased flash; don't write the
128 KB dump back. Restoring this way also repairs a module showing the
damaged-settings warning, if the calibration restored is in range, or is usable
and the mirror holds no valid record or a matching one. With `--calibration-copy`
the utility stops with an error, and writes nothing, when the module would
still lock.
See also [Details](#details).

### Host tests

Host tests run in the same Docker image:

```sh
beads/test/run.sh "$PWD/beads-base-tests"
```

Most suites use address and undefined-behaviour sanitizers. The backup suite
uses a mapped flash model with injected failures. No module is needed.
See [Adding or changing a test](https://github.com/insolentconstruct/eurorack/blob/beads-tuneup-2026.12.18/beads/test/README.md#adding-or-changing-a-test)
for suite registration, stubs and audio re-baselining.
See [OPTIMIZATIONS.md](https://github.com/insolentconstruct/eurorack/blob/beads-tuneup-2026.12.18/beads/build/docs/OPTIMIZATIONS.md) and [PORTING.md](https://github.com/insolentconstruct/eurorack/blob/beads-tuneup-2026.12.18/beads/build/docs/PORTING.md) for DSP notes, and [STYLE.md](https://github.com/insolentconstruct/eurorack/blob/beads-tuneup-2026.12.18/beads/build/docs/STYLE.md) for code style.
[MANUAL_ERRATA.md](https://github.com/insolentconstruct/eurorack/blob/beads-tuneup-2026.12.18/beads/build/docs/MANUAL_ERRATA.md) lists where the Beads manual differs from the firmware.

### Without Docker

These steps were checked on x86-64 Debian 13 (trixie); on other hosts use
Docker. They replace build.sh and skip the resource-table regeneration, so the
Docker-only notes above do not apply. The two pinned Arm compilers are GCC
9-2020-q2 for the firmware and GCC 4.9-2015-q2 for Mutable Instruments'
bootloader; the GCC 4.9 build is 32-bit, hence the i386 libraries. Outside the
repository:

```sh
sudo dpkg --add-architecture i386
sudo apt-get update
sudo apt-get install --no-install-recommends ca-certificates curl bzip2 git make \
  python3 python3-numpy libc6:i386 libstdc++6:i386 zlib1g:i386
curl -fLO https://launchpad.net/gcc-arm-embedded/4.9/4.9-2015-q2-update/+download/gcc-arm-none-eabi-4_9-2015q2-20150609-linux.tar.bz2
curl -fLO https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2020q2/gcc-arm-none-eabi-9-2020-q2-update-x86_64-linux.tar.bz2
printf '%s\n' \
  '3a574c5becfca496bafe07bbd76e9deae1fd0cc99c5a9de0f8c610750f2f89ac  gcc-arm-none-eabi-4_9-2015q2-20150609-linux.tar.bz2' \
  '5adc2ee03904571c2de79d5cfc0f7fe2a5c5f54f44da5b645c17ee57b217f11f  gcc-arm-none-eabi-9-2020-q2-update-x86_64-linux.tar.bz2' \
  | sha256sum -c -
sudo tar -xjf gcc-arm-none-eabi-4_9-2015q2-20150609-linux.tar.bz2 -C /opt
sudo tar -xjf gcc-arm-none-eabi-9-2020-q2-update-x86_64-linux.tar.bz2 -C /opt
```

Then, from the repository root, build the bootloader, the application and the
combo image, and check them:

```sh
git submodule update --init stmlib stm_audio_bootloader
export LC_ALL=C
mkdir -p build/beads_bootloader build/beads
make -o beads/resources.cc -o beads/resources.h -f beads/build/link-order.mk \
  KIT_MAKEFILE=beads/bootloader/makefile KIT_GCC9=0 \
  TOOLCHAIN_PATH=/opt/gcc-arm-none-eabi-4_9-2015q2/ -j"$(nproc)" bin hex
make -o beads/resources.cc -o beads/resources.h -f beads/build/link-order.mk \
  KIT_MAKEFILE=beads/makefile KIT_GCC9=1 \
  TOOLCHAIN_PATH=/opt/gcc-arm-none-eabi-9-2020-q2-update/ -j"$(nproc)" \
  bin hex build/beads/beads_bootloader_combo.bin
mkdir -p artifacts
cp build/beads_bootloader/beads_bootloader.bin artifacts/bootloader.bin
cp build/beads/beads.bin artifacts/app.bin
cp build/beads/beads_bootloader_combo.bin artifacts/combo.bin
(cd artifacts && grep -E ' (bootloader|app|combo)\.bin$' ../beads/build/expected-hashes.sha256 | sha256sum -c -)
```

Encode the update WAV:

```sh
PYTHONPATH=. python3 stm_audio_bootloader/qpsk/encoder.py \
  -t stm32h7 -k -s 48000 -b 12000 -c 6000 -p 256 artifacts/app.bin
```

This WAV decodes to the same firmware, but numpy's floating-point results depend
on the CPU, so its hash may differ from the release. build.sh runs the encoder
under QEMU with a fixed CPU model; to match the published WAV (checked with
trixie's numpy 2.2.4), encode the same way:

```sh
sudo apt-get install --no-install-recommends qemu-user-static
PYTHONPATH=. qemu-x86_64-static -cpu SandyBridge,-avx,-x2apic,-tsc-deadline \
  /usr/bin/python3 stm_audio_bootloader/qpsk/encoder.py \
  -t stm32h7 -k -s 48000 -b 12000 -c 6000 -p 256 artifacts/app.bin
echo "$(cut -c1-64 beads/build/expected-wav.sha256)  artifacts/app.wav" | sha256sum -c -
```

Matching the published hashes needs exactly these compilers and, for the WAV,
this encoder setup; other compiler versions may build, but produce different
binaries. `app.elf` also records build paths: it matches only when built from
`/src` with `BUILD_ROOT=/out/objects/`.

## Storage and licences

Settings use the unchanged stock 24-byte state. Backup bytes 0–9 and the audio
offset remain stock-compatible; a CRC and the last two bytes of a 12-bit
recording occupy formerly unused header bytes.
Untagged stock backups receive range checks only. A damaged CRC tag is treated
as an untagged stock backup, so this format cannot detect every corruption.

Firmware sources keep their original licence notices. New kit and test files
use Insolent Construct headers. See `beads/build/LICENSE`, source headers,
submodule licences and the generated `NOTICE.txt`; both compiler runtime
licences are included in that notice. This branch provides no new UI or saved
options.

## Test commits

Existing history is retained. `64da95f` carries the delay tests for #33 and
#57, the shared checker and the encoder submodule update. `db6662c` carries
backup tests for #36 and #56. `a26b7f7` carries the wavetable boundary test.
`1f088db` adds the remaining host suites, storage compatibility and preserved
header audio comparison; `53dd76b` separates stock source and binary paths.
`5403e9a` adds CI. `233a2d5` shares suite rules, stubs and FPU setup and improves capture
diagnostics. `c18cd7a` adds the golden capture, Docker runner and explicit
release re-baselining. The following documentation commit explains extension
and validation.
