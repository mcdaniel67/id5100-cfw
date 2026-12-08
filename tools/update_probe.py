#!/usr/bin/env python3
"""Ask a radio in update mode for its identity block, and write nothing.

The recovery drill without a reflash. With the radio powered on holding QUICK
(app update listener), or sitting in the resident boot server, this sends the
updater's Boot_Mode_ON frame `34 84 04` at 38400 baud and prints the 32-byte
identity block (four 8-byte versions, wire order MAIN, SUB, CONTROLLER, DSP).
It never sends `34 84 00`, so no CPU is ever selected and no loader is sent.

    tools/update_probe.py
    tools/update_probe.py --port /dev/ttyUSB0   # or set ID5100_PORT

Identity `X.XX-EXX …` = the boot server (signature missing); real versions =
the app's listener. notes/BOOT-BLOCK.md, notes/INSTALL-PATH.md.
"""
from __future__ import annotations

import argparse
import fcntl
import glob
import os
import select
import struct
import sys
import termios
import time



def default_port() -> str:
    """$ID5100_PORT, else the only RT Systems RTS05 cable, else /dev/ttyUSB0."""
    if os.environ.get("ID5100_PORT"):
        return os.environ["ID5100_PORT"]
    cables = sorted(glob.glob("/dev/serial/by-id/*RTS05*"))
    return cables[0] if len(cables) == 1 else "/dev/ttyUSB0"


DEFAULT_PORT = default_port()


def open_port(path: str) -> int:
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        configure_port(fd)
    except (OSError, termios.error):
        os.close(fd)
        raise
    return fd


def configure_port(fd: int) -> None:
    attrs = termios.tcgetattr(fd)
    attrs[0] = attrs[1] = attrs[3] = 0
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    attrs[4] = attrs[5] = termios.B38400
    attrs[6][termios.VMIN] = attrs[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    fcntl.ioctl(fd, termios.TIOCMBIS, struct.pack("I", termios.TIOCM_DTR | termios.TIOCM_RTS))
    termios.tcflush(fd, termios.TCIOFLUSH)


def probe(fd: int, tries: int, wait: float) -> bytes | None:
    for _ in range(tries):
        termios.tcflush(fd, termios.TCIFLUSH)
        os.write(fd, b"\x34\x84\x04")
        got = b""
        deadline = time.monotonic() + wait
        while time.monotonic() < deadline:
            r, _, _ = select.select([fd], [], [], 0.05)
            if r:
                got += os.read(fd, 256)
        if len(got) >= 32:
            if len(got) != 32:
                raise ValueError(f"expected 32 identity bytes, received {len(got)}")
            return got
        if got:
            print(f"# partial reply ({len(got)} B): {got.hex(' ')}", file=sys.stderr)
    return None


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", default=DEFAULT_PORT)
    ap.add_argument("--tries", type=int, default=6)
    ap.add_argument("--wait", type=float, default=1.5)
    a = ap.parse_args(argv)
    try:
        fd = open_port(a.port)
        try:
            block = probe(fd, a.tries, a.wait)
        finally:
            os.close(fd)
    except (OSError, termios.error, ValueError) as exc:
        print(f"identity probe: {exc}", file=sys.stderr)
        return 1
    if block is None:
        print("no identity block: the radio is not in update mode, or the listener is unreachable")
        return 1
    ident = block[:32]
    names = ("MAIN", "SUB", "CONTROLLER", "DSP")
    recs = [ident[i * 8:(i + 1) * 8] for i in range(4)]
    for n, r in zip(names, recs):
        print(f"{n:<10} {r.decode('ascii', 'replace')}")
    boot = recs[0] == b"X.XX-EXX"
    print("source:", "resident boot server (placeholders)" if boot else "app update listener")
    return 0


if __name__ == "__main__":
    sys.exit(main())
