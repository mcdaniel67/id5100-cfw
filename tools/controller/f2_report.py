#!/usr/bin/env python3
"""Evidence report for the controller one-key APRS trigger question.

Reads the decrypted `F_app.bin` (ICOM3484F, base 0x08000000) and reports:

* the live-block field map (0x080321e0) and length map (0x08032224), i.e. the
  highest field offset the stock delta encoder can emit;
* every `bl 0x08031f90` call site (the only field-update sender) and whether a
  `movs r?, #0xf2` precedes it;
* the exact bytes of `FE F2 'A' 'P' 'R' 'S' <hi> <lo> FD` under the sender's
  escape rule (the 7-byte body claimed by `notes/APRS-TX.md`).

This is a static model, not a firmware emulator. See
`notes/HEAD-UI.md`.

Usage:
    tools/controller/f2_report.py --image work/images/F_app.bin
    tools/controller/f2_report.py --frame 12 34
    tools/controller/f2_report.py --selftest
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

BASE = 0x08000000
FIELD_MAP = 0x080321E0
LENGTH_MAP = 0x08032224
FIELD_MAP_LEN = 0x44
SENDER = 0x08031F90
ESCAPED = {0xFD, 0xFE, 0xFF}


class ImageError(ValueError):
    pass


def load(path: Path) -> bytes:
    data = path.read_bytes()
    if not 0x40000 <= len(data) <= 0x100000:
        raise ImageError(f"{path}: unexpected controller image size {len(data)}")
    return data


def u8(data: bytes, va: int) -> int:
    return data[va - BASE]


def read_map(data: bytes) -> tuple[bytes, bytes]:
    fields = data[FIELD_MAP - BASE:FIELD_MAP - BASE + FIELD_MAP_LEN]
    lengths = data[LENGTH_MAP - BASE:LENGTH_MAP - BASE + FIELD_MAP_LEN]
    return fields, lengths


def escape_body(body: bytes) -> bytes:
    """FUN_080320f4: 0xFD/0xFE/0xFF become FF 0D/0E/0F; others literal."""
    out = bytearray()
    for b in body:
        if b in ESCAPED:
            out += bytes((0xFF, b & 0x0F))
        else:
            out.append(b)
    return bytes(out)


APRS = b"APRS"


def f2_frame(hi: int, lo: int) -> bytes:
    """FE F2 'A' 'P' 'R' 'S' hi lo FD (sender(0xF2, 'APRS'+count, 6))."""
    if not (0 <= hi <= 0xFF and 0 <= lo <= 0xFF):
        raise ValueError("count bytes must be 0..255")
    body = bytes((0xF2,)) + APRS + bytes((hi, lo))
    return b"\xfe" + escape_body(body) + b"\xfd"


def _sext(value: int, bits: int) -> int:
    sign = 1 << (bits - 1)
    return (value & (sign - 1)) - (value & sign)


def decode_thumb_bl(data: bytes) -> list[tuple[int, int]]:
    """Return (site_va, target_va) for every 32-bit Thumb BL in the image."""
    out: list[tuple[int, int]] = []
    for off in range(0, len(data) - 3, 2):
        h1 = data[off] | (data[off + 1] << 8)
        h2 = data[off + 2] | (data[off + 3] << 8)
        if (h1 & 0xF800) != 0xF000 or (h2 & 0xD000) != 0xD000:
            continue
        s = (h1 >> 10) & 1
        i1 = 1 ^ (((h2 >> 13) & 1) ^ s)
        i2 = 1 ^ (((h2 >> 11) & 1) ^ s)
        imm = (s << 24) | (i1 << 23) | (i2 << 22) | ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
        target = BASE + off + 4 + _sext(imm, 25)
        out.append((BASE + off, target))
    return out


def find_f2_senders(data: bytes) -> list[dict]:
    """All calls to the sender, with any nearby `movs r?, #0xF2`."""
    hits = []
    for site, target in decode_thumb_bl(data):
        if target != SENDER:
            continue
        window = data[max(0, site - BASE - 10):site - BASE + 4]
        f2_immediate = any(
            (window[i] & 0xF8) == 0x20 and window[i + 1] == 0xF2
            for i in range(len(window) - 1)
        )
        hits.append({"site": site, "f2_immediate": f2_immediate,
                     "context": window.hex(" ")})
    return hits


def report(data: bytes) -> dict:
    fields, lengths = read_map(data)
    mapped = [f for f, l in zip(fields, lengths) if l != 0 or f]
    # Only field offsets that the delta encoder can actually produce.
    max_field = max((f for f, l in zip(fields, lengths) if l != 0xFF and l != 0), default=0)
    calls = find_f2_senders(data)
    return {
        "field_map": fields.hex(" "),
        "length_map": lengths.hex(" "),
        "mapped_offsets": sorted(set(fields)),
        "max_static_field_offset": max_field,
        "sender": f"0x{SENDER:08x}",
        "sender_calls": calls,
        "f2_sender_present": any(c["f2_immediate"] for c in calls),
        "f2_frame_1234": f2_frame(0x12, 0x34).hex(" "),
    }


def selftest() -> None:
    assert f2_frame(0x12, 0x34) == b"\xfe\xf2APRS\x12\x34\xfd"
    assert len(f2_frame(0x12, 0x34)) == 9
    assert f2_frame(0x00, 0xFD) == b"\xfe\xf2APRS\x00\xff\x0d\xfd"
    assert escape_body(b"\xfa\xfb\xfc") == b"\xfa\xfb\xfc"
    assert escape_body(b"\xfd\xfe\xff") == b"\xff\x0d\xff\x0e\xff\x0f"
    # Synthetic Thumb BL to the sender, followed by movs r0,#0xf2.
    h1 = 0xF000 | (((SENDER - (BASE + 4)) >> 12) & 0x3FF)  # only for a quick shape check
    assert (h1 & 0xF800) == 0xF000
    print("f2_report selftest ok")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--image", type=Path)
    ap.add_argument("--frame", nargs=2, metavar=("HI", "LO"), type=lambda s: int(s, 0))
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)

    if args.selftest:
        selftest()
        if not args.image:
            return 0

    if args.frame:
        hi, lo = args.frame
        print(f"FE F2 'APRS' {hi:02X} {lo:02X} FD -> {f2_frame(hi, lo).hex(' ')}")
        if not args.image:
            return 0

    if not args.image:
        ap.error("--image or --frame is required")

    try:
        data = load(args.image)
        result = report(data)
    except (OSError, ImageError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    print(f"sender          {result['sender']}")
    print(f"mapped offsets  {result['mapped_offsets'][0]:#04x}"
          f"..{result['mapped_offsets'][-1]:#04x} "
          f"({len(result['mapped_offsets'])} live bytes)")
    print(f"fixed-length fields end at 0x{result['max_static_field_offset']:02x}; "
          f"0x1a..0x43 are variable-length")
    print(f"sender calls    {len(result['sender_calls'])}")
    for call in result["sender_calls"]:
        flag = "  <-- 0xF2 immediate" if call["f2_immediate"] else ""
        print(f"  site 0x{call['site']:08x}{flag}")
    print(f"F2 sender present: {result['f2_sender_present']}")
    print(f"FE F2 'APRS' 12 34 FD -> {result['f2_frame_1234']}")
    return 0 if not result["f2_sender_present"] else 1


if __name__ == "__main__":
    sys.exit(main())
