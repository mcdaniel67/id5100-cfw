#!/usr/bin/env python3
"""Decode MAIN's CI-V command tables and predict parser acceptance.

Evidence-only model of the stock CI-V dispatcher documented in
`notes/APRS-TX.md`:

* command table at `0xFFFA030C`, 8-byte records:
    +0 u8 handler id, +1 u8 match-unit length, +4 big-endian pattern pointer
* handler table at `0xFFFA0434`, 16-byte records:
    +0 u32 flags, +4 execute fn, +8 status fn, +0xC query fn   (big-endian)
* the parser (`FUN_FFF0B39F`/`FUN_FFF0B4A9`) scans the received data for any
  pattern group separated by `0xFD` before calling the execute function; a
  command/data pair with no matching group is rejected with `NG`.

It also pins the result that matters for TX ingress: command `0x1C` is
registered with the single pattern `00 FD`, so `1C 01` (the TX request) is
filtered out before the handler that would set `0x12424` bit 1.

The firmware is the `RX600(BIG)` build, so 32-bit table words are big-endian.

Usage:
    tools/rx/civ_tx.py --image work/images/M_app.bin --cmd 0x1c --data 01
    tools/rx/civ_tx.py --image work/images/M_app.bin --dump
    tools/rx/civ_tx.py --selftest

This never talks to a radio and never executes firmware.
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

IMAGE_BASE = 0xFFF00000
COMMAND_TABLE = 0xFFFA030C
COMMAND_STRIDE = 8
HANDLER_TABLE = 0xFFFA0434
HANDLER_STRIDE = 16
PATTERN_TERMINATOR = 0xFD
CI_V_1C = 0x1C
CI_V_1C_HANDLER = 0x30
CI_V_1C_PATTERN = bytes((0x00, PATTERN_TERMINATOR))


class ImageError(ValueError):
    """The supplied image does not contain the expected tables."""


@dataclass(frozen=True)
class Command:
    cmd: int
    handler: int
    unit: int
    pattern_va: int
    pattern: bytes


@dataclass(frozen=True)
class Handler:
    index: int
    flags: int
    execute: int
    status: int
    query: int


def load_image(path: Path) -> bytes:
    data = path.read_bytes()
    if len(data) != 0x100000:
        raise ImageError(f"{path}: expected a 1 MiB MAIN image, got {len(data)}")
    return data


def read_va(image: bytes, va: int, size: int) -> bytes:
    off = va - IMAGE_BASE
    if not 0 <= off <= len(image) - size:
        raise ImageError(f"VA {va:#x} outside the image")
    return image[off:off + size]


def read_u32_be(image: bytes, va: int) -> int:
    return struct.unpack(">I", read_va(image, va, 4))[0]


def read_command(image: bytes, cmd: int) -> Command:
    base = COMMAND_TABLE + cmd * COMMAND_STRIDE
    header = read_va(image, base, 8)
    handler, unit = header[0], header[1]
    ptr = int.from_bytes(header[4:8], "big")
    if ptr == 0:
        return Command(cmd, handler, unit, 0, b"")
    if not IMAGE_BASE <= ptr < IMAGE_BASE + len(image):
        raise ImageError(f"cmd {cmd:#04x}: pattern pointer {ptr:#010x} outside image")
    pattern = b""
    # A record's pattern is a run of groups separated/terminated by FD.  Keep
    # reading until the next record's pointer or a sane cap.
    for _ in range(0x40):
        chunk = read_va(image, ptr + len(pattern), 1)
        pattern += chunk
        if chunk == bytes((PATTERN_TERMINATOR,)) and len(pattern) > unit:
            break
    return Command(cmd, handler, unit, ptr, pattern)


def read_handler(image: bytes, index: int) -> Handler:
    base = HANDLER_TABLE + index * HANDLER_STRIDE
    raw = read_va(image, base, HANDLER_STRIDE)
    return Handler(
        index=index,
        flags=int.from_bytes(raw[0:4], "big"),
        execute=int.from_bytes(raw[4:8], "big"),
        status=int.from_bytes(raw[8:12], "big"),
        query=int.from_bytes(raw[12:16], "big"),
    )


def pattern_groups(pattern: bytes, unit: int) -> list[bytes]:
    if unit <= 0:
        return []
    groups: list[bytes] = []
    for chunk in pattern.split(bytes((PATTERN_TERMINATOR,))):
        if len(chunk) < unit:
            continue
        for i in range(0, len(chunk) - unit + 1, unit):
            groups.append(chunk[i:i + unit])
    return groups


def accepts(cmd: Command, data: bytes) -> bool:
    """True if the stock scanner would find a pattern group in `data`."""
    groups = pattern_groups(cmd.pattern, cmd.unit)
    if not groups:
        return False
    for group in groups:
        for start in range(0, max(1, len(data) - len(group) + 1)):
            if data[start:start + len(group)] == group:
                return True
    return False


def describe(image: bytes, cmd: int, data: bytes) -> dict:
    entry = read_command(image, cmd)
    handler = read_handler(image, entry.handler) if entry.handler else None
    return {
        "cmd": f"0x{cmd:02x}",
        "registered": bool(entry.handler or entry.unit or entry.pattern_va),
        "handler": f"0x{entry.handler:02x}",
        "unit": entry.unit,
        "pattern_va": f"0x{entry.pattern_va:x}",
        "pattern": entry.pattern.hex(" "),
        "groups": [g.hex(" ") for g in pattern_groups(entry.pattern, entry.unit)],
        "data": data.hex(" "),
        "accepted": accepts(entry, data) if entry.unit else True,
        "execute": f"0x{handler.execute:08x}" if handler else None,
        "query": f"0x{handler.query:08x}" if handler else None,
    }


def selftest() -> None:
    # Pinned facts from notes/APRS-TX.md (E8 MAIN image).
    assert CI_V_1C_PATTERN == b"\x00\xfd"
    assert pattern_groups(b"\x00\x01\x02\xfd", 1) == [b"\x00", b"\x01", b"\x02"]
    assert pattern_groups(b"\x00\x00\x00\x01\xfd", 2) == [b"\x00\x00", b"\x00\x01"]
    fake = Command(CI_V_1C, CI_V_1C_HANDLER, 1, 0xFFFBAE34, CI_V_1C_PATTERN)
    assert accepts(fake, b"\x00"), "1C 00 must be accepted"
    assert not accepts(fake, b"\x01"), "1C 01 must be rejected"
    # The stock scanner searches the data for a group, so 01 00 does contain
    # the 00 group; a bare 01 does not.  The handler reads its own byte.
    assert accepts(fake, b"\x01\x00")
    assert not accepts(fake, b"\x01")
    print("civ_tx selftest ok")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--image", type=Path, help="decrypted M_app.bin (1 MiB)")
    ap.add_argument("--cmd", type=lambda s: int(s, 0), help="CI-V command byte")
    ap.add_argument("--data", default="", help="data bytes as hex, e.g. 01")
    ap.add_argument("--dump", action="store_true", help="dump registered commands")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)

    if args.selftest:
        selftest()
        if not args.image:
            return 0

    if not args.image:
        ap.error("--image is required for a real query")

    image = load_image(args.image)

    if args.dump:
        for cmd in range(0x26):
            try:
                entry = read_command(image, cmd)
            except ImageError as exc:
                print(f"0x{cmd:02x}: {exc}", file=sys.stderr)
                continue
            if not (entry.handler or entry.unit or entry.pattern_va):
                continue
            print(
                f"0x{cmd:02x} handler=0x{entry.handler:02x} unit={entry.unit} "
                f"pattern={entry.pattern.hex(' ')}"
            )
        return 0

    if args.cmd is None:
        ap.error("--cmd is required (or use --dump/--selftest)")

    data = bytes.fromhex(args.data) if args.data else b""
    entry = read_command(image, args.cmd)
    if not (entry.handler or entry.unit or entry.pattern_va):
        print(f"cmd 0x{args.cmd:02x} is not registered")
        return 1
    result = describe(image, args.cmd, data)
    print(
        f"cmd {result['cmd']} handler {result['handler']} "
        f"match-unit {result['unit']} pattern '{result['pattern']}' "
        f"data '{result['data']}' -> "
        f"{'ACCEPTED' if result['accepted'] else 'REJECTED'}"
    )
    if result["execute"]:
        print(f"execute {result['execute']}  query {result['query']}")
    if args.cmd == CI_V_1C and result["pattern"] == "00 fd":
        print("1C TX (data 01) is filtered before the handler; see notes/APRS-TX.md")
    return 0 if result["accepted"] else 1


if __name__ == "__main__":
    sys.exit(main())
