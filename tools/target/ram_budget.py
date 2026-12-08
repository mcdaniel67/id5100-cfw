#!/usr/bin/env python3
"""RAM budget around the MAIN tone/DAC buffers.

The RX610 has 128 KiB of RAM (0x00000000..0x0001FFFF).  This tool uses the
absolute references exported by tools/rx/rx_analyze.py (work/rx/M_app.refs.tsv)
to show what is directly referenced in the tone-buffer neighbourhood and which
gaps have no direct reference at all.

It deliberately does not claim a gap is free: a gap can still be an array or a
task stack reached through a base pointer and an index.  The output labels each
gap with the evidence and the reason it is or is not a candidate.

Usage:

    python3 tools/target/ram_budget.py
    python3 tools/target/ram_budget.py --json work/target/ram.json
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
DEFAULT_REFS = "work/rx/M_app.refs.tsv"
RAM_LO = 0x00000000
RAM_HI = 0x00020000

# Known tone/DAC layout, from notes/FIRMWARE-ARCH.md section 6.1 and the
# decompilation of 0xFFF242CD/0xFFF243BB/0xFFF2451B.
TONE_REGIONS = [
    (0x00C19C, 2, "phase accumulator 0"),
    (0x00C19E, 2, "phase accumulator 1"),
    (0x00C1A0, 2, "phase increment 0"),
    (0x00C1A2, 2, "phase increment 1"),
    (0x00C1A4, 0x80, "sine table 0 (64 x u16)"),
    (0x00C224, 0x80, "sine table 1 (64 x u16)"),
    (0x00C2A4, 0x20, "DMA half-buffer pair (DMCBC=0x20, base 0xC2A4)"),
]


def load_refs(path: Path):
    refs = []
    for line in path.read_text().splitlines():
        parts = line.split("\t")
        if len(parts) < 2:
            continue
        try:
            target = int(parts[0], 0)
            count = int(parts[1])
        except ValueError:
            continue
        if RAM_LO <= target < RAM_HI:
            refs.append((target, count))
    refs.sort()
    return refs


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--refs", default=DEFAULT_REFS)
    ap.add_argument("--json", help="write the full report as JSON")
    args = ap.parse_args()

    refs_path = Path(args.refs)
    if not refs_path.is_absolute():
        refs_path = ROOT / refs_path
    refs = load_refs(refs_path)
    if not refs:
        print(f"no RAM references in {refs_path}", file=sys.stderr)
        return 1

    print("tone/DAC region (direct references)")
    print("address  count  region")
    for addr, size, name in TONE_REGIONS:
        hits = [(a, c) for a, c in refs if addr <= a < addr + size]
        inside = ", ".join(f"{a:#06x}({c})" for a, c in hits) or "none"
        print(f"{addr:#08x} {size:#06x} {name}; refs: {inside}")

    # Gaps in the 0xC000..0xD000 window: show every directly referenced
    # address and the holes between them.
    lo, hi = 0x00C000, 0x00D000
    window = [(a, c) for a, c in refs if lo <= a < hi]
    print("\n0xC000..0xD000 direct-reference map")
    prev = lo
    gaps = []
    for a, c in window:
        if a > prev:
            gaps.append((prev, a))
        prev = max(prev, a + 1)
    if prev < hi:
        gaps.append((prev, hi))
    gaps = [(a, b) for a, b in gaps if b - a >= 0x20]
    for a, b in gaps:
        print(f"  gap {a:#08x}..{b:#08x}  {b-a} bytes  no direct reference")

    # The tone DMA buffer ends at 0xC2C4 (base 0xC2A4 + DMCBC 0x20).  Check
    # for any direct reference in the next 0x20 bytes.
    scratch_lo, scratch_hi = 0x00C2C4, 0x00C2E4
    scratch_refs = [a for a, _ in refs if scratch_lo <= a < scratch_hi]
    print(f"\ntone-adjacent scratch {scratch_lo:#08x}..{scratch_hi:#08x}: "
          f"{len(scratch_refs)} direct refs")
    print("  evidence: DMA base 0xC2A4, DMCBC=0x20 (DMA covers 0xC2A4..0xC2C3); "
          "next direct ref is 0xC2E4")

    # Highest referenced RAM and the observed no-direct-ref gaps.
    highest = max(a for a, _ in refs)
    print(f"\nhighest directly referenced RAM: {highest:#08x}; "
          f"reset ISP is 0x00020000")

    large_gaps = []
    prev = RAM_LO
    for a, c in refs:
        if a > prev and a - prev >= 0x100:
            large_gaps.append((prev, a))
        prev = max(prev, a + 1)
    if prev < RAM_HI and RAM_HI - prev >= 0x100:
        large_gaps.append((prev, RAM_HI))
    print("\nlarge no-direct-ref holes >=0x100 (NOT proven free):")
    for a, b in large_gaps:
        print(f"  {a:#08x}..{b:#08x}  {b-a} bytes")

    report = {
        "refs": str(refs_path),
        "tone_regions": [
            {"start": hex(a), "size": n, "name": name,
             "refs": [hex(x) for x, _ in refs if a <= x < a + n]}
            for a, n, name in TONE_REGIONS
        ],
        "tone_adjacent_scratch": {
            "start": hex(scratch_lo),
            "end": hex(scratch_hi),
            "direct_refs": [hex(x) for x in scratch_refs],
        },
        "window_gaps": [{"start": hex(a), "end": hex(b), "size": b - a}
                        for a, b in gaps],
        "large_gaps": [{"start": hex(a), "end": hex(b), "size": b - a}
                       for a, b in large_gaps],
        "highest_ref": hex(highest),
    }
    if args.json:
        out = Path(args.json)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(report, indent=2) + "\n")
        print(f"\nwrote {out}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
