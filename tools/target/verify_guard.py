#!/usr/bin/env python3
"""Verify the recovery-guard build against its contract (notes/BOOT-BLOCK.md).

The guard runs in Reset's context with no stack, so "it assembled" is not
enough. This pins the exact instruction stream:

* load order, a single 0x8C048 bit-6 test, two counted loops;
* exactly two exits, both `jmp r5`: 0xFFFFC66E (Reset's boot-server path) and
  0xFFF024D3 (the stock app entry);
* no stores, no stack, no other absolute address, nothing past the code but
  alignment padding;
* fits one 256-byte programming unit at 0xFFFFBE00.

With --image (decrypted M_app.bin) it also checks both exits against the stock
code: 0xFFFFC66E must still be the `bsr 0xFFFFE019` that opens Reset's
mismatch path, and the descriptor word 0xFFF0047C must still hold 0xFFF024D3.

Exit 0 verified, 1 contract violation, 2 bad input.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

BASE = 0xFFFFBE00
UNIT = 0x100
IMAGE_BASE = 0xFFF00000
IMAGE_SIZE = 0x100000
BOOT_SERVER = 0xFFFFC66E
APP_ENTRY = 0xFFF024D3
SLOT = 0xFFF0047C

# (mnemonic, operands) in order; branch operands are absolute targets that the
# objdump of a raw binary prints as plain hex.
EXPECTED = [
    ("mov.l", "#0x8c048, r4"),
    ("mov.l", "#50, r3"),
    ("btst", "#6, [r4].b"),
    ("bne.b", "0xffffbe1e"),
    ("mov.l", "#0x61a8, r2"),
    ("sub", "#1, r2"),
    ("bne.b", "0xffffbe10"),
    ("sub", "#1, r3"),
    ("bne.b", "0xffffbe08"),
    ("mov.l", "#0xffffc66e, r5"),
    ("jmp", "r5"),
    ("mov.l", "#0xfff024d3, r5"),
    ("jmp", "r5"),
]
CODE_END = 0xFFFFBE25  # one past the final jmp

# Stock bytes in CPU (instruction) order, i.e. after undoing the word swap.
STOCK_BOOT_PATH = bytes.fromhex("05ab1900")       # bsr.a 0xffffe019
STOCK_SLOT = APP_ENTRY.to_bytes(4, "big")


class GuardError(Exception):
    pass


def word_swap(data: bytes) -> bytes:
    """RX big-endian mode stores code byte-reversed in each 32-bit word."""
    if len(data) % 4:
        data += b"\0" * (-len(data) % 4)
    return b"".join(data[i:i + 4][::-1] for i in range(0, len(data), 4))


def disassemble(code: bytes, objdump: str) -> list[tuple[int, str, str]]:
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "guard.cpu.bin"
        path.write_bytes(code)
        out = subprocess.run(
            [objdump, "-D", "-b", "binary", "-m", "rx",
             f"--adjust-vma=0x{BASE:x}", str(path)],
            check=True, capture_output=True, text=True,
        ).stdout
    rows = []
    for line in out.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\s+(?:[0-9a-f]{2} )+\s*\t(\S+)\s*(.*)$", line)
        if m:
            rows.append((int(m.group(1), 16), m.group(2), m.group(3).strip()))
    return rows


def verify_binary(raw: bytes, objdump: str) -> dict:
    if not raw:
        raise GuardError("empty binary")
    if len(raw) > UNIT:
        raise GuardError(f"{len(raw)} bytes does not fit one {UNIT}-byte unit")
    if len(raw) % 4:
        raise GuardError(f"length {len(raw)} is not word aligned")
    code = word_swap(raw)
    rows = disassemble(code, objdump)
    body = [r for r in rows if r[0] < CODE_END]
    got = [(mn, ops) for _, mn, ops in body]
    if got != EXPECTED:
        diff = "\n".join(
            f"  {i:2}: got {g!r} want {w!r}"
            for i, (g, w) in enumerate(zip(got + [None] * 20, EXPECTED + [None] * 20))
            if g != w
        )
        raise GuardError(f"instruction stream differs from the contract:\n{diff}")
    tail = code[CODE_END - BASE:]
    if any(tail):
        raise GuardError(
            f"non-padding bytes after the final jmp: {tail.hex(' ')}"
        )
    return {
        "length": len(raw),
        "instructions": len(body),
        "exits": [f"0x{BOOT_SERVER:08x}", f"0x{APP_ENTRY:08x}"],
    }


def verify_image(image: bytes) -> dict:
    if len(image) != IMAGE_SIZE:
        raise GuardError(f"M_app must be {IMAGE_SIZE} bytes, got {len(image)}")

    def cpu_bytes(addr: int, n: int) -> bytes:
        lo = (addr - IMAGE_BASE) & ~3
        hi = (addr - IMAGE_BASE + n + 3) & ~3
        swapped = word_swap(image[lo:hi])
        off = (addr - IMAGE_BASE) - lo
        return swapped[off:off + n]

    boot = cpu_bytes(BOOT_SERVER, 4)
    if boot != STOCK_BOOT_PATH:
        raise GuardError(
            f"0x{BOOT_SERVER:08x} is {boot.hex(' ')}, not the stock "
            f"{STOCK_BOOT_PATH.hex(' ')} (bsr 0xffffe019)"
        )
    slot = image[SLOT - IMAGE_BASE:SLOT - IMAGE_BASE + 4]   # data: plain BE
    if slot != STOCK_SLOT:
        raise GuardError(
            f"descriptor word 0x{SLOT:08x} is {slot.hex(' ')}, not the stock "
            f"{STOCK_SLOT.hex(' ')}"
        )
    unit = image[BASE - IMAGE_BASE:BASE - IMAGE_BASE + UNIT]
    if unit != b"\xff" * UNIT:
        raise GuardError(f"0x{BASE:08x} unit is not erased in this image")
    return {"boot_server_site": "stock", "slot": "stock", "unit": "erased"}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--binary", type=Path, required=True)
    ap.add_argument("--objdump", default=str(Path.home() / "rx/bin/rx-elf-objdump"))
    ap.add_argument("--image", type=Path, help="decrypted stock M_app.bin")
    args = ap.parse_args(argv)
    try:
        raw = args.binary.read_bytes()
        image = args.image.read_bytes() if args.image else None
    except OSError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    try:
        report = verify_binary(raw, args.objdump)
        if image is not None:
            report.update(verify_image(image))
    except GuardError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1
    print("recovery guard verified:", report)
    return 0


if __name__ == "__main__":
    sys.exit(main())
