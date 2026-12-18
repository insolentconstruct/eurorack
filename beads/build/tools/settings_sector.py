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
    settings_sector.py --calibration LIVE.bin --calibration-copy LIVE_COPY.bin
                       --settings SETTINGS.bin OUT.bin

Each input is a dump of the settings sector (0x081E0000, 128 KB) from the same module, as the
README's backup command makes. OUT holds the calibration record of the first and the latest settings
record of the second, laid out as stmlib's ChunkStorage writes them after erasing the sector. OUT is
only those two records (160 bytes): the README's restore command erases the whole sector and programs
just them, so the firmware's later saves land on erased flash, as after its own rewrite.
With --calibration-copy, supply the live primary and its mirror (0x081C0000) from the same module.
A measured mirror supplies calibration when the live primary is damaged or holds factory values.
"""

import argparse
import struct
import sys

SECTOR_SIZE = 0x20000
CALI = 0x494C4143
STAT = 0x54415453
CALI_SIZE = 120  # PersistentData: 6 calibration pairs, 72 bytes padding.
STATE_SIZE = 24  # State.
CALI_CHUNK = 128  # Header + data, rounded up to the 32-byte flash word.
STATE_CHUNK = 32
FACTORY_BYTES = struct.pack(
    "<12f", -2, 1, -2, 1, -120, 60, -3.2, 1.6, -3.2, 1.6, -3.2, 1.6)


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


def check_size(sector):
    if len(sector) != SECTOR_SIZE:
        raise ValueError("a dump is %d bytes, not %d" % (len(sector), SECTOR_SIZE))


def read_calibration(sector):
    check_size(sector)
    calibration = read_chunk(sector, 0, CALI, CALI_SIZE)
    if calibration is None:
        raise ValueError("no valid calibration record: the firmware would not read this dump")
    return calibration


def read_state(sector):
    check_size(sector)
    state = None
    address = CALI_CHUNK
    while address + STATE_CHUNK <= SECTOR_SIZE:
        record = read_chunk(sector, address, STAT, STATE_SIZE)
        if record is None:
            break
        state = record
        address += STATE_CHUNK
    if state is None:
        raise ValueError("no valid settings record: the firmware would not read this dump")
    return state


def parse(sector):
    """Returns the calibration and the latest settings, as the firmware loads them."""
    return read_calibration(sector), read_state(sector)


def usable_for_tuneup(calibration):
    """Whether Tuneup can use a calibration: the firmware's test, on the bits.

    A scale that is zero, subnormal, infinite or NaN is refused, and an offset that is infinite or NaN.
    A subnormal offset counts as zero, which is accepted.
    """
    exponents = [(bits >> 23) & 0xff for bits in struct.unpack_from("<12I", calibration)]
    return (all(exponent not in (0, 0xff) for exponent in exponents[0::2])
            and all(exponent != 0xff for exponent in exponents[1::2]))


def plausible_for_tuneup(calibration):
    factory = struct.unpack("<12f", FACTORY_BYTES)
    values = struct.unpack_from("<12f", calibration)
    for value, reference in zip(values, factory):
        ratio = value / reference
        if not 0.5 <= ratio <= 1.5:
            return False
        ratio, = struct.unpack("<f", struct.pack("<f", ratio))
        if not 0.75 <= ratio <= 1.25:
            return False
    return True


def known_calibration_padding(padding):
    return (padding == bytes(72)
            or (padding[64:66] in (b"AS", b"MB") and padding[66:] == b"\xff" * 6))


def same_stored_calibration(primary, mirror):
    values = len(FACTORY_BYTES)
    return (primary == mirror
            or (primary[:values] == mirror[:values]
                and known_calibration_padding(primary[values:])
                and known_calibration_padding(mirror[values:])))


def locks_tuneup(calibration, copy):
    """Whether Tuneup locks storage with this calibration beside this mirror record (None: none valid)."""
    if plausible_for_tuneup(calibration) or (copy and plausible_for_tuneup(copy)):
        return False
    return (not usable_for_tuneup(calibration)
            or (copy is not None and not same_stored_calibration(calibration, copy)))


def build(calibration, state):
    return chunk(CALI, calibration) + chunk(STAT, state)


def erased(image):
    """The sector after the restore command: the image, the rest erased."""
    return image + b"\xff" * (SECTOR_SIZE - len(image))


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--calibration", required=True, help="dump to take the calibration from")
    parser.add_argument("--calibration-copy", help="live mirror dump paired with the live primary")
    parser.add_argument("--settings", required=True, help="dump to take the settings from")
    parser.add_argument("out", help="image to write (must not exist)")
    args = parser.parse_args(argv)
    calibration_source = args.calibration
    with open(calibration_source, "rb") as f:
        primary = f.read()
    calibration = None
    copy = None
    if args.calibration_copy:
        check_size(primary)
        with open(args.calibration_copy, "rb") as f:
            mirror = f.read()
        check_size(mirror)
        copy = read_chunk(mirror, 0, CALI, CALI_SIZE)
        calibration = read_chunk(primary, 0, CALI, CALI_SIZE)
        primary_factory = (calibration is not None
                           and calibration.startswith(FACTORY_BYTES))
        if (calibration is None or not plausible_for_tuneup(calibration)
                or primary_factory):
            if (copy and (plausible_for_tuneup(copy)
                          or (calibration is None and usable_for_tuneup(copy)))
                    and (not primary_factory or not copy.startswith(FACTORY_BYTES))):
                calibration = copy
                calibration_source = args.calibration_copy
    if calibration is None:
        calibration = read_calibration(primary)
    if args.calibration_copy and locks_tuneup(calibration, copy):
        raise ValueError(
            "Tuneup would lock storage: the calibration is %s. Nothing was written" % (
                "outside its range and the mirror holds a different record"
                if usable_for_tuneup(calibration)
                else "valid but not usable, which needs a mirror in range"))
    with open(args.settings, "rb") as f:
        state = read_state(f.read())
    image = build(calibration, state)
    if parse(erased(image)) != (calibration, state):
        raise ValueError("the image does not read back")
    with open(args.out, "xb") as f:
        f.write(image)
    pitch_scale, pitch_offset = struct.unpack_from("<ff", calibration, 2 * 8)  # CV_ADC_CHANNEL_PITCH
    print("calibration from %s (PITCH scale %.4f, offset %.4f)" % (
            calibration_source, pitch_scale, pitch_offset))
    print("settings from %s" % args.settings)
    if not usable_for_tuneup(calibration):
        print("settings_sector.py: calibration is outside the Tuneup range. "
              "It isn't usable either: Tuneup needs a mirror in range or enters storage recovery.", file=sys.stderr)
    elif not plausible_for_tuneup(calibration) and not args.calibration_copy:
        print("settings_sector.py: calibration is outside the Tuneup range. "
              "Tuneup uses it only if the mirror holds no valid calibration record or the same one; "
              "pass --calibration-copy to check.", file=sys.stderr)
    print("wrote %s" % args.out)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, ValueError) as error:
        print("settings_sector.py: %s" % error, file=sys.stderr)
        sys.exit(1)
