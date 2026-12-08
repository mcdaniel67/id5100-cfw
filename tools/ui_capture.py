#!/usr/bin/env python3
"""Read-only UI capture: sequential snapshots of the MAIN UI selectors/windows.

Repeats the same set of `dbg.py peek` reads N times and appends one JSON object
per sample to a JSONL file: raw hex, address/length, UTC timestamp and an ASCII
*render* of the bytes. Nothing is interpreted: the ASCII field is a byte view of
memory, not confirmed on-screen text, and the windows overlap depend on the
display mode (notes/APRS-UI.md, notes/APRS-UI.md).

Read-only by construction: only `R` (read) frames are sent; no poke, no module
load, no arming. One port owner; the port is closed in a finally block.

    tools/ui_capture.py --label home --samples 20 --interval 0.5
    tools/ui_capture.py --label f2 --samples 40 --interval 0.25 -o work/ui/f2.jsonl
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dbg  # noqa: E402

SCHEMA = 1
DEFAULT_PORT = "/dev/serial/by-id/usb-RT_Systems_RTS05_Radio_Cable_RT63SY92-if00-port0"
DEFAULT_OUTPUT = "work/ui-capture.jsonl"
MAX_SAMPLES = 1000

# Read map. Order is the wire order: selectors, display windows, input state.
# Meanings are from notes/APRS-UI.md; only the two "proven" labels below
# are static-fact, everything else is context for the capture.
SELECTORS = (
    ("0xCE9", 0x000CE9, 1),      # store+0x55: MAIN -> head current screen id
    ("0xE46", 0x000E46, 1),      # store+0x1B2: current legend group
    ("0xACFC", 0x00ACFC, 1),     # home/status mode byte (UI branch test)
    ("0x0AFC", 0x000AFC, 1),     # legend group byte read by FUN_fff41fac
    ("0x13983", 0x013983, 2),    # menu screen id, 16-bit: live 0x0001 in a menu
    ("0x1397B", 0x01397B, 1),    # band/display mode bits: 7 = band, 6 = home CE9 bit
    ("0xB08", 0x000B08, 1),      # legend display gate (bit 7)
)
WINDOWS = (
    ("0xD1C", 0x000D1C, 90),     # 3 x 30 legend rows (overlaps the band record)
    ("0xAD4", 0x000AD4, 30),     # legend config, 3 groups x 10 bytes
    ("0xE28", 0x000E28, 30),     # observed home F-page header + five labels
)
INPUTS = (
    ("0x12046", 0x012046, 3),    # live inbound event publish slot
    ("0x12002", 0x012002, 3),    # latched event work copy
    ("0x11D3A", 0x011D3A, 1),    # input prefilter state bits
)

ASCII_NOTE = (
    "ascii_preview is a byte-for-byte printable render (non-printables as '.'); "
    "it is not confirmed on-screen text. 0xD1C/0xD20 windows are mode-dependent "
    "and overlap; a value read here may belong to another builder in this mode."
)


def ascii_preview(data: bytes) -> str:
    return "".join(chr(b) if 32 <= b < 127 else "." for b in data)


def _read_record(addr: int, data: bytes) -> dict:
    return {
        "addr": f"0x{addr:08X}",
        "length": len(data),
        "hex": data.hex().upper(),
        "ascii_preview": ascii_preview(data),
    }


def _samples(text: str) -> int:
    try:
        value = int(text)
    except ValueError:
        raise argparse.ArgumentTypeError(f"not an integer: {text!r}")
    if not 1 <= value <= MAX_SAMPLES:
        raise argparse.ArgumentTypeError(
            f"must be 1..{MAX_SAMPLES}, got {value}")
    return value


def _interval(text: str) -> float:
    try:
        value = float(text)
    except ValueError:
        raise argparse.ArgumentTypeError(f"not a number: {text!r}")
    if not math.isfinite(value) or value < 0:
        raise argparse.ArgumentTypeError(
            f"must be a finite, non-negative number of seconds, got {text!r}")
    return value


def parse_args(argv=None) -> argparse.Namespace:
    ap = argparse.ArgumentParser(
        description="Read-only sequential capture of the MAIN UI selectors "
                    "and display windows into JSONL.")
    ap.add_argument("--port", default=DEFAULT_PORT)
    ap.add_argument("--baud", type=int,
                    help="skip auto-detect (the platform build's baud)")
    ap.add_argument("--label", default="unlabelled",
                    help="free-form tag recorded with the session and samples")
    ap.add_argument("--samples", type=_samples, default=1,
                    help=f"number of snapshots, 1..{MAX_SAMPLES} (default 1)")
    ap.add_argument("--interval", type=_interval, default=1.0,
                    help="seconds between snapshots (default 1.0)")
    ap.add_argument("-o", "--output", default=DEFAULT_OUTPUT,
                    help=f"JSONL path, appended (default {DEFAULT_OUTPUT})")
    return ap.parse_args(argv)


def session_record(port, args) -> dict:
    return {
        "schema": SCHEMA,
        "type": "session",
        "tool": "tools/ui_capture.py",
        "label": args.label,
        "port": args.port,
        "baud": getattr(port, "baud", None),
        "protocol_layout": dict(getattr(port, "layout", {})),
        "samples": args.samples,
        "interval_s": args.interval,
        "read_only": True,
        "started_utc": datetime.now(timezone.utc).isoformat(
            timespec="milliseconds"),
        "reads": [
            {"kind": kind, "addr": f"0x{addr:08X}", "length": n}
            for kind, group in (("selectors", SELECTORS),
                                ("windows", WINDOWS),
                                ("inputs", INPUTS))
            for _, addr, n in group
        ],
        "ascii_note": ASCII_NOTE,
    }


def sample(port, index: int, label: str, started: float,
           peek_fn=dbg.peek, clock=time.monotonic) -> dict:
    record = {
        "schema": SCHEMA,
        "type": "sample",
        "sample": index + 1,
        "label": label,
        "utc": datetime.now(timezone.utc).isoformat(timespec="milliseconds"),
        "mono_s": round(clock() - started, 3),
    }
    for kind, group in (("selectors", SELECTORS),
                        ("windows", WINDOWS),
                        ("inputs", INPUTS)):
        record[kind] = {
            name: _read_record(addr, peek_fn(port, addr, n))
            for name, addr, n in group
        }
    record["ascii_note"] = ASCII_NOTE
    return record


def capture(port, args, out, peek_fn=None, clock=None, sleep=None) -> int:
    peek_fn = peek_fn or dbg.peek
    clock = clock or time.monotonic
    sleep = sleep or time.sleep
    started = clock()
    for index in range(args.samples):
        record = sample(port, index, args.label, started,
                        peek_fn=peek_fn, clock=clock)
        out.write(json.dumps(record, ensure_ascii=False) + "\n")
        out.flush()
        if index + 1 < args.samples:
            sleep(args.interval)
    return 0


def main(argv=None) -> int:
    args = parse_args(argv)
    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("a", encoding="utf-8") as out:
        port = dbg.open_port(args)
        try:
            out.write(json.dumps(session_record(port, args)) + "\n")
            out.flush()
            return capture(port, args, out)
        finally:
            port.close()


if __name__ == "__main__":
    raise SystemExit(main())
