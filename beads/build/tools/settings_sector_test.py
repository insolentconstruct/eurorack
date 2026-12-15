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
    """A module's own calibration, within 25% of the factory values."""
    seed *= 0.4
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
    # Stock reads the calibration chunk whole; this firmware's snapshot sits in its padding.
    return (fields["loaded"] == "1", ss.strip(bytes.fromhex(fields["calibration"])),
            bytes.fromhex(fields["settings"]))


def mirror_dump(cali, records):
    """A calibration copy sector: the calibration, then options records one after another."""
    data = ss.chunk(ss.CALI, cali)
    for r in records:
        data += ss.chunk(ss.DRZL, r)
    return data + b"\xff" * (ss.SECTOR_SIZE - len(data))


def record(seed):
    """An options record of layout version 1, its values within their counts."""
    return bytes([1, 0, 255, 255]) + struct.pack("<I", 0) + \
        bytes((seed + i) & 1 for i in range(16)) + b"\xff" * 32


def load_both(settings_image, mirror_image, directory):
    paths = []
    for name, data in (("s15.bin", settings_image), ("s14.bin", mirror_image)):
        path = Path(directory) / name
        path.write_bytes(data)
        paths.append(str(path))
    lines = subprocess.check_output([CHECK] + paths, text=True).split("\n")
    fields = dict(line.split(" ", 1) for line in lines if line)
    return (fields["locked"] == "0", fields["record"] == "1",
            bytes.fromhex(fields["calibration"]), bytes.fromhex(fields["settings"]),
            bytes.fromhex(fields["options"]))


def start(settings_image, mirror_image, directory):
    """The settings sector, the copy sector and the staging area after the module starts on these."""
    paths = [str(Path(directory) / name) for name in ("b15.bin", "b14.bin", "a15.bin", "a14.bin", "a13.bin")]
    for path, data in zip(paths, (settings_image, mirror_image)):
        Path(path).write_bytes(data)
    subprocess.check_output([CHECK] + paths)
    return [Path(path).read_bytes() for path in paths[2:]]


def run_mirror(directory, cali_dump, settings_dump, options_dump, now_dump, copy_dump=None,
               staging_now=None, keep=False):
    paths = {}
    for name, data in (("cal", cali_dump), ("set", settings_dump),
                       ("opt", options_dump), ("now", now_dump), ("live-copy", copy_dump),
                       ("staging-now", staging_now)):
        if data is not None:
            path = Path(directory) / (name + ".bin")
            path.write_bytes(data)
            paths[name] = str(path)
    out = Path(directory) / "out.bin"
    mirror = Path(directory) / "mirror.bin"
    for path in (out, mirror):
        if path.exists():
            path.unlink()
    command = [sys.executable, str(Path(__file__).parent / "settings_sector.py"),
               "--calibration", paths["cal"], "--settings", paths["set"]]
    if "opt" in paths:
        command += ["--options", paths["opt"]]
    if "now" in paths:
        command += ["--now", paths["now"], "--mirror-out", str(mirror)]
    if "live-copy" in paths:
        command += ["--calibration-copy", paths["live-copy"]]
    if keep:
        command += ["--keep-calibration"]
    if "staging-now" in paths:
        command += ["--staging-now", paths["staging-now"]]
    result = subprocess.run(command + [str(out)], capture_output=True, text=True)
    return result, out, mirror


def run(directory, cali_dump, settings_dump):
    paths = []
    for name, data in (("cal.bin", cali_dump), ("set.bin", settings_dump)):
        path = Path(directory) / name
        path.write_bytes(data)
        paths.append(str(path))
    out = Path(directory) / "out.bin"
    if out.exists():
        out.unlink()
    result = subprocess.run(
        [sys.executable, str(Path(__file__).parent / "settings_sector.py"),
         "--calibration", paths[0], "--settings", paths[1], str(out)],
        capture_output=True, text=True)
    return result, out


with tempfile.TemporaryDirectory() as directory:
    backup = dump(calibration(0.5), [state(1), state(2), state(3)])
    now = dump(calibration(0.25), [state(4)] * 300)  # Many saves since.

    # The checker reads real dumps as the firmware does: the latest settings win.
    assert load(backup, directory) == (True, calibration(0.5), state(3))
    assert load(now, directory) == (True, calibration(0.25), state(4))

    # Calibration only, settings only, and both: each loads as chosen.
    for cali_dump, settings_dump, expected in (
            (backup, now, (calibration(0.5), state(4))),
            (now, backup, (calibration(0.25), state(3))),
            (backup, backup, (calibration(0.5), state(3)))):
        result, out = run(directory, cali_dump, settings_dump)
        assert result.returncode == 0, result.stderr
        image = out.read_bytes()
        # Only the two records: the rest of the sector stays erased, never programmed.
        assert len(image) == ss.CALI_CHUNK + ss.STATE_CHUNK
        assert load(ss.erased(image), directory) == (True,) + expected
        assert ss.parse(ss.erased(image)) == expected

    # Each input needs only the requested record.
    cali_only = dump(calibration(0.5), [])
    state_only = dump(calibration(0.5), [state(6)], cali_tag=ss.STAT)
    result, out = run(directory, cali_only, state_only)
    assert result.returncode == 0, result.stderr
    assert load(ss.erased(out.read_bytes()), directory) == (
        True, calibration(0.5), state(6))

    # A full sector: the last settings record wins.
    full = dump(calibration(0.5), [state(i) for i in range(4092)])
    assert ss.parse(full) == (calibration(0.5), state(4091))
    assert load(full, directory) == (True, calibration(0.5), state(4091))

    # Malformed sector sizes and damage to requested records are refused.
    bad_checksum = bytearray(backup)
    bad_checksum[8] ^= 1
    blank = b"\xff" * ss.SECTOR_SIZE
    for broken in (backup[:-1], blank, cali_only, state_only, bytes(bad_checksum)):
        if len(broken) == ss.SECTOR_SIZE:
            assert not load(broken, directory)[0]
    for broken in (backup[:-1], blank, state_only, bytes(bad_checksum)):
        result, out = run(directory, broken, now)
        assert result.returncode == 1 and not out.exists(), result
    for broken in (backup[:-1], blank, cali_only):
        result, out = run(directory, now, broken)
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

    # The calibration copy sector: the same calibration, then the latest options record, which
    # this firmware loads with both images; with no options dump, none (the profile's defaults).
    options_backup = mirror_dump(calibration(0.5), [record(1), record(2)])
    assert ss.options(options_backup) == record(2)
    assert ss.options(mirror_dump(calibration(0.5), [])) is None
    torn = bytearray(mirror_dump(calibration(0.5), [record(1), record(2)]))
    torn[ss.CALI_CHUNK + ss.OPTIONS_CHUNK + 12] ^= 1
    assert ss.options(bytes(torn)) == record(1)
    no_cali = bytearray(options_backup)
    no_cali[8] ^= 1
    assert ss.options(bytes(no_cali)) is None
    for opt, expected in ((options_backup, record(2)), (None, None)):
        result, out, mirror = run_mirror(directory, backup, backup, opt, now)
        assert result.returncode == 0, result.stderr
        assert len(mirror.read_bytes()) == ss.CALI_CHUNK + (ss.OPTIONS_CHUNK if expected else 0)
        unlocked, found, cali, settings, options = load_both(
            ss.erased(out.read_bytes()), ss.erased(mirror.read_bytes()), directory)
        # Stock bytes 2-9 as saved (media and the CV destination are clamped), zero after.
        assert unlocked and cali == calibration(0.5)
        assert settings[2:10] == state(3)[2:10] and settings[10:] == bytes(14)
        assert found == (expected is not None)
        assert expected is None or options == expected
        # A usable calibration in the settings sector now: the copy sector goes first.
        assert result.stdout.index("write 1: " + str(mirror)) < result.stdout.index("write 2: ")
    # No usable calibration in the settings sector now: it goes first, the copy untouched meanwhile.
    for damaged in (b"\xff" * ss.SECTOR_SIZE, dump(bytes(120), [])):
        result, out, mirror = run_mirror(directory, backup, backup, options_backup, damaged)
        assert result.returncode == 0, result.stderr
        assert "write 1: " + str(out) in result.stdout, result.stdout
    # Exact factory values cannot protect an older measured mirror.
    factory = b"".join(struct.pack("<ff", *pair) for pair in ss.FACTORY) + bytes(72)
    factory_now = dump(factory, [state(4)])
    result, out, mirror = run_mirror(directory, now, backup, options_backup, factory_now)
    assert result.returncode == 0, result.stderr
    assert "write 1: " + str(out) in result.stdout, result.stdout

    # A settings-only restore uses the live measured mirror, not old options.
    live_mirror = Path(directory) / "live-mirror.bin"
    live_mirror.write_bytes(mirror_dump(calibration(0.25), []))
    result, out, mirror = run_mirror(directory, factory_now, backup,
                                     options_backup, factory_now)
    assert result.returncode == 1 and not out.exists() and not mirror.exists()
    command = [sys.executable, str(Path(__file__).parent / "settings_sector.py"),
               "--calibration", str(Path(directory) / "cal.bin"),
               "--calibration-copy", str(live_mirror),
               "--settings", str(Path(directory) / "set.bin"),
               "--options", str(Path(directory) / "opt.bin"),
               "--now", str(Path(directory) / "now.bin"),
               "--mirror-out", str(mirror), str(out)]
    result = subprocess.run(command, capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    assert "write 1: " + str(out) in result.stdout, result.stdout
    assert load_both(ss.erased(out.read_bytes()), ss.erased(mirror.read_bytes()),
                     directory)[2] == calibration(0.25)
    assert ss.options(ss.erased(mirror.read_bytes())) == record(2)

    # Settings-only recovery also follows the mirror after live CALI damage.
    damaged_now = bytearray(now)
    damaged_now[8] ^= 1
    for source in ("cal.bin", "now.bin"):
        (Path(directory) / source).write_bytes(damaged_now)
    out.unlink()
    mirror.unlink()
    result = subprocess.run(command, capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    assert load(ss.erased(out.read_bytes()), directory) == (
        True, calibration(0.25), state(3))

    # A calibration no CV can use, an options dump without the copy image, or a copy image without
    # the sector as it is now: refused, nothing written.
    def with_pitch(scale, offset=60.0):
        return calibration(0.5)[:16] + struct.pack("<ff", scale, offset) + calibration(0.5)[24:]
    nan = float("nan")
    unusable = [dump(with_pitch(*pitch), [state(1)]) for pitch in (
        (0.0,), (1e-40,), (float("inf"),), (nan,), (-120.0, nan), (-120.0, float("inf")))]
    for args in [(wild, backup, options_backup, now) for wild in unusable] + [
            (backup, backup, options_backup, None)]:
        result, out, mirror = run_mirror(directory, *args)
        assert result.returncode == 1 and not out.exists() and not mirror.exists(), result

    # One out of range, as stock keeps it, needs both images, and loads from them.
    outside = with_pitch(-200.0)
    wild = dump(outside, [state(1)])
    result, out = run(directory, wild, backup)
    assert result.returncode == 1 and "--mirror-out" in result.stderr and not out.exists(), result
    other = dump(with_pitch(-201.0), [state(1)])
    marked = mirror_dump(ss.read_chunk(ss.build_mirror(with_pitch(-201.0), None, 1), 0, ss.CALI,
                                       ss.CALI_SIZE), [])
    in_range = mirror_dump(calibration(0.25), [])
    # The live copy is needed, then every live pair: the first write leaves the module on a live or
    # the restored calibration, as the firmware reads it, or locked where the tool says so.
    for cali_dump, live in ((wild, now), (wild, blank), (backup, other)):
        result, out, mirror = run_mirror(directory, cali_dump, backup, options_backup, live)
        assert result.returncode == 1 and "--calibration-copy" in result.stderr, result
        assert not out.exists() and not mirror.exists()
    for cali_dump, expected in ((wild, outside), (backup, calibration(0.5))):
        for live in (now, other, wild, factory_now, blank):
            for live_copy in (blank, in_range, marked, mirror_dump(with_pitch(-201.0), []),
                              mirror_dump(outside, []), mirror_dump(outside[:-1] + b"\x01", [])):
                before = load_both(live, live_copy, directory)
                result, out, mirror = run_mirror(
                    directory, cali_dump, backup, options_backup, live, live_copy)
                assert result.returncode == 0, result.stderr
                image, copy_image = ss.erased(out.read_bytes()), ss.erased(mirror.read_bytes())
                loaded = load_both(image, copy_image, directory)
                assert loaded[0] and loaded[2] == expected and loaded[4] == record(2), loaded
                copy_first = "write 1: " + str(mirror) in result.stdout
                # The sector the module starts with is never the first to be erased.
                if copy_first:
                    assert load_both(live, blank, directory)[2] == before[2], result
                elif before[0] and live != blank and live != factory_now:
                    assert load_both(blank, live_copy, directory)[2] == before[2], result
                between = load_both(live, copy_image, directory) if copy_first else \
                    load_both(image, live_copy, directory)
                assert ("locks storage" in result.stdout) == (not between[0]), (result, between)
                assert not between[0] or between[2] in (before[2], expected), between
                # The module starts between the writes, and may undo the first: from new dumps, the
                # restore completes, or is cut the same way again.
                pair = (live, copy_image) if copy_first else (image, live_copy)
                for _ in range(2):
                    now15, now14, now13 = start(pair[0], pair[1], directory)
                    result, out, mirror = run_mirror(
                        directory, cali_dump, backup, options_backup, now15, now14, now13)
                    assert result.returncode == 0, result.stderr
                    image, copy_image = ss.erased(out.read_bytes()), ss.erased(mirror.read_bytes())
                    loaded = load_both(image, copy_image, directory)
                    assert loaded[0] and loaded[2] == expected and loaded[4] == record(2), loaded
                    settled = start(image, copy_image, directory)
                    assert load_both(settled[0], settled[1], directory) == loaded
                    copy_first = "write 1: " + str(mirror) in result.stdout
                    pair = (now15, copy_image) if copy_first else (image, now14)
    # Calibration only, the first write cut after its erase: run again with the first files for the
    # settings and options, and the sectors as they are now for the order.
    for live_copy in (options_backup, blank):
        result, out, mirror = run_mirror(directory, wild, now, options_backup, now, live_copy)
        assert result.returncode == 0, result.stderr
        assert "write 1: " + str(mirror) in result.stdout, result.stdout
        assert "--calibration " + str(Path(directory) / "cal.bin") in result.stdout, result.stdout
        loaded = load_both(ss.erased(out.read_bytes()), ss.erased(mirror.read_bytes()), directory)
        assert loaded[0] and loaded[2] == outside and loaded[4] == record(2), loaded
    # A backup of factory values, the second write cut: run again, it is still the one restored.
    result, out, mirror = run_mirror(directory, factory_now, backup, options_backup, blank, in_range)
    assert result.returncode == 0 and "write 1: " + str(out) in result.stdout, result
    first = ss.erased(out.read_bytes())
    for keep, expected in ((True, factory), (False, calibration(0.25))):
        result, out, mirror = run_mirror(directory, factory_now, backup, options_backup, first, in_range,
                                         keep=keep)
        assert result.returncode == 0, result.stderr
        loaded = load_both(ss.erased(out.read_bytes()), ss.erased(mirror.read_bytes()), directory)
        assert loaded[0] and loaded[2] == expected, loaded
    # A dump cut short says nothing of the sector: refused.
    for short in range(2):
        sizes = [len(options_backup), ss.SECTOR_SIZE]
        sizes[short] = 128
        result, out, mirror = run_mirror(directory, backup, backup, options_backup[:sizes[0]], wild,
                                         blank[:sizes[1]])
        assert result.returncode == 1 and "a dump is 128 bytes" in result.stderr, result
        assert not out.exists() and not mirror.exists()
    # A settings-only restore keeps the live one unless the copy is in range or another.
    for primary, copied, expected, first in (
            (wild, blank, outside, "mirror.bin"), (wild, mirror_dump(outside, []), outside, "mirror.bin"),
            (wild, mirror_dump(calibration(0.25), []), calibration(0.25), "out.bin"),
            (blank, mirror_dump(outside, []), outside, "out.bin"),
            (wild, mirror_dump(with_pitch(-201.0), []), None, None),
            # Another firmware's padding: the module locks on it, so does the tool.
            (wild, mirror_dump(outside[:-1] + b"\x01", []), None, None),
            (blank, mirror_dump(outside[:-1] + b"\x01", []), None, None),
            (blank, blank, None, "no valid calibration record")):
        live_mirror.write_bytes(copied)
        for source, data in (("cal.bin", primary), ("now.bin", primary), ("set.bin", backup)):
            (Path(directory) / source).write_bytes(data)
        for path in (out, mirror):
            if path.exists():
                path.unlink()
        live_command = [str(Path(directory) / "now.bin") if arg == str(Path(directory) / "cal.bin") else arg
                        for arg in command]
        result = subprocess.run(live_command, capture_output=True, text=True)
        if expected is None:
            assert result.returncode == 1 and (first or "the module locks") in result.stderr, result
            assert not out.exists() and not mirror.exists()
            continue
        assert result.returncode == 0, result.stderr
        assert "write 1: " + str(Path(directory) / first) in result.stdout, result.stdout
        loaded = load_both(ss.erased(out.read_bytes()), ss.erased(mirror.read_bytes()), directory)
        assert loaded[0] and loaded[2] == expected, loaded

    # A record staged before a copy-sector erase that a cut interrupted: newer than the journal.
    staging = bytearray(b"\xff" * ss.STAGING_SIZE)
    staged = ss.chunk(ss.STGR, record(3) + struct.pack("<I", 5))
    staging[ss.STAGED_SLOT:ss.STAGED_SLOT + len(staged)] = staged
    staging = bytes(staging)
    assert ss.staged_items(staging)[0] == (record(3), 5)
    assert ss.options(options_backup, backup, staging) == record(3)
    assert ss.options(options_backup, backup) == record(2)
    # Once the copy sector is rewritten under a newer generation, the staged record is stale.
    newer = ss.build_mirror(calibration(0.5), record(4), 6)
    newer = newer + b"\xff" * (ss.SECTOR_SIZE - len(newer))
    assert ss.options(newer, backup, staging) == record(4)

    # Records fill the slots up, settings copies down from the last.
    copy = ss.chunk(ss.SCPY, state(5) + struct.pack("<IIHH", 7, 0, 0, 0)) + b"\xff" * 20
    older = ss.chunk(ss.SCPY, state(6) + struct.pack("<IIHH", 6, 0, 0, 0)) + b"\xff" * 20
    mixed = ss.chunk(ss.CALI, calibration(0.5)) + ss.chunk(ss.DRZL, record(1)) + \
        ss.chunk(ss.DRZL, record(2))
    mixed += b"\xff" * (ss.SECTOR_SIZE - 2 * ss.SLOT - len(mixed)) + copy + older
    assert ss.options(mixed) == record(2)
    assert ss.newest_copy(mixed)[0] == state(5)

    # Either write order, cut after the first image: the old or the restored values boot.
    live_mirror.write_bytes(mirror_dump(calibration(0.25), [record(1)]))
    for source, data in (("cal.bin", backup), ("set.bin", backup), ("opt.bin", options_backup),
                         ("now.bin", now)):
        (Path(directory) / source).write_bytes(data)
    for path in (out, mirror):
        if path.exists():
            path.unlink()
    result = subprocess.run(command, capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    restored = ss.erased(out.read_bytes())
    restored_mirror = ss.erased(mirror.read_bytes())
    old_mirror = live_mirror.read_bytes()
    loaded = load_both(restored, restored_mirror, directory)
    assert loaded[3][2:10] == state(3)[2:10] and loaded[4] == record(2), loaded
    for sector, copy_sector in ((restored, old_mirror), (now, restored_mirror)):
        unlocked, found, cali, settings, opts = load_both(sector, copy_sector, directory)
        assert unlocked and cali in (calibration(0.5), calibration(0.25))
        assert settings[2:10] in (state(3)[2:10], state(4)[2:10]), settings
        assert opts in (record(1), record(2)), opts

print("settings_sector_test: OK")
