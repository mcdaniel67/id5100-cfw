#!/usr/bin/env python3
"""Annotate RX610 peripheral-I/O addresses used by a firmware image.

The ID-5100 MAIN CPU is a Renesas RX610 (`R5F56106WNBG`, service manual
`DX-3484A-2`).  Its I/O register map is published in the RX610 Group User's
Manual: Hardware (R01UH0032EJ), which is a vendor document and therefore not
committed here.  Fetch it, convert it with ``pdftotext -layout`` and point this
tool at the text:

    pdftotext -layout R01UH0032EJ0120.pdf work/docs/rx610.txt
    tools/rx/rx_regmap.py work/docs/rx610.txt work/rx/M_app.refs.tsv

It prints the modules the firmware actually touches, with ref counts, and can
emit an annotated TSV:

    tools/rx/rx_regmap.py ... --tsv work/rx/M_app.peripherals.tsv

Only addresses in the peripheral window (0x0008_0000-0x000F_FFFF) are
annotated; the tool never guesses a module for an address it cannot find.
"""

from __future__ import annotations

import argparse
import re
import sys

ROW = re.compile(r"^\s*([0-9A-F]{4}) ([0-9A-F]{4})h\s{2,}(\S+)\s+(.+?)\s{2,}(\S+)\s+(\d+)\s+(\d+)")
PERIPH_LO, PERIPH_HI = 0x00080000, 0x00100000


def parse_manual(path: str):
    """Return [(address, module, register, description)] sorted by address."""
    regs = {}
    for line in open(path, errors="replace"):
        m = ROW.match(line)
        if not m:
            continue
        addr = int(m.group(1) + m.group(2), 16)
        if not PERIPH_LO <= addr < PERIPH_HI:
            continue
        module, desc, reg = m.group(3), m.group(4).strip(), m.group(5)
        regs.setdefault(addr, (module, reg, desc))
    return sorted(regs.items())


def lookup(regs, addr):
    """Nearest register at or below addr, but only within 4 bytes."""
    best = None
    for a, (module, reg, desc) in regs:
        if a > addr:
            break
        best = (a, module, reg, desc)
    if best is None:
        return None
    a, module, reg, desc = best
    if addr - a > 3:
        return (module, f"{reg}+{addr - a:#x}", desc)
    return (module, reg, desc)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("manual_txt")
    ap.add_argument("refs_tsv")
    ap.add_argument("--tsv")
    ap.add_argument("--min-refs", type=int, default=0)
    args = ap.parse_args()

    regs = parse_manual(args.manual_txt)
    if not regs:
        raise SystemExit("no I/O register rows parsed - check pdftotext -layout output")

    rows = []
    for line in open(args.refs_tsv):
        if line.startswith("target"):
            continue
        f = line.rstrip("\n").split("\t")
        if len(f) < 3 or f[2] != "RX610 peripheral I/O":
            continue
        addr, count = int(f[0], 16), int(f[1])
        hit = lookup(regs, addr)
        if hit is None:
            rows.append((addr, count, "?", "?", "no manual row <= address"))
        else:
            module, reg, desc = hit
            rows.append((addr, count, module, reg, desc))

    rows.sort(key=lambda r: (r[2], r[0]))
    by_module: dict[str, list] = {}
    for r in rows:
        by_module.setdefault(r[2], []).append(r)

    print(f"{len(rows)} peripheral addresses, {len(by_module)} modules\n")
    for module, items in sorted(by_module.items(), key=lambda kv: -sum(i[1] for i in kv[1])):
        total = sum(i[1] for i in items)
        print(f"{module:<12} {total:5d} refs over {len(items):3d} registers")
        for addr, count, _m, reg, desc in items:
            if count >= args.min_refs:
                print(f"    {addr:#010x} {count:4d}x {reg:<10} {desc[:70]}")
        print()

    if args.tsv:
        with open(args.tsv, "w") as fh:
            fh.write("address\trefs\tmodule\tregister\tdescription\n")
            for addr, count, module, reg, desc in rows:
                fh.write(f"{addr:#010x}\t{count}\t{module}\t{reg}\t{desc}\n")
        print(f"wrote {args.tsv}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
