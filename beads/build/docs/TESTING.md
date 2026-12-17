# Testing

**TL;DR:** the host tests, audio references, fault checks and reproducible builds pass in CI. On one module, the checks below passed, except one that could only partly decide and three that have not been run.

The application under test is `2e98bf1e…` (300,212 bytes), built at commit `5b117d22`.

## Automated checks

| Check | What it covers | Result at `5b117d22` |
|---|---|---|
| Host tests | 13 programs with 234 named tests, listed below | [Passed](https://github.com/insolentconstruct/eurorack/actions/runs/49555625636) |
| Stock storage exchange | Vanilla and Tuneup code read each other's settings and backed-up recordings, in all eight quality and mono/stereo formats | Passed, same run |
| Audio reference | 20 scenarios match a pinned hash, and match a build with four DSP headers from before selected optimizations | Passed, same run |
| Settings recovery utility | `settings_sector.py` output, checked with stmlib's own loader | Passed, same run |
| Reproducible build | Two independent builds match each other and the pinned hashes for the bootloader, application, combo image and WAV | Passed, same run |
| Update WAV | The bootloader's decoder recovers the application from the WAV as made and after resampling to 44.1 kHz and back; the check rejects a damaged file, one without its end marker and a decoded application that differs by one byte | Passed, same run |
| Fault check | 300 deliberate faults, each of which must make its named test fail | [All 300 detected](https://github.com/insolentconstruct/eurorack/actions/runs/49555637899) |

The host tests build the firmware's own source for a PC with simulated hardware. Most run with address and undefined-behaviour sanitizers. Flash is a model: erases and writes can fail, stop halfway or leave words that can't be read.

| Program | Tests | Covers |
|---|---:|---|
| `backup` | 32 | FREEZE backups: format, retries, power cuts, flash errors, the wait between backups |
| `codec` | 8 | Converter start, restart and pause; the one-frame output delay |
| `delay` | 14 | Delay clock, frozen slices and their envelopes |
| `delay_mode` | 4 | Delay mode through the whole processor |
| `firmware` | 37 | `beads.cc` itself: start-up, the crash cue, quality and synth changes, FREEZE, SEED |
| `gain` | 5 | Automatic and manual gain, clipping |
| `granular` | 19 | Grain playback, stealing and randomization |
| `mix` | 7 | Feedback, dry/wet and reverb |
| `pots_adc` | 1 | A knob converter that never calibrates |
| `processor` | 9 | Every quality, mono and stereo; FREEZE and restored recordings |
| `storage` | 75 | Settings and calibration: damage, power cuts, low supply, flash that won't erase, repair, Drizzlet's copy |
| `trigger` | 12 | Grain triggering and the SEED clock divider |
| `wavetable` | 11 | The wavetable synth |

These checks can't show analog behaviour, real flash wear or failure, supply behaviour, LED colours, or timing on the module. The audio reference runs on a PC, so it doesn't prove that the Arm build sounds the same.

To run them, see [the host test README](../../test/README.md) and [Build and verify](../../../README-BASE.md#build-and-verify).

## Module checks

All on one module. Each result comes from a run on the exact release build, or on a timing build of the same source for CPU load and the four-quality crackle check.

| Check | Result |
|---|---|
| Install by audio; application read back; calibration unchanged | Passed |
| Stereo playback, delay mode and the quality button | Passed |
| Saved settings and the calibration's second copy read back | Passed |
| Quality LED colours, mono and stereo, at two of the four qualities | Passed: they follow stock's pattern |
| CPU load, granular and wavetable synth | Passed: at most 81.3% of the time available granular and 84.4% in the synth, both at 48 kHz, where the limit is 95.5% |
| CPU load and clicks in the historical crackle patch, with the 2021/2024 grain stealing | Passed: at most 80.8% of the time available, at 48 kHz; no clicks found at any of the four qualities; an added test click was found at each |
| Clicks at quality changes | Partly decided: no clicks found in 132 recordings, but in a few places the noise was too high to tell. In 120 of them, compared with 120 of 2026.11.09, no measure was significantly worse. The changes between qualities 0 and 1 weren't among those 120, and the test couldn't settle them fully on either build |
| FREEZE backup restored after a power cycle | **Not yet run** |
| Inputs unplugged and replugged | Passed |
| SEED clock stopped | **Not yet run** |
| Going to Drizzlet 2026.12.12 from this build | Passed, written with a programmer: it started normally, with the calibration and its second copy unchanged |
| Going back to stock and returning | **Not yet run** |

One open observation: during testing on the timing build, the processor's flash read-error flag was set once. Every later read, on both builds, was clear. The cause is unknown.

Covered by host tests only, with no module check listed here: power cuts during a save, low supply, damaged flash or flash that won't erase, how Tuneup handles calibration and options records in Drizzlet's format (simulated; no test runs Drizzlet itself), the knob converters' three-attempt limit, the 0 V fallback of a CV converter that never calibrated (its own retry limit has no test), the crash cue, a calibration more than 25% from the factory values, and the counters after hours without a grain or a clock.

## Earlier builds

Module results for earlier builds are in [README-BASE.md](../../../README-BASE.md) and [OPTIMIZATIONS.md](OPTIMIZATIONS.md). They don't qualify this one.
