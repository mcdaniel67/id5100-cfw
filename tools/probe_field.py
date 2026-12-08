#!/usr/bin/env python3
"""Pin a radio RAM field by diffing two operator-visible states.

The runner needs two things it cannot guess: the selected band's operating
frequency and the receive-busy state. Both live somewhere in stock RAM and are
found the same way: sample a set of candidate windows, have the operator make
one visible change, sample again, and diff. Read-only.

    tools/probe_field.py sample --name before
    # operator: change the selected VFO to another frequency (or open squelch)
    tools/probe_field.py sample --name after
    tools/probe_field.py diff before after

Samples are stored as JSON under `work/bench/` (ignored). `diff` prints every
changed byte with its window, which is what turns a candidate into a pin.

Windows are chosen from the constant map: the per-band/operating structs around
0x0640, the VFO copies near 0x0520/0x0AB0/0x1F60 and the live-state block at
0x12000 (a control window: it must NOT move for a frequency change).
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import dbg  # noqa: E402

STORAGE = ROOT / "work" / "bench"
WINDOWS = (
    (0x0500, 0x0060),   # VFO copies / flags
    (0x0640, 0x0120),   # operating struct, per-band fields
    (0x0A80, 0x00E0),   # second copy
    (0x1F40, 0x0070),   # highest live records (per-band pairs)
    (0x12000, 0x0100),  # live state block: control window, must not move
)


def sample(name: str, baud: int) -> int:
    class Args:
        port = "/dev/serial/by-id/usb-RT_Systems_RTS05_Radio_Cable_RT63SY92-if00-port0"
    Args.baud = baud
    STORAGE.mkdir(parents=True, exist_ok=True)
    path = STORAGE / f"{name}.json"
    if path.exists():
        print(f"refusing to overwrite {path}", file=sys.stderr)
        return 1
    port = dbg.open_port(Args())
    try:
        data = {f"{base:06x}": dbg.peek(port, base, length).hex() for base, length in WINDOWS}
        state = dbg.peek(port, 0x13909, 1).hex()
        version = dbg.peek(port, 0xFFF00480, 8).decode("ascii", "replace")
    finally:
        port.close()
    path.write_text(json.dumps({"version": version, "gps_state": state, "windows": data}, indent=1) + "\n")
    print(f"wrote {path}")
    return 0


CONTROL_WINDOWS = (0x12000,)   # must not move for a frequency/squelch change
FREQ_MIN_HZ, FREQ_MAX_HZ = 80_000_000, 170_000_000


def _hint(base: int, offset: int, raw_a: bytes, raw_b: bytes) -> str:
    """Name what a changed span could be, so a pin needs no follow-up guess."""
    address = base + offset
    # a 4-byte big-endian frequency word covering this byte
    for start in (offset - 3, offset - 2, offset - 1, offset):
        if 0 <= start <= len(raw_a) - 4:
            for raw in (raw_a, raw_b):
                value = int.from_bytes(raw[start:start + 4], "big")
                if FREQ_MIN_HZ <= value <= FREQ_MAX_HZ:
                    return f"  <- possible frequency {value / 1e6:.4f} MHz at 0x{base + start:06x}"
    return ""


def diff(first: str, second: str) -> int:
    a = json.loads((STORAGE / f"{first}.json").read_text())
    b = json.loads((STORAGE / f"{second}.json").read_text())
    moved = 0
    for base_hex, chunk_a in a["windows"].items():
        base = int(base_hex, 16)
        raw_a, raw_b = bytes.fromhex(chunk_a), bytes.fromhex(b["windows"][base_hex])
        for offset, (old, new) in enumerate(zip(raw_a, raw_b)):
            if old != new:
                moved += 1
                print(f"  0x{base + offset:06x}  {old:02x} -> {new:02x}" + _hint(base, offset, raw_a, raw_b))
    print(f"{moved} byte(s) changed")
    if moved and any(base == c for c in CONTROL_WINDOWS for base in (int(h, 16) for h in a["windows"])):
        for control in CONTROL_WINDOWS:
            key = f"{control:06x}"
            if key in a["windows"] and a["windows"][key] != b["windows"][key]:
                print(f"  NOTE: control window 0x{control:06x} moved; treat this diff as noise")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--baud", type=int, default=153600)
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("sample")
    s.add_argument("--name", required=True)
    d = sub.add_parser("diff")
    d.add_argument("first")
    d.add_argument("second")
    args = ap.parse_args()
    owner = subprocess.run(["fuser", "/dev/ttyUSB0"], capture_output=True, text=True)
    if owner.returncode != 1:
        raise SystemExit("serial port occupied: " + owner.stdout + owner.stderr)
    return sample(args.name, args.baud) if args.cmd == "sample" else diff(args.first, args.second)


if __name__ == "__main__":
    raise SystemExit(main())
