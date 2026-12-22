Drizzlet
========

Drizzlet is alternative firmware for Mutable Instruments Beads. It keeps the
stock module and adds to it:

* Grains that follow a scale, start on drum hits, or spread across the stereo
  field.
* Other engines: the spectral mode from Clouds, the Oliverb and Abyss reverbs,
  and the Resonestor, a resonator.
* Two more synths, Plaits and Rings, when nothing is patched in.
* A resonator you can play from the grains.

Until you change an option, Beads plays as it always has, except that latching
SEED in delay mode fades instead of popping.

This is not a Mutable Instruments product, and you install it at your own
risk. TESTING.md says what has been tested.

I want to...

* learn what's new: Features
* find a knob or an LED colour: Options guide, also as a printable and for a
  phone
* choose my own features: Hygrostat
* read every limit and exception: Feature details
* recalibrate: Calibration
* build the firmware: Building
* see every guide: All guides

In these guides, [A] is the quality button and [M] the CV assign button, as in
the Beads manual.

Install
-------

Download <tag>-wav.zip from the releases page.

  The update signal is loud and can harm your hearing. Disconnect your
  speakers first.

If your module is behaving strangely, an update is unlikely to fix it. Make
sure it starts normally before you go on.

1. Power off. Unplug every CV cable. Connect your computer or audio interface
   to IN L, and turn TIME to about 12 o'clock.
2. Turn off notification sounds and any audio effects on the computer.
3. Power on while holding FREEZE.
4. Play the WAV. Adjust TIME or the volume until [A] is yellow.
5. Beads restarts by itself at the end.

If only [A] is lit, white, after the file ends, wait a minute. If it stays
that way, follow the erase steps under Reset and recovery. If anything else
went wrong (the file stopped early, all the LEDs blinked, Beads didn't
restart), power off and start again from step 3, louder if the LEDs blinked.
If that doesn't help, try another computer or audio interface. Power off
before every new try.

A complete audio update doesn't touch the bootloader or the calibration.
Replaying an interrupted one without powering off can erase the calibration's
backup copy and Drizzlet's options (#547). To use an ST-Link instead, download
the combo ZIP: the HEX file carries its address, and the BIN file goes at
0x08000000.

First steps
-----------

1. Hold [M] for three seconds, then release it. The options are open, on page
   1.
2. Turn REVERB down to 12 o'clock, then fully CW: [A] turns red. Attacks is
   now on Snap and trigger.
3. Hold [M] again to close. Play some drums into Beads, with DENSITY at 12
   o'clock and DRY/WET fully CW: each hit Beads detects plays a grain.

Tap [M] while the options are open to see the other pages. Your choices are
saved about a second after you stop turning.

Updating and going back
-----------------------

Your stock settings and calibration carry over. So do Drizzlet options from
release candidate 1 or later; older ones start from the defaults.

A frozen recording saved by stock firmware isn't restored after you install
Drizzlet. Record it somewhere else first if you want to keep it.

To go back, install the stock WAV the same way. Turn off monophonic grains
first. Stock ignores Drizzlet's options, and loads its frozen recordings.
Saved data has the rare exceptions.

Reset and recovery
------------------

Reset the settings: power on while holding SEED. The calibration is kept.

All LEDs blink fast for three seconds at power-on: the calibration is lost.
Beads plays with the factory one and saves nothing until it's repaired. Power
on holding SEED:

* [A] blinks green: repaired. Recalibrate with accurate voltages.
* [A] blinks fast red: it failed. Try again.

[A] stays red and no button works: the firmware crashed. Power on holding
SEED, then reinstall. If it still crashes, read the page of the storage
recovery tool.

[A] stays white and nothing else lights up more than a minute after an update:
the install usually didn't take. Playing the file again the same way rarely
helps. Erase the old firmware first:

1. Power on holding FREEZE and [M]. Keep holding for two seconds after FREEZE
   and SEED start alternating, then release.
2. Wait 15 seconds. Nothing shows that the erase is running.
3. Play the WAV.

If [A] is still white, Beads needs an ST-Link. Back up the calibration first,
and never use a full-chip erase: it wipes the calibration. RECOVERY.md has the
commands.

Help and credits
----------------

Report problems as an issue, and ask questions in the discussions. Please
don't contact Mutable Instruments about Drizzlet. Changes are listed in the
changelog.

The code is MIT licensed, from the Mutable Instruments source, with credits to
Frédéric Meslin / Fred's Lab and Oliver Rockstedt: see LICENSE. The manual
excerpt and hardware designs are CC-BY-SA 3.0. Keep the notices in NOTICE.txt
when you redistribute it.

Links
-----

TESTING.md:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/TESTING.md
Features:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md
Options guide:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/OPTIONS.md
Printable:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/options-guide.svg
Phone:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/options-guide-mobile.svg
Hygrostat:
  https://hygrostat.insolentconstruct.net/
Feature details:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/DETAILS.md
Calibration:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/CALIBRATION.md
Building:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/BUILDING.md
All guides:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/README.md
Beads manual:
  https://pichenettes.github.io/mutable-instruments-documentation/modules/beads/manual/
Releases page:
  https://github.com/insolentconstruct/eurorack/releases
#547:
  https://github.com/insolentconstruct/eurorack/issues/547
Monophonic grains:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#monophonic-grains
Saved data:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/DETAILS.md#saved-data
Recalibrate:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/CALIBRATION.md
Storage recovery tool:
  https://github.com/insolentconstruct/eurorack/releases/tag/storage-recovery-2026.10.27
RECOVERY.md:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/RECOVERY.md
Issue:
  https://github.com/insolentconstruct/eurorack/issues
Discussions:
  https://github.com/insolentconstruct/eurorack/discussions
Changelog:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/CHANGELOG.md
LICENSE:
  https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/LICENSE
