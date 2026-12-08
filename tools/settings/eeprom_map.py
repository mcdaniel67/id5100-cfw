#!/usr/bin/env python3
"""Evidence reports for the MAIN CPU's M24M02 settings EEPROM.

Two jobs, both static (no radio):

  --image  M_app.bin    locate the version tag and the default settings block
                        that the firmware ships in flash
  --listing M_app.lst   scan the disassembly for EEPROM-address constants and
                        report which offsets/lengths the code actually touches

The point of the second report is to keep us honest: a range only appears here
because an instruction references it. Nothing is labelled free.

Background: notes/SETTINGS-STORAGE.md.
"""

from __future__ import annotations

import argparse
import re
import sys

IMAGE_BASE = 0xFFF00000        # M_app is linked for execution from flash here
EEPROM_SIZE = 0x40000          # M24M02 = 2 Mbit = 256 KiB
VERSION_TAG_VA = 0xFFFC9A33    # "DX3484 V0.20    "
VERSION_TAG_LEN = 0x10
DEFAULT_BLOCK_VA = 0xFFF9E29C
DEFAULT_BLOCK_LEN = 0x24C


def report_image(path: str) -> int:
    data = open(path, "rb").read()

    def read(va: int, n: int) -> bytes:
        off = va - IMAGE_BASE
        return data[off:off + n]

    tag = read(VERSION_TAG_VA, VERSION_TAG_LEN)
    print(f"image            : {path} ({len(data)} bytes)")
    print(f"version tag      : {tag!r}  (flash 0x{VERSION_TAG_VA:08x})")

    blk = read(DEFAULT_BLOCK_VA, DEFAULT_BLOCK_LEN)
    print(f"default settings : {len(blk)} bytes at flash 0x{DEFAULT_BLOCK_VA:08x}")
    print("  head:", blk[:32].hex(" "))
    printable = "".join(chr(c) if 32 <= c < 127 else "." for c in blk[:64])
    print("  ascii:", printable)
    print("  tail:", blk[-32:].hex(" "))
    uniq = len(set(blk))
    print(f"  distinct byte values: {uniq}"
          f"{'  (looks like structured data)' if uniq > 32 else '  (looks like padding)'}")
    return 0


def report_listing(path: str) -> int:
    # EEPROM offsets are small constants (0x3FBxx, 0x3FExx) added to a register;
    # lengths appear as the R3 argument before the driver call.
    hits: dict[int, set[int]] = {}
    rows = []
    for line in open(path):
        if "\t" not in line:
            continue
        head, ins = line.rstrip("\n").split("\t", 1)
        rows.append((int(head.split()[0], 16), ins.strip()))

    for addr, ins in rows:
        for m in re.finditer(r"#0x(3f[0-9a-f]{3})", ins):
            off = int(m.group(1), 16)
            if 0 < off < EEPROM_SIZE:
                hits.setdefault(off, set()).add(addr)

    print(f"listing          : {path}")
    print(f"EEPROM offsets referenced by instructions: {len(hits)}")
    for off in sorted(hits):
        sites = ", ".join(f"0x{a:08x}" for a in sorted(hits[off])[:4])
        more = "" if len(hits[off]) <= 4 else f" (+{len(hits[off]) - 4} more)"
        print(f"  0x{off:05x}  <- {sites}{more}")
    print("\nNote: absence from this list means 'no constant reference found',")
    print("not 'unused'. Ranges reached through computed pointers are invisible")
    print("to this scan, so a raw dump is required before claiming free space.")
    return 0


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--image")
    ap.add_argument("--listing")
    a = ap.parse_args(argv[1:])
    if a.image:
        report_image(a.image)
    if a.image and a.listing:
        print()
    if a.listing:
        report_listing(a.listing)
    if not (a.image or a.listing):
        ap.print_help()
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
