# Copyright 2026 Insolent Construct.
#
# Author: Insolent Construct (insolentconstruct@gmail.com)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
# See http://creativecommons.org/licenses/MIT/ for more information.
#
# -----------------------------------------------------------------------------
"""Build a settings sector image from the calibration of one dump and the settings of another.

    settings_sector.py --calibration CALIBRATION.bin --settings SETTINGS.bin OUT.bin
    settings_sector.py ... [--options OPTIONS.bin] [--calibration-copy COPY.bin]
                       --now NOW.bin --mirror-out MIRROR.bin OUT.bin

Each settings input is a dump of the settings sector (0x081E0000, 128 KB) from the same module, as
RECOVERY.md's backup command makes. OUT holds the calibration record of the first and the latest
settings record of the second. Each dump needs only the requested record. OUT uses stmlib's
ChunkStorage layout after an erase. It contains only those two records (160 bytes), so the
firmware's later saves land on erased flash. Its calibration carries this firmware's snapshot of
the settings (and, with --mirror-out, the options) under a new generation, which stock ignores.

With --mirror-out, MIRROR is the image for the calibration copy sector (0x081C0000): the same
calibration, the latest options record of OPTIONS, a dump of that
sector read with SETTINGS as the firmware reads the pair (none: the options start from their
defaults). Either write order boots the old or the restored values if interrupted between the
two writes, or locks storage until the second where the tool says so. NOW, the current settings
sector, decides which image goes first to protect the measured calibration during the restore.
COPY is the current mirror dump. Its
usable calibration takes precedence if the chosen live calibration is damaged or out of range, or
if the chosen and current calibrations both match factory values and COPY holds a measured one. A
calibration more than 25% from the factory values, restored or current, needs COPY.
"""

import argparse
import os
import struct
import sys
import zlib

SECTOR_SIZE = 0x20000
CALI = 0x494C4143
STAT = 0x54415453
CALI_SIZE = 120  # PersistentData: 6 calibration pairs, 72 bytes padding.
STATE_SIZE = 24  # State.
CALI_CHUNK = 128  # Header + data, rounded up to the 32-byte flash word.
STATE_CHUNK = 32
DRZL = 0x4C5A5244
OPTIONS_SIZE = 56  # OptionsRecord.
OPTIONS_CHUNK = 64
SCPY = 0x59504353
# State, the generation, and of what it replaces: the calibration chunk's CRC, the first State's
# checksum and the number of States.
COPY_SIZE = 36
SLOT = 64
SECTOR_MARKER = 0x5341
MIRROR_MARKER = 0x424d
CARRIED = 30  # Options record bytes the settings sector's calibration carries.
# The staging area: the last 16 KB of the sector before the copy sector, 96-byte slots holding an
# options record staged before a copy-sector erase (STGR) or a settings copy (SCPY).
STAGING_SIZE = 16384
STAGED_SLOT = 96
STGR = 0x52475453
STAGED_SIZE = OPTIONS_SIZE + 4
# Above any generation a module can have reached: flash endurance bounds them far below.
GENERATION_STEP = 0x100000
# Settings::Init's factory calibration: (scale, offset) per CV channel.
FACTORY = [(-2.0, 1.0), (-2.0, 1.0), (-120.0, 60.0), (-3.2, 1.6), (-3.2, 1.6), (-3.2, 1.6)]
FACTORY_BYTES = b"".join(struct.pack("<ff", *pair) for pair in FACTORY)


def checksum(data):
    return (sum(data) & 0xffff) ^ 0xffff


def chunk(tag, data):
    return struct.pack("<IHH", tag, len(data), checksum(data)) + data


def read_chunk(sector, address, tag, size):
    header_tag, header_size, header_checksum = struct.unpack_from("<IHH", sector, address)
    data = sector[address + 8:address + 8 + size]
    if header_tag != tag or header_size != size or checksum(data) != header_checksum:
        return None
    return data


def check_sector_size(sector):
    if len(sector) != SECTOR_SIZE:
        raise ValueError("a dump is %d bytes, not %d" % (len(sector), SECTOR_SIZE))


def trailer(calibration, marker):
    """This firmware's fields in a calibration's padding, or None without its marker."""
    if calibration is None:
        return None
    fields = struct.unpack_from("<H30s24sIIH", calibration, 48)
    return fields if fields[5] == marker else None


def strip(calibration):
    """The calibration as the firmware hands it out: its padding cleared."""
    return calibration[:48] + bytes(72)


def read_calibration(sector):
    check_sector_size(sector)
    calibration = read_chunk(sector, 0, CALI, CALI_SIZE)
    if calibration is None:
        raise ValueError("no valid calibration record")
    return strip(calibration)


def read_state(sector, mirror=None, staging=None):
    """The newest settings, as the firmware picks them from a settings sector and its copy sector."""
    check_sector_size(sector)
    state = None
    address = CALI_CHUNK
    while address + STATE_CHUNK <= SECTOR_SIZE:
        record = read_chunk(sector, address, STAT, STATE_SIZE)
        if record is None:
            break
        state = record
        address += STATE_CHUNK
    calibration = read_chunk(sector, 0, CALI, CALI_SIZE)
    marked = trailer(calibration, SECTOR_MARKER)
    if state is None and marked:
        state = marked[2]
    copy = newest_copy(mirror) if mirror else None
    staged = staged_items(staging)[1] if staging else None
    if staged and (copy is None or staged[1] > copy[1]):
        copy = staged
    if copy:
        first = read_chunk(sector, CALI_CHUNK, STAT, STATE_SIZE)
        if calibration is None:
            in_sector = first is not None and first == copy[0] and (
                checksum(first) != copy[3] or count_states(sector) > copy[4])
        elif marked:
            in_sector = marked[3] >= copy[1]
        else:
            first = read_chunk(sector, CALI_CHUNK, STAT, STATE_SIZE)
            in_sector = state is not None and (zlib.crc32(sector[:CALI_CHUNK]) != copy[2] or
                                               checksum(first) != copy[3])
        if not in_sector:
            state = copy[0]
    if state is None:
        raise ValueError("no valid settings record")
    return state


def blank(sector, address):
    return sector[address:address + SLOT] == b"\xff" * SLOT


def count_states(sector):
    count = 0
    while CALI_CHUNK + (count + 1) * STATE_CHUNK <= SECTOR_SIZE and read_chunk(
            sector, CALI_CHUNK + count * STATE_CHUNK, STAT, STATE_SIZE) is not None:
        count += 1
    return count


def newest_copy(mirror):
    """The settings copy with the highest generation in a copy sector, (State, generation, CRC):
    the copies fill the slots down from the last."""
    if read_chunk(mirror, 0, CALI, CALI_SIZE) is None:
        return None
    newest = None
    for address in range(SECTOR_SIZE - SLOT, CALI_CHUNK - 1, -SLOT):
        if blank(mirror, address):
            break
        data = read_chunk(mirror, address, SCPY, COPY_SIZE)
        if data is not None:
            copy = (data[:24],) + struct.unpack_from("<IIHH", data, 24)
            if newest is None or copy[1] > newest[1]:
                newest = copy
    return newest


def parse(sector):
    """Returns the calibration and the latest settings, as the firmware loads them."""
    return read_calibration(sector), read_state(sector)


def usable(calibration):
    """Within 25% of the factory values, as Settings::CalibrationPlausible checks; NaN fails."""
    for i, (scale, offset) in enumerate(FACTORY):
        s, o = struct.unpack_from("<ff", calibration, 8 * i)
        if not (abs(s / scale - 1.0) <= 0.25 and abs(o / offset - 1.0) <= 0.25):
            return False
    return True


def sane(calibration):
    """What a calibration out of range must be to load, as Settings::CalibrationSane checks the bits:
    no zero, subnormal, infinite or NaN scale, no infinite or NaN offset."""
    exponents = [(bits >> 23) & 0xff for bits in struct.unpack_from("<12I", calibration)]
    return (all(exponent not in (0, 0xff) for exponent in exponents[0::2]) and
            all(exponent != 0xff for exponent in exponents[1::2]))


def known_padding(calibration):
    """Beside one out of range, the firmware reads only a record with stock's padding or its own."""
    marker = struct.unpack_from("<H", calibration, 112)[0]
    return not any(calibration[48:]) or marker in (SECTOR_MARKER, MIRROR_MARKER)


def booted(calibration, copy):
    """Of the two sectors' calibration records (None: none valid), the one the firmware starts with;
    None where it locks storage."""
    factory = calibration is not None and calibration.startswith(FACTORY_BYTES)
    if calibration and usable(calibration) and not factory:
        return calibration
    if copy and usable(copy) and not (factory and copy.startswith(FACTORY_BYTES)):
        return copy
    if factory:
        return calibration
    if copy and not known_padding(copy):
        return None
    if calibration is None:
        return copy if copy and sane(copy) else None
    same = copy is None or copy[:48] == calibration[:48]
    return calibration if sane(calibration) and same else None


def carried(fields):
    record = fields[1] + b"\xff" * (OPTIONS_SIZE - CARRIED)
    return record if checksum(record) == fields[0] else None


def staged_items(staging):
    """The newest staged options record (record, generation) and settings copy in a staging dump."""
    if len(staging) != STAGING_SIZE:
        raise ValueError("a staging dump is %d bytes, not %d" % (len(staging), STAGING_SIZE))
    record = copy = None
    for address in range(0, STAGING_SIZE - STAGED_SLOT + 1, STAGED_SLOT):
        data = read_chunk(staging, address, STGR, STAGED_SIZE)
        if data is not None:
            generation = struct.unpack_from("<I", data, OPTIONS_SIZE)[0]
            if record is None or generation >= record[1]:
                record = (data[:OPTIONS_SIZE], generation)
            continue
        data = read_chunk(staging, address, SCPY, COPY_SIZE)
        if data is not None:
            item = (data[:24],) + struct.unpack_from("<IIHH", data, 24)
            if copy is None or item[1] >= copy[1]:
                copy = item
    return record, copy


def options(sector, settings=None, staging=None):
    """The newest options record of a calibration copy sector dump, read with the settings sector
    dump (and staging dump) of the same moment as the firmware reads them."""
    if len(sector) != SECTOR_SIZE:
        raise ValueError("a dump is %d bytes, not %d" % (len(sector), SECTOR_SIZE))
    marked = trailer(read_chunk(settings, 0, CALI, CALI_SIZE), SECTOR_MARKER) if settings else None
    mirror_calibration = read_chunk(sector, 0, CALI, CALI_SIZE)
    mirror_fields = trailer(mirror_calibration, MIRROR_MARKER) if mirror_calibration else None
    generation = mirror_fields[3] if mirror_fields else 0
    # The records fill the slots up from the first, read until an invalid one.
    latest = None
    if mirror_calibration is not None:
        for address in range(CALI_CHUNK, SECTOR_SIZE - SLOT + 1, SLOT):
            record = read_chunk(sector, address, DRZL, OPTIONS_SIZE)
            if record is None:
                break
            latest = record
    staged = staged_items(staging)[0] if staging else None
    # A staged record no rewrite of either sector has followed.
    if staged and (staged[1] > generation or (staged[1] == generation and latest is None)) and (
            not marked or staged[1] > max(marked[3], marked[4])):
        return staged[0]
    if mirror_calibration is not None and (not marked or generation >= marked[4]) and latest:
        return latest
    return carried(marked) if marked else None


def generation(*dumps):
    """Above every generation in the dumps, and any a module may hold beyond them."""
    highest = 0
    for dump in dumps:
        if not dump:
            continue
        calibration = read_chunk(dump, 0, CALI, CALI_SIZE)
        for marker in (SECTOR_MARKER, MIRROR_MARKER):
            fields = trailer(calibration, marker)
            if fields:
                highest = max(highest, fields[3], fields[4] if marker == SECTOR_MARKER else 0)
        copy = newest_copy(dump) if len(dump) == SECTOR_SIZE else None
        if copy:
            highest = max(highest, copy[1])
        if len(dump) == STAGING_SIZE:
            for item in staged_items(dump):
                if item:
                    highest = max(highest, item[1])
    return highest + GENERATION_STEP


def build_mirror(calibration, record, mirror_generation):
    """The copy sector image: only the records, so later saves land on erased flash."""
    padding = b"\xff" * 56 + struct.pack("<IIH", mirror_generation, 0xffffffff, MIRROR_MARKER) + \
        b"\xff" * 6
    return chunk(CALI, calibration[:48] + padding) + (chunk(DRZL, record) if record else b"")


def build(calibration, state, record=None, sector_generation=1, mirror_generation=0):
    """The settings sector image: its calibration carries the settings and the options record."""
    canonical = record[:CARRIED] + b"\xff" * (OPTIONS_SIZE - CARRIED) if record else None
    padding = struct.pack("<H", checksum(canonical) if canonical else 0xffff)
    padding += canonical[:CARRIED] if canonical else b"\xff" * CARRIED
    padding += state + struct.pack("<IIH", sector_generation, mirror_generation, SECTOR_MARKER)
    padding += b"\xff" * 6
    return chunk(CALI, calibration[:48] + padding) + chunk(STAT, state)


def erased(image):
    """The sector after the restore command: the image, the rest erased."""
    return image + b"\xff" * (SECTOR_SIZE - len(image))


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--calibration", required=True, help="dump to take the calibration from")
    parser.add_argument("--keep-calibration", action="store_true",
                        help="never take the copy's calibration instead, as when running again after a cut")
    parser.add_argument("--settings", required=True, help="dump to take the settings from")
    parser.add_argument("--calibration-copy", help="current calibration copy sector dump")
    parser.add_argument("--options", help="calibration copy sector dump to take the options from")
    parser.add_argument("--staging", help="staging area dump (16 KB at 0x081BC000) taken with --options")
    parser.add_argument("--staging-now", help="the staging area as it is now")
    parser.add_argument("--now", help="the settings sector as it is now")
    parser.add_argument("--mirror-out", help="calibration copy sector image to write (must not exist)")
    parser.add_argument("out", help="image to write (must not exist)")
    args = parser.parse_args(argv)
    if (args.now is None) != (args.mirror_out is None) or (
            (args.options or args.calibration_copy) and not args.mirror_out):
        raise ValueError("--mirror-out needs --now, and copy-sector inputs need --mirror-out")
    for name in (args.out, args.mirror_out):
        if name and os.path.exists(name):
            raise ValueError("%s exists" % name)
    calibration_source = args.calibration
    with open(calibration_source, "rb") as f:
        calibration_dump = f.read()
    check_sector_size(calibration_dump)
    calibration = read_chunk(calibration_dump, 0, CALI, CALI_SIZE)
    now = current = None
    if args.now:
        with open(args.now, "rb") as f:
            now = f.read()
        check_sector_size(now)
        current = read_chunk(now, 0, CALI, CALI_SIZE)
    # A backup of the same bytes is still the one asked for, if the module can use it.
    live = calibration_dump == now and (
        os.path.samefile(calibration_source, args.now) or not (calibration and sane(calibration)))
    unusable_live = live and (calibration is None or not usable(calibration))
    factory_live = current and current.startswith(FACTORY_BYTES) and (
        calibration and calibration.startswith(FACTORY_BYTES))
    if (unusable_live or factory_live) and not args.keep_calibration:
        if not args.calibration_copy:
            raise ValueError("supply the current --calibration-copy to recover the live calibration")
        with open(args.calibration_copy, "rb") as f:
            source = f.read()
        check_sector_size(source)
        copy = read_chunk(source, 0, CALI, CALI_SIZE)
        chosen = booted(calibration, copy)
        if chosen is None and (calibration or copy):
            raise ValueError("the module locks on these two sectors: take the calibration from a backup")
        if chosen is not calibration:
            calibration, calibration_source = chosen, args.calibration_copy
    if calibration is None:
        raise ValueError("no valid calibration record")
    calibration = strip(calibration)
    with open(args.settings, "rb") as f:
        settings_dump = f.read()
    check_sector_size(settings_dump)
    options_dump = copy_dump = None
    if args.options:
        with open(args.options, "rb") as f:
            options_dump = f.read()
        check_sector_size(options_dump)
    if args.calibration_copy:
        with open(args.calibration_copy, "rb") as f:
            copy_dump = f.read()
        check_sector_size(copy_dump)
    staging_dump = staging_now = None
    if args.staging:
        with open(args.staging, "rb") as f:
            staging_dump = f.read()
    if args.staging_now:
        with open(args.staging_now, "rb") as f:
            staging_now = f.read()
    state = read_state(settings_dump, options_dump, staging_dump)
    if not usable(calibration) and not sane(calibration):
        raise ValueError("the calibration isn't usable")
    if not usable(calibration) and not args.mirror_out:
        raise ValueError("a calibration more than 25% from the factory values needs both images: "
                         "add --now and --mirror-out")
    if args.mirror_out and not copy_dump and not (
            usable(calibration) and (current is None or usable(current) or not sane(current))):
        raise ValueError("supply the current --calibration-copy: with a calibration more than 25% from "
                         "the factory values, it decides the write order")
    # Above the live sectors' generations too: nothing left in them stays newer.
    base = generation(calibration_dump, settings_dump, options_dump, now, copy_dump, staging_dump,
                      staging_now)
    record = options(options_dump, settings_dump, staging_dump) if options_dump else None
    # Settings only: the copy sector's journal still counts (mirror generation 0).
    image = build(calibration, state, record, base + 1, base + 2 if args.mirror_out else 0)
    if parse(erased(image)) != (calibration, state):
        raise ValueError("the image does not read back")
    if args.mirror_out:
        mirror = build_mirror(calibration, record, base + 2)
        if strip(read_chunk(erased(mirror), 0, CALI, CALI_SIZE)) != calibration or \
                options(erased(mirror), erased(image)) != record or \
                read_state(erased(image), erased(mirror)) != state:
            raise ValueError("the copy image does not read back")
        with open(args.mirror_out, "xb") as f:
            f.write(mirror)
    with open(args.out, "xb") as f:
        f.write(image)
    pitch_scale, pitch_offset = struct.unpack_from("<ff", calibration, 2 * 8)  # CV_ADC_CHANNEL_PITCH
    print("calibration from %s (PITCH scale %.4f, offset %.4f)" % (
            calibration_source, pitch_scale, pitch_offset))
    print("settings from %s" % args.settings)
    print("wrote %s" % args.out)
    if args.mirror_out:
        print("options from %s" % (args.options if record else "none: the profile's defaults"))
        print("wrote %s" % args.mirror_out)
        # The copy goes first only if the module starts with the settings sector's calibration.
        # Factory values cannot protect a measured copy in the mirror.
        copy = read_chunk(copy_dump, 0, CALI, CALI_SIZE) if copy_dump else None
        restored = read_chunk(image, 0, CALI, CALI_SIZE)
        if current and not current.startswith(FACTORY_BYTES) and booted(current, copy) is current:
            between = booted(current, read_chunk(mirror, 0, CALI, CALI_SIZE))
            order = [(args.mirror_out, "0x081C0000"), (args.out, "0x081E0000")]
        else:
            between = booted(restored, copy)
            order = [(args.out, "0x081E0000"), (args.mirror_out, "0x081C0000")]
        for step, (name, address) in enumerate(order, 1):
            print("write %d: %s at %s" % (step, name, address))
        print("write both before the module starts. If it has started, or a write was cut, dump the sectors "
              "again for --now, --calibration-copy and --staging-now, and run this with the other inputs as "
              "they are and --calibration %s --keep-calibration" % calibration_source)
        if between is None:
            print("started after write 1 alone, the module locks storage and shows the damaged-settings "
                  "warning: don't hold SEED, which would reset the calibration")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, ValueError) as error:
        print("settings_sector.py: %s" % error, file=sys.stderr)
        sys.exit(1)
