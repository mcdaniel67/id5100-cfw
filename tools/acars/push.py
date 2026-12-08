#!/usr/bin/env python3
"""Feed decoded ACARS messages to the RAM page on the radio head.

Reads JSON lines from acars_host (target/acars) on stdin and writes each
BCS-good message into the loaded ACARS module's `acars_box` over the debug
link. The box layout is target/modules/acars/view.h.

    arecord -q -f S16_LE -c1 -r48000 | work/acars/acars_host \\
        | python3 -m tools.acars.push --elf work/modules/acars.elf

    python3 -m tools.acars.push --elf ... --selftest   # labelled test entries

The tool checks the box magic before the first write and continues numbering
from the box's own total, so restarting it does not reuse slots. It writes RAM
inside the module region only; it never touches radio settings or I/O.
"""
from __future__ import annotations

import argparse
import json
import os
import struct
import subprocess
import sys

MAGIC = b"ACV1"
SLOTS = 8
ENTRY = 96                         # flight 8, reg 8, label 4, text 72, tag 4
HEADER = 12                        # magic, total, feed
FIELDS = ((8, "flight"), (8, "reg"), (4, "label"), (72, "text"))
MOD_LO, MOD_HI = 0x1D000, 0x1E800  # integrated module region (dbg.py layout v3/v4)
BOX_SIZE = HEADER + SLOTS * ENTRY


def ascii_field(value: str, size: int) -> bytes:
    raw = "".join(c if 32 <= ord(c) < 127 else "." for c in value).encode("ascii")
    return raw[:size].ljust(size, b"\0")


def pack_fields(msg: dict) -> bytes:
    """Entry bytes without the trailing tag (92 bytes)."""
    return b"".join(ascii_field(str(msg.get(key, "")), size) for size, key in FIELDS)


def entry_addr(box: int, number: int) -> int:
    return box + HEADER + ((number - 1) % SLOTS) * ENTRY


def plan_writes(box: int, number: int, msg: dict) -> list[tuple[int, bytes]]:
    """Ordered RAM writes for message `number` (see the protocol in view.h)."""
    at = entry_addr(box, number)
    fields = pack_fields(msg)
    return [
        (at + ENTRY - 4, b"\0\0\0\0"),            # hide the message being overwritten
        (at, fields),
        (at + ENTRY - 4, struct.pack(">I", number)),
        (box + 4, struct.pack(">I", number)),     # publish
    ]


def box_address(elf: str, nm: str) -> int:
    out = subprocess.run([nm, elf], check=True, capture_output=True, text=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == "_acars_box":
            return int(parts[0], 16)
    raise SystemExit(f"_acars_box not found in {elf}")


def check_box(box: int) -> None:
    if not (MOD_LO <= box and box + BOX_SIZE <= MOD_HI and box % 4 == 0):
        raise SystemExit(f"box 0x{box:x} is outside the module region")


SELFTEST = [
    {"flight": "TEST01", "reg": ".SELFTST", "label": "H1", "text": "SELFTEST: page and link check, not received traffic"},
    {"flight": "", "reg": ".SELFTST", "label": "_d", "text": ""},
    {"flight": "TEST02", "reg": ".SELFTST", "label": "Q0", "text": "SELFTEST second entry"},
]


class Radio:
    def __init__(self, port_path: str, baud: int | None):
        sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        import dbg  # noqa: E402  (tools/dbg.py)
        self.dbg = dbg
        self.port = dbg.open_port(argparse.Namespace(port=port_path, baud=baud))

    def read(self, addr: int, n: int) -> bytes:
        return self.dbg.peek(self.port, addr, n)

    def write(self, addr: int, data: bytes) -> None:
        self.dbg.write_pool(self.port, addr, data)


class DryRun:
    def __init__(self):
        self.total = 0

    def read(self, addr: int, n: int) -> bytes:
        return MAGIC + struct.pack(">I", self.total) if n == 8 else bytes(n)

    def write(self, addr: int, data: bytes) -> None:
        print(f"W {addr:08x} {data.hex()}")


def run(radio, box: int, messages, show=print) -> int:
    head = radio.read(box, 8)
    if head[:4] != MAGIC:
        raise SystemExit(f"no ACARS box at 0x{box:x} (read {head[:4]!r}); is acars.bin loaded?")
    number = struct.unpack(">I", head[4:8])[0]
    sent = 0
    for msg in messages:
        if not msg.get("crc_ok", True):
            continue
        number += 1
        for addr, data in plan_writes(box, number, msg):
            radio.write(addr, data)
        sent += 1
        show(f"#{number} {msg.get('flight') or '-':6} {msg.get('reg', '')[:8]:8} "
             f"{msg.get('label', '')} {msg.get('text', '')[:40]}")
    return sent


def json_lines(stream):
    for line in stream:
        line = line.strip()
        if not line:
            continue
        try:
            yield json.loads(line)
        except json.JSONDecodeError:
            print(f"# skipped non-JSON line: {line[:60]}", file=sys.stderr)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--elf", help="acars.elf from the module build (finds _acars_box)")
    ap.add_argument("--box", help="box address instead of --elf, e.g. 0x1d69c")
    ap.add_argument("--nm", default=os.path.expanduser("~/rx/bin/rx-elf-nm"))
    ap.add_argument("--port", default="/dev/serial/by-id/usb-RT_Systems_RTS05_Radio_Cable_RT63SY92-if00-port0")
    ap.add_argument("--baud", type=int)
    ap.add_argument("--selftest", action="store_true", help="send three labelled SELFTEST entries")
    ap.add_argument("--dry-run", action="store_true", help="print the writes, open no port")
    a = ap.parse_args(argv)
    if not a.elf and not a.box:
        ap.error("give --elf or --box")
    box = int(a.box, 0) if a.box else box_address(a.elf, a.nm)
    check_box(box)
    radio = DryRun() if a.dry_run else Radio(a.port, a.baud)
    messages = SELFTEST if a.selftest else json_lines(sys.stdin)
    sent = run(radio, box, messages)
    print(f"# {sent} message(s) written to 0x{box:x}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
