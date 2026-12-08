#!/usr/bin/env python3
"""Log MAIN's menu state live while someone walks the menus (notes/HEAD-UI.md).

On every change of screen id or cursor it prints: the screen id (0x13983), the
list state (0xBF1C-0xBF27), the decoded item list at 0x11068 ({type, id}; a
type-2 id is resolved through the 40-byte setting descriptors at 0xFFFA5968 to
its RAM variable and current value), and the page text in the 0xD1C buffer.
Read-only. Uses tools/dbg.py's Port; the channel must already be up.

    tools/menu_watch.py --seconds 300 --log work/snap/menu-walk.log
"""
from __future__ import annotations

import argparse
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dbg  # noqa: E402

SCREEN, LIST, STATE, PAGE = 0x13983, 0x11068, 0xBF1C, 0xD1C
DESC, DESC_N, DESC_SZ = 0xA5968, 256, 40            # image offset of 0xFFFA5968
IMAGE = Path(__file__).resolve().parent.parent / "work/images/M_app.bin"


def descriptors() -> list[dict]:
    d = IMAGE.read_bytes()
    out = []
    for i in range(DESC_N):
        r = d[DESC + i * DESC_SZ: DESC + (i + 1) * DESC_SZ]
        out.append(dict(var=struct.unpack(">I", r[0:4])[0], flags=r[4:8].hex(),
                        rng=struct.unpack(">I", r[16:20])[0],
                        fmt=struct.unpack(">I", r[20:24])[0]))
    return out


def text(b: bytes) -> str:
    return "".join(chr(c) if 32 <= c < 127 else "." for c in b)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", default="/dev/serial/by-id/usb-RT_Systems_RTS05_Radio_Cable_RT63SY92-if00-port0")
    ap.add_argument("--baud", type=int, default=153600)
    ap.add_argument("--seconds", type=float, default=300)
    ap.add_argument("--items", type=int, default=40, help="list entries to decode")
    ap.add_argument("--log", type=Path)
    a = ap.parse_args(argv)
    desc = descriptors()
    port = dbg.Port(a.port, a.baud)
    port.learn_version(port.request("P", timeout=0.4, tries=3))
    log = a.log.open("a") if a.log else None

    def say(s: str) -> None:
        print(s, flush=True)
        if log:
            log.write(s + "\n"); log.flush()

    last = None
    t_end = time.monotonic() + a.seconds
    try:
        while time.monotonic() < t_end:
            scr = int.from_bytes(dbg.peek(port, SCREEN, 2), "big")
            st = dbg.peek(port, STATE, 12)
            key = (scr, st)
            if key != last:
                last = key
                lst = dbg.peek(port, LIST, 3 * a.items)
                page = dbg.peek(port, PAGE, 9 + 32 * 8)
                say(f"\n=== {time.strftime('%H:%M:%S')} screen {scr} (0x{scr:x})  state {st.hex(' ')}")
                for k in range(a.items):
                    typ, ident = lst[3 * k], int.from_bytes(lst[3 * k + 1:3 * k + 3], "big")
                    if typ == 0 and ident == 0:
                        break
                    extra = ""
                    if typ == 2 and ident < DESC_N:
                        dd = desc[ident]
                        val = dbg.peek(port, dd["var"], 1)[0] if 0 < dd["var"] < 0x20000 else None
                        extra = (f"  -> desc {ident}: var 0x{dd['var']:x} = {val}"
                                 f"  range {dd['rng']} flags {dd['flags']} fmt 0x{dd['fmt']:x}")
                    say(f"  [{k:2}] type {typ} id {ident}{extra}")
                for ln in range(8):
                    row = page[9 + 32 * ln: 9 + 32 * (ln + 1)]
                    if any(32 < c < 127 for c in row):
                        say(f"  |{text(row)}|")
            time.sleep(0.1)
    except KeyboardInterrupt:
        pass
    finally:
        port.close()
        if log:
            log.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
