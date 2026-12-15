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
"""Check settings_sector.py against stmlib's ChunkStorage, as the firmware loads the sector."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).parent))
import settings_sector as ss

CHECK = "./build/settings_sector_check"


def calibration(seed):
    pairs = [(-2.0 + seed, 1.0), (-2.0, 1.0 + seed), (-120.0 + seed, 60.0),
             (-3.2, 1.6), (-3.2, 1.6 - seed), (-3.2, 1.6)]
    return b"".join(struct.pack("<ff", s, o) for s, o in pairs) + bytes(72)


def state(seed):
    return bytes((seed * 7 + i * 13) & 0xff for i in range(24))


def dump(cali, states, cali_tag=ss.CALI):
    """A sector as the firmware leaves it: the calibration, then settings saved one after another."""
    data = struct.pack("<IHH", cali_tag, len(cali), ss.checksum(cali)) + cali
    for s in states:
        data += ss.chunk(ss.STAT, s)
    return data + b"\xff" * (ss.SECTOR_SIZE - len(data))


def load(image, directory):
    path = Path(directory) / "load.bin"
    path.write_bytes(image)
    lines = subprocess.check_output([CHECK, str(path)], text=True).split("\n")
    fields = dict(line.split(" ", 1) for line in lines if line)
    return (fields["loaded"] == "1", bytes.fromhex(fields["calibration"]),
            bytes.fromhex(fields["settings"]))


def run(directory, cali_dump, settings_dump, live_mirror=None):
    paths = []
    for name, data in (("cal.bin", cali_dump), ("set.bin", settings_dump)):
        path = Path(directory) / name
        path.write_bytes(data)
        paths.append(str(path))
    out = Path(directory) / "out.bin"
    if out.exists():
        out.unlink()
    command = [sys.executable, str(Path(__file__).parent / "settings_sector.py"),
               "--calibration", paths[0], "--settings", paths[1]]
    if live_mirror is not None:
        path = Path(directory) / "mirror.bin"
        path.write_bytes(live_mirror)
        command.extend(("--calibration-copy", str(path)))
    result = subprocess.run(command + [str(out)], capture_output=True, text=True)
    return result, out


with tempfile.TemporaryDirectory() as directory:
    backup = dump(calibration(0.5), [state(1), state(2), state(3)])
    now = dump(calibration(0.25), [state(4)] * 300)  # Many saves since.

    # The checker reads real dumps as the firmware does: the latest settings win.
    assert load(backup, directory) == (True, calibration(0.5), state(3))
    assert load(now, directory) == (True, calibration(0.25), state(4))

    cali_only = dump(calibration(0.5), [])
    states_only = dump(calibration(0.25), [state(1), state(4)], cali_tag=ss.STAT)

    # Calibration only, settings only, and both: each loads as chosen.
    for cali_dump, settings_dump, expected in (
            (backup, now, (calibration(0.5), state(4))),
            (cali_only, states_only, (calibration(0.5), state(4))),
            (now, backup, (calibration(0.25), state(3))),
            (backup, backup, (calibration(0.5), state(3)))):
        result, out = run(directory, cali_dump, settings_dump)
        assert result.returncode == 0, result.stderr
        image = out.read_bytes()
        # Only the two records: the rest of the sector stays erased, never programmed.
        assert len(image) == ss.CALI_CHUNK + ss.STATE_CHUNK
        assert load(ss.erased(image), directory) == (True,) + expected
        assert ss.parse(ss.erased(image)) == expected

    # A full sector: the last settings record wins.
    full = dump(calibration(0.5), [state(i) for i in range(4092)])
    assert ss.parse(full) == (calibration(0.5), state(4091))
    assert load(full, directory) == (True, calibration(0.5), state(4091))

    # Refuse dumps that lack the requested record or are the wrong size.
    bad_checksum = bytearray(backup)
    bad_checksum[8] ^= 1
    blank = b"\xff" * ss.SECTOR_SIZE
    for cali_dump, settings_dump in (
            (backup[:-1], now), (backup, now[:-1]), (states_only, now),
            (backup, cali_only), (bytes(bad_checksum), now),
            (blank, now), (backup, blank)):
        result, out = run(directory, cali_dump, settings_dump)
        assert result.returncode == 1 and not out.exists(), result

    # Keep the stock restore usable and flag calibration that Tuneup rejects.
    for outlier in (float("nan"), 3.4028234663852886e38):
        wild = bytearray(calibration(0.5))
        struct.pack_into("<f", wild, 4, outlier)
        result, out = run(directory, dump(wild, []), now)
        assert result.returncode == 0 and "outside the Tuneup range" in result.stderr
        assert load(ss.erased(out.read_bytes()), directory) == (True, bytes(wild), state(4))

    # A settings-only restore keeps the measured calibration from the live mirror.
    live_mirror = dump(calibration(0.25), [])
    factory = dump(calibration(0), [])
    implausible = dump(calibration(0.5), [])
    for primary in (factory, bytes(bad_checksum), implausible):
        result, out = run(directory, primary, backup, live_mirror)
        assert result.returncode == 0 and "mirror.bin" in result.stdout, result
        assert load(ss.erased(out.read_bytes()), directory) == (
            True, calibration(0.25), state(3))

    result, out = run(directory, now, backup, dump(calibration(0.125), []))
    assert result.returncode == 0, result.stderr
    assert load(ss.erased(out.read_bytes()), directory) == (
        True, calibration(0.25), state(3))

    for primary in (bytes(bad_checksum), implausible):
        result, out = run(directory, primary, backup, factory)
        assert result.returncode == 0 and "mirror.bin" in result.stdout, result
        assert load(ss.erased(out.read_bytes()), directory) == (
            True, calibration(0), state(3))

    # Out of range, the mirror's is taken only for a lost primary.
    result, out = run(directory, bytes(bad_checksum), backup, implausible)
    assert result.returncode == 0 and "mirror.bin" in result.stdout, result
    assert not result.stderr, result
    assert load(ss.erased(out.read_bytes()), directory) == (
        True, calibration(0.5), state(3))
    # A primary out of range is restored beside no valid record or the same one.
    for mirror in (blank, bytes(bad_checksum), implausible):
        result, out = run(directory, implausible, backup, mirror)
        assert result.returncode == 0 and "cal.bin" in result.stdout, result
        assert not result.stderr and out.exists(), result
    result, out = run(directory, implausible, backup)
    assert result.returncode == 0 and "--calibration-copy to check" in result.stderr, result
    # A checksummed Drizzlet mirror with the same calibration is safe to keep.
    marked = bytearray(calibration(0.5))
    marked[48:] = b"\xff" * 72
    struct.pack_into("<I", marked, 108, 2)
    marked[112:114] = b"MB"
    result, out = run(directory, implausible, backup, dump(marked, []))
    assert result.returncode == 0 and "cal.bin" in result.stdout, result
    assert load(ss.erased(out.read_bytes()), directory) == (
        True, calibration(0.5), state(3))
    for offset in (0, 112, 114):
        different = bytearray(marked)
        different[offset] ^= 1
        result, out = run(directory, implausible, backup, dump(different, []))
        assert result.returncode == 1 and not out.exists(), result
    result, out = run(directory, implausible, backup, dump(marked, [])[:-1])
    assert result.returncode == 1 and "a dump is" in result.stderr and not out.exists(), result

    # Refused where Tuneup would lock: another record, if only its padding
    # differs, or a primary no CV can use.
    padded = bytearray(calibration(0.5))
    padded[-1] ^= 0x5a
    zero_scale = bytearray(calibration(0.25))
    struct.pack_into("<f", zero_scale, 0, 0.0)
    for primary, message in ((calibration(0.75), "a different record"),
                             (padded, "a different record"), (zero_scale, "needs a mirror in range")):
        result, out = run(directory, dump(bytes(primary), []), backup, implausible)
        assert result.returncode == 1 and not out.exists(), result
        assert "would lock storage" in result.stderr and message in result.stderr, result

    result, out = run(directory, dump(bytes(zero_scale), []), backup)
    assert result.returncode == 0 and "needs a mirror in range" in result.stderr, result
    # The same record is usable in the mirror, but only for a lost primary.
    assert ss.usable_for_tuneup(calibration(0.5)) and not ss.plausible_for_tuneup(calibration(0.5))
    # The same bits as TestStoredCalibrationBits in storage_test.cc.
    for bits, scale_ok, offset_ok in (
            (0x00000000, False, True), (0x00000001, False, True),
            (0x007fffff, False, True), (0x00800000, True, True),
            (0x7f7fffff, True, True), (0x7f800000, False, False),
            (0x7f800001, False, False), (0x7fc00000, False, False)):
        for sign in (0, 0x80000000):
            for field, usable in ((0, scale_ok), (4, offset_ok)):
                record = bytearray(calibration(0.25))
                struct.pack_into("<I", record, field, bits | sign)
                assert ss.usable_for_tuneup(record) == usable, (hex(bits | sign), field)
                result, out = run(directory, dump(bytes(record), []), backup, blank)
                assert result.returncode == (not usable) and out.exists() == usable, result
                assert usable or "not usable" in result.stderr, result

    result, out = run(directory, bytes(bad_checksum), backup, blank)
    assert result.returncode == 1 and not out.exists(), result

    # An existing output is never overwritten.
    result, out = run(directory, backup, now)
    assert result.returncode == 0
    second = subprocess.run(
        [sys.executable, str(Path(__file__).parent / "settings_sector.py"),
         "--calibration", str(Path(directory) / "cal.bin"),
         "--settings", str(Path(directory) / "set.bin"), str(out)],
        capture_output=True, text=True)
    assert second.returncode == 1 and "exists" in second.stderr, second

print("settings_sector_test: OK")
