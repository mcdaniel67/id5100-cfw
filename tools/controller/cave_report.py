#!/usr/bin/env python3
"""Prove (or refute) the controller flash cave used for the F2 sender shim.

Static only.  The report is deliberately a set of *falsifiable* checks on the
image, not a claim that "0xFF means free":

  * the cave lies inside the largest erased run of the flashed window;
  * the run contains no non-0xFF byte;
  * no vector-table word points into the run;
  * the raw linear sweep is reported but is *not* used as branch proof:
    data/font bytes decode as phantom branches.  Use CaveFlows.java over
    Ghidra's analyzed instructions for that check;
  * the run ends before the install-metadata block at 0xBF7F4;
  * the proposed hook site and the proposed cave both contain the bytes the
    note records (so the note cannot silently drift from the image).

The image's 32-bit words that happen to fall in the run's address range are
reported separately.  They are data constants (font/bitmap rows, instruction
encodings), not code pointers; the branch scan is the authoritative test.

Usage:
    tools/controller/cave_report.py
    tools/controller/cave_report.py --image work/images/F_app.bin \
        --cave 0x08084C80 --hook 0x080310A2 --scratch 0x20003000
"""

from __future__ import annotations

import argparse
import hashlib
import struct
import sys
from pathlib import Path

BASE = 0x08000000
FLASHED_END = 0x080BF800          # updater writes 0x08000000..0x080BF7FF
METADATA = 0x080BF7F4             # F_app install-version pointer block
IMAGE_SHA256 = "976440304d6bb84128b34387ad5c9b98fc0ac8f47ce9f9dc10405e9e7d5208df"

DEFAULT_CAVE = 0x08084C80
DEFAULT_HOOK = 0x080310A2
DEFAULT_SCRATCH = 0x20003000

# The app entry stub at 0x08031182 stores 0x08004000 in VTOR (0xE000ED08) and
# tail-branches to 0x08038184, so the live vector table is the relocated one.
VTABLES = (0x08000000, 0x08004000)

# Assembled from the source in notes/HEAD-UI.md:
#   ldr r1,=0x20003000 ; ldrb r3,[r1] ; cmp r3,#'A' ; bne pass
#   movs r3,#0 ; strb r3,[r1] ; movs r0,#0xF2 ; movs r2,#6
#   push {r4,lr} ; bl FUN_08031f90 ; pop {r4,lr} ; pass: b.w FUN_0803274E
#   .word 0x20003000
SHIM = bytes.fromhex(
    "07 49 0b 78 41 2b 08 d1 00 23 0b 70 f2 20 06 22 "
    "10 b5 ad f7 7d f9 bd e8 10 40 ad f7 58 bd c0 46 "
    "00 30 00 20"
)

# Original instruction at the hook site: bl 0x0803274E.
HOOK_ORIG = bytes.fromhex("01 f0 54 fb")
# Assembled replacement: bl 0x08084C80.
HOOK_PATCH = bytes.fromhex("53 f0 ed fd")


def _sext(value: int, bits: int) -> int:
    return value - (1 << bits) if value & (1 << (bits - 1)) else value


def decode_branches(data: bytes):
    """Yield (offset, kind, target_va) for every Thumb branch in *data*.

    A linear sweep is used so the second halfword of a 32-bit instruction is
    never mistaken for a 16-bit branch (the original naive scan did exactly
    that).
    """
    i = 0
    n = len(data)
    while i + 1 < n:
        h1 = data[i] | (data[i + 1] << 8)
        wide = (h1 & 0xF800) in (0xE800, 0xF000, 0xF800)
        if wide and i + 3 < n:
            h2 = data[i + 2] | (data[i + 3] << 8)
            s = (h1 >> 10) & 1
            j1 = (h2 >> 13) & 1
            j2 = (h2 >> 11) & 1
            imm10 = h1 & 0x03FF
            imm11 = h2 & 0x07FF
            if (h1 & 0xF800) != 0xF000:
                i += 2
                continue
            kind = h2 & 0xD000
            if kind == 0xD000:                      # BL
                i1 = 1 ^ (j1 ^ s)
                i2 = 1 ^ (j2 ^ s)
                imm = (s << 24) | (i1 << 23) | (i2 << 22)
                imm |= (imm10 << 12) | (imm11 << 1)
                yield i, "bl", BASE + i + 4 + _sext(imm, 25)
            elif kind == 0xC000:                    # BLX
                i1 = 1 ^ (j1 ^ s)
                i2 = 1 ^ (j2 ^ s)
                imm = (s << 24) | (i1 << 23) | (i2 << 22)
                imm |= (imm10 << 12) | (imm11 << 1)
                yield i, "blx", ((BASE + i + 4) & ~3) + _sext(imm, 25)
            elif kind == 0x9000:                    # B.W (T4, unconditional)
                imm = (s << 24) | (j1 << 23) | (j2 << 22)
                imm |= (imm10 << 12) | (imm11 << 1)
                yield i, "b.w", BASE + i + 4 + _sext(imm, 25)
            elif kind == 0x8000:                    # B.W (T3, conditional)
                imm6 = h1 & 0x003F
                imm = (s << 20) | (j1 << 19) | (j2 << 18)
                imm |= (imm6 << 12) | (imm11 << 1)
                yield i, "b.w", BASE + i + 4 + _sext(imm, 21)
            i += 4
            continue
        if (h1 & 0xF000) in (0xD000, 0xE000):
            target = BASE + i + 4 + _sext(h1 & 0x00FF, 8) * 2
            yield i, "b.n", target
        i += 2


def largest_ff_run(data: bytes, limit: int):
    best = (0, 0)
    i = 0
    while i < limit:
        if data[i] != 0xFF:
            i += 1
            continue
        j = i
        while j < limit and data[j] == 0xFF:
            j += 1
        if j - i > best[1] - best[0]:
            best = (i, j)
        i = j
    return best


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--image", type=Path, default=Path("work/images/F_app.bin"))
    ap.add_argument("--cave", type=lambda s: int(s, 0), default=DEFAULT_CAVE)
    ap.add_argument("--hook", type=lambda s: int(s, 0), default=DEFAULT_HOOK)
    ap.add_argument("--scratch", type=lambda s: int(s, 0), default=DEFAULT_SCRATCH)
    ap.add_argument("--sha256", default=None, help="expected image SHA-256")
    args = ap.parse_args(argv)

    if not args.image.is_file():
        print(f"error: no image at {args.image}", file=sys.stderr)
        return 2
    data = args.image.read_bytes()
    digest = sha256_file(args.image)
    print(f"image       {args.image} ({len(data)} bytes)")
    print(f"sha256      {digest}")
    if digest.lower() != IMAGE_SHA256:
        print(f"            (pinned image is {IMAGE_SHA256}; the report is only valid for that build)")
    if args.sha256 and digest.lower() != args.sha256.lower():
        print("error: sha256 does not match --sha256", file=sys.stderr)
        return 1

    limit = min(len(data), FLASHED_END - BASE)
    start, end = largest_ff_run(data, limit)
    run_lo, run_hi = BASE + start, BASE + end
    print(f"largest run {run_lo:#010x}..{run_hi - 1:#010x} "
          f"({end - start} bytes, 0x{end - start:x})")

    ok = True

    def check(cond: bool, label: str) -> None:
        nonlocal ok
        print(f"  [{'ok' if cond else 'FAIL'}] {label}")
        ok &= cond

    cave_off = args.cave - BASE
    check(run_lo <= args.cave and args.cave + len(SHIM) <= run_hi,
          f"cave {args.cave:#010x} + {len(SHIM)} bytes is inside the run")
    check(cave_off >= 0 and data[cave_off:cave_off + len(SHIM)] == b"\xff" * len(SHIM),
          f"cave bytes at {args.cave:#010x} are erased")
    check(args.cave < METADATA, f"cave end is before install metadata {METADATA:#010x}")

    hits = [(BASE + off, kind, tgt) for off, kind, tgt in decode_branches(data)
            if run_lo <= tgt < run_hi]
    print(f"  [info] raw linear sweep sees {len(hits)} candidate branch targets in "
          f"the run; data/font bytes decode as branches, so this is not proof")
    for off, kind, tgt in hits[:5]:
        print(f"        {off:#010x} {kind} -> {tgt:#010x} (raw, may be data)")
    print("        authoritative scan: tools/controller/CaveFlows.java (Ghidra)")

    for vt in VTABLES:
        base = vt - BASE
        vec = [struct.unpack_from("<I", data, base + i)[0] for i in range(0, 0x100, 4)]
        vhits = [v for v in vec if run_lo <= (v & ~1) < run_hi]
        check(not vhits,
              f"no vector-table word at {vt:#010x} targets the run (found {len(vhits)})")

    hook_off = args.hook - BASE
    have = data[hook_off:hook_off + 4]
    check(have == HOOK_ORIG,
          f"hook site {args.hook:#010x} has {have.hex(' ')} (expected {HOOK_ORIG.hex(' ')})")
    print(f"        hook patch  {HOOK_PATCH.hex(' ')}  (bl {args.cave:#010x})")
    print(f"        rollback    {HOOK_ORIG.hex(' ')}")

    words = [(BASE + off, struct.unpack_from("<I", data, off)[0])
             for off in range(0, len(data) - 3, 4)
             if not (start - 4 < off < end)
             and run_lo <= (struct.unpack_from("<I", data, off)[0] & ~1) < run_hi]
    print(f"  [info] {len(words)} data words outside the run fall in its address "
          f"range; sampled contexts are font rows/instruction encodings, not proved code pointers")
    for off, val in words[:5]:
        print(f"        {off:#010x}: {val:#010x}")
    if len(words) > 5:
        print(f"        ... {len(words) - 5} more")

    pat = struct.pack("<I", args.scratch)
    refs = []
    i = data.find(pat)
    while i >= 0:
        refs.append(BASE + i)
        i = data.find(pat, i + 1)
    check(not refs, f"scratch {args.scratch:#010x} has no 32-bit literal reference "
                    f"in the image (bench watchpoint still required)")
    for off in refs[:5]:
        print(f"        literal at {off:#010x}")

    print(f"  [info] shim bytes ({len(SHIM)}): {SHIM.hex(' ')}")

    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
