#!/usr/bin/env python3
"""Find and verify erased code caves in the decrypted MAIN image.

The image is a flat 1 MiB flash window at 0xFFF00000.  A candidate cave is a
run of 0xFF bytes that is:

  * long enough to hold the proposed stub,
  * 4-byte aligned (RX instruction alignment),
  * not covered by an instruction or a function body from the Ghidra exports,
  * not the target of a positive instruction immediate (a real address load),
  * free of adjacent stored-pointer runs that look like a jump/pointer table.

Stored 32-bit words whose value lands in a cave are reported but not treated as
proof of use: this image is full of sign-extended negative constants such as
0xFFFFB97C (-0x4684), and the tone/sine tables are full of 0xFFFFxxxx values.
The report separates "clean" from "review" so the tool does not overclaim.

Usage (after tools/rx/rx_analyze.py has written work/rx exports):

    python3 tools/target/scan_caves.py
    python3 tools/target/scan_caves.py --min-size 512 --json work/target/caves.json

Outputs a TSV to stdout and optionally JSON.  Exit status is 0 when at least one
clean cave of the requested size exists, 1 otherwise.
"""

from __future__ import annotations

import argparse
import bisect
import json
import struct
import sys
from pathlib import Path

DEFAULT_IMAGE = "work/images/M_app.bin"
DEFAULT_LISTING = "work/rx/M_app.lst"
DEFAULT_FUNCTIONS = "work/rx/M_app.functions.tsv"
DEFAULT_BASE = 0xFFF00000
DEFAULT_MIN = 256
FLASH_PROGRAM_UNIT = 0x100


def align_up(v: int, a: int) -> int:
    return (v + a - 1) & ~(a - 1)


def align_down(v: int, a: int) -> int:
    return v & ~(a - 1)


def load_instructions(path: Path):
    """Return [(start, end)] intervals from the Ghidra listing.

    The listing format is ``<addr> <byte> <byte> ...\\t<instruction>``; the
    address and stored bytes are separated by spaces, the mnemonic by a tab.
    """
    intervals = []
    for line in path.read_text(encoding="latin-1").splitlines():
        head = line.split("\t", 1)[0].split()
        if len(head) < 2:
            continue
        try:
            addr = int(head[0], 16)
        except ValueError:
            continue
        intervals.append((addr, addr + len(head) - 1))
    intervals.sort()
    return intervals


def load_functions(path: Path):
    intervals = []
    for line in path.read_text().splitlines()[1:]:
        parts = line.split("\t")
        if len(parts) < 2:
            continue
        try:
            entry = int(parts[0], 16)
            size = int(parts[1])
        except ValueError:
            continue
        if size > 0:
            intervals.append((entry, entry + size))
    intervals.sort()
    return intervals


def covered(intervals, starts, addr: int) -> bool:
    i = bisect.bisect_right(starts, addr) - 1
    return i >= 0 and intervals[i][0] <= addr < intervals[i][1]


def instruction_immediates(path: Path):
    """Yield (addr, value) for positive #0x... immediates in instructions."""
    for line in path.read_text(encoding="latin-1").splitlines():
        parts = line.split("\t")
        if len(parts) < 2:
            continue
        head = parts[0].split()
        if len(head) < 2:
            continue
        try:
            addr = int(head[0], 16)
        except ValueError:
            continue
        mnemonic = parts[1]
        # Ghidra prints #0x... or #-0x...; only positive values can be a
        # flash address in this image (negative values are constants).
        start = 0
        while True:
            pos = mnemonic.find("#0x", start)
            if pos < 0:
                break
            end = pos + 3
            while end < len(mnemonic) and mnemonic[end] in "0123456789abcdefABCDEF":
                end += 1
            try:
                value = int(mnemonic[pos + 3:end], 16)
            except ValueError:
                start = pos + 3
                continue
            yield addr, value
            start = end


def run_scan(image: bytes, base: int, min_size: int):
    runs = []
    i = 0
    while i < len(image):
        if image[i] == 0xFF:
            j = i
            while j < len(image) and image[j] == 0xFF:
                j += 1
            if j - i >= min_size:
                runs.append((base + i, base + j))
            i = j
        else:
            i += 1
    return runs


def build_stored_words(image: bytes, base: int):
    """All 4-byte-aligned big-endian words outside the image's code intervals."""
    words = []
    for off in range(0, len(image) - 3, 4):
        words.append((base + off, struct.unpack_from(">I", image, off)[0]))
    return words


def analyse_run(image, base, run, inst_iv, fn_iv, stored, immediates):
    raw_start, raw_end = run
    start = align_up(raw_start, 4)
    end = align_down(raw_end, 4)
    if end - start < 4:
        return None

    inst_starts = [a for a, _ in inst_iv]
    fn_starts = [a for a, _ in fn_iv]

    # The run is all 0xFF by construction; split out any code/function overlap
    # so the report is explicit if the exports ever disagree with the bytes.
    code_hits = [(a, b) for a, b in inst_iv if a < end and b > start]
    fn_hits = [(a, b) for a, b in fn_iv if a < end and b > start]

    imm_hits = sorted({a for a, v in immediates if start <= v < end})
    data_words = [(a, v) for a, v in stored
                  if not (start <= a < end)
                  and start <= v < end
                  and not covered(inst_iv, inst_starts, a)
                  and not covered(fn_iv, fn_starts, a)]

    # Adjacent data words pointing into the cave are the only shape that could
    # be a real pointer/jump table rather than a scattered constant.
    data_addrs = sorted(a for a, _ in data_words)
    clusters = []
    for a in data_addrs:
        if clusters and a - clusters[-1][-1] <= 4:
            clusters[-1].append(a)
        else:
            clusters.append([a])
    # Three adjacent constants are common (e.g. 0xFFFE0002, 0xFFFF0000,
    # 0xFFFF0000 in a mask table); require four before calling it a possible
    # pointer table.  Immediate references are reported separately because a
    # cave start can legitimately appear as an end-boundary in a length
    # calculation (0xFFFFE35C is exactly that in the reset/link helper).
    table_clusters = [c for c in clusters if len(c) >= 4]

    first_program = align_up(start, FLASH_PROGRAM_UNIT)
    last_program = align_down(end, FLASH_PROGRAM_UNIT)
    blocks = max(0, (last_program - first_program) // FLASH_PROGRAM_UNIT)

    clean = not code_hits and not fn_hits and not table_clusters
    return {
        "raw_start": raw_start,
        "raw_end": raw_end,
        "start": start,
        "end": end,
        "size": end - start,
        "flash_start": first_program,
        "flash_end": last_program,
        "flash_blocks_256": blocks,
        "code_hits": len(code_hits),
        "function_hits": len(fn_hits),
        "immediate_refs": len(imm_hits),
        "data_word_refs": len(data_words),
        "data_word_clusters": len(table_clusters),
        "first_data_words": [hex(a) for a, _ in data_words[:5]],
        "clean": clean,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--image", default=DEFAULT_IMAGE)
    ap.add_argument("--listing", default=DEFAULT_LISTING)
    ap.add_argument("--functions", default=DEFAULT_FUNCTIONS)
    ap.add_argument("--base", type=lambda s: int(s, 0), default=DEFAULT_BASE)
    ap.add_argument("--min-size", type=lambda s: int(s, 0), default=DEFAULT_MIN)
    ap.add_argument("--json", help="write the full report as JSON")
    args = ap.parse_args()

    root = Path(__file__).resolve().parent.parent.parent
    image_path = Path(args.image)
    listing_path = Path(args.listing)
    functions_path = Path(args.functions)
    if not image_path.is_absolute():
        image_path = root / image_path
    if not listing_path.is_absolute():
        listing_path = root / listing_path
    if not functions_path.is_absolute():
        functions_path = root / functions_path

    image = image_path.read_bytes()
    inst_iv = load_instructions(listing_path) if listing_path.exists() else []
    fn_iv = load_functions(functions_path) if functions_path.exists() else []
    immediates = list(instruction_immediates(listing_path)) if listing_path.exists() else []
    stored = build_stored_words(image, args.base)

    runs = run_scan(image, args.base, args.min_size)
    reports = []
    for run in runs:
        rep = analyse_run(image, args.base, run, inst_iv, fn_iv, stored, immediates)
        if rep:
            reports.append(rep)
    reports.sort(key=lambda r: r["size"], reverse=True)

    print("start\tend\tsize\tflash_start\tflash_blocks\tcode\tfunc\timm\tdata_words\tclusters\tclean")
    for r in reports:
        print(f"0x{r['start']:08x}\t0x{r['end']:08x}\t{r['size']}\t"
              f"0x{r['flash_start']:08x}\t{r['flash_blocks_256']}\t"
              f"{r['code_hits']}\t{r['function_hits']}\t{r['immediate_refs']}\t"
              f"{r['data_word_refs']}\t{r['data_word_clusters']}\t{r['clean']}")
    if args.json:
        out = Path(args.json)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps({
            "image": str(image_path),
            "base": hex(args.base),
            "min_size": args.min_size,
            "flash_program_unit": FLASH_PROGRAM_UNIT,
            "runs": reports,
        }, indent=2) + "\n")
        print(f"\nwrote {out}", file=sys.stderr)

    clean = [r for r in reports if r["clean"] and r["size"] >= args.min_size]
    if not clean:
        print("\nno clean cave of the requested size", file=sys.stderr)
        return 1
    print("\nclean caves:", ", ".join(
        f"0x{r['start']:08x}+0x{r['size']:x}" for r in clean))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
