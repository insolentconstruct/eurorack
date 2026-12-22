#!/usr/bin/env python3
"""decode.py result.bin: one tab-separated line per row of the Seed3 probe."""
import struct
import sys

GROUPS = {1: "setup", 2: "panel", 3: "stress32", 4: "six", 5: "voice",
          6: "switch", 7: "speech", 8: "voice+grains", 9: "switch+grains",
          10: "two+grains", 11: "rings", 12: "rings+grains", 13: "alias"}


def main(path):
    with open(path, "rb") as f:
        data = f.read()
    rows = [struct.unpack_from("<8I", data, i) for i in range(0, len(data), 32)]
    head = rows[0]
    if head[0] != 0x48454144:
        sys.exit("no header row")
    print("# clock ratio %.3f CFGR %08x CCR %08x ACR %08x FPSCR %08x ID %08x"
          % (head[1] / 1000, head[2], head[3], head[4], head[6], head[7]))
    print("group\tmodel\tvariant\tquality\tstealing\tmedian\tmax\tp999"
          "\tstack\tcheck\tgrains_min\tgrains_max")
    done = False
    for row in rows[1:]:
        if row[0] == 0x444F4E45:
            done = True
            break
        if row[0] == 0xFFFFFFFF:
            break
        if row[7] != 0x524F5721:
            sys.exit("bad row %s" % (row,))
        tag, med, mx, p999, stack, check, grains, _ = row
        print("\t".join(map(str, [
            GROUPS[tag >> 24], (tag >> 16) & 255, (tag >> 8) & 255,
            (tag >> 4) & 15, tag & 15, med, mx, p999, stack, check,
            grains & 0xFFFF, grains >> 16])))
    print("# complete" if done else "# INCOMPLETE: no end row")
    return 0 if done else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
