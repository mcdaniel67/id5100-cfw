#!/usr/bin/env python3
"""Verify the proposed manual-trigger patch site in the MAIN disassembly.

Prints the inbound-dispatch sequence around 0xFFF8FC84, the exact stored bytes
at the proposed patch site (0xFFF8FCB1), and the bytes needed for rollback.

The script fails closed: if the instructions at the expected addresses do not
match, it says so and exits non-zero, so a re-exported listing cannot silently
move the hook.

  python3 tools/rx/manual_trigger_site.py --listing work/rx/M_app.lst

Background: notes/APRS-TX.md
"""

from __future__ import annotations

import argparse
import sys

SITE_ADDR = 0xFFF8FCB1
EXPECT = [
    (0xFFF8FC84, "MOVU.B [R15],R5"),
    (0xFFF8FC86, "CMP #0xf0,R5"),
    (0xFFF8FC8A, "CMP #0xf1,R5"),
    (0xFFF8FCB1, "MOV.L R5,R4"),
    (0xFFF8FCB3, "CMP #0x44,R5"),
]
# Spans read from the listing at the site; the 5 bytes from B1 through the
# operand of CMP are what a patch would replace and what rollback restores.
SITE_SPAN = (0xFFF8FCB1, 0xFFF8FCB5)


def parse(path: str):
    for line in open(path):
        if "\t" not in line:
            continue
        head, ins = line.rstrip("\n").split("\t", 1)
        address, *stored = head.split()
        yield int(address, 16), "".join(stored), ins.strip()


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--listing", required=True)
    args = ap.parse_args(argv[1:])

    rows = {addr: (raw, ins) for addr, raw, ins in parse(args.listing)}
    ok = True

    print(f"listing: {args.listing}\n")
    print("inbound dispatch (payload[0] selection):")
    for addr, want in EXPECT:
        raw, ins = rows.get(addr, ("?", "?"))
        mark = "" if ins.startswith(want) else "   <-- MISMATCH"
        ok &= not mark
        print(f"  0x{addr:08x}  {raw:<14} {ins}{mark}")

    print("\nproposed patch site 0x%08x..0x%08x" % SITE_SPAN)
    for addr in range(SITE_SPAN[0], SITE_SPAN[1] + 1, 1):
        if addr in rows:
            raw, ins = rows[addr]
            print(f"  0x{addr:08x}  {raw:<14} {ins}")

    print("\nrollback: write these bytes back at 0x%08x" % SITE_SPAN[0])
    restore = " ".join(rows[a][0] for a in sorted(rows)
                       if SITE_SPAN[0] <= a <= SITE_SPAN[1])
    print(f"  {restore}")

    print("\nSafety properties that make the site claimable:")
    print("  * payload[0] in 0x44..0xEF / 0xF2..0xFC is currently DROPPED")
    print("    (explicit CMP #0x44 / BGEU reject), so no stock message uses it")
    print("  * displaced instructions are MOV.L R5,R4 + CMP #0x44,R5 only")
    print("  * aprs_state_begin is guarded by APRS_MAGIC in the state block,")
    print("    so a zeroed state falls back to the stock tone path")

    if not ok:
        print("\nRESULT: listing does not match the expected site — do not patch")
        return 1
    print("\nRESULT: site verified against this listing")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
