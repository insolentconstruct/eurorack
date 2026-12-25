# Optimizations

For developers: how Drizzlet makes room for new features without changing the stock sound. Measure audio-path changes by worst-case cycles and sound identity.

**In short:** Beads must finish each block of audio before the next one is due. In the same heavy granular patches on a module, stock firmware used 91% of that time at its peak, and Beta 2 used 79%. The gain comes from a newer compiler and four code changes, and the stock sound is bit-identical. Newer releases are in [TESTING.md](TESTING.md#on-a-module).

## TL;DR

Historical comparison (October 2026, Beta 1 era), same panel test, whole
callback: Drizzlet peaked at 94,311/120,000 cycles (78.6%); vanilla source at
110,947 (92.5%). Audio is unchanged. Module results are in [TESTING.md](TESTING.md#on-a-module).

| Module, whole audio callback, worst block | Stock, panel | Stock, stress test | Clouds-style, panel |
|---|---:|---:|---:|
| Vanilla source (GCC 4.9.3) | 110,947 (92.5%) | 114,053 (95.0%) | – |
| Drizzlet before the integer Hermite read | 102,433 (85.4%) | 106,014 (88.3%) | 103,665 (86.4%) |
| Drizzlet with it | 94,311 (78.6%) | 98,802 (82.3%) | 96,022 (80.0%) |

Headroom in budget points: development-board DSP only, except Hermite and
total (whole module callback, stock panel settings).

| Change | Headroom |
|---|---:|
| GCC 9.3.1 instead of 4.9.3 (no code changes) | about 2.0 |
| Mono/stereo chosen once per block | 2.2 |
| Grains summed in a local frame | 3.0 |
| Unsigned modulo for the delay-line read | 0.6 |
| Grains interpolate the stored integers (integer Hermite) | 6.8 |
| Total, module | 13.9 |

Clouds-style tails-first diffusion gains 1.0 budget point. Plain GCC 11–16
adds 5,800–9,300 stock-peak cycles over GCC 9; unverified GCC 10.3 adds 10,200.
Raising inlining puts GCC 11 within noise. Explicit FMA/rounding matches GCC 9
audio/buffer hashes in 28 scenarios. Bootloader remains on 4.9.3.

Vanilla-only [beads-tuneup](https://github.com/insolentconstruct/eurorack/tree/beads-tuneup):
development-board stock peak, 24 scenarios, all hashes matched.

| Build | Cycles | Budget |
|---|---:|---:|
| Vanilla source (beads-build-kit, GCC 4.9.3) | 99,511 | 82.9% |
| beads-tuneup (GCC 9 and the first three code changes) | 90,529 | 75.4% |
| beads-tuneup with the integer Hermite read | 82,911 | 69.1% |

On a module (timing builds, one 2021 Beads, heavy test patches), peak load is
91% stock, 77% beads-tuneup and 79% Beta 2 in granular mode; 86%, 83% and 84%
in wavetable synth mode. See [TESTING.md](TESTING.md).

- **Sound:** GCC 9 matched 4.9.3 in 20 of 20 emulator scenarios. Each code change matched bit for bit on the development board (28 of 28 hashes) and in the host tests; the emulator agreed wherever it was run (integer Hermite: 70 of 70 comparisons).
- **Rejected:** newer compilers (slower as plain builds, no clear gain with tuning), ITCM code placement, an extra grain/delay template, freeze state as a template parameter, synth grains rendered a block at a time, one Hermite read per synth sample (about 2 points slower on the Cortex-M7 and not bit-identical).

## Build comparison

Budget is 120,000 cycles per block at 480 MHz. The DAC DMA reads each word one slot before sending it, so without the [one-frame output delay](#one-frame-output-delay) audio breaks earlier: on the module the callback maximum was clean up to 108,908 cycles at 48 kHz (q1, q3 and the synth), 103,935 at 32 kHz (q2) and 99,182 at 24 kHz (q0) ([Audio deadline](#audio-deadline)). "Stock" is the worst stock case: q3 (48 kHz digital), stereo, 32 grains held active (stress32). "Clouds-style" is the same case with the Clouds-style reverb. Same probe and 28 scenarios on every row; flash is the whole application binary.

| Build | App flash | Stock peak / median | Clouds-style peak | Sound vs GCC 9 | Verdict |
|---|---:|---|---:|---|---|
| GCC 9.3.1 baseline | 274,340 B | 97,255 / 95,610 (81.05%) | 100,009 | reference | kept |
| GCC 9.3.1 + mono/stereo template | 273,700 B | 94,719 / 93,111 (78.93%) | 97,287 | bit-identical | kept |
| GCC 9.3.1 + all three changes | 275,076 B | 90,333 / not recorded (75.28%) | not recorded | bit-identical | kept, Beta 1 |
| GCC 10.3 | not measured | not measured | not measured | not measured | not run: no verified archive checksum |
| GCC 11.3 | 251,644 B | 100,634 / 98,974 (83.86%) | 103,118 | differs, 0.000296535 FS | rejected |
| GCC 12.3 | 251,944 B | 99,675 / 98,147 (83.06%) | 102,586 | differs, 0.000296535 FS | rejected |
| GCC 13.3 | 252,296 B | 99,516 / 98,011 (82.93%) | 102,243 | differs, 0.000296535 FS | rejected |
| GCC 14.3 | 255,696 B | 100,369 / 98,826 (83.64%) | 102,830 | differs, 0.000296535 FS | rejected |
| GCC 15.3 | 253,760 B | 100,899 / 99,455 (84.08%) | 103,331 | differs, 0.0282450 FS | rejected |

GCC 11–15 use GCC 9 baseline source; template-source stock peaks were
100,069–101,526. `-fno-inline-functions` changed sound/timing by under 0.1%.
All-three flash is template +1,376 B. Worst errors across 13 long scenarios
exceed the -90 dBFS (0.0000316 FS) gate by 9–890 times. Seed3 hashes match
except GCC 15.3 (19/28).

**Earlier sweep (vanilla source, GCC 4.9 to 15, emulator).** Relative to GCC 4.9.3 (image 268,384 B, median 96,826, worst 101,804 cycles):

| GCC | Image | Median | Worst | Output vs 4.9.3 | Verdict |
|---|---:|---:|---:|---|---|
| 4.9.3 | 268,384 B | 96,826 | 101,804 | reference | previous build |
| 5, 6 | -3.5, -4.6% | +1.3, +0.5% | +1.2, +0.5% | 20/20 exact | not chosen |
| 7 | -6.6% | +0.7% | +0.1% | 16/20, max 1 float ulp | not chosen |
| 8 | -6.7% | -1.2% | -1.7% | 16/20, max 1 float ulp | runner-up |
| 9 | -2.3% | -2.2% | -2.3% | 16/20, max 1 ulp (20/20 with the pan pin) | chosen |
| 10 to 15 | -10 to -11.5% | +0.2 to +1.5% | +0.4 to +1.6% | 8/20 or 12/20, max 1.4e-5 | rejected |

Seed3 worst/median remeasure: GCC 4.9.3 101,773/96,818; 8.3.1
99,957/95,533; 9.3.1 99,430/94,672. Older source/different probe: GCC 15.3
was 5.7% slower at peak than 4.9.3; 12/20 short scenarios matched.

## Compiler

- **GCC 9 vs 8:** both improve median/peak over 4.9.3. GCC 8 saves more flash
  (-6.7% vs -2.3%), but GCC 9 lowers peak load (82.9% vs 83.3%) and alone
  was confirmed bit-exact with the pan pin. Headroom takes priority over flash.
- **GCC 10+ inlining:** emulator instructions, not module cycles. GCC 10's
  `-O2` enables `-finline-functions` and lowers `max-inline-insns-single`
  200→70. Hermite reads stop inlining: 384 extra calls/block in stress32,
  with stack register saves. `--param max-inline-insns-single=140` lets GCC 10
  beat GCC 9 instruction count for about 12 KB flash; lowering GCC 9's limit
  reproduces the slowdown. Against GCC 9: GCC 10/12/14/16 add
  7.9/4.4/0.9/1.5% instructions (vanilla: +6.0/+2.2/-0.7/-0.4%).
  `always_inline` or the parameter could permit newer compilers; sound
  differences remain a separate gate.
- **Build.** GCC 9.3.1 (Arm GNU Embedded 9-2020-q2), `-std=gnu++98` as for the vanilla source. The build kit still builds the vanilla app with 4.9.3 as a fixed reference. Both compiler licences ship with the release.
- **Pan pin:** `randomized_parameter.h` uses explicit `fmaf` for
  `0.5 + (u - 0.5) * min(spread * v, 1)`, one ARM instruction. Without it,
  inconsistent contraction makes GCC 7–9 differ from 4.9.3 by up to one float
  ulp in 4/20 scenarios.
- **Evidence.** GCC 9 matched 4.9.3 in 20 of 20 emulator scenarios. The emulator runs the real linked ARM code with fused multiply-add and flush-to-zero modelled.
- **GCC 10+ rejection:** stock peak 99,516–100,899 vs 97,255 (+2.3–3.7%).
  Of 13 long scenarios, 11 match; others differ up to 0.000296535 FS (11–14)
  or 0.0282450 FS (15). Short suites missed this. Separate per-sample calls
  in the saturated digital renderer add 1.60% instructions and 84.42% stack
  instructions. Disabling contraction worsens sound differences.
- **Bootloader:** GCC 4.9.3, byte-identical to Mutable Instruments' build.
  Runs only at startup/updates; WAV updates never replace it. Keep recovery stable.

## Code changes

Cycles saved on the Seed3 worst stock and worst Clouds-style cases, peak / median, against the build in the "Against" column. Run 1 is the figure used; run 2 is a repeat. Negative is a slowdown.

| Change | Based on | Against | Stock | Clouds-style | Flash | RAM | Sound | Verdict |
|---|---|---|---|---|---:|---|---|---|
| GCC 9 instead of 4.9.3 | Drizzlet: compiler choice; an explicit `fmaf` pins one pan line so the arithmetic stays Mutable Instruments' | GCC 4.9.3 | about 2% in the worst block | not measured | about -2% | n/a | 20/20 emulator | kept |
| Mono/stereo chosen once per block (19-line template) | Mutable Instruments: template specialization on configuration (STM32 miscellania; Clouds' grain renderer) | GCC 9 | 2,669 / 2,499 | 2,828 / 2,756 | -640 B | 0 | 28/28 Seed3, 20/20 emulator, 13/13 long, error 0 | kept |
| Sum delay grains in a local frame | Mutable Instruments: keep loop state in locals across the block (Timing and processes) | template | 3,630 / 3,725 (run 2: 3,826 / 3,732) | 3,805 / 3,904 (run 2: 3,788 / 3,907) | +1,648 B | 0 | same gates | kept |
| Unsigned modulo for the delay-line read index | Mutable Instruments: the same file's `LoadQuad` already uses `size_t(i) % items_per_bank()` | local frame | 739 / 556 (run 2: 636 / 550) | 832 / 626 (run 2: 871 / 628) | -272 B | 0 | gates run on the combined tree | kept |
| Both pass-2 changes together | the two rows above | template | 4,369 / 4,281 | 4,637 / 4,530 | +1,376 B | 0 | 28/28, 20/20, 13/13, error 0 | kept |
| All sample loops in ITCM | Mutable Instruments: stmlib's `IN_RAM` placement | GCC 9 | -765 / -770 | -270 / -377 | +336 B | +21,440 B ITCM | 28/28 Seed3 | rejected |
| ITCM on top of the template | Mutable Instruments: stmlib's `IN_RAM` placement | template | -611 / -505 | -213 / -277 | +360 B | +23,448 B ITCM | 28/28 Seed3 | rejected |
| Extra grain/delay template | Mutable Instruments: template specialization | GCC 9 | -1,693 / -1,812 | -1,406 / -1,627 | -336 B | 0 | 28/28 Seed3 | rejected |
| Freeze state as a template parameter | Mutable Instruments: template specialization | both pass-2 changes | 769 / 728 | 343 / 378 | not built | n/a | 28/28 Seed3 | rejected |
| Diffuser: all delay-line tails read before the eight all-passes | Drizzlet: the compiler cannot move a load above an earlier store that may alias, so the in-order core waited on every load, conversion and multiply; Clouds' diffuser shape and constants unchanged | current tree | within noise (about 200) | 1,234 / 1,257 (run 2: 1,244 / 1,254) | -116 B | -32 B | 28/28 Seed3 hashes; host tests 6/6, Clouds goldens unchanged; emulator not run | kept |
| Diffuser: one body for stock and modulated-tap use (`template<bool>`), tails-first helpers shared as `AllPassMemory` | Mutable Instruments: template specialization on configuration; the same helpers read the long all-passes of the frozen-loop prototype | tails-first diffuser | within noise (worst 91,700 vs 91,796) | not recorded | not recorded | 0 | 28/28 Seed3 flag off and flag on unfrozen | kept |
| Diffuser: constant amount and `Load` instead of `Read` | Mutable Instruments: keep loop state in locals; Clouds' reverb uses `Load` | current tree | within noise | 4 / -3 (noise) | not recorded | 0 | 28/28 | rejected: no gain |
| Diffuser: one pass per all-pass over the block | Mutable Instruments: block processing | current tree | -43 / -13 (noise) | -925 / -977 (slower) | not recorded | 0 | 28/28 | rejected |
| Diffuser: 32-bit float storage (Clouds' format) | Mutable Instruments: Clouds' `FORMAT_32_BIT` diffuser | tails-first diffuser | within noise | 602 / 449 more | not recorded | +4,096 B DTCM | 26/28 (differs) | rejected |
| Grain Hermite read on the stored integers, scaled once | Mutable Instruments: Clouds' `ReadHermite` interpolates the unscaled samples and multiplies by `scale` once (`clouds/dsp/audio_buffer.h:241-277`) | diffuser change | 6,775 / 7,140 (run 2: 6,840 / 7,130) | 7,089 / 7,301 (run 2: 6,924 / 7,307) | -504 B | 0 | 28/28 Seed3 hashes (audio and buffers); host tests, 154 fault checks | kept |
| Synth: two playing grains computed side by side, mixed in index order | Drizzlet: the in-order core overlaps two independent grains' sample and envelope chains; each grain's arithmetic is unchanged | current tree | unchanged (synth only) | unchanged (synth only) | +2,120 B | 0 | 14/14 synth and 28/28 granular Seed3 hashes; emulator long runs; host tests, `TestSynthGrainPairs` | kept |
| Plaits synth Speech: bit reversal through a 256-byte table | Mutable Instruments: the same file's class-static `energy_lut_` and `period_lut_` tables | current tree | unchanged (Plaits synth only: Speech's six-voice worst block 6.1 points lighter) | unchanged (Plaits synth only) | -192 B | 0 | 750/750 output hashes on the host and Seed3, voice hashes equal; host tests, `TestBitReversal` | kept |
| Plaits synth Speech: word banks decoded once for all six voices | Mutable Instruments: the stock decoder, run once; a class-static pointer like the same file's tables | bit-reversal table | unchanged (Plaits synth only: Speech's worst block 14.4 points lighter, every other model within the ±0.3-point layout band) | unchanged (Plaits synth only) | +448 B | +4 B; 36 KB more borrowed delay memory | 24/24 voice hashes and 97/97 comparison cases on the host and Seed3; host tests, `TestSharedWordBanks` | kept |
| Plaits synth: the three 6-op banks unpacked once, shared by all six voices | Mutable Instruments: `SixOpEngine::LoadUserData`'s own unpack, done once; buffers lent by the caller as for the reverb | current tree | unchanged (Plaits synth only: 6-op switch-in block 13.1 to 18.0 points lighter; other models within layout noise) | unchanged (Plaits synth only) | +928 B | +14,976 B in the borrowed delay bank 0 while the synth plays; +24 B DTCM | 24/24 Seed3 voice hashes in three layouts; host tests, 48 pinned synth hashes and a pinned bank-switch hash | kept |
| Plaits synth 6-op FM: the `(2, 0, false)` and `(2, 0, true)` chain renderers enabled in `Algorithms<6>` | Mutable Instruments: the same list's commented-out optimized renderers; the other eight fuse a multiply-add across operators and change the output, so they stay off | current tree | unchanged (Plaits synth only: 6-op FM A and C worst steady blocks 1.4 / 1.5 points lighter; six-voice medians and synth maxima 1.4-2.0 lighter; FM B worst and switch-in unchanged) | unchanged (Plaits synth only) | +1,032 B | 0 | bit-identical in 256/256 emulator cases and 750/750 Seed3 cases; voice hashes unchanged | kept |
| Spectral FFT set up for 4096 points only, not through `arm_rfft_fast_init_f32` | Drizzlet: later CMSIS-DSP versions add per-size init functions for the same reason; the instance gets the same tables | current tree | unchanged (start-up only) | unchanged | -38,912 B | 0 | 5/5 emulator spectral hashes and instruction counts; host `TestFftInit` | kept |
| Plaits synth: work that only feeds AUX, which Beads never plays, skipped in five engines (`PLAITS_NO_AUX`) | Mutable Instruments: Plaits' compile-time `VA_VARIANT` switch | current tree | unchanged (Plaits synth only: six-voice worst block 8.7 to 23.5 points lighter) | unchanged (Plaits synth only) | -10,288 B | 0 | 24/24 Seed3 voice hashes; host tests, 48 pinned synth hashes with and without AUX | kept |
| Delay taps: one SHAPE envelope (pulse width and both slopes) per sample, shared by the eight taps | Mutable Instruments: do the work once, outside the inner loop; the stock code divided both slopes for every tap | current tree | unchanged (granular worst within the layout spread); delay worst blocks 1,765 to 3,909 lighter (5.5% to 7.9%) in all three layouts | unchanged (granular worst within the spread); Clouds-style q3 stereo delay 3,909 lighter (6.5%) | -88 B | 0 | 28/28 Seed3 hashes (audio and buffers) in three layouts; 88/88 emulator cases, 24/24 Plaits voices; host `TestTapShapeMatchesStock`, 2 fault checks | kept |

**Speech word banks:** the synth decodes all five banks once when it starts (about 0.5 ms, estimated) into 36 KB after the voices' RAM (172,032 → 208,896 B of the 262,143 B delay bank it borrows; the shared 6-op banks follow, 223,872 B in all). Each voice's load still copies 32 frames per block into its own RAM, so its state and timing match its own decode call for call. Worst block 58,402–58,500 → 41,145–41,366 cycles of 120,000 (three layouts; switch-in similar). The pointer is class-static: as a member of each voice's word bank it shifted the engines after Speech and made Inharmonic string 0.6 points slower. Not yet measured on a module.

**Template:** first paired peak savings are 2,669/2,828 (template peak
94,586). The second run in Build comparison peaks at 94,719, giving
2,536/2,722 against the first baseline. q1 stereo stress32 slows 794–808
median cycles; some q1/q2 cases regress. q3/Clouds-style set the peak.

**Local frame:** possible aliasing forced per-grain, per-sample output
loads/stores. A local register sum adds once with identical addition order.
GCC leaves `Render` out of line, costing flash. Off-peak dense/delay cases
slow up to 558 cycles; q2 mono stress32 by 1,023 (all ≤60,000 cycles).

**Unsigned modulo:** callers keep write-pointer-plus-delay nonnegative.
Unsigned `%` removes per-read sign correction. Combined changes improve
26/28 scenarios; worst off-peak loss 544 cycles.

**Freeze template.** Small gain, but it shifts GCC's inlining (q2 mono delay median 40,546 to 47,444) and changes the grain `Render` signature used at 17 host-test call sites.

**Diffuser:** removal saves 2,772/2,740 cycles; a scratch second copy costs
2,819/2,878. Cost is about 2,800 per 12-sample block (235/sample), of the
2,700–3,200 Clouds-style overhead. Each dependent tail read/conversion/multiply
stalled about 28 cycles after the previous store. Disjoint delay lines allow
all eight reads first; interleaved conversions/filter chains reduce this to
about 125 cycles/sample. Expressions/rounding and all 28 audio/buffer hashes
match. The engine now supplies only layout; unused `Start` LFO is removed
(-32 B RAM). Mutation check flips the all-pass output sign.

Per-stage block loops match but slow down without overlap/unrolling.
Float storage saves another 449–602 cycles but removes 16-bit rounding/clipping:
0.1-FS noise differs at -77 dBFS, above the -90 dBFS gate; full-scale clips
only in 16-bit. Two-sample unrolling was untried for style reasons.

**Integer Hermite:** interpolate `Item::raw`, then scale once, as Clouds'
`ReadHermite` does (`clouds/dsp/audio_buffer.h:241-277`). Stereo reads need
two multiplies instead of eight. µ-law and delay taps retain float reads.
Keep `c` first as `float(c) * 0.5f`: another order changes fused rounding and
10/28 hashes. Delay taps differ too. Host check: `TestHermiteRawMatchesScaled`.

**Synth pairs:** separate 14-scenario probe (not the 28 granular scenarios).
Saved median/peak budget points: worst synth (Clouds-style, reverb 0.7)
3.80/3.95; 32 grains 3.71/4.00; 32 frozen grains 3.35/3.25; stock synth
2.89/3.66; repeat within 0.15. Fixed pairs compute both samples, then both
envelopes, then mix in order; lone grains render alone. Emulator: 600,000
blocks across three qualities, FREEZE held/gated, 32 grains, fades/restarts,
and 20 fixtures match bitwise. Pairing arbitrary active grains saved only
0.3–0.6 points.

**ITCM.** It helped some delay cases but cost more than it saved in the saturated case. Hot state and the stack already sit in fast core-coupled memory.

**Result.** On the development board the stock worst block goes 97,255 (GCC 9 baseline) to 90,333 with the first three changes, and to 83,345 (69.5%) with the integer Hermite read; the worst of all 28 scenarios is 84,567 (70.5%), under the 90,000-cycle (75%) DSP-only target. On the module the whole callback is in the TL;DR table.

**Block-per-grain synth (rejected):** three bit-identical versions split
blocks at grain starts. Development-board heavy-synth median worsened from
83,099 to 84,332–87,093 cycles; retained block state gave no benefit.

**Single Hermite synth read (rejected):** crossfade neighbouring wave
samples before interpolation in `WavetableGrain::ReadSample`. Saves about six
float operations in exact arithmetic, but costs about two budget points on
Cortex-M7: two independent reads overlap; one combined chain cannot.
Audio differs by about -87 dBFS RMS at 16-bit, peaks -35 dBFS at 4-bit.

**Attack template (prototyped, not measured).** Templating the granular paths on the attack setting was prototyped but not kept: attacks already cost nothing when Off (worst block 84,434 against 84,643 without the feature).

**Grain bandwidth (ID 56), Delay only.** Release ELF in an emulator
(instructions, not cycles), 10 granular, spectral, synth and UI scenarios
against the previous build with the same profile: with no other options,
output and instructions per audio block are identical, and the stock
`Processor::Process` paths disassemble the same. With the gentle mix law, alone
or with TIME scan, the output is identical and a block runs 0 to 16 more
instructions; with Send mix, up to 13 more (some FREEZE fade blocks, up to 47
fewer). The options block calls the
filter out of line. With **Grains
too** and the knob at noon a filter returns before any per-sample work; a
steady block still runs 308 more instructions than stock when it is the only
option, as any option switches to the options
block. These counts are from the build before the third value was cut and the
filter moved out of line. Cycles and stack are not
measured ([TESTING.md](TESTING.md#grain-bandwidth-timing-not-yet-measured)).

**Untried ideas** (none fits the rules below): whole-block rendering per granular grain (changes the sound through feedback and per-sample triggers); delay versus granular as a per-block template (1.7k slower); the local-sum idea in the multitap delay (not the peak).

## Method

- **Seed3 probe.** The real `Processor::Process` at 480 MHz with caches on and memory placed as in the firmware (state and stack in DTCM, delay buffers in AXI and D2 SRAM, reverb in D3 SRAM). 16,000 warm blocks, then 4,096 measured; median is the upper middle. 28 scenarios: q0 to q3, stereo and mono, dense, stress32 and delay, Clouds-style and pitch-scale cases. Stress32 holds all 32 grains active at +4x speed. Peaks are finite-sample maxima, not proven bounds.
- **Timed.** Granular scheduling and rendering, feedback and filtering, wet/dry, reverb, output limiter. Not timed: setup, ADC and CV, UI, codec conversion, interrupts, DMA contention, flash saving, wavetable synth mode. The full callback on the module is higher ([TESTING.md](TESTING.md)).
- **Module calibration.** A calibration build adds DWT cycle counters around `Process` and the whole callback; it ran the same stress32 fixture and the panel settings in [TESTING.md](TESTING.md) on the module. The 90,000-cycle reserve target applies to the DSP-only Seed3 figures above, not to the whole callback.
- **Bit-identical checks.** Seed3 output and buffer hashes; 20 short and 13 long emulator scenarios (272,000 blocks in all) compared sample by sample; host tests with sanitizers. Counts are in [TESTING.md](TESTING.md).

## Audio deadline

Measured in November 2026 on one 2021 module, and on a development board with the same chip and clock.

**TL;DR:** Audio most likely breaks [inferred] when the callback stores a block's first left word after the DAC DMA has already read it, one slot before sending it. That comes before a full-block underrun, and the SAI flags nothing. Without the [one-frame output delay](#one-frame-output-delay), the first left word stays on time on the module up to 90.8% of the block at 48 kHz, 86.6% at 32 kHz and 82.7% at 24 kHz; with it, the deadline is about the full block.

- **Module, without the delay (measured).** A test build held the audio callback at set lengths; firmware counters flag a block whose first left word is stored after the DMA has read it. Each edge was found twice. Callback peak cycles, budget 120,000:

| Codec rate (qualities) | Clean up to |
|---|---:|
| 48 kHz (Bright digital, Sunny tape, synths) | 108,908 (90.8%) |
| 32 kHz (Cold digital) | 103,935 (86.6%) |
| 24 kHz (Scorched cassette) | 99,182 (82.7%) |

Just above each clean edge, the step search found isolated late points with exactly one late block, always among the window's first eight: probably a start-up effect of the test build, not yet explained, so it is not used as an edge. Repeated late blocks with stale OUT L began at 92.3% at 48 kHz and by 89.2% at 32 kHz and 85.0% at 24 kHz (the gaps above the 32 and 24 kHz edges were not tested step by step). With the delay, see [One-frame output delay](#one-frame-output-delay).

- **Development board (measured).** With the check made at callback exit (has the DMA already read the first word?), the callback maximum was clean up to about 91.5% of the block at 48 kHz, 87.5% at 32 kHz and 83.5% at 24 kHz; every block failed from 92.1%, 88.1% and 84.1%. The first store comes before exit, so the true deadline sits a little above these bounds. Three repeats per rate, 60 s per step. No SAI underrun or overrun at any load up to 105%. The module's edges are 0.7 to 0.9 points lower.
- **Why the first left word [inferred].** The TX DMA runs in direct mode and reads each word from RAM one slot before sending it (RM0433). When the callback is late, the slot still holds the value from one ring lap earlier (0.5 ms), and the DMA keeps the SAI FIFO fed, so the SAI never underruns. The first right word is read one slot later, so in the loads studied only OUT L clicked.
- **The historical left-channel click.** Reproduced on one module in the historical crackle recipe: Bright digital (48 kHz), DENSITY 0.98, PITCH +24, SIZE 0.92. The shipped 2021 and 2024 apps clicked on OUT L about 430–520 times a minute and on OUT R not at all; GCC 4.9.3 rebuilds of the same code with timing hooks peaked at 95.8 to 96.5%, above the 48 kHz edge, and clicked about twice as often [measured]; the shipped apps' peaks are not measured. The 2024 source rebuilt with GCC 9 (plus deadline tracing) peaked at 93.5 to 94.0% and also clicked [measured]. On every build, practically all clicks fall at one point of the audio block, and about three quarters closely match the output one ring lap earlier [measured], which points to a late first left word [inferred; moderately high confidence, exploratory, not seen on the codec data line]. In the same recipe, beads-tuneup with the 2024 grain stealing (81.7 to 82.7%) and current beads-tuneup (78.1 to 78.8%) stayed clean [measured].
- **Input level (measured).** Level barely moves CPU: a 4.5x louder input moved the module's callback peak by at most 0.7 points; on the development board (vanilla DSP, 24 scenarios), silence to overload moved the peak by at most 0.74 points.
- **Headroom.** Without the delay, a 90% working limit holds only at 48 kHz; Cold digital (32 kHz) and Scorched cassette (24 kHz) would need lower ones. With it, [INTERNALS.md](INTERNALS.md) sets the 48 and 32 kHz limits from Beta 4's module edges ([One-frame output delay](#one-frame-output-delay)); 24 kHz keeps 90% until measured.

### One-frame output delay

Drizzlet writes each block's output one frame late: the codec driver stores the last block's last frame at the start of the half before the callback runs, then copies the callback's first N−1 frames after it. The first word the callback must reach in time is then the third word of the half, one frame later, and the deadline moves to about the next codec interrupt.

- **Development board (measured, 3 repeats, 60 s per step, 0.1% steps).** Callback maximum, budget 120,000:

| Codec rate | Before: no late word | With the delay: no late word | With the delay: next interrupt not yet pending |
|---|---:|---:|---:|
| 48 kHz | 109,765 (91.5%) | 119,483 (99.6%) | 118,995 (99.2%) |
| 32 kHz | 104,963 (87.5%) | 119,835 (99.9%) | 119,115 (99.3%) |
| 24 kHz | 100,179 (83.5%) | 119,967 (100.0%) | 119,247 (99.4%) |

  The limit is now about the block itself at every rate: from there the next interrupt is already due when the driver finishes. In these steps that overlap alone did not corrupt output; late words followed 0.3 to 0.6 points higher. Without the store checks, the overlap started about 220 to 260 cycles later (one repeat).
- **Sound (measured).** Bit-identical to the driver without the delay, shifted by exactly one frame, at all three rates (development board, 1,000 halves each, words read from RAM as the DMA sends them).
- **Cost (measured).** `Codec::Fill` with Beads' conversion loop, codec stopped, mean: +144, +93 and +86 cycles per block at 48, 32 and 24 kHz (about 0.12% of the block or less). The copy runs after the callback, so the DWT load figures do not include it. The callback writes cached RAM and the driver copies to the DMA buffer. Flash +384 bytes, RAM +200 bytes. The bootloader links the same driver; the delay is compiled for the application only, so the bootloader is unchanged.
- **Behaviour.** Latency rises by one frame. Patches that feed OUT back to IN, or line audio up with gates or triggers, shift by one frame. A pause or restart (quality changes) drops the one pending frame, inside the existing fade.
- **Why Beads differs.** Mutable Instruments' other STM32 modules share one codec pattern (callback output written in place), but the Beads H7 DMA reads ahead of its sends, and Mutable Instruments noted that every project has something unique in hardware that makes reusable layers above the GPIO level of limited use ([STM32 miscellania](https://pichenettes.github.io/mutable-instruments-documentation/tech_notes/stm32_miscellania/)).
- **Module (measured, beads-tuneup build).** The beads-tuneup build has the same codec driver change. On one module, late samples start at 96.9%, 97.3% and 97.7% of the block at 48, 32 and 24 kHz, up from 90.8%, 86.6% and 82.7% without the delay; just above those points the firmware flagged occasional late blocks while the output was still clean. Its release build played the crackle recipe with no clicks in about 6 minutes.
- **Module (measured, Beta 4 test build).** A test build of an earlier Beta 4 commit held the callback at set lengths, with the DSP skipped and a test sine playing, as for beads-tuneup. It is clean up to 117,320 cycles (97.8%) at 48 kHz and 117,747 (98.1%) at 32 kHz; the firmware flagged its first late block at 98.8% and 98.6%, with the output still clean. The working limits are floor(2 × (edge − 1)) / 2, fixed before the run: 96.5% and 97.0%. The 24 kHz search was inconclusive: the SAI underrun flag was already set before its first point, most likely left by the rate change [inferred], so 24 kHz keeps 90% until it is measured.
- **Module (measured, RC1 timing build).** All 19 workload checks passed with zero dropped callbacks, and all 10 click scans were clean. These checks do not remeasure the deadline edge. Figures: [TESTING.md](TESTING.md#release-candidate-1).
- **Module (measured, RC2 timing build).** All 30 checks passed with zero dropped callbacks and clean click scans. Figures: [TESTING.md](TESTING.md#release-candidate-2).
- **Not yet measured.** The module deadline edge at 24 kHz and output behavior during deliberate overruns above 100% of the block budget. The [RC1 module checks](TESTING.md#release-candidate-1) cover synth start, rate-change flags and blanking during four quality changes.

## Rules for future changes

### From Mutable Instruments

From Mutable Instruments code and tech notes ([STM32 miscellania](https://pichenettes.github.io/mutable-instruments-documentation/tech_notes/stm32_miscellania/), "Timing and processes", the Beads history page).

1. Specialize on configuration with template parameters: Clouds' grain renderer on channel count, quality and interpolation, stmlib's filter on its type, Warps on FIR templates. It is not always faster, as the freeze template shows.
2. Look at the data format first. Mutable Instruments' own Beads gain was changing delay-line addresses from 47:16 to 21:10 fixed point, which avoids an int64-to-float conversion.
3. Keep loop state in registers across the block; watch for state reloaded every sample, aliasing through `this`, and calls inside the sample loop.
4. Judge the worst block, not the mean. Mutable Instruments toggle a pin around the block callback, design for 80 to 95% of the CPU, and treat 99% of the block as the ceiling. DSP-only, Beads is at about 75 to 81% here.

### Drizzlet's own rules

These acceptance gates are Drizzlet policy.

1. Follow [STYLE.md](STYLE.md): upstream master conventions win, Beads first; keep compatible Drizzlet policies marked `(Drizzlet)`.
2. Measure the gain on the worst case (q3 stereo stress32, plus Clouds-style). Report peak and median, flash and RAM, and what got slower.
3. Prefer bit-identical output; show it with Seed3 hashes, emulator audio and long runs.
4. Any difference is flagged with its largest error and whether it drifts. It is accepted only if the error stays strictly below -90 dBFS (0.0000316 FS) with no drift, and is documented here.
5. Reject changes that spend RAM or ITCM for a small gain, or that help one quality and hurt the one that sets the peak.
6. No compiler change without the same comparison: a faster compiler that changes the sound is not an optimization. The app uses GCC 9, where Mutable Instruments used 4.9.3; the bootloader stays on 4.9.3.

## Stereo width and delay mode

Measured with the Cortex-M7 emulator, counting executed Thumb instructions rather than hardware cycles (so not module headroom). Default audio stays byte-identical in all 20 scenarios (420,000 stereo frames).

- **Width:** conversion and CV clamping run once per callback; each new grain receives a normalized width and an enabled flag, and active grains keep their pan. DSP-only q3 stereo stress32 median / peak: 77,723 / 77,737 instructions; delay 51,548.5 / 51,680 (+11 and +88). A filter-only template increased both and was removed.
- **Delay mode:** Wide/smooth filter Q uses coefficients selected outside the sample loop. The ramp changes whole-callback counts by -34..+35, accepted to remove an audible click. In q3 stereo granular playback, median / peak goes 13,040 / 15,180 → 13,043 / 15,183; delay 53,319 / 53,505 → 53,323 / 53,509. The wide-detent and ramp-position checks add 1..13 instructions per granular, mono or delay callback; wavetable synth counts are unchanged. Of 8,000 whole-callback counts, 4,800 differ; compiler inlining and register allocation affect them. No compiler hints, padding or whole-loop specialization were kept.
- **Ramp:** Q coefficients approach their target once per block with a 0.005 one-pole coefficient and a rounded 16-bit position that reaches both endpoints exactly. The wet delay regression checks 100-, 512- and 4,096-block windows, including the completed transition; each maximum output step stays within its no-switch control's range.
