# Backup and recovery with an ST-Link

Most problems don't need an ST-Link: try [Reset and recovery](../README.md#reset-and-recovery) first. This page is for a module that can't be updated by audio, and for keeping a copy of its calibration.

You need an ST-Link and [OpenOCD](https://openocd.org/).

- [Back up the calibration and settings](#back-up)
- [Install the firmware](#st-link-recovery)
- [Restore a backup](#restore)

**Never use a full-chip or mass erase** (STM32CubeProgrammer's "Full chip erase"). It wipes the calibration and settings.

## Back up

Do this first, after the module has started normally if it still can: a start completes any save that a power cut interrupted.

```sh
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
    -c "init; halt; dump_image beads-settings.bin 0x081E0000 0x20000; dump_image beads-options.bin 0x081C0000 0x20000; dump_image beads-staging.bin 0x081BC000 0x4000; reset run; shutdown"
```

Check that the first two files are 131072 bytes and the staging file 16384. Label them with the module they came from, and only ever use them on that module.

## ST-Link recovery

Back up first. Then flash the combo image from `<tag>-combo.zip`. Whatever programmer you use, erase only the sectors being written.

With OpenOCD, use your downloaded filename in place of `drizzlet-YYYY.MM.DD-combo.bin`. `write_image erase` erases only the sectors it writes:

```sh
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
  -c "init; halt; flash write_image erase drizzlet-YYYY.MM.DD-combo.bin 0x08000000; verify_image drizzlet-YYYY.MM.DD-combo.bin 0x08000000; reset run; shutdown"
```

With STM32CubeProgrammer and most other programmers, use the `.hex`, which carries its address. The `.bin` goes at 0x08000000.

Older releases have no `.hex`; make one from the `.bin`:

```sh
arm-none-eabi-objcopy -I binary -O ihex --change-addresses 0x08000000 drizzlet-YYYY.MM.DD-combo.bin drizzlet-YYYY.MM.DD-combo.hex
```

## Restore

The module must have started normally since its last power cut. If you only want the default settings back, hold SEED while powering on instead: the calibration is kept.

**1. Dump what is there now,** with the backup command above, naming the files `beads-now.bin`, `beads-options-now.bin` and `beads-staging-now.bin`.

**2. Build the two images** with Python 3. Choose one:

- **Both:** `python3 beads/build/tools/settings_sector.py --calibration beads-settings.bin --settings beads-settings.bin --options beads-options.bin --staging beads-staging.bin --now beads-now.bin --calibration-copy beads-options-now.bin --staging-now beads-staging-now.bin --mirror-out beads-restore-copy.bin beads-restore.bin`
- **Calibration only**, keeping today's settings and options, e.g. to undo a recalibration: `--calibration beads-settings.bin --settings beads-now.bin --options beads-options-now.bin --staging beads-staging-now.bin`, the rest as above.
- **Settings only**, keeping today's calibration: `--calibration beads-now.bin --calibration-copy beads-options-now.bin --settings beads-settings.bin --options beads-options.bin --staging beads-staging.bin`, the rest as above.

The tool prints `write 1` and `write 2`, each an image and its address.

**3. Write them in that order.** Go on to the second only if the first verifies. The first command leaves the module halted, so the firmware doesn't start between the two:

```sh
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
    -c "init; halt; flash write_image erase IMAGE1 ADDRESS1; verify_image IMAGE1 ADDRESS1; shutdown"
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
    -c "init; halt; flash write_image erase IMAGE2 ADDRESS2; verify_image IMAGE2 ADDRESS2; reset run; shutdown"
```

If power is lost between the two writes, the module starts with the old or the restored values. If it's lost during a write, the options or settings can be at their defaults: write both images again.

## Restore: the details

- **What the files hold.** The settings sector (0x081E0000) has the calibration and stock settings. The copy sector (0x081C0000) has a copy of the calibration, then Drizzlet's options. The staging file holds settings a power cut left only there.
- **Use dumps of the same moment.** The tool reads the settings and options as a pair, as the firmware does. Pass the staging file with `--staging` alongside `--options`.
- **Without `--options`,** Drizzlet's options start from the profile's defaults. Between the two writes, the module can show options older than its last save.
- **Order.** The copy sector goes first while the settings sector holds a usable measured calibration. Otherwise the settings sector goes first.
- **Settings only, with a damaged or factory calibration in the settings sector:** supply the current copy-sector dump with `--calibration-copy`. The tool prefers the same calibration as a normal boot.
- **Don't write the 128 KB backups themselves back.** Each image holds only the calibration and the latest settings or options, so later saves land on erased flash.
- **Checks.** The tool requires the requested record in each input, rejects a calibration more than 25% from the factory values, and creates only new files.
- **Damaged settings.** If the module showed the damaged-settings warning, restoring this way also repairs it.
