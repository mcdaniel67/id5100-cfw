#!/usr/bin/env python3
"""Control and read the in-radio ACARS experiment (target/modules/acarsrx).

    python3 tools/dbg.py load work/modules/acarsrx.bin
    python3 -m tools.acars.inradio status --elf work/modules/acarsrx.elf [--watch 2]
    python3 -m tools.acars.inradio stop   --elf ...    # always before unload
    python3 -m tools.acars.inradio start  --elf ...

`stop` clears the module's ctl byte, waits for its tick to release CMT3, the
DTC and the ICU routing, and confirms DTCST reads 0. RAM writes only: the
module's own status block, nothing in stock RAM or I/O.
"""
from __future__ import annotations

import argparse
import os
import struct
import subprocess
import sys
import time

MAGIC = 0x41525831                     # "ARX1"
FMT = ">IBBBBi9I4HI"                   # struct acarsrx_state (acarsrx.h)
FIELDS = ("magic ctl eq_stages reason pad eq_a ticks starts samples frames rejected "
          "gaps behind lost last_ms lvl_mean lvl_dev lvl_min lvl_max messages").split()
SIZE = struct.calcsize(FMT)
MSG = 7 + 8 + 3 + 26
REASONS = ["running", "paused: transmit", "yield: APRS receiver", "paused: DTC in use",
           "stopped: lost resource", "stopped by host"]
DTCST = 0x8740C


def symbols(elf: str, nm: str) -> dict[str, int]:
    out = subprocess.run([nm, elf], check=True, capture_output=True, text=True).stdout
    return {p[2]: int(p[0], 16) for p in (l.split() for l in out.splitlines()) if len(p) == 3}


def decode(raw: bytes) -> dict:
    return dict(zip(FIELDS, struct.unpack(FMT, raw[:SIZE])))


def text(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("ascii", "replace")


def describe(s: dict, msgs: list[bytes]) -> str:
    reason = REASONS[s["reason"]] if s["reason"] < len(REASONS) else f"? {s['reason']}"
    lines = [f"{reason}; ticks {s['ticks']} starts {s['starts']} samples {s['samples']} "
             f"gaps {s['gaps']} behind {s['behind']} lost {s['lost']}",
             f"AN11 level mean {s['lvl_mean']} dev {s['lvl_dev']} "
             f"min {s['lvl_min']} max {s['lvl_max']} (10-bit ADC)",
             f"frames {s['messages']} BCS-rejected candidates {s['rejected']}"]
    count = min(s["messages"], len(msgs))
    for k in range(count):
        m = msgs[(s["messages"] - 1 - k) % len(msgs)]
        lines.append(f"  {text(m[:7]) or '-':6} {text(m[7:15]):8} {text(m[15:18]):2} {text(m[18:44])}")
    return "\n".join(lines)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("cmd", choices=["status", "stop", "start"])
    ap.add_argument("--elf", required=True)
    ap.add_argument("--nm", default=os.path.expanduser("~/rx/bin/rx-elf-nm"))
    ap.add_argument("--port", default="/dev/serial/by-id/usb-RT_Systems_RTS05_Radio_Cable_RT63SY92-if00-port0")
    ap.add_argument("--baud", type=int)
    ap.add_argument("--watch", type=float, help="repeat status every N seconds")
    a = ap.parse_args(argv)
    sym = symbols(a.elf, a.nm)
    state, msgs = sym["_acarsrx"], sym["_acarsrx_msgs"]
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    import dbg  # noqa: E402
    port = dbg.open_port(argparse.Namespace(port=a.port, baud=a.baud))
    s = decode(dbg.peek(port, state, SIZE))
    if s["magic"] != MAGIC:
        raise SystemExit(f"no acarsrx state at 0x{state:x}; is acarsrx.bin the loaded module?")
    if a.cmd in ("stop", "start"):
        dbg.write_pool(port, state + 4, bytes([0 if a.cmd == "stop" else 1]))
        for _ in range(20):
            time.sleep(0.1)
            s = decode(dbg.peek(port, state, SIZE))
            dtc = dbg.peek(port, DTCST, 1)[0] & 1
            if a.cmd == "stop" and s["reason"] == 5 and not dtc:
                print("stopped: CMT3, DTC and routing released; safe to unload")
                return 0
            if a.cmd == "start" and s["reason"] != 5:
                print(f"started: {REASONS[s['reason']] if s['reason'] < len(REASONS) else s['reason']}")
                return 0
        raise SystemExit(f"{a.cmd} not confirmed (reason {s['reason']}, DTCST {dtc}); power-cycle if unsure")
    while True:
        raw = dbg.peek(port, msgs, MSG * 4)
        print(describe(s, [raw[i * MSG:(i + 1) * MSG] for i in range(4)]))
        if not a.watch:
            return 0
        time.sleep(a.watch)
        print()
        s = decode(dbg.peek(port, state, SIZE))


if __name__ == "__main__":
    raise SystemExit(main())
