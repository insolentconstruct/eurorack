# Bug classes

**TL;DR:** the ways this kind of firmware goes wrong, Drizzlet's own examples of each, and the check that guards against it. The generic catalogue (mechanisms, code patterns, detection, examples from other firmware) lives in its own repository: [audio-firmware-bug-classes](https://github.com/insolentconstruct/audio-firmware-bug-classes). This page lists only what is specific to Drizzlet.

Use it when reviewing a change, planning tests, or sweeping a release candidate. The checks named here are those of RC2 "Haar".

## DSP

| Class | Drizzlet examples | Drizzlet's check |
|---|---|---|
| Table or buffer overread | #33, #35, #280, #452, #468 | Host tests build with AddressSanitizer and UBSan. Gap: renders must reach each control's exact end points |
| Long-run counters | #57, #451 | `trigger_test`, `delay_test` long-gap cases under UBSan |
| Uninitialised or stale state | #34, #352, #471 | Host tests; pattern-filled RAM in the emulator boot |
| State not reset on reconfigure | #470, #474 | Transition tests: let a tail build, switch, feed silence, expect silence |
| Rate-dependent constants | #457, #477 | Run each effect's tests at 48, 32 and 24 kHz |
| Clicks, zipper noise, unramped switches | #53, #183, #354, #446, #456 | Emulator transition runs (`beads/test/transition_emu/`); module click scan |
| Runaway feedback and DC | #420, #459 | `oliverb` and `abyss` decay and DC tests |
| Aliasing | #419, #457 | Desktop alias sweeps against a reference |
| Decisions on noisy or slewed CV | #243, #441 | Quantizer chatter and glide tests with CV noise seeds |
| New path inherits idle metadata | #438 | Per-SEED-state trigger tests |
| Feature interaction across modes | #288, #290, #293, #294 | Per-option host tests. Gap: no option-by-mode matrix |
| Intended no-op or bug | #449, #455, #472, #478 | Tests pin the intended no-ops; `OPTIONS.md` lists them |

## Embedded

| Class | Drizzlet examples | Drizzlet's check |
|---|---|---|
| Interrupt versus main-loop races | #357, #432, #440 | Host tests that inject the interrupt's write; review of every shared variable |
| Flash work in an interrupt | #464 | Review; flash calls are main-loop only |
| Main-loop stall | #37, #439 | Host tests of stalled Spectral frames and of the erase stand-in |
| Millisecond clock wrap | #445 | Cue-ageing unit tests near the wrap |
| Boot-time input state | #442, #467 | Emulator boot with buttons held and gates high |
| Unbounded start-up retry | #112 | Boot-fault emulation |

## Storage

| Class | Drizzlet examples | Drizzlet's check |
|---|---|---|
| Power-cut windows | #317, #447, #453 | `storage_test` power-cut cases after every flash operation |
| Unchecked flash results | #36, #149 | Flash stub fault injection |
| Wear | #56, #348, #443, #476 | Erase counts per gesture in host tests; module measurement |
| Partial or refused saves, wrong cue | #346, #347, #358, #448 | `calibration_save_test`, options refusal tests |
| Format migration | Beta 1 to Beta 3 records | Golden images in `storage_test`; stock reads Drizzlet's sectors |

## I/O

| Class | Drizzlet examples | Drizzlet's check |
|---|---|---|
| Late audio block | #1 | Cycle budgets per mode (`OPTIMIZATIONS.md`); module timing image |
| Codec pause and restart | #53, #456, #460 | `codec_test` mock DMA; module loopback over rate changes |
| Clock and gate edge cases | #293, #438, #451, #469, #475 | `trigger_test`, including a clock that stops |
| LED linearity | #240, #313 | Measured LED curves |

## UI

| Class | Drizzlet examples | Drizzlet's check |
|---|---|---|
| Gesture timing and precedence | #289, #423, #442 | `firmware_test` gesture sequences; scripted emulator input sequences |
| Gesture ignores the active engine | #353, #472, #473 | Per-engine gesture tests |
| Apply and preview timing | #288, #355, #356 | Host tests: edit without saving, check the audio parameter |
| Cue priority | #444 | LED state probe per cue pair |
| Layouts with dead ends | #291, #292 | Profile reachability tests |

## Updates and tools

| Class | Drizzlet examples | Drizzlet's check |
|---|---|---|
| Audio update start failure | #454 | Module A/B against the 2021 WAV; the release WAV decodes back to the application |
| Tools behind the firmware | #318, #449, #450 | Editor and firmware byte-agreement checks |

## Performance

| Class | Drizzlet examples | Drizzlet's check |
|---|---|---|
| Block overrun in a corner | #1, #225 | Development-board cycle counts; DWT timing image on the module |

## Sweeping a release candidate

For each class: search for the patterns in the catalogue, prove each hit with a host test, an emulator run or a code argument, get a second read, and check it against the tracker. Record new defects, classes checked clean, and classes that need a module measurement.
