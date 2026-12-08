#!/usr/bin/env python3
"""Report the MAIN-side link constants and where they are used.

Scans a Ghidra listing (or any text listing of the decrypted MAIN image) for the
constants that define the MAIN<->CONTROLLER protocol, so the claims in
notes/MAIN-LINK.md can be re-checked against a fresh export.

  python3 tools/rx/main_link_map.py --listing work/rx/M_app.lst

Every hit is an instruction that mentions the constant, which is the only thing
treated as evidence. Nothing here infers offsets or field names.
"""

from __future__ import annotations

import argparse
import re
import sys
from collections import defaultdict

# Constants the note depends on. Names are neutral: they say what the code does
# with them, not what the radio means by them.
WATCH = {
    "0x88248": "SCI1 register block (link)",
    "0x12036": "inbound 0x44-byte block base (controller -> MAIN)",
    "0x1207a": "link state word",
    "0x17875": "link frame buffer",
    "0x17cbb": "inbound byte counter",
    "0x17cbc": "outbound state byte",
    "0xd51e": "outbound length",
    "0xd520": "outbound index",
    "0xc94": "0x444-byte settings store (MAIN)",
    "0x10d8": "settings staging copy",
    "0x444": "settings block size / small-record offset",
}


def parse_listing(path: str):
    for line in open(path):
        if "\t" not in line:
            continue
        head, ins = line.rstrip("\n").split("\t", 1)
        try:
            addr = int(head.split()[0], 16)
        except (ValueError, IndexError):
            continue
        yield addr, ins.strip()


STORE_BASE = 0xC94
STORE_SIZE = 0x444


def report_listing(path: str, max_sites: int = 6) -> int:
    """Print, per watched constant, the instructions that reference it."""
    hits: dict[str, list[tuple[int, str]]] = defaultdict(list)
    for addr, ins in parse_listing(path):
        for const in WATCH:
            value = const[2:]
            if re.search(rf"0x0*{value}\b", ins) and len(hits[const]) < max_sites:
                hits[const].append((addr, ins))

    print(f"listing: {path}")
    for const, label in WATCH.items():
        print(f"\n{const}  {label}")
        sites = hits.get(const, [])
        if not sites:
            print("   (no direct reference found)")
        for addr, ins in sites:
            print(f"   0x{addr:08x}  {ins}")
    print("\nReminder: a hit proves *this instruction touches this constant*.")
    print("It does not prove a field name, a length, or that a range is free.")
    return 0


def report_store(decomp_dir: str) -> int:
    """Field map of the 0x444-byte store from decompiled globals.

    The store is one contiguous RAM object, so every global the decompiler names
    inside STORE_BASE..STORE_BASE+STORE_SIZE-1 is a field of it.
    """
    import collections
    import glob
    import os
    counts = collections.Counter()
    for path in glob.glob(os.path.join(decomp_dir, "*.c")):
        text = open(path, errors="ignore").read()
        for m in re.finditer(r"DAT_0000([0-9a-f]{4})", text):
            v = int(m.group(1), 16)
            if STORE_BASE <= v < STORE_BASE + STORE_SIZE:
                counts[v] += 1
    if not counts:
        print("no globals found in the store range (wrong directory?)")
        return 1

    runs = []
    for v in sorted(counts):
        if runs and v == runs[-1][1] + 1:
            runs[-1][1] = v
        else:
            runs.append([v, v])

    named = len(counts)
    print(f"store 0x{STORE_BASE:x}..0x{STORE_BASE + STORE_SIZE - 1:x} "
          f"({STORE_SIZE} bytes)")
    print(f"bytes with a named reference: {named} "
          f"({named * 100 // STORE_SIZE}% of the store)")
    print("the rest move only as part of whole-block copies; "
          "unattributed != unused\n")
    print("offset-in-store   length   refs")
    for a, b in runs:
        refs = sum(counts[x] for x in range(a, b + 1))
        hot = "  *" if refs >= 20 else ""
        print(f"  +0x{a - STORE_BASE:04x}..+0x{b - STORE_BASE:04x}"
              f"   {b - a + 1:4d}   {refs:4d}{hot}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--listing", help="disassembly listing (constant -> sites)")
    ap.add_argument("--decomp", help="directory of decompiled .c files "
                                     "(field map of the 0x444 store)")
    ap.add_argument("--max-sites", type=int, default=6)
    args = ap.parse_args(argv[1:])

    if not (args.listing or args.decomp):
        ap.print_help()
        return 2
    if args.listing:
        report_listing(args.listing, args.max_sites)
    if args.decomp:
        if args.listing:
            print()
        report_store(args.decomp)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
