# Changelog

Changes from the vanilla Mutable Instruments Beads source (`f4cfa76`). Every
change, one line each, is in [README-BASE.md](../../README-BASE.md). Changes
from the 2021 and 2024 firmware to the vanilla source are in the
[beads-build-kit changelog](https://github.com/insolentconstruct/eurorack/blob/beads-build-kit/beads/build/CHANGELOG.md).

## Unreleased
- The first grain after about 12 hours without one no longer steals as if grains were arriving fast, with a negative fade: the audio callback holds the grain interval at 2^30 samples (6.2 h at 48 kHz) once per block, in the granular processor and the synth. Shorter pauses and the 20 audio reference scenarios are unchanged; 27 instructions per granular block and 8 per synth block, none per sample (#504).
- A restored frozen recording in clean tape or vintage digital keeps its last frame, and every restored recording gets back the copy of its first frames past the end, so reads across the end of the buffer no longer glitch until FREEZE is released (#514).
- Frozen delay slices longer than about a second no longer invert their envelope near full SHAPE (#515).
- Long delay slices also end at zero gain near full SHAPE, so the restart no longer clicks: the slice envelope follows the sample count. The 20 audio reference scenarios are unchanged (#520).
- A knob converter that never calibrates no longer stops the start-up: after three attempts its knobs read as centred (#516).
- **Behaviour change:** grains are stolen as in the 2021 and 2024 firmware: from 5 ms between grains the ones closest to their end are taken, where the vanilla source takes the next one in turn below 25 ms (#237). If you used an earlier beads-tuneup build, dense textures with grains 5 ms to just under 25 ms apart sound slightly different, 0.3 to 1.1 dB louder in desktop renders of dense random patches, as with the firmware shipped on stock modules. This costs CPU in that range: in the historical crackle patch a test build peaked at 81.7 to 82.7% of the block instead of 78.1 to 78.8%.
- DWT tool: `dwt.py openocd sai` reads the SAI status registers (0x40015818, 0x40015838) instead of the write-only clear-flag registers, which always read 0 (#229).
- A FREEZE press or gate that arrives as a quality, mono/stereo or synth change finishes fading out now holds the change, instead of letting it clear the recording under FREEZE; audio still starts at power-up with the FREEZE gate high (#432, #467).
- A thaw whose save was refused for a low supply is saved once the supply recovers, retried up to three times 10, 20 and 40 s apart, so the discarded recording no longer returns at the next power-up (#483).
- The factory test's calibration is saved by the main loop rather than the interrupt that receives the request, so it can't cut into another save; the reply waits for the save and is 0 when it is refused (#464).
- A refused calibration no longer reaches the CVs for a moment before the stored one returns; an accepted one is copied in with interrupts masked (#481).
- The SEED clock divider keeps its counters in range after hours without an edge; shorter gaps are unchanged (#451).
- Grains stop shortly after a SEED clock faster than about 48 Hz stops, instead of firing at the divided rate indefinitely (#469).
- Plugging a cable into SEED no longer fires a grain from a gate seen before the jack was last unplugged (#475).
- A quality, mono/stereo or synth change at the same sample rate plays the last two blocks of its fade out instead of cutting them (#456).
- **Behaviour fix:** a completed frozen-buffer backup also doubles the wait before the next one, so a slow LFO on FREEZE no longer erases the backup sectors every cycle. A minute unfrozen or a reboot still resets the wait to 10 s, so this flash-wear protection changes stock timing only when FREEZE is re-engaged within a minute of a release (#476).
- A power cut while the settings sector is erased no longer resets the settings: they are copied beside the calibration's copy first, which stock firmware doesn't read (#453).
- Power-up rewrites a settings sector whose saved settings end at an unreadable word, which stock firmware would crash on after a downgrade (#482).
- The CV converter calibration gives up after three failures instead of hanging start-up, and a crash shows red [A] with the start-up stage reached (#112).
- The settings recovery tool can keep measured calibration from the live mirror.
- A press that starts during the storage warning stays suppressed until release.
- The codec resets its DMA handles on a stopped retry so it can recover from an abort timeout.
- Settings saves compact when a slot after a gap contains data or cannot be read.
- A frozen-buffer backup retries failed flash operations while FREEZE stays on, with waits of 10, 20 and 40 seconds. The FREEZE LED stays dim while a retry is pending.
- Damaged calibration triggers the storage warning even if its checksum matches. An interrupted recalibration keeps the measured mirror until a measured copy has been staged in the settings sector.
- Settings saves avoid reviving old records after a gap and retry erases that leave data behind. Frozen buffer saves lock flash between writes.
- A failed codec restart retries without audio callbacks. The fade into synth mode completes once the required quiet interval has passed.
- The storage warning suppresses held chord modifiers until they are pressed again. Exiting calibration before its first measurement resumes jack detection.
- The settings sector recovery tool accepts a partial dump that contains the requested record.
- **Behaviour fix:** a failed calibration save blinks all LEDs and keeps the calibration selected at reboot, or the prior calibration in RAM if neither flash copy is usable.
- **Behaviour fix:** a calibration that doesn't complete is no longer used or saved. A rejected step, or leaving calibration with [M]+FREEZE, used to keep the offsets and pitch already measured, and the next settings rewrite saved them over the calibration. Now the run is measured separately and only a completed one replaces the calibration; a rejected step still blinks all LEDs. The vanilla source kept the partial calibration ([#346](https://github.com/insolentconstruct/eurorack/issues/346)).
- **Behaviour change:** a recalibration more than 25% from the factory values is no longer saved. The stored calibration stays in use, in flash and in its copy, and all LEDs blink for about a second, as for a rejected calibration step. The vanilla source saved and used it.
- The delay uses less CPU, with the same sound: the taps' SHAPE envelope is computed once per sample instead of once per tap. On a development board, the busiest blocks of the delay scenarios use 4.4% to 7.8% fewer cycles.
- Once a failed restore at power-up had left the settings sector blank, a recalibration erased the only copy of the calibration, and a power cut during that save lost it. A usable second copy is now erased only while the settings sector holds a usable calibration (#317).
- When an interrupted save leaves the calibration record blank or invalid, stock firmware rewrites the settings sector with the factory calibration; back on this firmware, the next settings rewrite then replaced the second copy, the module's own calibration, with those values. Exact factory values in the settings sector now give way to a different usable copy at power-up (#370).
- Flash records are read with a byte copy, which needs no word alignment; storage only, no change to the sound (#315).
- Notes: the 2026.11.20 entry below had the 48 kHz and 24 kHz clean edges swapped; corrected here and in OPTIMIZATIONS.md.
- Host tests: the test build directory is created before its dependency files, which a parallel build could otherwise fail to write.

## beads-tuneup-2026.11.20
- Audio output is one frame later (21 µs at 48 kHz, 31 µs at 32 kHz, 42 µs at 24 kHz). This addresses the likely cause of the historical left-channel click (#1): the audio callback can now run to about the full block instead of stopping a frame short. About 0.1% of the CPU. In uninterrupted playback it is otherwise identical; a quality, mono/stereo or synth change drops the one pending frame, inside the fade. Feedback loops through OUT and IN gain one frame of delay, and audio moves one frame against gates or triggers. On one module the audio stays clean up to 96.9%, 97.3% and 97.7% of the block at 48, 32 and 24 kHz (90.8%, 86.6% and 82.7% before), the historical crackle patch makes no clicks, and a comparison with beads-tuneup-2026.11.09 found no significant increase in the remaining rate-change click (it rules out only a large increase).
- The reverb uses less CPU, with the same sound: about 1,200 fewer cycles per audio block in the wavetable synth and in the busiest granular case on a development board. On a module, the peak load of a heavy synth patch is now 81–82% (stock 85–86%).
- Manual errata: manual gain needs FEEDBACK moved within about 1.5 s of holding [A]; otherwise automatic gain restarts.

## beads-tuneup-2026.11.09
- A module whose settings flash is damaged no longer crashes at every start. The calibration is kept in a second sector and restored from it when needed, so a save interrupted by a power cut keeps the calibration; at worst the settings return to their defaults. If both copies of the calibration are lost, the module plays on the factory calibration and default settings, blinks all LEDs for 3 s at each power-up and writes nothing to flash; hold SEED at power-up to repair it, then recalibrate. A damaged frozen buffer is skipped instead of crashing (#148).
- A damaged calibration record no longer resets the calibration and starts the factory test; a record with no saved settings after it keeps the calibration and resets only the settings (#148).
- No flash erase or write starts while the module's 3.3 V supply is below about 2.8 V. An operation already underway cannot be stopped; an interrupted save is handled like a power cut (#175).
- The build refuses an application large enough to reach the frozen buffer and settings flash (#155).
- Quality, mono/stereo and synth changes now fade the output out over 10 ms instead of cutting it at full level, and fade back in afterwards. The stock synth reverb tail is retained when the synth stops (#53).
- Fix a settings save that could, rarely, skip erasing the flash and write over the old settings, leaving a module that crashes at every start. Each flash operation is now checked, and settings are only written onto erased flash (#149).
- Quality, mono/stereo and synth changes that keep the sample rate no longer stop the converter, which removes the pop it made; changes to or from vintage digital (32 kHz) and dirty tape (24 kHz) still restart it (#53).
- Changes to or from vintage digital (32 kHz) and dirty tape (24 kHz) hold the converter in reset while its clocks change, as its datasheet specifies. The same change cut the click by about 25 dB in Drizzlet Beta 2; a small click remains (#53).
- Less flash wear from a modulated FREEZE: each interrupted buffer save doubles the wait before the next, from 10 s up to 320 s; a completed save, a minute unfrozen or a reboot resets it (#56).
- Frozen-buffer backups carry a CRC and are range-checked; stock backups still load. An interrupted or failed backup is never restored, and a setting saved during a backup no longer breaks it (#36).
- Delay mode: no tempo glitch on the first clock after about 12 hours without one (#57).
- Frozen delay with negative FM no longer reads outside the buffer, and very fast SEED clocks no longer create a zero-length slice (#33).
- Fixed undefined reads in the dummy CPU-load grains and past the last wavetable; output unchanged (#34, #35).
- App built with GCC 9 instead of 4.9.3; the sound is unchanged.
- More CPU headroom, with the same sound: about 16,600 fewer cycles per audio block in the heaviest stock case on a development board. On a module, the peak load of a heavy granular patch falls from 91% to 76–78%.
- The wavetable synth uses less CPU, with the same sound: about 6,800 fewer cycles per audio block in its busiest case on a development board. On a module, the peak load of a heavy synth patch falls from 85–86% to 82–83%.

Controls, settings and the default sound are those of the vanilla source; no features are added.
