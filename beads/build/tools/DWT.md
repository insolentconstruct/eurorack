<!--
Copyright 2026 Insolent Construct.
Author: Insolent Construct (insolentconstruct@gmail.com)
-->

**TL;DR:** a bench-only build (`DWT_CALIBRATION=1` through `beads/build/link-order.mk`, off by default) counts CPU cycles per audio block and per spectral frame; read the counters over SWD and decode them offline with `dwt.py`. `build_dwt.sh OUTPUT` archives committed sources and builds with Docker (optional `BUILD_CONTEXT`). It touches no hardware, and `dwt.py decode DUMP` is entirely offline.

Build from a committed checkout (including the stmlib submodule):

```sh
bash beads/build/tools/build_dwt.sh "$PWD/dwt-output"
```

Plain local Docker works too; the image is `${BEADS_BUILD_IMAGE:-drizzlet}`. Flash the calibration application with your usual application-only procedure at 0x08020000, preserving bootloader, settings and calibration, and verify the binary SHA256 against `calibration.bin` in `expected-hashes.sha256`. Flashing and reset requests need an operator at the bench.

Start OpenOCD with an ST-LINK and a board-appropriate configuration that
attaches without resetting or halting the running core, for example:

```sh
openocd -f interface/stlink.cfg \
  -f target/stm32h7x.cfg -c 'adapter speed 1000' -c init
# In another terminal: telnet localhost 4444
python3 beads/build/tools/dwt.py openocd read
python3 beads/build/tools/dwt.py openocd reset
python3 beads/build/tools/dwt.py openocd sai
```

The last three commands only print Tcl to paste into OpenOCD's console. Read prints `mdw 0x30041000 308` (1232 bytes), then saves `capture.bin` in OpenOCD's working directory with the same before/after guard on both sequence counters; discard the dump on any error. Decode with `dwt.py decode capture.bin`.

Reset **writes RAM** at 0x3004100c and does not verify the running application hash, so confirm calibration firmware first. Record generation at 0x30041010 before the write; require it to advance and request at 0x3004100c to clear. Request 3 enters the fixture; request 1 restores panel acquisition.

Stats live at 0x30041000, 1232 bytes in uncached SRAM3, dedicated NOLOAD
section `.dwt_calibration`. The supplemental linker script asserts size and
no overlap with codec DMA. Layout, little endian:
0 magic=0x44575443; 4 version=2; 8 sequence; 12 request byte;
13 synthetic bool; 14..15 reserved; 16 reset generation; 20 block counter.
The C++ fields are `synthetic` and `block`.
The decoder exposes these as `fixture` and `blocks_elapsed`.
Four 272-byte brackets at 24,296,568,840: maximum u32, count u32, sum u64,
64 u32 histogram counters. Bins are 2000 cycles; last is [126000,infinity).
Brackets: callback, DSP inner, fixture preparation, callback minus fixture.
The decoder returns quantile intervals, including budget percentages.
Spectral frames at 1112 (version 2): frame sequence u32, reserved u32, then
two 56-byte channels (left, right) at 1120 and 1176: generation, produced,
completed, skipped, backlog maximum, wall maximum, exclusive maximum, STFT
done count, discontinuities, reserved (u32 each), wall sum and exclusive sum
(u64). The main loop writes them under
the frame sequence; the callback never does. A channel belongs to the current
acquisition only if its generation equals the header's.
TX slack: `codec_tx_slack_minimum` (int32) and `codec_tx_late` (u32), outside the stats block at the addresses `arm-none-eabi-nm` gives for them in the calibration `app.elf`. Once the whole half is stored, the driver records how many word slots the TX DMA still is from reading the half's third word, the first the callback must reach, -1 if it already had or the next interrupt is pending. A reset request clears both, and both keep counting after the cycle acquisition ends, so the minimum covers at least its blocks. One slot is 5,000, 7,500 and 10,000 cycles at 48, 32 and 24 kHz. A row passes with a minimum of at least 4, 3 and 3 slots and no late block.

Snapshot acceptance requires both sequences even and identical before/after the read.

Request 1 clears and captures 240000 blocks (~60 s). Request 3 clears, selects the q3 stereo stress32 fixture, warms 16000 blocks (4 s) and captures 4096 (1.024 s). Acquisition then stops updating stats so SWD reads them coherently while audio continues; a new request starts another acquisition. Counts must reach the expected window before accepting a result.

The fixture requires settled q3 stereo, Stock limiter, pitch scale Off, no switching, UI, background save or buffer trim (do not trim during acquisition). It resets DSP, buffers and PRNG, and primes 32 +4x grains every block from Seed3's deterministic input, gates and parameters (the extracted preparation helper preserves the original samples, PRNG seed, gate sequence, parameters and grain setup). Its compiled instruction layout and instrumentation overhead can change, so earlier cycle measurements are not measurements of this image. The initial buffer clear is outside acquisition and can overrun the warmup callback: mute monitoring for fixture entry and ignore its first callback. The fixture replaces live audio and controls until the next normal reset. Warmup is not in the stats. Preparation is measured separately; callback minus fixture subtracts that block's preparation, not independent maxima.

Spectral frames: each channel's call to `STFT::Buffer` that computes a frame
is timed in the main loop. Wall time is DWT cycles from before the call to
after it, interrupts included. Exclusive time subtracts the callback bracket
cycles recorded meanwhile (interrupts are masked for the paired reads of the
cycle counter and the bracket sum, a few cycles); ISR entry/exit, the callback
code outside its bracket and other interrupts stay in it. Skipped counts
frames `STFT::Buffer` dropped as overdue; backlog is the frames one call took
(the computed one plus the skipped). Produced is completed + skipped + frames
still queued, as of the channel's last recorded frame. Discontinuities count
recorded frames that do not follow the previous one (an STFT restart, such as
a quality change, within the acquisition); a valid run has none. Only
panel acquisitions record frames, and only frames that start and end inside
one: a frame a reset or the end of acquisition overlaps is discarded. A
channel's counters are reset by its first frame after a reset. The hop
deadline is 1024 samples at the spectral rate: 48 kHz for Bright digital
(10,240,000 cycles), 32 kHz for Cold digital (15,360,000), 24 kHz for the tapes
(20,480,000).

Timing: DWT barriers match Seed3; unsigned subtraction handles CYCCNT wrap within a block; 64-bit sums avoid overflow; no logging in the callback. IRQ preemption inside brackets is counted; IRQ work outside the callback and ISR entry/exit are not. Prologue, constructor/reset bookkeeping, the final callback histogram update and return machinery are outside the total's read pair; inner and preparation histogram updates are inside it. Readout runs after acquisition, so there is no SWD traffic in the measurement.

Offline checks: `python3 -m unittest test_dwt` from this directory.
`verify_dwt.py RELEASE_BIN CALIBRATION_BIN` checks artifact SHA256 identity;
it does not emulate firmware or establish hardware timing.

Read SAI1 block A SR (DAC) with `mdw 0x40015818 1` and block B SR (ADC)
with `mdw 0x40015838 1`. Bit 0 is DAC underrun / ADC overrun respectively.
(0x4001581c and 0x4001583c are the write-only clear-flag registers; they read 0.)
These reads never clear either sticky flag. Read before and after capture;
a pre-existing flag makes a new occurrence inconclusive. Avoid debug traffic
during acquisition.

Seven settled panel scenarios use stereo/polyphonic operation, Stock limiter
and pitch scale Off except where specified. Common controls: Bright digital,
DENSITY .95, SIZE .85, PITCH +24 semitones, SHAPE/TIME .5, FEEDBACK .8,
DRY/WET .8, REVERB .7. Patch music into both inputs; use fixed CV for fixed
controls. Settle 4 s after changes/saves, reset, wait 65 s, then read. Do not
trim or change controls during capture. Preserve stimulus and capture logs.

| # | Scenario | Changes from common controls |
|---:|---|---|
| 1 | Stock worst patch | Stock reverb; also capture matching synthetic fixture |
| 2 | Clouds-style | Clouds-style on; also capture matching synthetic fixture |
| 3 | Pitch scale | Clouds-style on; Scale=Shri; optional matched fixture |
| 4 | Delay | SIZE fully CW; Stock reverb |
| 5 | Synth | Stock reverb; wavetable synth Automatic (Stock); disconnect both inputs, wait >10 s quiet then settle |
| 6 | Sunny tape | Sunny tape quality; Stock reverb; reconnect both inputs |
| 7 | Crackle | Bright digital, Clouds-style on, DRY/WET fully CW, FEEDBACK fully CCW, REVERB as left by options exit, DENSITY .98, PITCH +24 semitones, SIZE .92, SHAPE .5 by fixed CV; music into both inputs |

Scenario 7 passes when total callback maximum is at or below the 48 kHz
limit: 115800 cycles (the 96.5% working limit) with the one-frame output
delay (OPTIMIZATIONS.md), or 108908 (the module's clean edge, below) on a
build without it; and SAI DAC underrun is not newly set.
Capture SAI before reset and after the completed capture; record ADC
overrun too. A pre-existing DAC flag makes the underrun check inconclusive. This settled capture does not prove
transition safety. Existing Stock reserve criterion remains maximum <=90000
cycles for rows 1/4/5/6 (callback) and Stock fixture (callback minus fixture).
Report Clouds and combined-option margins separately; no hardware result
is implied by offline checks.

Deadline without the one-frame output delay: the DAC DMA reads each word
from RAM one slot before sending it, so a late block is heard before the
120000-cycle budget runs out: the first left word of the half goes stale
once the DMA has read it. Measured on one 2021 module with a test build that
held the callback at set lengths, the callback maximum was clean up to
108908 cycles at 48 kHz (q1, q3, synth), 103935 at 32 kHz (q2) and 99182 at
24 kHz (q0). Just above that, isolated late points had a single late block
among the window's first eight (probably start-up, unexplained); repeated
late blocks began at 92.3%, and by 89.2% and 85.0%, of the budget. The
development board (same core, codec driver and clocks) was clean up to
109700, 104900 and 100100. The callback maximum leaves out interrupt entry
and the driver's work before `Process`, which also spend the deadline. A
late first word sets no SAI flag; that it causes the left-only click is
inferred (see OPTIMIZATIONS.md, Audio deadline). (The earlier 115800 /
113900 / 111500 timed RAM at send time, one slot late.)

Options: set each scenario's options as the [options guide](../docs/OPTIONS.md) for the build under test describes; pages and value counts change between releases. Restore the scenario mix controls and settle before capture.

Operator sequence: read both SAI status registers; record generation;
write request 1; confirm generation advanced and request cleared; wait 65 s
without debug traffic or control changes; run the printed read commands;
read both SAI registers again; decode the saved dump. Use distinct dump
names per scenario. For the fixture phase use request 3, mute monitoring at
entry, wait 7 s, then read. Ordinary request 1 restores panel acquisition.

`test_dwt.py` is suitable for offline CI. Release builds keep calibration off.
