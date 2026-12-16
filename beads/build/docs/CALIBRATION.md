# CV calibration

Beads is calibrated at the factory, and most modules never need this. Recalibrate only if **PITCH** CV is clearly out of tune.

You need accurate voltages of 1 V and 3 V. With poor ones the tracking gets worse, and the factory calibration is replaced. Back it up first.

Mutable Instruments' manual doesn't mention this mode. It works the same in stock firmware and Drizzlet.

## What you need

Two steady voltages, 1 V and 3 V, each accurate to about ±1–2 mV. At PITCH, 1 mV is about 1.2 cents. Calibrate and check any source first:

- **A factory-calibrated quantizer**, such as Intellijel Scales set to chromatic with no transpose, fed roughly 1 V and 3 V. Hold each note steady.
- **Mutable Instruments Module Tester** (DIY) after its own calibration: the "c1 note" and "c3 note" modes hold 1 V and 3 V. Older tester firmware lacks them; its "2oct arp" alternates 1 V and 3 V, so you must time each press to the right half.
- **A calibrated MIDI-to-CV converter**, such as Yarns (notes 48 and 72 are 1 V and 3 V) with no transpose, bend or glide.
- **Any stable adjustable source checked with a meter** whose specified DC accuracy, not its resolution, is good to ±1–2 mV, measured while plugged into Beads.

DC-coupled audio interfaces (Expert Sleepers ES-8, ES-9) are not calibrated sources unless you have measured and corrected their outputs.

## Before you start

- Back up the settings sector ([RECOVERY.md](RECOVERY.md)). It holds the calibration.
- Unplug every CV input except the reference. The first [A] press also stores the 0 V point of TIME, SIZE, SHAPE and the [M] CV input.

## Steps

| Step | Patch | Then | LEDs afterwards |
|---|---|---|---|
| 1 | | Press [M] and [A] together | FREEZE lit, [A] green, [M] LEDs breathing |
| 2 | 1 V into PITCH | Press [A] | [A] yellow |
| 3 | 3 V into PITCH | Press [A] | SEED lit, [A] green |
| 4 | 1 V into DENSITY | Press [A] | [A] yellow |
| 5 | 3 V into DENSITY | Press [A] | Normal display if the save succeeds |

The last press saves. Then play a few octaves to check the tuning.

To leave without saving, hold [M] and press FREEZE. This also toggles autosave, so do it once more to set autosave back.

## If all the LEDs blink

A step was rejected, or the save failed. After a rejected step, Beads keeps the calibration it had. After a failed save, check the tuning: it may already use the new one.

- **Check the cables and voltages.** The step from 1 V to 3 V must measure between about 1.8 and 2.2 V: a scale more than 10% from nominal is rejected. Beads can't catch smaller errors, or references of 2 V and 4 V.
- **A result more than 25% from the factory values isn't saved.** Neither is any result while the Hygrostat profile is invalid, or if writing to flash fails.
- **After a failed write,** Beads uses the calibration it can read from flash, even after a partial write. If it can't read one, it keeps the previous one until you power off.

To undo a calibration, restore only the calibration from the backup ([RECOVERY.md](RECOVERY.md)); your settings stay as they are.
