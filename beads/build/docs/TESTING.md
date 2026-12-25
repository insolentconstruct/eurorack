# Testing

**TL;DR:** the newest release, RC2, passed all 30 of its checks on one Beads, with no dropped audio blocks and no clicks found. Every change also runs through automatic tests on a computer. One module can't speak for all of them: install at your own risk.

- [Results on a module](#on-a-module), newest first
- [What isn't tested](#not-tested)
- [Automatic tests](#automated-every-push), and [how much of the Beads manual they cover](#coverage-of-the-manual)
- [Checks before a release](#before-release)
- For developers: [totals and release builds](#totals-and-release-builds), [options checks](#options-checks), [settings sector tool](#settings-sector-tool), [CI groups](#host-ci-groups), older host measurements for [Beta 4](#beta-4-host-measurements) and [Beta 3](#beta-3-host-measurements)

## On a module

**Setup:** one Beads, driven remotely and recorded:
- a Bela Gem Multi sets control voltages and gates;
- an ST-LINK debug probe reads the processor's state without stopping it;
- an oscilloscope captures both outputs;
- a laptop plays audio into the inputs.

### Release candidate 2

**TL;DR:** all 30 checks passed on the RC2 timing build (nine of them in a rerun
after fixes to the bench), with zero dropped callbacks and clean click scans.
Oliverb handoffs mute once with no click detected, and none of the 17
audio-update trials for #454 stopped early.

- **CPU:** peak callback / full interrupt cycles of the Granular, resonator and
  reverb patches by quality: Scorched cassette (24 kHz) 49,190 / 50,360
  against a 95,095-cycle limit; Sunny tape
  (48 kHz) 60,170 / 61,572 against 104,215; Cold digital (32 kHz)
  61,399 / 62,606 against 99,655; Bright digital (48 kHz) 70,166 / 71,658
  against 104,215. Plaits peaked at 80,013 / 81,436 cycles against 104,215
  at 48 kHz; all 72 model windows passed. Oliverb, now at 32 kHz for every
  quality, peaked at 22,549 / 23,654 against 99,655.
- **Underruns:** zero dropped callbacks. SAI TX underrun flags appeared only in
  checks that change the sample rate, some during engine-switch captures; the
  timing measurements started clear and every check ended clear. RX stayed
  clear in every reading.
- **Clicks:** no candidates in any of the 10 scans. Both channels carried more
  than the 0.15 FS a sensitive scan needs in every scan; the dry control
  measured 0.371 / 0.216 FS.
- **Oliverb handoffs:** each of the eight handoffs into and out of Oliverb, at
  four qualities, muted once for 0.25–0.34 s (the firmware's 250 ms blank plus
  its restart time where the sample rate changes) and faded out, with no click
  detected as the sound faded out or returned.
- **Recording through Oliverb:** a Scorched cassette recording stayed intact
  while Oliverb ran, and Granular resumed recording at its saved position at
  24 kHz.
- **Returns:** from Oliverb at each quality the module returned to Granular,
  Spectral, Abyss and both synths, each at its own sample rate and audible.
- **Audio update (#454):** 11 trials through a stackable cable and 6 through a
  direct cable all locked and received all 8 packets of a deliberately cut
  test update before its designed stop; none stopped early as in #454.
- **Crash cue:** on 2026-12-10, on the RC2 custom image, a deliberate one-byte
  fault froze the module clock, with [A] driven red and the three mix LEDs lit.
  The watchdog restarted the module about 2.1 s later. This was measured by
  reading registers over SWD, not checked by eye.
- **Return:** the custom firmware was restored and verified; calibration and its
  copy were byte-identical to their starting values and were never written.

All 26 host test programs pass and all 1,269 deliberate faults are detected.

### Grain bandwidth timing (not yet measured)

The cycles of Bandwidth's **Grains too** have not been measured on any board.
An active filter runs two state variable filters per sample, one per channel.
Each row records the worst time from the DMA event to the end of the cache
clean, with the margin left to the deadline. A later timing
build needs these rows, each against a matched row with **Delay only**. The
filter is switched on by a profile (feature ID 56), and the existing callback
and interrupt counters cover it.

| Rows | Load |
|---|---|
| Bright digital, Cold digital, Scorched cassette | 32 grains, SIZE attenurandomizer fully clockwise; pass limits as for that rate |
| Sunny tape, tape scratch in use | Peak cycles and stack use |
| Resonator after grains, reverb and diffuser on | The knob sweeping end to end while SIZE CV is plugged and unplugged |

### Release candidate 1

**TL;DR:** all 19 timing checks passed on 2026-12-03, with zero dropped
callbacks. All 10 click scans passed with no candidates and both channels
above the 0.15 FS detection floor.

The RC1 timing build adds cycle counters to the release code. Both the callback
and full interrupt peaks were below the run's pass limits, fixed before it:
104,215 cycles at 48 kHz, 99,655 at 32 kHz and 95,095 at 24 kHz. The Plaits rows
show the worst model; all 72 model windows passed. The 19 timing checks are the
workload rows; the last two rows are the click controls, which also passed.

| Check | Image | Result |
|---|---|---|
| Abyss, Scorched cassette | RC1 timing | Pass: 24 kHz; callback / full interrupt peak 18,996 / 19,985 cycles |
| Oliverb, Scorched cassette | RC1 timing | Pass: 24 kHz; callback / full interrupt peak 18,692 / 22,651 cycles |
| Abyss, Sunny tape | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 32,541 / 33,675 cycles |
| Oliverb, Sunny tape | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 34,980 / 36,216 cycles |
| Abyss, Cold digital | RC1 timing | Pass: 32 kHz; callback / full interrupt peak 23,751 / 24,774 cycles |
| Oliverb, Cold digital | RC1 timing | Pass: 32 kHz; callback / full interrupt peak 25,610 / 26,675 cycles |
| Resonator in feedback, Scorched cassette | RC1 timing | Pass: 24 kHz; callback / full interrupt peak 49,268 / 50,339 cycles |
| Bloom with feedback, Scorched cassette | RC1 timing | Pass: 24 kHz; callback / full interrupt peak 46,747 / 47,859 cycles; click scan clean, L / R 0.299 / 0.281 FS, 0 candidates |
| Resonator after grains, Sunny tape | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 63,438 / 64,703 cycles; click scan clean, L / R 0.227 / 0.182 FS, 0 candidates |
| Resonator Chord, Sunny tape | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 51,240 / 52,499 cycles; click scan clean, L / R 0.186 / 0.185 FS, 0 candidates |
| Bloom with feedback, Sunny tape | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 59,695 / 60,992 cycles; click scan clean, L / R 0.264 / 0.204 FS, 0 candidates |
| Resonator in feedback, Cold digital | RC1 timing | Pass: 32 kHz; callback / full interrupt peak 54,016 / 55,179 cycles |
| Bloom with feedback, Cold digital | RC1 timing | Pass: 32 kHz; callback / full interrupt peak 51,269 / 52,383 cycles; click scan clean, L / R 0.232 / 0.193 FS, 0 candidates |
| Resonator after grains, Bright digital | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 68,110 / 69,388 cycles; click scan clean, L / R 0.268 / 0.215 FS, 0 candidates |
| Resonator Chord, Bright digital | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 70,944 / 72,258 cycles; click scan clean, L / R 0.196 / 0.226 FS, 0 candidates |
| Bloom with feedback, Bright digital | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 60,301 / 61,569 cycles; click scan clean, L / R 0.244 / 0.269 FS, 0 candidates |
| Plaits, Clouds-style reverb, normal buffer (24 models, 3 banks) | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 80,495 / 81,825 cycles |
| Plaits, Clouds-style reverb, trimmed buffer (24 models) | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 80,833 / 82,113 cycles |
| Plaits, Plate reverb, trimmed buffer (24 models) | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 80,419 / 81,713 cycles |
| Dry control, Bright digital, no grains | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 29,973 / 31,285 cycles; click scan clean, L / R 0.414 / 0.201 FS, 0 candidates |
| Alternate grain stealing, Bright digital | RC1 timing | Pass: 48 kHz; callback / full interrupt peak 67,171 / 68,445 cycles; click scan clean, L / R 0.268 / 0.240 FS, 0 candidates |

SAI TX checks were clean before and after every measurement. A flag left by the
48 to 24 kHz rate change was cleared before measurement; RX stayed clear.
The guarded return restored and verified the custom firmware. Calibration and
its copy were unchanged, never written, and byte-identical to admission.

**Owner session** (2026-12-04, release and custom images):

| Check | Result |
|---|---|
| Release WAV by audio | Pass on the first attempt; readback is the release firmware |
| Calibration entry | Pass: calibration mode entered, both copies unchanged |
| Power cut during calibration, before saving | Pass: both copies unchanged, normal start read over SWD, audio through the module audible and unclipped |
| Custom Hygrostat WAV by audio | Pass on the second attempt; the first played in full, but the updater blinked all LEDs (decode failure) and flash was unchanged |
| Spectral shortcut ([A]+FREEZE) | Pass: into Spectral with the 500 ms yellow [A] cue and back with the green cue; each mode read over SWD |

**Final pass** (2026-12-04 to 2026-12-05, release image, owner at the module):

| Check | Result |
|---|---|
| Release WAV by audio, from the custom firmware | Pass on the third attempt; the first two stopped in the updater near the start with flash unchanged |
| Frozen recording autosave, power cycle, restore | Pass: saved in one pass with no retry; after the power cycle FREEZE came back with the saved buffer unchanged in flash, and SEED-gated grains replayed the saved tones (440 Hz left, 659 Hz right) |
| Completed calibration save, power cycle | Pass: both copies written and matching, kept across the power cycle; the original calibration was then put back and verified |
| Both inputs unplugged, then replugged | Pass: about 10 s of quiet, the synth started smoothly, and the input faded back about 4 s after replugging; each mode read over SWD |
| Four quality changes ([A]) with input playing | Pass: each change blanked 0.2–0.3 s for the codec restart and returned to full level with no pop; quality wrapped back to the start; four settings appends, no erase |
| SIZE fully clockwise and back | Pass: delay mode on and off, read over SWD; echoes recorded with no silence or pop either way |
| Grain overlap ([A]+SEED), trim ([A]+FREEZE), assignment ([M]) | Pass, read over SWD: overlap toggled and saved; the recording length dropped and grew back; the assignment moved to DRY/WET and was saved |
| Options page: Attacks from Off to Snap and trigger, power cycle | Pass: a separate save cue, a new options record without an erase, and the same record and value after the power cycle |
| Custom Hygrostat WAV by audio, back from the release | Pass on the first attempt; readback is the custom firmware, calibration byte-identical to the start |

### Beta 3

**Images** (2026-11-14). Timing builds (the release code plus DWT cycle
counters) of `12180c6` and of the first LED fix `8da49f7` (even dimming plus a slower
quality-LED PWM; Beta 3 keeps only the even dimming, the PWM change moved to Beta 4), each with a
qualification Hygrostat profile, then the Beta 2
release image (`2558dd77…`) put back, verified, with the calibration checked
at the end of each run. Re-checks (2026-11-15 and 2026-11-16) used timing builds of `c9608d0`
and of `9f8be78`, whose code the release build shares. Budget 120,000 cycles per block.

| Check | Image | Result |
|---|---|---|
| Options timeout, 5 s: open the pages, hands off | `12180c6` | Pass: the pages closed by themselves 5.0 s after the release (4,951–5,054 ms) |
| Pages 5–7: four [M] taps about 2 s apart | `12180c6` | Pass: the taps kept the pages open (18.7 s in all), then they closed by themselves. The bench does not read which page is shown |
| Option cost: Off, IDs 23, 26, 28, 30, 32 and 33 each alone, all On, Off again (granular stress fixture, 4,096 blocks each) | `12180c6` | Callback peaks 84.2–85.1%; each row's mean and peak within about 0.5 point of Off; the two Off means agree within 0.1%. The fade was armed outside delay mode and attacks had a silent input, so delay-mode fade cost and attack-driven grain counts are not measured |
| Hot granular: pinned music at about 5 V, FEEDBACK 0.9, heavy granular CVs, Snap, all options On (140 s) | `12180c6` | Pass: callback peak 98,450 (82.0%), no DAC underrun; the input limiter engaged. The click scan was not sensitive at this output level |
| Hot granular, rerun | `8da49f7` | Pass: callback peak 98,308 (81.9%), no DAC underrun |
| Hot granular, release code | `9f8be78` | Pass: callback peak 98,481 (82.1%), no DAC underrun |
| Recent notes CPU: the same melody with the attenurandomizer clockwise (follow) and counter-clockwise (Recent notes) | `12180c6` | Peaks 32,816 (follow) and 32,552 (Recent notes); the Recent notes mean 85 cycles higher (0.07 point) |
| Recent notes, stepped 16-note melody, 1.25 s per note (91 steps judged) | `12180c6` | Pass: 96.7% of steps sounded only pitch classes of the last eight notes |
| Recent notes, the same melody with 0.3 s glides | `12180c6` | Fail (#243): 28.6% of steps met that rule; mid-glide pitches registered as notes |
| Recent notes with the glide rule, stepped and 0.3 s glides (91 steps each); this code is unchanged in the release | `c9608d0` | Pass: 93.4% stepped, 94.5% glided |
| Quality LED registers at 66%, white | `8da49f7` | Pass: TIM1 prescaler 7 (not in Beta 3); CCR 129/129/118 as computed. Beta 3 now uses the rule chosen by eye on the module (CCR 153/125/114 at 66%, 219/184/179 at 33%) |
| Quality LED registers, release rule: white at 66% and 33%, quality 0 at 100%, 66% and 33% | `9f8be78` | Pass: every CCR as computed (white 153/125/114 at 66%, 219/184/179 at 33%). By eye, white looked white at 33% |
| Noise floor at 66% against 100% LED brightness | `8da49f7` | Dropped: Beta 3 has no LED PWM change |
| Plaits Speech word-bank change (#225): inputs unplugged, TIME stepped through the word banks every second | `c9608d0` | Fail: callback peak 203,724 (169.8%) against 38,428 (32.0%) with the bank held; fixed after `c9608d0` (word banks decode over several blocks) |
| Plaits Speech word-bank change, release code | `9f8be78` | Pass: callback peak 52,680 (43.9%) against 38,166 (31.8%) with the bank held, no DAC underrun |
| Delay mode, SIZE fully clockwise, music, FEEDBACK 0.5: SEED latch fade, gentler dry/wet and grains-only reverb on, then all three off | `9f8be78` | Pass: callback peaks 74,469 (62.1%) on and 74,129 (61.8%) off, no DAC underrun |
| Delay-mode SEED latch and unlatch, fade on and off | `9f8be78` | Inconclusive: without the fade the output did not pop at every change, so the fade's effect is not shown |
| Plaits banks: [A]+FREEZE to red, yellow, then green, the settings sector read after each press | `9f8be78` | Pass: each press saved its bank. The first save also stored the test profile's unity manual gain, which that profile gives a blank gain |
| Plaits banks: FEEDBACK stepped through the bank's eight models, 7 s each, inputs unplugged | `9f8be78` | Pass: callback peaks 84,832 (70.7%) red, 97,334 (81.1%) yellow, 77,313 (64.4%) green, no DAC underrun |

**CPU ceiling** (2026-11-15). Test builds of Beta 3 before the Speech fix
(`b92c048`, and `f547e2a` with the 2024 grain stealing restored) held the
callback at set lengths. Firmware counters flag a block whose first left
sample is written after the DAC DMA has read it. Each edge was found twice;
a first 48 kHz run (2026-11-14, `961bf6e`) agreed within 100 cycles.

| Codec rate (qualities) | Clean up to |
|---|---:|
| 48 kHz (Bright digital, Sunny tape, synths) | 108,908 (90.8%) |
| 32 kHz (Cold digital) | 103,935 (86.6%) |
| 24 kHz (Scorched cassette) | 99,182 (82.7%) |

Just above each clean edge, the step search found isolated late points with
exactly one late block, always among the window's first eight: probably a
start-up effect of the test build, not yet explained, so it is not used as
an edge. Repeated late blocks with stale OUT L began at 92.3% at 48 kHz and
by 89.2% at 32 kHz and 85.0% at 24 kHz (the gaps above the 32 and 24 kHz
edges were not tested step by step).

Heavy granular patch per quality: callback peak, and margin in points to
that rate's clean edge. The first left sample was on time in every row.
The release code was rerun (2026-11-16) on the same test build rebuilt on
`fab20b1`, hold off, because its code layout moved.

| Quality | Beta 3 release code | Margin | Beta 3 `b92c048` | 2024 grain stealing (#237) | Margin |
|---|---:|---:|---:|---:|---:|
| Bright digital | 97,535 (81.3%) | 9.5 | 98,625 (82.2%) | 102,751 (85.6%) | 5.1 |
| Sunny tape | 75,722 (63.1%) | 27.7 | 75,598 (63.0%) | 79,833 (66.5%) | 24.2 |
| Cold digital | 77,577 (64.6%) | 22.0 | 77,679 (64.7%) | not measured | – |
| Scorched cassette | 61,110 (50.9%) | 31.7 | 61,116 (50.9%) | 65,380 (54.5%) | 28.2 |

The 2024 grain stealing costs 3.4 to 3.6 points.

**Install and upgrade** (2026-11-16). The release WAV installed over Beta 2
by audio; Beta 2 settings and calibration carried over, the SEED-held repair
passed, and stock-format and Recent notes settings read back as written.
Beta 2 reading a Recent notes setting plays it as Free (checked on the host
and on the module's sector).

Not yet checked on the module for Beta 3: whether the delay-mode latch
fade removes the pop (above), Off-equals-stock output, custom scales and
the Gentler dry/wet and grains-only reverb sound.

### Beta 2

**Release image** (2026-11-07 and 2026-11-08): application `b11fe81c…`, standard
options. Peak load of the whole audio callback from timing builds of the same
code; Stock is a GCC 4.9.3 build of the vanilla source, Tuneup is beads-tuneup.
Budget 120,000 cycles.

| Heavy test patch | Stock | Tuneup | Beta 2 |
|---|---:|---:|---:|
| Granular | 91% | 77% | 79% |
| Wavetable synth | 86% | 83% | 84% |
| Wavetable synth, Clouds-style reverb, SIZE 97% | | | 84% (83.7%) |
| Plaits string model | | | 70% |
| Spectral | | | 18% |

No audio underruns in any capture; no late or skipped spectral frames.

| Check | Result |
|---|---|
| Install by audio file | Pass: application and WAV as pinned |
| Upgrade from Beta 1 (2026.10.18) | Pass: expected settings, calibration kept |
| Invalid Hygrostat profile | Pass: standard options, calibration kept |
| Storage repair (SEED at power-on), then a normal start | Pass |
| Settings after a power cycle | Pass: kept |
| Beta 1 or a vanilla build started once without saving, then Beta 2 | Pass: settings kept |
| Pops and fades at quality, mono/stereo and synth changes | Pending |

Profiles, custom scales, LED indications and synth-tail choices were not
checked on the module.

**Earlier images.** The release code, including the converter fix, on 2026-10-27, and with the storage fix (#149) on 2026-10-28. Outputs recorded with an Expert Sleepers ES-8; CPU load from a timing build of the same code.

| Check | Result |
|---|---|
| Audio after changes between all four qualities | Pass: right pitch and level each time |
| Eight presses of the quality button | Pass: each fades out and back in. Every press changed the sample rate, so the converter still restarted |
| Converter pop at changes that keep the sample rate, 12 per build (separate comparison, 2026-10-25) | About +18 dB above a −34 dBFS test tone before the fix, about −50 dB after (median; worst −35 dB) |
| CV calibration with Intellijel Scales | Saved, then the factory calibration restored (below) |
| Install by audio file; storage recovery tool; SEED at power-on (2026-10-25) | Pass: settings and frozen buffer erased, calibration kept |
| Installing over Beta 1, with every Beta 1 option saved away from stock | Pass: all kept, live and saved; the new options at stock. This was before Hygrostat profiles; this release starts Drizzlet's own options from their defaults instead (not yet rechecked with profiles) |
| [M] CV at 0 V and 2 V, assigned to stereo width, then to grain diffusion | Pass: each rose by 0.40 of its range (0.2 needed) |
| Storage fix: the firmware's own settings saves (FREEZE held 60 s, then released) | Pass: two records appended, calibration unchanged |
| Storage fix: the settings sector full, so the next save rewrites it | Pass: calibration byte-identical, one new settings record, the rest erased |
| Storage fix: frozen buffer restored after a reset | Pass |

| Settings | Peak audio load |
|---|---:|
| Wavetable synth, Clouds-style reverb, width at maximum, a pitch scale, SIZE near maximum | 86.3% (87.2% with the storage fix, within session-to-session spread) |
| Wavetable synth, Clouds-style reverb, width at maximum, a pitch scale | 86.1% |
| Wavetable synth, width at maximum, a pitch scale | 85.8% |
| Evolving frozen feedback | 83.3% |
| Granular features together, frozen: Clouds-style reverb, diffusion and width at maximum, a pitch scale, Evolving frozen feedback | 83.0% |
| Granular features together, recording: as above with attacks (Snap and trigger) instead of Evolving | 81.3% |
| Granular, random intervals drawing | 79.6% |
| Plaits synth with Clouds-style reverb | 69.4% |
| Spectral with Clouds-style reverb | 17.4% |
| Plaits synth, string model | 69.8% |
| Spectral, Sunny tape | 23.6% |
| Spectral | 17.9% |

No audio underruns.

**Damaged settings** (2026-10-29), on the code with the startup guard, the module's own settings sector saved first and written back at the end:

| Check | Result |
|---|---|
| Calibration record damaged, calibration copy blank | Pass: the module started, played on the factory calibration and default settings, and locked all flash writes. The 3 s LED warning was not confirmed: the rig's check for it was faulty |
| Power on holding SEED | Pass: repaired with the factory calibration and the calibration copy written; the green repair blink was seen by eye |
| Next start | Pass: normal, nothing locked |
| Good calibration, calibration copy erased | Pass: normal start, no warning |
| Own settings sector written back | Pass: byte-identical |
| Heavy wavetable synth case, CPU | 87.2%; 84.0–84.2% with synth grains computed in pairs (#168); vanilla source 86.0%. Some repeat rows were rejected by the rig's audio check |

Not yet checked on the module: a damaged calibration restored from its copy (host tests only), a stale flash error flag before a settings save (shown on a development board with the same flash controller, and in host tests), attacks with Snap alone. Hygrostat profiles, custom scale selection/pitch/LEDs, the nine additional options and both synth-tail choices were not checked on the module.

**CV calibration** ([M]+[A]):

| Run | Result |
|---|---|
| 2026-10-26, Intellijel Scales | Saved: PITCH scale 0.11% from the factory calibration, within 9 cents from 0 to 5 V |
| 2026-10-27, Intellijel Scales | Saved: PITCH scale 0.08% from the factory calibration, within 8 cents from 0 to 5 V |

The factory calibration was restored by debug probe after each saved run. Before calibrating, the Module Tester's 1 V and 3 V read about 2.5 mV low and Scales' 2–4 mV high, against the factory calibration.

### Beta 1

Recorded with a Focusrite Scarlett 18i8: both outputs, a copy of the input
signal and a timecode from the Bela for alignment. CPU load comes from a
calibration build: the same code with timing counters added.

**Release candidate 3 against the vanilla source** (2026-10-17), same panel
settings. *Measured* scenarios record values for comparison and have no pass
threshold.

| Scenarios | Vanilla source | Drizzlet |
|---|---|---|
| Dry path; PITCH, TIME, SIZE and SHAPE CV; SEED; FREEZE gate; gated DENSITY; latched clock; monophonic grains; dry and wet output in the qualities checked | 15 pass | 15 pass |
| Dry crosstalk | Inconclusive (the laptop's playback skipped) | Pass |
| Dry output, first quality; three delay scenarios | Inconclusive (measurement limits) | Inconclusive, same reasons |
| Input gain and limiter, delay echoes | Measured | Measured |
| Random amounts for PITCH, TIME, SIZE and SHAPE | Measured | Measured |
| Wavetable synth, inputs unplugged | Pass | Pass |
| Drizzlet only: limiter Fast and Off, three [M] destinations | | Measured |
| Drizzlet only: Clouds-style switching | | Inconclusive here, pass on release candidate 5 |
| Drizzlet only: all nine pitch scales | | Measured, see below |

Compared with vanilla source: no firmware differences, dropouts or digital
clipping. Test errors were corrected. Click candidates came from music, delay
echoes and synth audio, at similar counts in both builds.

**Pitch scales.** With PITCH randomness turned up, 222 grains were detected
across the nine scale settings. Every one landed on a note of its scale, the
worst within 4.6 cents.

**CPU load on the module.** Peak cycles for the whole audio callback, including
codec and control input handling; the budget is 120,000 cycles per block. The
shared settings are DENSITY 0.95, SIZE 0.85, PITCH +24 semitones, Bright
digital, with inputs playing.

| Settings | Peak cycles | Budget |
|---|---:|---:|
| Delay mode | 72,472 | 60% |
| Sunny tape | 76,746 | 64% |
| Default options (heaviest grain case) | 102,009–103,223 | 85–86% |
| Crackle recipe, Clouds-style reverb | 105,346 | 87.8% |
| Clouds-style reverb | 105,720 | 88.1% |
| Clouds-style reverb and Raag Shri scale | 105,761 | 88.1% |
| Synth mode, inputs unplugged | 108,590 | 90.5% |

No audio underruns in any capture. The vanilla source has no timing counters,
so it was not timed the same way.

**Release candidate 5** (2026-10-18, Beta 1). Since candidate 3: Clouds-style
modulation rate, explicit GCC 9 rounding and tidying. Default-option emulator
audio remains identical. Module checks:

| Check | Result |
|---|---|
| Clouds-style switching, A/B/A | Pass |
| PITCH CV, gated DENSITY | Pass |
| Clouds-style CPU | 105,764 cycles (88.1%), no underruns, same as release candidate 3 |
| Wavetable synth | Inconclusive: the noise rule expects a quiet start, which wavetable synth never has |
| Dry path | Inconclusive: weak alignment, as before |
| Delay | Inconclusive at first: the alignment check fell 0.13 s short. Reduced again with the check corrected: loop period pass, pitch shift and echo levels measured |
| Dropouts, clipping | None |
| Click candidates | None in Clouds-style, PITCH, DENSITY or CPU recordings; dry path, delay and wavetable synth at the counts seen before |

**Test module totals** (2026-10-11 to 2026-11-17). Firmware installs:

| Firmware | Debug probe | Audio file |
|---|---:|---:|
| 2021 forum release (and rebuilds) | 8 | 4 |
| 2024 recovery firmware (and rebuilds) | 14 | 2 |
| Vanilla source (and timing builds) | 30 | 2 |
| Drizzlet (all builds) | 192 | 8 |
| Beads tuneup | 17 | 2 |
| Storage recovery tool | 0 | 2 |
| Reverse-engineered port | 0 | 1 |
| **Total** | **261** | **21** |

Every probe install verified, as did 112 settings sector writes and 13 calibration copy erases; six probe attempts stopped at a check before writing. Every audio install booted; one quiet audio update stopped partway, and replaying it at full volume worked. No bench write targeted the bootloader sector, and on 2026-11-17 the module was back on the Beta 3 release. The most-written flash sector has used under 3% of its rated 10,000 erases (estimated; erases before 2026-10-30 are partly reconstructed).

To 2026-11-17, about 63 hours of automated runs on the module (about 9.5 before the Beta 1 sessions, 34 more to the Beta 2 release, 14.5 to the Beta 3 release and 5.4 after it), counted from run logs, excluding waits for owner actions; a run recorded by several instruments counts once.

### 2026.10.16

Control voltages and gates from the Bela; OUT L on the oscilloscope; flash activity from samples of the program counter.

| # | Check | Result |
|---|---|---|
| 1 | Install with the release update file, over the 2021 firmware | Decoded; new firmware running; the settings read back (trigger output, FREEZE, mode) unchanged |
| 2 | Crackle recipe (#1), below | No clicks in 83 s (2021 firmware: 145 in 21 s) |
| 3 | 20 s LFO into FREEZE, autosave on (#56) | Flash activity in the first cycle only (11–15 s), none in the next 77 s; the 2021 firmware showed it every cycle |
| 4 | Frozen-buffer save from the FREEZE gate, then the same image re-flashed by the debug probe while still frozen | Flash activity for 7 s, ending before the restart; after it FREEZE was back on and the restored audio played (1.4 V RMS, inputs silent, grains from a DENSITY CV) |
| 5 | Monophonic grains (#31): SEED pulsed 10 times a second into long grains | Quality LED [A] at half brightness. Between triggers the envelope dips to 23 % of its peak (81 % with monophonic grains off); 48 % of its power is at 10 Hz and harmonics (5 % off) |
| 6 | Wavetable synth, Automatic (Stock) (the default): both inputs unplugged, SEED pulsed 10 times a second | Plays (1.4 V RMS); silent without the pulses, since a patched, unlatched SEED jack is the only grain trigger |

Wavetable synth Manual, the delay clock fix (#57) and the frozen-delay slice fix (#33) were checked by host tests only.

**Crackle (#1).** Settings: DENSITY 0.98, PITCH +24 semitones, SIZE 0.92 (just below delay) and SHAPE 0.5, set by CV; DRY/WET fully clockwise, FEEDBACK and REVERB fully counter-clockwise; Bright digital; music into both inputs. OUT L went to a scope with OUT R unplugged, so it carried L+R. A detector counted clicks on the scope captures:

| Firmware | Clicks | Output observed |
|---|---:|---:|
| 2021 forum release | 145 | 21 s |
| 2024 recovery firmware | 164 | 20.6 s |
| Vanilla source, same GCC 4.9.3 compiler | 0 | 14 s |
| Drizzlet 2026.10.16 | 0 | 83 s (four runs) |

Reverse, square-envelope, low-pitch and no-grain variants gave no clicks on any firmware. A desktop run of both grain schedulers produced none either, so the DSP logic is not the cause; CPU timing is the working hypothesis (the 2024 scheduler costs more in that range). Drizzlet peaks at 105,346 cycles (87.8%) on the recipe; the 2024 firmware was not timed on the module. The source difference is in CHANGELOG.md.

### 2026.10.14

| # | Check | Result |
|---|---|---|
| 1 | Install with the release update file, over the stock 2021 firmware | Decoded first time; new firmware running |
| 2 | Settings from an earlier Drizzlet survive the update | Yes |
| 3 | Options page: change the limiter, wait one second, power cycle | Saved and kept |
| 4 | Frozen-buffer save and restore across a power cycle | Restored audio plays, stereo |
| 5 | A setting saved while the buffer is being saved | Restore still complete (the recorded tone plays back) |
| 6 | Frozen delay, FM swept negative with SEED low, held and pulsed | No faults in 1,200 samples of the program counter |
| 7 | Stock firmware (2021 release) loads a Drizzlet save | Yes: restored audio plays |

## Not tested

Everything above used one module. Also done on it for release candidate 3 (2026-10-17): trim, freeze, power cycle and stock downgrade with a trimmed save. Options page LED colours were checked by eye for all pitch scales, the limiter and a few other settings, not yet for every value.

- More than one module, or different hardware revisions.
- Long sessions and temperature.
- Power cuts while the settings memory is rewritten. About once every 4,000 settings saves, Mutable Instruments' storage code erases the settings sector and rewrites calibration and settings. A power cut during that rewrite loses the settings being saved; the calibration copy keeps the calibration. The host tests check this window and that the full rewrite keeps everything.
- The module's noise floor (hiss, #59), planned for a later release.
- Attack sensitivity on a module.
- Voice into grains (feature 61, a prototype that is off by default) on a module: its CPU use, sound and stack headroom. A Seed3 dev board has run its DSP only.
- Listening tests of the limiter modes. Their code is unchanged since the limiter's own measurements.
- The full bench suite was not rerun on 2026.10.16.

Report problems in [this repository's issues](https://github.com/insolentconstruct/eurorack/issues).

## Automated (every push)

Host programs use sanitizers. After README.md edits, run `python3 beads/build/tools/readme_text.py` to rewrite README.txt. After guide-generator edits, run
`ASAN_OPTIONS=detect_leaks=0 ./build/options_tables | python3 beads/build/tools/options_guide.py`.
`make -f beads/build/tools/options_tables.mk test` checks both formats,
72-column text, firmware tables, guides and release packaging, and pins the
permanent Plaits model and library IDs in `profile-features.json`.

| Check | What it covers |
|---|---|
| Reproducible build | App, bootloader, synth-data region, full image, combo and WAV must match pinned SHA-256 hashes. The RC1 proof uses the bootloader decoder and compares the payload against `image.bin` padded with erased bytes to a whole block. |
| `beads/test/options.mk` | Options page: entry, pages (optional pages 5-7: order, wrap, LED masks), knob zones, one-second save-on-settle, close gestures, the optional page preview and opening page (off by default; walk skipped at once on every page, first used page and knob, held entry, idle timeout, unchanged saves), the optional idle timeout (off by default; restarts, jitter, slow cumulative turns, holds, clock wrap, unchanged and pending saves), settings format. Stock UI: [M] routing, amounts and LEDs, the autosave chord and display, SEED latch gestures, quality cycling, the [A] gain hold (acting on release), manual gain and meter, the input-level blink, the FREEZE LED while saving, recovery mode keeping calibration, input patch detection, the quality lock while frozen, the trigger-output chord, the overwrite indicator, a corrupted calibration rewritten once. Limiter arithmetic and mode switching. Monophonic grain gesture, LED cue and saving; engine setting (zones, LED, applied when the page closes), storage and the [A] hold; pitch and reverb option storage, zones and scale cycling; Random pitch steps' three zones, colours and saving; trim gesture and FREEZE gate. Settings saves until the flash sector fills and rolls over, with power cut at each of the six rewrite steps: options and calibration survive a clean rollover, and the windows where the stock storage loses them are pinned. Settings storage (#149): a stale flash error flag, refused or stuck erases, refused programs and a non-blank free slot never write over old records, and normal saves match stmlib's byte for byte; the Plaits bank gesture: stepping, wrap, saving, the profile's starting bank, its [A] cue, FREEZE kept, buffer trim in granular and the wavetable synth, and custom profiles with Synth start or monophonic grains on [A]+FREEZE |
| `beads/test/pitch_quantizer.mk` | Major and Minor pentatonic grids and nearest-note boundaries, negative pitches, octave wrapping and ties; randomized pitch on scale notes, including microtonal scales; custom bank boundaries, repeat intervals and finite pitch ratios at the full synth input range; hysteresis for the continuous synths: noise at a midpoint holds the note, which changes 1/16 of a step past it, built-in and custom scales, afresh after a new scale is published; Recent notes: a note counts once the CV settles (stepped after 10 ms; glides from 6.7 down to 0.12 semitone per second, with noise, an RC glide and vibrato add no notes on the way; the bench melody with 0.1 to 1 s glides and 0.02 semitone RMS noise at 4 readings per ms, and 0.143 semitone per second glides under 20 noise seeds), draws stay within the newest one to eight notes, Free when unpatched, the scale applied afterwards, Free and Fifths and octaves unchanged |
| `beads/test/clouds.mk` | Stock output hashes, Clouds-style output and switching, diffuser impulse energy and stereo channels |
| `beads/test/gain.mk` | Input gain with sanitizers: the learning window, headroom after a level rise, digital and tape clipping, and gain on quiet inputs; a gain ceiling changed while playing ramps both ways, then returns to the stock path |
| `beads/test/trigger.mk` | Grain triggering with sanitizers: free-running rates at both ends of DENSITY, silence at noon (free and clocked), clock probability and divisions, SEED and gate enabling, one grain per press or gate at noon, density FM, and SEED latch Sync as a hard sync (a grain per edge, also with a clock faster than DENSITY's rate and at noon); Sync and Add edges as regular as a clock; hours without an edge keep the divider arithmetic in range and still resynchronize |
| `beads/test/granular.mk` | Grain playback and attenurandomizers with sanitizers: TIME, direction, SIZE, SHAPE, the PITCH notches and the smooth PITCH law, patched and unpatched knob laws, random distributions and the shared random stream; through the processor, parameters fixed at grain start, envelopes, voice stealing and the grain count, PITCH CV response, random pan, and CV channel separation; monophonic grains fading earlier grains; quantized grain pitch and trimmed-window reads; Recent notes grains; the first grain after hours without one steals as after a ten-second pause |
| `beads/test/delay.mk` | Frozen delay with sanitizers: clocked delay with short and start-up clock intervals, free-running delay with FM from −0.7 to +0.5, slice changes only at slice boundaries, every clock divider ratio, and the clock's idle counter stopping at its limit; every tap reads a valid delay. Also DENSITY and its CV, the secondary tap, SEED clocking and its crossfade, TIME multipliers, SHAPE envelopes (one shape per sample, equal to the stock per-tap envelopes) and TIME's random modulation |
| `beads/test/abyss.mk` | Impulse delay, tail decay, FREEZE retention, onset shaping, shimmer and dry bypass at 48, 32 and 24 kHz. Fully CW Gravity keeps a sustained input 20 dB below noon. No DC held while frozen (a chord, and a 30 Hz worst case). PITCH notch, subtle detune, fifth and octave in both directions. Moving SHAPE and SIZE, or jumping TIME and SIZE under Gravity, keeps the drift depth and decay gain from stepping the output (second difference under the test's bounds; the drift rate still changes once per block, #615). |
| `beads/test/oliverb.mk` | Oliverb at Parasites' 32 kHz: shimmer settings that held at 24 or 48 kHz die away, a setting Parasites holds still self-oscillates, FREEZE holds, and an output hash equal to the earlier 32 kHz path |
| `beads/test/backup.mk` | Frozen-buffer save format byte by byte; no save before 10 s of FREEZE and a clean cancel; stock saves are not restored; out-of-range headers refused when loading; corrupted audio or header refused on saves carrying the CRC tag; power lost at 428 points (including half-erased sectors) never restores a partial save; flash errors at 103 points abandon cleanly; trimmed and empty buffer saves, older saves, invalid lengths and trim under a FREEZE gate; settings saved during a save; the backoff after finished and cut-short saves and slow FREEZE cycles, its cap and resets, across the clock wrapping and after a restored frozen buffer |
| `beads/test/wavetable.mk` | Synth mode with sanitizers: last-bank, last-wave reads stay inside the table, and the guard row matches the last wave; the FM bank's four frequency ratios; FEEDBACK's bank selection and its hysteresis; dry/wet, FREEZE, the output resolution of each quality, 1 V/octave and pitch spread, and the dry sine level at octaves from C3 to C9; quantized synth grains; stereo width in rendered grains (Stock, zero, small and full displacement, CV clamped at both ends, grains keep the width they started with); the first grain after hours without one steals as after a ten-second pause |
| `beads/test/processor.mk` | The whole audio processor with sanitizers: each quality's sample rate, bit depth and buffer length, mono and stereo; FREEZE from the button and the gate; frozen grains keep playing; the crossfade when recording resumes; trim dispatch for every quality, mono and stereo |
| `beads/test/mix.mk` | Mixing with sanitizers: feedback into the recording, feedback saturation per quality, dry/wet, reverb after dry/wet and its tail when the send is closed, stereo output from a mono recording, feedback echoes in delay mode; the Mix law's stock and gentle gains and rendered grain levels; Reverb input Grains (no reverb fully dry, the dry neither sent nor ducked, delay and spectral); the options block matching the stock block bit for bit with no option on (every quality, mono, Clouds-style, diffusion, delay mode, spectral, gate output); Reverb full wet leaving no dry at maximum on both paths, and its peaks around the limiter per character |
| `beads/test/firmware.mk` | The firmware's own start-up, main loop and audio callback (`beads.cc`, unmodified) with hardware stubs and sanitizers: grain intervals kept in range after hours without a grain, granular and synth; smooth Abyss attenurandomizers and PITCH kept in range; the wavetable synth after 10 s and on a [A] hold, mono/stereo switching, the quality lock while frozen, the overwrite indicator, the trigger output, CV routing, the power-on reset and corrupted-calibration branches, the pitch chain from CV input, and leaving the wavetable synth with a frozen buffer; pitch-scale CV routing and reverb switching; a saved pitch scale reaching wavetable synth grains (Automatic and Manual, random and CV, across a reboot) while the continuous oscillator stays unquantized; switching to and from the spectral engine (fade, cleared recording, frozen buffer kept in flash and restored with granular, no wavetable synth, no flash writes while frozen). A check keeps the test's copy of the main loop identical to `main()`'s; the Plaits banks from a blank sector, [A]+FREEZE to the played model, power cycles and a profile's starting bank; Mix law and Reverb input set at power-on by the profile, Off by default, both synths unchanged; Recent notes from PITCH CV through the main loop to the grains; Snap and trigger with SEED unpatched (a grain per hit on top of DENSITY's, frozen too, no marks while frozen, none at FREEZE changes; delay knob timing and both synths unaffected); a Processor change while frozen playing on until FREEZE is released; slow [A] gestures (width, diffusion, trim, Plaits bank) not pre-empted by the hold; custom layouts with Monophonic or Buffer trim on the [A] hold, or Synth start without a gesture, refused; the Resonator profile choice setting each placement at power-on, Off by default, both synths unchanged; page 5 placing it live and setting Material and Ring time, saved across a power cycle, exact profile values replacing curated ones; [M] reaching resonator damping after REVERB, the CV moving damping and not FEEDBACK, its LEDs, cleared when the resonator turns off, when a synth starts and at power-up; a SEED press striking it through the callback, not the press that unlatches SEED, and a patched latched jack's edge; a calibration run that doesn't complete (a step rejected after the offsets or the pitch, or left by the autosave chord, with a sector rewrite during it) changing nothing in use or in flash; the rejection blink for a recalibration while the profile is refused; the factory test repeating its last step; Oliverb starting the codec at 32 kHz for every quality with the quality's input clipping, and a quality change in Oliverb and back keeping the tail sample for sample, with the clipping change ramped under live input; switching from tape to digital through a non-reset gain initialization clips hard from the first sample; block traces of Oliverb handoffs at each rate and their hold under panel or jack FREEZE; Spectral keeps playing through a one-second flash erase that holds up the main loop; factory calibration saved in the main loop before the serial reply, with restart deferred during the save; Reverb full wet set at power-on for the granular engine and both synths, omitted and Stock identical |
| `beads/test/codec.mk` | Real codec driver with a fake HAL: reset asserted during old clocks, 2048 old-rate frames before clock removal, new clocks stable before reset release, silent TX and callback detached throughout, unchanged boot start, null callback and SAI initialization failures; the one-frame output delay: output equals input shifted by one frame, the carried frame stored before the callback; a pause letting both queued blocks play out before each half falls silent |
| `beads/test/spectral.mk` | Spectral engine with sanitizers: CMSIS and ShyFFT conventions (imaginary sign, Nyquist slot, inverse scaling); the 4096-point FFT set-up equal to CMSIS' generic one; the port against Clouds' own phase vocoder fed the same input and parameters: identical with ShyFFT, 94/77/63 dB agreement with CMSIS in plain settings (coarse quantization and glitches turn rounding into whole steps); every quality, mono and stereo, through the whole processor with pinned hashes; diffuser and delay mode off; controls drawn once per frame, freeze, glitch and the pitch scale, with its hysteresis at a midpoint; the recording cleared on engine changes |
| `beads/test/delay_mode.mk` | Delay mode through the processor with sanitizers: continuous playback with SIZE fully clockwise, the fade when switching modes, the pitch shifter and its bypass at noon, the delay bandwidth control and SIZE CV |
| `beads/test/attack.mk` | Attacks: hit detection on the input and its three sensitivities, marks in the recording, grain starts moved onto them, Off leaving the grains alone; a hit at noon with no randomness plays centred, latched or not, at every quality |
| `beads/test/feedback_diffuser.mk` | Evolving frozen feedback: a stable loop, running only while FREEZE is on, cleared after a fade |
| `beads/test/plaits_synth.mk` | Plaits synth: every model renders, with and without AUX (five engines skip it, as in the firmware), the 6-op banks unpacked once for all voices as each engine unpacks them, with notes switching banks on every voice pinned to per-voice unpacking, voice allocation, DENSITY noon with SEED unpatched silent after the last note decays while a SEED press there still plays, on every model (square-wave chords, with no decay, hold their note), the eight-model banks on FEEDBACK (detents, both ends and the held detent, including at DENSITY noon, after a bank change, notes keeping their model), FREEZE sustain, RAM bounds; Speech word banks: the sliced decode matches Mutable Instruments' for every bank and after interrupted loads, at most 32 frames per block, and the word after a bank change is sample-exact to Mutable Instruments' controller with the change made once the bank is loaded; a waiting word is dropped by a Reset or the phonemes; the last consonant reads nothing past the phoneme table; the bit-reversal table matches a computed reversal for all 256 bytes; the banks decoded once for all voices leave each voice's RAM as its own decode does, call for call |
| `beads/test/profile.mk` | Profile validation, feature modes/control allocation (only Synth start on the [A] hold; Synth start needs a gesture unless Automatic), page slots 1-21, defaults and packed settings; ordered custom scale banks, IDs, UTF-8 names, finite note/repeat limits, reserved bytes, checksums, malformed banks and absent selections; the valid and invalid profiles in `profile_cases.txt`, which Hygrostat's codec must answer alike; the factory profile fades a delay-mode SEED latch, and Off parses |
| `beads/test/storage.mk` | Damaged settings: an uncorrectable flash error at each calibration and settings record the firmware reads, bad checks, blank sectors with and without the calibration copy, interrupted saves and rewrites; nothing written while damaged; the SEED repair, the calibration it keeps, failed erases and programs, and power lost at each repair step; a calibration copy in one sector after every erase and program of a save; State as stock writes it, with older releases' bytes 10–23 ignored; each saved option's record byte, dormant values and the not-set rule; the optional start quality (#287): once per new profile, over stock and older saves, after a settings reset, never over a frozen recording, and the saved profile identity; a recalibration reported as refused, with nothing written, while writes are locked |
| `beads/test/record.mk` | The options record in sector 14: appends, record before State, the unsigned checksum, other versions and bad tags, sizes or checksums, torn slots, a full journal; power cut at each compaction step; compaction refused unless the settings sector's calibration is readable, usable and in use; a stale mirror refreshed; the factory-calibration guard; an implausible settings sector with a cut at every recalibration step; SEED resets through append or compaction; low supply; gestures across reboots; Beta 3 downgrades and recalibration; foreign records in either sector (stock's overwrite and boot fault, kept from the design study); a record slot that never programs, compacted once per power-up, with a cut at each step |
| `beads/test/power_cut.mk` | Power cut at every erase and program of each save that erases a sector (rollover, compaction, recalibration, a recalibration from the copy alone, a boot restore, an RC1 journal with no free slot, a stale copy calibration, a staged restore, restores from factory values and a stock recalibration, a stock sector's rollover), clean or tearing the operation: never the defaults, [A]'s refusal cue exactly when the reboot loses the options, a second boot agrees and leaves nothing pending, a calibration stays in flash, the next save works, and stock reads, appends and recalibrates over the result; stock reads the calibration carrying the snapshot (#447, #453); the save's read-back answering as a boot from flash, staged records included, and only under a usable calibration; a boot with no usable calibration keeping [A] quiet |
| `beads/test/bandwidth_filter.mk` | The grain bandwidth filter with sanitizers: cutoffs and no resonance at every rate; exact passthrough at the centre with nothing kept from before; the cutoff ramped across each block; a fresh start after every reconfigure (in the firmware harness); no larger steps on a sweep, a SIZE CV plug or delay entry; the knob leaving SIZE and pan unrandomized; the knob stock again with SIZE CV patched; the grain filter opened with the mode fade before delay mode empties it; Spectral identical with Bandwidth on; with Delay only, output identical to the previous build, with and without other options |
| `beads/test/resonator.mk` | The modal resonator with sanitizers: the bank alone (the fundamental rings, decays, modes at 0.49 of the rate silent, the mono sum equal to both halves); tuning by PITCH and CV (not randomness), Recent notes, Pitch scale and the range clamp at every rate; its level on full-scale noise and strikes; after the grains (recording and dry unchanged) and before the buffer (resonance recorded, dry unchanged); Off and spectral identical to the stock block; strikes from Snap and trigger and Snap hits only; every quality, mono, stereo and delay mode finite and bounded; a full-scale sine at a mode held under its ceiling at every rate; every option played identically through the resonator's instance of the options block; Spectral restarting it from silence; the curated Material and Ring time values (defaults equal to the fixed resonator, bit for bit; each Ring time rings longer; Materials within 4 dB of String), Amount exact, controls kept across a rate change; the strike, SEED's and a hit's alike (level from silence), its edge policy (button and jack as one gate, latched jack edges, no strike when turned on held) and, through the block, none in delay mode, a hit striking as SEED does, one per block with both, and none heard before the buffer while frozen |
| `beads/test/resonestor.mk` | The Resonestor with sanitizers at 48, 32 and 24 kHz: pitch over four octaves (within 15 cents from SHAPE 0.3 to 0.75), decay rising with DENSITY and holding fully clockwise, a burst across the whole TIME knob, at six octaves up too, and silence without one, FREEZE keeping a voice while PITCH moves, level on plucks and full-scale noise, a trigger's controls going to the voice it starts, input on one side, every comb tap inside its line, SEED and FREEZE edges within a block, a held button or input masking neither, pitch and chord held while a pulse is delayed, coefficients computed at most twice per voice in a block, the DRY/WET ramp, the delay memory's bounds; the decay rate, no alias at 3 kHz with the duck idle or holding (80 dB under the tone), the duck still at the lowest note at 24 kHz and recovering, no sample clamped under a full-scale driven hold, notes held a minute, feedback never over 1, the clamp with feedback forced over 1, every control moving under drive, a tail running out, DC, plucks untouched by the duck, a NaN or infinity recovered; per-sample ramps of taps and stereo, fast sweeps, the fade of the voice a pluck lands on (also plucks 1 ms apart and FREEZE moving), nothing of a voice's old note after a pluck, the pluck's own tuning from its first sample, each attenurandomizer drawing once per pluck per voice, none with CV clockwise, and a raised knob staying in range |

| Program | Tests | Assertion sites |
|---|---:|---:|
| abyss | 12 | 55 |
| attack | 5 | 24 |
| backup | 36 | 263 |
| bandwidth_filter | 11 | 52 |
| clouds | 5 | 17 |
| codec | 10 | 95 |
| delay | 14 | 50 |
| delay_mode | 27 | 177 |
| feedback_diffuser | 4 | 23 |
| firmware | 150 | 1,312 |
| gain | 8 | 40 |
| granular | 30 | 134 |
| mix | 17 | 80 |
| oliverb | 4 | 5 |
| options | 109 | 1,191 |
| pitch_quantizer | 9 | 94 |
| plaits_synth | 16 | 70 |
| pot | 4 | 12 |
| power_cut | 16 | 70 |
| processor | 15 | 59 |
| profile | 12 | 155 |
| record | 35 | 319 |
| resonator | 36 | 260 |
| resonestor | 38 | 128 |
| spectral | 17 | 68 |
| storage | 47 | 621 |
| trigger | 17 | 56 |
| wav_target | 1 | 6 |
| wavetable | 15 | 72 |
| **Total** | **720** | **5,508** |

Counts cover the programs listed here. They count named test sections
and `CHECK` sites in each primary test source. Loops and parameter sweeps
can execute a site many times.

Run `make -f beads/test/<name>.mk test` from the repository root. Tests
follow firmware where it differs from the manual, including the shortest
requested grain, reset, [M] LED levels and overload recovery. See
[MANUAL_ERRATA.md](MANUAL_ERRATA.md).

The mutation check requires each injected fault to fail its test. Use
`python3 beads/test/mutation_check.py --patterns-only` to count the faults
and verify shard coverage. GitHub Actions runs 12 cost-balanced shards
(`--shard K/12`) on firmware and test pull requests, weekly and on demand.

Saves without the CRC tag (every stock save, or a damaged tag) are not restored: stock writes its header first, so one cut short would load as complete. Stock still reads Drizzlet's saves.


Plaits blobs (development builds, `beads/blob/ABI.md`), in the build and
host-test jobs; the release app does not link them:
- `plaits_blob.mk`: version 1 and 2 header refusals, synth (kind 3) header
  refusals and fields, services version 2 (contents, the generator's
  address), `WAVE`/`TERR`/`PLTS`/`RNGS` sections and their faults one at a
  time (none hides another), the directory's layout, the `PLTS` table, all
  or none, `RNGS`'s one synth blob (count, size, kind, allowlist, a model or
  library in it, a synth in `PLTS`), the default layout by digest, and the
  synth locks. Libraries: their header
  and export table refusals; a missing library, a wrong digest, a library
  refused for its own reason (newer services, not listed), a cycle, a later
  or the same library, no RAM or scratch for it, libraries out of order or
  more than eight; the synth-entry builder's records, cleared RAM, exports
  and dependency order. A rebuilt blob's fade-in: its squared ramp on OUT in
  blocks of any size, nothing changed after it. Model header flags (`TERR`'s
  record only on version 2); `WAVE`'s rows and `TERR`'s grids as the reader
  hands them over, and `TERR`'s record after a flagged model's libraries,
  empty when `TERR` is damaged, refused or hit by an ECC error.
- `wave_section.mk`: Beads' synth reading a `WAVE` section placed off the
  table's own alignment renders bit for bit as the compiled-in table (every
  bank, quality, grains and drone); a changed wave changes the drone and the
  grains, each on its own.
- `profile_blobs.mk` and `storage_blobs.mk`: version 3 profiles (bank table,
  directory, unknown IDs, counts, start bank) and the saved bank's fallback,
  built with `PLAITS_BLOBS`.
- `blob_gate_test.sh`: five positive and twenty-seven negative blobs, each
  refused for its named reason (`R_ARM_REL32` outside the blob, a version 1
  blob importing the generator or naming services version 2, a state over the
  slot, its own generator state; a library call outside an import, an import
  of another shape or loading from another register, a branch into an
  import, two local imports of one name, imports or a dependency count
  without libraries, export tables on a model, missing or naming the
  services, libc beyond `memcpy`, `memmove` and `memset`, a fixed pointer
  into the blob).
- `libm_blob_emu/build.sh` and `compare.py`: copied newlib `sinf`/`tanhf`
  against the pinned toolchain, 84,489 inputs including subnormals, reduction
  boundaries, infinities and NaNs, at two placements and both FPSCR modes.
  Every sin/tanh/expm1 output word and per-input exception flag must match;
  NZCV is incidental. The
  unchanged gate checks three bases; the errno control must be refused.
- `blob_emu/run_profiles.py` runs the render suite in overlapping profiles
  that fit the existing bank-1 placement bounds, including the library gap
  and terrain fixtures. Each profile keeps every stock model and the original
  proof models for the fault and control cases. The combined model and switch
  coverage must equal the full registry; every profile must pass. Compiled-in
  reference code uses bank 2 so it cannot overwrite bank-1 blob fixtures;
  the exported service tables retain their fixed bank-1 addresses.
- `blob_emu/render_compare.py`: every OUT and AUX word and the generator's
  state of the 24 stock models, Spectral Spiral, Phase Weave and a test sine
  as blobs against the same classes compiled in (the stock models against
  Plaits' own engines, built in the voice's order), at two placements and two
  FPSCR modes; every model that calls a library also with its libraries
  placed apart (four layouts); every 6-op patch; the libraries built in the emulator
  as at synth entry; switch sequences with the slot and arena poisoned;
  writes from blob or library code outside the slot, arena, stack and
  outputs (a library's shared RAM included); canaries; section and library
  faults (`RNGS`'s included, with the synth blob served only when `RNGS` is
  valid) and the lock for every `WAVE`/`PLTS` outcome. A blob's first 48
  OUT samples after each build must equal the compiled-in samples times the
  fade-in, bit for bit, and every other OUT and AUX sample must equal them. Differences
  after a return to a model that kept state compiled in, and Wave terrain's
  reads past Plaits' wavetable (`KNOWN`), are reported as findings.
- `build_region.sh` (run by the release build): every blob, the default
  region (the 24 stock models and their four libraries in `PLTS`, the Rings
  synth in `RNGS`), and `plaits_catalog.cc` regenerated and compared;
  `blob_libraries.py` checks every model ID each blob serves lists exactly its
  catalogue libraries, built there, and `blob_emu/build.sh` checks five wrong
  catalogues are refused.

The Rings synth blob (development only, `beads/blob/ABI.md` "Synth blobs"):
- `rings_synth.mk`: the core at block 12 with sanitizers: sizes, a used bank
  zeroed before `init` renders as fresh RAM, refused targets keep the
  configuration, Beads' controls (clamps, FREEZE, Rings' chord hysteresis,
  FEEDBACK's twelve zones), strum precedence for every SEED/PITCH patching
  (triggers, PITCH steps, the 10 ms inhibit), the pitch bound against the
  active chord tables read from Rings' source, and the scale's hysteresis at
  a midpoint, and smooth attenurandomizers.
- `rings_vanilla.py` (G1): Rings' sources equal Mutable Instruments master
  except the four allowed edits, also after preprocessing; five faults caught.
- `rings_emu/build.sh`: the blob at block 12 and 24, refused when built from
  the unedited sources or with newlib's `errno`; vanilla references at each
  block size, linked with the toolchain's libm.
- `rings_emu/rings_compare.py`: every OUT and AUX word of the blob against
  vanilla Rings (G2 at block 24, G2b at 12), 40 scenarios (six models and six
  Disastrous peace FX at polyphony 1, 2 and 4, model, FX and core changes,
  PITCH strums, a held tail), two placements, two FPSCR modes; a nudged
  model gain must differ; writes outside the synth's RAM, stack, outputs,
  controls and generator; canaries; no reconfiguration or FX clear inside
  `render` (and some inside `configure`). Then G3: block 12 against vanilla
  block 24, difference over RMS per scenario, with WAV pairs.
- `six_op_blob.mk`: the 6-op blob's indexed algorithms compile every
  algorithm to Plaits' render calls, and each index runs the renderer
  Plaits' function pointer names.

Feature checks beyond the table:
- **Stereo width:** the unchanged Stock calculation and RNG sequence, zero displacement, full spread with zero randomness, CV clamping, stock and enabled [M] cycles, every saved width byte, the [A]+DRY/WET gesture, its meter and saving, unchanged bytes 12/13, WIDTH CV routing, processor and synth propagation, rendered grain pan retention, saved assignments through the stock destination clamp.
- **Delay mode:** every stored byte value, preview and settled saving, Disabled at SIZE fully clockwise in every quality and channel mode, returning from delay to granular, detent boundaries, and neutral playback within 1e-7 FS with SIZE CV inside the detent.

Expanded feature checks also cover custom scale ID15 through the actual audio
callback in all four engines; reordered and removed saved selections; the
permanent pitch extension distinguishing ID15 from legacy unset settings;
Keep/Clear reverb tails through both synths and actual exit paths; stock
versus faded delay-mode SEED latching in all four qualities; and the four
profile choices of IDs 27-30, powered on through the firmware's own profile
block: unity manual gain for a blank gain (saved gains win), Attacks
thresholds, SEED unlatched with the latch options and fade, and the smooth
PITCH law without the notch cue, plus the Off defaults; and the Mix law
and Reverb input choices (IDs 32-33) from the profile. Recent notes is checked from the CV input to the grains.
Factory reference output and finite custom-scale pitch conversion have
focused checks. Module results are under [On a module](#on-a-module).

## Coverage of the manual

Of 117 behaviours in the Beads manual, the module page and the [April 2021 update notes](https://forum.mutable-instruments.net/t/beads-firmware-update-release-candidate/18572), host tests check 110.

| Area | Behaviours | Host tests | Not covered by host tests |
|---|---:|---:|---|
| Recording quality, mono/stereo | 9 | 8 | 1 needs a module |
| Input gain | 10 | 10 | |
| FREEZE, buffer save, autosave | 9 | 9 | |
| Grain generation: SEED, DENSITY | 16 | 16 | |
| Grain playback: TIME, PITCH, SIZE, SHAPE | 13 | 12 | 1 untestable |
| Attenurandomizers | 9 | 9 | |
| Mixing, output, CV assignment | 14 | 11 | 2 need a module, 1 untestable |
| Delay and slicer | 19 | 19 | |
| Synth mode | 15 | 14 | 1 untestable |
| Calibration and recovery | 3 | 2 | 1 untestable |
| **Total** | **117** | **110** | **3 module, 4 untestable** |

- **Only in part (3):** audio-rate FM and 1 V/octave pitch (granular and synth) are checked through the real CV input path with the default calibration. How closely a given module tracks depends on its own stored calibration.
- **Module:** the left-channel crackle report (checked on a module since, below), and audio and triggers summed into OUT L when OUT R is unpatched.
- **Untestable:** three compare with the original factory firmware, which the developers do not have; one needs a corrupted-storage sample, and none has been identified.

## Before release

A Drizzlet release requires zero open issues labelled `bug`, except those also labelled `other-module`: bugs in another module's firmware, such as a Peaks tuneup. The `release-gate` job lists every open bug and blocks approval if any Drizzlet bug is open. API pages can shift while read and skip a bug, so the gate reads all rows, pull requests included, twice, most recently updated first, and stops if the reads differ. A skip leaves a row missing or repeated in that read, so a bug open through both reads is missed only if matching changes land mid-read in both. A bug labelled during the reads, like one labelled after them, is left to the check at publication. Configure the owner as the sole required reviewer for the protected `release` environment and disable administrator bypass before pushing a release tag. The owner reviews the gate summary before approving. Publishing checks the open bug list again and requires its digest to match the one recorded before approval.

External checks; scripts and results are not in this repository.

| Check | Result |
|---|---|
| Frozen delay with negative FM (#33), host build with AddressSanitizer and UBSan | Previous code: out-of-bounds read. Fixed code: clean; output at FM 0 and +0.5 identical |
| Wavetable interpolation past the last wave (#35) | Previous code: out-of-bounds read. Fixed code: clean; normal output identical |
| Emulator comparison, GCC 9 against GCC 4.9.3 builds of the vanilla source (2026.10.16) | 20 of 20 scenarios bit-identical |
| Emulator comparison against the previous release (2026.10.14) | 44 of 44 scenarios bit-identical: all four qualities, extreme knobs, wavetable synth, freeze, save/restore, clipping, input gain, 16 grain-scheduler cases |
| Instruction counts | No audio-path function grew |
| Damaged settings, on a development board with the same processor and caches on | 8 of 8 cases pass with real uncorrectable flash errors: errors reported instead of crashing, no stale data from the cache, clean reads after a failed one, erase and rewrite, and interrupts held off for under 1 µs |

## Totals and release builds

The 29 host programs in the table below hold 720 named test sections and
5,508 assertion sites; the mutation check has 1,502 deliberate fault patterns.
On the RC2 firmware commit `a9295b24`, [host CI](https://github.com/insolentconstruct/eurorack/actions/runs/48258354102),
the [build and emulator CI](https://github.com/insolentconstruct/eurorack/actions/runs/48258354294)
and all 12 shards of [mutation CI](https://github.com/insolentconstruct/eurorack/actions/runs/48254753146),
which detected all 1,269 faults, passed.
On the RC1 firmware commit `8bfec8ec` (23 programs, 502 sections, 4,230 sites, 1,069 patterns), [host CI](https://github.com/insolentconstruct/eurorack/actions/runs/46799147200)
and the [build and emulator CI](https://github.com/insolentconstruct/eurorack/actions/runs/46799146999)
passed, and a local run of all 12 mutation shards on it (Ubuntu 24.04,
GCC 13) detected all 1,069 faults. Named sections and assertion sites are
source inventory counts; loops and parameter sweeps execute them repeatedly.

Historical: before Beta 3, on `c9608d0` (20 programs, 299 sections, 2,536
sites, 484 patterns; Beta 2: 275, 2,199 and 396), [host CI](https://github.com/insolentconstruct/eurorack/actions/runs/43678309834)
passed and [mutation CI](https://github.com/insolentconstruct/eurorack/actions/runs/43678309848)
detected all 484 faults across eight shards.

The Beta 2 release build reproduces application `2558dd77…`, timing image
`8459e0fa…` and WAV `28e28efa…`, and decodes the WAV back to the application.
The Beta 3 “Smirr” release build reproduces application `e0546edb…`,
combined image `e8f171f7…` and WAV `664acbf4…`, and decodes the WAV back to
the application. The RC1 “Rime” release build ([CI](https://github.com/insolentconstruct/eurorack/actions/runs/47514191515))
reproduces application `43a797da…`, full image `167e5392…`, combo
`529a03df…` and WAV `1281ec24…`; the RC2 “Haar” release build
([CI](https://github.com/insolentconstruct/eurorack/actions/runs/49070961334))
reproduces application `1586a7dd…`, full image `f939496d…`, combo
`7b4d073f…` and WAV `21ef58c9…`.
Each decodes its WAV back to the full image, padded with erased bytes. The release documentation and
generated guides pass their checker. The newest module results are under
[Release candidate 2](#release-candidate-2).

Tests are separated into desktop/CI checks, STM32H7 development-board checks,
unattended module measurements and attended module checks. The development
board supports functional checks and relative cycle measurements; it cannot
qualify Beads audio/CV, supply behaviour, physical LED colours or final timing.
Group related module checks by exact firmware/profile image and keep physical
setup together. No shorter final end-to-end duration is claimed here.

Count named `test_checker.Start` sections and `CHECK` call sites in test
sources; spectral counts once despite its alternate FFT build. Loop assertions
execute repeatedly.

## Options checks

- `make -f beads/build/tools/options_tables.mk test` builds the TSV exporter and compares [options.tsv](options.tsv) with the firmware tables, and README.txt with README.md. `./build/options_tables` prints page, LED, knob, setting, value, colour and pulse.
- The UI host checks all 21 page/knob slots, cycling and wrap over sparse pages, the page LED masks, RAM page memory, inert Not-used knobs, the stored-value preview when a page opens, takeover, a sweep with one settled save, idle pages, close gestures, pending saves after closing, SEED scale cycling, steady-green stock values, and distinct colour/pattern combinations within each setting.
- Renderer checks cover the full 2.048 s pattern, and every width byte on [A]+DRY/WET against Beads' meter. Entry, close and save confirmations last 100 ms; idle controls do not repeat the save flash.
- Regressions: width hysteresis at the bottom of [A]+DRY/WET; short SEED taps and long holds during a pending save; volatile commit publication; a second FREEZE press before the pending save settles. Closing restores the normal [A] indication immediately.
- The delay mode test compares the maximum wet-output step when switching Auto (Stock) to Wide with an identical no-switch render at the clockwise filter endpoint.
- Physical LED colour separation and audio during flash writes still need module checks.

Generate the options guides (Python 3, standard library only):

```sh
make -f beads/build/tools/options_tables.mk build/options_tables
./build/options_tables | python3 beads/build/tools/options_guide.py
make -f beads/build/tools/options_tables.mk test
```

The test regenerates all three guide files in a temporary directory and compares bytes, checks the Markdown values against the firmware TSV, mutates each exported zone boundary to check that both SVGs change, and exercises release ZIP packaging with placeholder assets. The printable SVG is 190 mm wide, within A4 and Letter; print at actual size, centred, without browser headers and footers.

## Settings sector tool

`make -f beads/build/tools/settings_sector.mk test` builds images with `settings_sector.py` (calibration only, settings only, both, a full sector) and loads each with stmlib's own storage code, as the firmware does at boot; dumps the firmware would not read are refused.

## Host CI groups

- The [CI manifest](../../test/ci-jobs.json) lists the host jobs and their commands. The workflow's `list-host-tests` job reads it into the matrix.
- Each make call uses `-j$(nproc)` and keeps its sanitizer flags. Native tests use `-O1` rather than `-Os`, which made sanitized DSP renders slow on the Ubuntu 24.04 compiler. Firmware flags are unchanged.
- The quantizer delay comparison warms each quality/channel processor once and restores that state, keeping all eight quality/channel cases, the 16000-block warmup and 1200 comparison blocks per output.
- Selection and local commands: [host test README](../../test/README.md).

## Beta 4 host measurements

- Delay feedback, Unity notch (desktop renders, knob timing, one tap):
  a repeat at 1 kHz loses 0.003 dB (Bright digital) to 0.10 dB (Scorched
  cassette) per pass; at 100 Hz 0.09 to 0.12 dB, against 1.27 to 1.30 dB
  with stock's 40 Hz filter at stock unity. Fully clockwise still grows
  2.6 to 3.3 dB per pass, as stock. Past noon on DENSITY (two taps) the loop
  never grows; a short burst fades 5 to 10 dB over 4 s on the tape and
  Cold digital qualities and dies out on Bright digital, where stock grows
  into the limiter. Granular playback is identical with the choice on.
- Delay time, Crossfade (750 Hz sine, DENSITY 0.258 to 0.3): a step bends
  the pitch 4,553 to 5,950 cents with the glide and 2 to 12 cents with the
  crossfade; a one-second sweep 316 to 1,907 cents against 2 to 13 (cycles
  12 dB down skipped). Holding the delay time until DENSITY has been still
  for 50 ms makes the sweep one equal-power fade: the level changes by
  -6.7 to +3.5 dB on a step or a sweep, where a linear fade on every
  filter step dipped up to 9.7 dB on a step and 32 dB on a sweep. Gliding
  while DENSITY moves instead bent the pitch up to 5,950 cents; settling
  after one block, or 10 ms, still chained fades on a sweep (dips of 14
  and 31 dB). Clocked timing and TIME are identical with it on.
- Both choices Off, release ELF in an emulator (instructions, not cycles),
  19 granular, delay and spectral scenarios: output and executed
  instructions per block identical to the previous build. Knob-timing delay
  renders hash as before in all four qualities, mono and stereo. On, per
  block: Unity notch +170 to +242; Crossfade +237 to +372 (+331 to +905
  before the block-rate decision); both +363 to +518. Flash +7.0 KB.
- Off code is the previous build's, instruction for instruction: Crossfade
  has its own copy of the knob-timing render, because edits inside the
  shared one changed GCC's register allocation for Off. On the Seed3
  (seven code layouts) the Off worst delay block still moves by -0.14 to
  +0.31 points; the previous build with an unused block of the same size
  in the same place moves by -0.10 to +0.40, so this is code placement,
  not code.
- Unity notch with DENSITY jumping across noon every two blocks for 4 s:
  the loop does not grow, and the feedback at each block's end holds unity
  for the taps at both of its ends.
- Both choices on, FEEDBACK at the notch, a tone in phase at the old and
  new delay times: the fade's taps add to 1.41, the loop gain stays at
  1.00001 at most (it reached 1.414 before the notch allowed for the
  fade) and the passage that faded comes round within -0.13 to +0.06 dB
  (it was up to +2.3 dB). FREEZE slices glide with Crossfade on,
  identical to stock.
- Snap and trigger while frozen (#294), on the Seed3: the attack detector
  plus `Processor::Process`, as the audio callback runs them, granular
  stress (a grain per block, 32 grains), three code layouts. Listening while
  frozen adds 0.40 to 0.48 points: worst blocks 68.3% (Bright digital),
  54.0% (Cold digital), 39.6% (Scorched cassette) and 49.5% (Sunny tape),
  below Bright digital's 70.0% while recording with Snap and trigger. Attacks
  Off, and Snap and trigger while recording, move by -0.07 to +0.03 points,
  within layout noise, with equal output hashes. SEED latch Sync with a
  4 Hz clock costs 0.15 to 0.53 points more, for the grains it now starts at
  each edge (#293).
- Resonator (ID 41) Off, release ELF in an emulator (instructions, not
  cycles), 11 granular, delay and spectral scenarios: output and executed
  instructions per block identical to the previous build, the whole audio
  call included. `processor.cc` is unchanged: a resonator reset in
  `Configure` changed GCC's inlining of the stock block, so the resonator
  starts afresh when the rate changes instead. The options block is one
  template, inlined twice in `ProcessWithOptions`: as before, and with the
  resonator. The other options run 1 to 5 more instructions per block, the
  same output. On, per block: after the grains +3,966 to +6,090, before the
  buffer +4,020 to +6,161; spectral +69 (the options block only). Flash
  +8.8 KB, RAM +0.4 KB in DTCM. One call site for both SVF batches saved
  1.5 KB more but ran up to 432 more instructions per block, so each parity
  keeps its own.
- Resonator level, host: a full-scale sine on the fundamental or the second
  mode, C3 and C7, every rate, peaks at 0.50 to 0.56 (-6.0 to -5.0 dBFS);
  full-scale noise with strikes at 0.23 to 0.64. Beads' limiter clamps its
  detector at 40, so the resonance is scaled by 1/16 around it; unscaled, a
  sine at C7 reached 2.99. Frozen, before the buffer, with silence and no
  hits, every option (TIME scan, Mix law, Reverb input, Delay feedback, Delay
  time, Evolving, diffusion) plays and records exactly as without the
  resonator, frozen and then recording.
- Resonator with 32 grains on the Seed3 (stress32 priming, a strike every
  block, PITCH +24 and 0, one code layout): Bright digital 77.1% worst block
  (+8.6 points), Cold digital 59.8% (+6.7), Scorched cassette 45.9% (+6.4),
  Sunny tape 57.0% (+8.3). With the +11.8 point module offset the estimate is
  88.9% at Bright digital against the 90% limit then in force, so all 32 grains play. 32
  modes measured 78.6% (an estimated 90.4%) and would cost a grain, so the
  bank has 24 modes. Not measured on a module.

## Beta 3 host measurements

- Attack sensitivity, synthetic drums: High caught ghost notes 6 dB below the
  main hit where Normal caught about half; Low kept every main hit and ignored
  ghosts 3 dB down. Noise jumping by up to 6 dB every 10 ms: High marked 4
  false attacks in 4 s, Normal none. Steady and tremolo tones: none at any
  setting.
- Delay SEED latch fade: the choice is made once per block outside the sample
  loop; Off runs the stock delay code with no extra instructions per block
  (GCC 9 disassembly).
- PITCH knob: read once per audio block; Notches runs the stock law plus one
  comparison.
- Mix law: wet against dry at 9 o'clock (20%) is −7.6 dB with Gentle,
  −2.5 dB stock (Clouds −8.8 dB); at noon Gentle's wet is 3.5 dB under
  stock. Rendered grain levels follow the law: at 20% the wet energy is
  0.1296 (stock) and 0.0400 (Gentle) of fully wet, the squared gains.
- Reverb input: with Grains, fully dry leaves no reverb tail and the dry
  passes unducked with REVERB up; stock reverbs the dry in all three
  engines checked (granular, delay, spectral).
- Both choices: `Processor::Process` makes one test per block and runs the
  stock block when TIME scan, Mix law and Reverb input are all off; the
  options run a copy of the block in `processor_options.cc`. Measured on the
  GCC 9 release ELF in an emulator (instructions, not cycles), nine
  granular, delay and spectral scenarios: Off output is identical to the
  previous build and `Process` runs 4-8 fewer instructions per block. The
  test alone moved register allocation by 1-4 more; computing
  `sample_rate()` once (same output) more than recovers it. Heavy
  granular (Bright digital, stereo, Clouds-style, diffusion, 52,126 per
  block Off): Gentle +85, Grains +94, both +91; TIME scan On costs 77
  more than before, still the same output. Flash +8.5 KB.
- Plaits banks: FEEDBACK uses stmlib's hysteresis quantizer over eight equal
  detents. Against the first Beta 3 build's inset range, detent edges move by
  at most 0.58% of the knob's travel. A bank change now keeps the knob's
  side of a detent edge; before, hysteresis worked on the model number, so at
  noon green to red gave red's fourth model and red to yellow yellow's fifth,
  whichever side the knob came from. Idle voices start on model 0 on every
  synth entry (before, re-entry started them on the last selected model).
- Plaits Speech word banks (#225): stock decodes a whole bank in the block
  that selects it, up to 164,041 cycles for the largest (926 frames) on the
  Seed3. At most one voice changes bank per block (host count over the drone of the time,
  notes at every DENSITY, FREEZE, stepped, fast and random TIME), so the
  module's 169.8% was one decode. The bank now decodes 32 frames per block
  (at most 8,092 cycles); the voice holds its current frame meanwhile and a
  word triggered then starts when the bank is loaded: 7, 7, 16, 18 or 28
  blocks later (1.75 to 7 ms) for banks 1 to 5, each time a voice changes
  bank. From then on the output is sample-exact to Mutable
  Instruments' code with the change made at that block. Seed3, six voices
  (`PlaitsVoice` only), worst block before and after: note on a new bank
  every block 179,243 and 54,852; all six voices changing bank in one block
  1,000,112 and 62,409; five String voices beside Speech notes changing bank
  221,951 and 64,875, against six steady String voices at 65,290. Module
  estimate (69.8% with String, plus the Seed3 difference x 1.044): about 70%
  at worst; the stock sweep estimates 169%, as measured.
