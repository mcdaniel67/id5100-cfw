#!/usr/bin/env python3
"""PC side of the ID-5100 debug channel (notes/DEBUG-CHANNEL.md).

Talks FE FE 7E 7E <ascii> FD frames to the platform build over the SCI5 data
jack (RTS05 cable). Standard library only: termios, no pyserial.

    tools/dbg.py ping                      # finds the baud rate too
    tools/dbg.py peek 0x13909 1            # GPS fix state
    tools/dbg.py dump 0x1C000 64           # our pool
    tools/dbg.py poke 0x1C100 deadbeef     # RAM only unless --io
    tools/dbg.py watch 0x13B8A 12 --every 1

The radio enforces its own address policy (RAM, I/O, flash read-only). This
tool adds one more: pokes outside our pool (0x1C000-0x1FFFF) need --force,
and I/O pokes need --io. Bytes from stock output on the same jack (GPS NMEA,
for example) are skipped; only our frames are parsed.

Three protocol/layout versions exist. `ping` reports which one the connected
build speaks, and the tool picks that layout automatically:

  v1  overlay 0x1C100, 32-byte reads/writes        (historical)
  v2  overlay 0x1C200, tick 0x1C300, 120/56        (default build)
  v3  same as v2, but modules must END at 0x1E800  (INTEGRATED_BUILD)

v3 exists because the integrated build keeps the APRS receive state (ring +
control block) in 0x1E800-0x1F7FF; `load` therefore refuses any module image
that would reach it, and requires both the page and tick hooks to point inside
the uploaded image. Raw `poke`/`upload` remain explicit low-level tools.
"""
from __future__ import annotations

import argparse
import fcntl
import os
import select
import struct
import sys
import termios
import time
from pathlib import Path

try:
    import update_probe
except ImportError:  # imported as tools.dbg
    from . import update_probe

PREFIX = b"\xfe\xfe\x7e\x7e"
BAUDS = {4800: termios.B4800, 9600: termios.B9600, 19200: termios.B19200,
         38400: termios.B38400}
POOL_LO, POOL_HI = 0x1C000, 0x20000            # pool + module region


TCGETS2, TCSETS2 = 0x802C542A, 0x402C542B       # x86_64 <asm-generic/ioctls.h>
CBAUD, BOTHER = 0o010017, 0o010000
PCLK = 24_576_000                                 # MAIN SCI5 BRR = PCLK/(32*baud) - 1


def set_custom_baud(fd: int, baud: int) -> None:
    """Any rate via termios2/BOTHER (76800, 153600, ...)."""
    buf = bytearray(44)
    fcntl.ioctl(fd, TCGETS2, buf)
    iflag, oflag, cflag, lflag = struct.unpack_from("4I", buf, 0)
    cflag = (cflag & ~(CBAUD | (CBAUD << 16))) | BOTHER | (BOTHER << 16)
    struct.pack_into("4I", buf, 0, iflag, oflag, cflag, lflag)
    struct.pack_into("2I", buf, 36, baud, baud)
    fcntl.ioctl(fd, TCSETS2, buf)


class Port:
    def __init__(self, path: str, baud: int):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.flock(self.fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            os.close(self.fd)
            raise SystemExit(f"serial port already in use: {path}")
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = 0                                            # iflag
        attrs[1] = 0                                            # oflag
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag
        attrs[3] = 0                                            # lflag
        attrs[4] = attrs[5] = BAUDS.get(baud, termios.B9600)
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        bits = struct.pack("I", termios.TIOCM_DTR | termios.TIOCM_RTS)
        fcntl.ioctl(self.fd, termios.TIOCMBIS, bits)            # like the updater
        if baud not in BAUDS:
            set_custom_baud(self.fd, baud)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.buf = b""
        self.baud = baud
        self.layout = LAYOUTS["1"]

    def learn_version(self, reply: str | None) -> None:
        if reply and reply.startswith("pNI7O"):
            v = reply[5:6]
            if v in LAYOUTS:
                self.layout = LAYOUTS[v]
            else:                       # unknown capability set
                print(f"# unknown protocol {reply[1:]}: using the v3 layout",
                      file=sys.stderr)
                self.layout = LAYOUTS["3"]

    def switch(self, baud: int) -> None:
        termios.tcdrain(self.fd)
        if baud in BAUDS:
            attrs = termios.tcgetattr(self.fd)
            attrs[4] = attrs[5] = BAUDS[baud]
            termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        else:
            set_custom_baud(self.fd, baud)
        termios.tcflush(self.fd, termios.TCIFLUSH)
        self.buf = b""
        self.baud = baud

    def close(self):
        os.close(self.fd)

    def request(self, payload: str, timeout: float = 0.6, tries: int = 3) -> str | None:
        frame = PREFIX + payload.encode("ascii") + b"\xfd"
        # Lost acknowledgements are ambiguous for commands with side effects.
        # Never repeat a call or command-register write behind the user's back.
        if payload.startswith(("W", "C")):
            tries = 1
        for _ in range(tries):
            deadline = time.monotonic() + timeout
            sent = 0
            while sent < len(frame):
                if time.monotonic() >= deadline:
                    return None
                try:
                    sent += os.write(self.fd, frame[sent:])
                except BlockingIOError:
                    select.select([], [self.fd], [], 0.05)
            while time.monotonic() < deadline:
                r, _, _ = select.select([self.fd], [], [], 0.05)
                if r:
                    self.buf += os.read(self.fd, 512)
                reply = self._take()
                if reply is not None:
                    return reply
        return None

    def _take(self) -> str | None:
        while True:
            i = self.buf.find(PREFIX)
            if i < 0:
                self.buf = self.buf[-3:]
                return None
            j = self.buf.find(b"\xfd", i + 4)
            newer = self.buf.find(PREFIX, i + 4)
            if newer >= 0 and (j < 0 or newer < j):
                self.buf = self.buf[newer:]
                continue
            if j < 0:
                self.buf = self.buf[i:]
                return None
            body = self.buf[i + 4:j]
            self.buf = self.buf[j + 1:]
            if all(32 <= c < 127 for c in body):
                return body.decode("ascii")


def check(reply: str | None, want: str) -> str:
    if reply is None:
        raise SystemExit("no reply (wrong baud? radio not running the platform build? see --baud)")
    if reply.startswith("e"):
        raise SystemExit(f"radio refused: e{reply[1:]} "
                         "(A=address policy, L=length, X=hex, C=command)")
    if not reply.startswith(want):
        raise SystemExit(f"unexpected reply {reply!r}")
    return reply[1:]


# A full 120-byte read reply is ~260 bytes on the wire (~270 ms at 9600) and
# MAIN answers between foreground passes; long module compares lost replies at
# the 0.6 s x 3 default. Reads have no side effects, so give them more room.
READ_TIMEOUT, READ_TRIES = 1.0, 5


def peek(port: Port, addr: int, n: int) -> bytes:
    out = b""
    while n > 0:
        k = min(n, port.layout["read"])
        body = check(port.request(f"R{addr:08X}{k:02X}", READ_TIMEOUT, READ_TRIES), "r")
        if int(body[:8], 16) != addr:
            raise SystemExit(f"reply for 0x{int(body[:8], 16):08x}, asked 0x{addr:08x}")
        out += bytes.fromhex(body[8:])
        addr += k
        n -= k
    return out


# Pool layout per protocol version (ping reply "NI7O<v>"; target/platform/plat.h)
# mod/rx/util are the module image bounds: v3 stops before the APRS RX state.
LAYOUTS = {
    "1": dict(ovl=0x1C100, read=32, write=32),
    "2": dict(ovl=0x1C200, read=120, write=56, tick=0x1C300,
              mod=(0x1D000, 0x20000), util=0x1F800),
    "3": dict(ovl=0x1C200, read=120, write=56, tick=0x1C300,
              mod=(0x1D000, 0x1E800), rx=(0x1E800, 0x1F800), util=0x1F800),
}
LAYOUTS["4"] = {**LAYOUTS["3"], "ui_abi": 1}
BAUD_PARAMS = (0x1C1F0, 0x1C2F0)               # v1, v2; util/baud.c reads the v2 one
MOD_PTR = 0x1C00C                              # pool spare[1]: RAM module pointer
MOD_LO, MOD_HI = 0x1D000, 0x20000              # historical (v1/v2) module region
MOD_HDR = 16                                   # sizeof(struct ram_module)


UTIL_AT = 0x1F800                              # target/modules/util.ld


def module_bounds(layout: dict) -> tuple[int, int]:
    """Usable module image range for this layout (historical range if unset)."""
    return layout.get("mod", (MOD_LO, MOD_HI))


def require_standalone_module(image: bytes) -> None:
    if image[16:20] == b"LROM":
        raise SystemExit("Launcher depends on matching MAIN flash. Restore it by power cycling.")


def check_module(image: bytes, at: int, layout: dict) -> tuple[int, int]:
    """Validate a RAM module image before it is uploaded.

    Returns (page, tick) hook addresses. Raises SystemExit explaining the
    refusal. The image must fit the build's module region, be word aligned,
    and every non-zero hook must point inside the image itself - a hook
    outside it is a module linked for a different load address, and enabling
    one would run stock or RX-state memory as module code.
    """
    lo, hi = module_bounds(layout)
    end = at + len(image)
    if len(image) < MOD_HDR or image[:4] not in (b"RMOD", b"RMU1"):
        raise SystemExit("not a RAM module (expected RMOD or RMU1)")
    ui = image[:4] == b"RMU1"
    header = 20 if ui else MOD_HDR
    if ui and (layout.get("ui_abi") != 1 or len(image) <= header or
               int.from_bytes(image[4:8], "big") != 1):
        raise SystemExit("RMU1 requires a valid UI ABI 1 header and NI7O4")
    if at < lo or end > hi:
        raise SystemExit(f"module must fit 0x{lo:X}-0x{hi:X} "
                         f"(image {len(image)} B at 0x{at:x} ends at 0x{end:x})")
    if at % 4:
        raise SystemExit(f"module base 0x{at:x} is not 4-byte aligned")
    page = int.from_bytes(image[8:12], "big")
    tick = int.from_bytes(image[12:16], "big")
    hooks = [("page", page), ("tick", tick)]
    if ui:
        input_hook = int.from_bytes(image[16:20], "big")
        if not page or tick or not input_hook:
            raise SystemExit("RMU1 requires page and input hooks and a zero tick hook")
        hooks.append(("input", input_hook))
    for name, hook in hooks:
        if hook and not (at + header <= hook < end):
            raise SystemExit(f"{name} hook 0x{hook:x} is outside the image "
                             f"0x{at + header:x}-0x{end - 1:x} "
                             "(linked for another load address?)")
    return page, tick


DTCST = 0x8740C                                # RX610 DTC module start (manual 13.2.10)


def require_dtc_idle(port: "Port") -> None:
    """Refuse to replace or disable a module while the DTC runs.

    A DTC module (link4) points the DTC vector table at the module region;
    swapping the image under a running DTC would have it follow whatever
    bytes land there. Stock never starts the DTC.
    """
    if peek(port, DTCST, 1)[0] & 1:
        raise SystemExit("the DTC is running (a link module?): "
                         "run `tools/link0.py unload` first, or power-cycle")


def upload(port: "Port", image: bytes, at: int) -> None:
    write_pool(port, at, image)
    back = peek(port, at, len(image))
    if back != image:
        bad = next(i for i in range(len(image)) if back[i] != image[i])
        raise SystemExit(f"readback mismatch at 0x{at + bad:x}")


def write_pool(port: Port, addr: int, data: bytes) -> None:
    step = port.layout["write"]
    for o in range(0, len(data), step):
        chunk = data[o:o + step]
        check(port.request(f"W{addr + o:08X}{chunk.hex().upper()}"), "w")


def hexdump(addr: int, data: bytes) -> str:
    lines = []
    for o in range(0, len(data), 16):
        chunk = data[o:o + 16]
        text = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
        lines.append(f"{addr + o:08x}  {chunk.hex(' '):<47}  {text}")
    return "\n".join(lines)


def open_port(a) -> Port:
    if not getattr(a, "port", None):
        a.port = update_probe.DEFAULT_PORT
    if a.baud:
        p = Port(a.port, a.baud)
        p.learn_version(p.request("P", timeout=0.4, tries=2))
        return p
    for baud in (9600, 153600, 76800, 38400, 4800, 19200):
        p = Port(a.port, baud)
        reply = p.request("P", timeout=0.4, tries=2)
        if reply and reply.startswith("pNI7O"):
            print(f"# {a.port} @ {baud} baud, {reply[1:]}", file=sys.stderr)
            p.learn_version(reply)
            return p
        p.close()
    raise SystemExit("no debug channel at 9600/153600/76800/38400/4800/19200; is the platform build installed?")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", default=update_probe.DEFAULT_PORT)
    ap.add_argument("--baud", type=int, help="skip auto-detect (4800-153600)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("ping")
    p = sub.add_parser("peek"); p.add_argument("addr"); p.add_argument("n", nargs="?", default="4")
    p = sub.add_parser("dump"); p.add_argument("addr"); p.add_argument("n")
    p = sub.add_parser("poke"); p.add_argument("addr"); p.add_argument("hex")
    p.add_argument("--force", action="store_true", help="allow RAM outside our pool")
    p.add_argument("--io", action="store_true", help="allow I/O registers")
    p = sub.add_parser("say", help="put text on the version page (overlay)")
    p.add_argument("text"); p.add_argument("--line", type=int, default=5)
    p.add_argument("--col", type=int, default=1); p.add_argument("--width", type=int, default=30)
    p.add_argument("--scroll", action="store_true", help="marquee instead of static")
    p.add_argument("--speed", type=int, default=12, help="ticks per scroll step")
    p = sub.add_parser("overlay", help="overlay mode: off, ticks, or show settings")
    p.add_argument("mode", choices=["off", "ticks", "show"])
    p.add_argument("--line", type=int); p.add_argument("--col", type=int)
    p = sub.add_parser("load", help="upload a RAM module and enable it (power-cycle undoes it)")
    p.add_argument("bin"); p.add_argument("--at", default="0x1D000")
    sub.add_parser("unload", help="disable the RAM module")
    p = sub.add_parser("call", help="run RAM-module code, print r1")
    p.add_argument("addr")
    p = sub.add_parser("upload", help="write code/data to RAM and verify (no enable)")
    p.add_argument("bin"); p.add_argument("at")
    p = sub.add_parser("baud", help="switch the channel rate (both ends; power-cycle resets)")
    p.add_argument("rate", type=int, choices=[9600, 19200, 38400, 76800, 153600])
    sub.add_parser("tick", help="measure the background tick rate (protocol v2)")
    p = sub.add_parser("snap", help="save a range to a file (RAM snapshots, diffs)")
    p.add_argument("addr"); p.add_argument("end"); p.add_argument("-o", "--out", required=True)
    p.add_argument("--resume", action="store_true",
                   help="continue a previous -o file from where it stopped")
    p = sub.add_parser("watch"); p.add_argument("addr"); p.add_argument("n")
    p.add_argument("--every", type=float, default=0.5)
    p = sub.add_parser("capture",
                       help="log several RAM ranges to a file until stopped (Ctrl-C)")
    p.add_argument("-r", "--range", action="append", required=True, metavar="ADDR:LEN")
    p.add_argument("--every", type=float, default=0.5)
    p.add_argument("-n", "--count", type=int, default=0, help="samples then exit (0 = forever)")
    p.add_argument("-o", "--output", help="append here instead of stdout")
    a = ap.parse_args(argv)

    port = open_port(a)
    try:
        if a.cmd == "ping":
            print(check(port.request("P"), "p"))
        elif a.cmd in ("peek", "dump"):
            addr, n = int(a.addr, 0), int(a.n, 0)
            print(hexdump(addr, peek(port, addr, n)))
        elif a.cmd == "poke":
            addr, data = int(a.addr, 0), bytes.fromhex(a.hex)
            in_pool = POOL_LO <= addr and addr + len(data) <= POOL_HI
            is_io = 0x80000 <= addr < 0x90000
            if is_io and not a.io:
                raise SystemExit("I/O poke: pass --io (it can key the transmitter)")
            if not is_io and not in_pool and not a.force:
                raise SystemExit("poke outside the pool 0x1C000-0x1FFFF: pass --force")
            write_pool(port, addr, data)
            print(f"wrote {len(data)} bytes at 0x{addr:08x}")
        elif a.cmd == "say":
            text = a.text.encode("ascii", "replace")[:64]
            if not 0 <= a.line < 8 or a.line == 1:
                raise SystemExit("--line must be 0-7 and not 1 (the page signature)")
            mode = 2 if a.scroll else 1
            if a.scroll and len(text) < a.width:
                text = (text + b"   ") * ((a.width // (len(text) + 3)) + 1)
                text = text[:64]
            # text first, then the header (mode last) so a half-written update never shows
            write_pool(port, port.layout["ovl"] + 16, text)
            write_pool(port, port.layout["ovl"] + 1, bytes([a.line, a.col, a.width, max(1, a.speed), len(text)]))
            write_pool(port, port.layout["ovl"], bytes([mode]))
            print(f"overlay: {'marquee' if a.scroll else 'text'} on line {a.line}: {text.decode()!r}")
        elif a.cmd == "overlay":
            if a.mode == "show":
                raw = peek(port, port.layout["ovl"], 16 + 64)
                m, ln, col, w, sp, tl = raw[:6]
                tick, shown = int.from_bytes(raw[8:12], "big"), int.from_bytes(raw[12:16], "big")
                print(f"mode {m} line {ln} col {col} width {w} speed {sp} "
                      f"ticks {tick} shown {shown} text {raw[16:16 + tl].decode('ascii', 'replace')!r}")
            else:
                if a.line is not None or a.col is not None:
                    cur = peek(port, port.layout["ovl"] + 1, 2)
                    write_pool(port, port.layout["ovl"] + 1, bytes([a.line if a.line is not None else cur[0],
                                                     a.col if a.col is not None else cur[1]]))
                write_pool(port, port.layout["ovl"], bytes([0 if a.mode == "off" else 3]))
                print(f"overlay {a.mode}")
        elif a.cmd == "load":
            image, at = Path(a.bin).read_bytes(), int(a.at, 0)
            require_standalone_module(image)
            page, tick = check_module(image, at, port.layout)
            require_dtc_idle(port)
            write_pool(port, MOD_PTR, b"\0" * 4)            # disable first
            t0 = time.monotonic()
            write_pool(port, at, image)
            back = peek(port, at, len(image))
            if back != image:
                bad = next(i for i in range(len(image)) if back[i] != image[i])
                raise SystemExit(f"readback mismatch at 0x{at + bad:x}; module left disabled")
            write_pool(port, MOD_PTR, at.to_bytes(4, "big"))  # enable last
            lo, hi = module_bounds(port.layout)
            print(f"loaded {len(image)} B at 0x{at:x} (region 0x{lo:X}-0x{hi:X}) "
                  f"in {time.monotonic() - t0:.1f}s, "
                  f"page hook {('0x%x' % page) if page else 'none'}, "
                  f"tick hook {('0x%x' % tick) if tick else 'none'}; power-cycle to unload")
        elif a.cmd == "unload":
            require_dtc_idle(port)
            write_pool(port, MOD_PTR, b"\0" * 4)
            print("module disabled")
        elif a.cmd == "call":
            addr = int(a.addr, 0)
            body = check(port.request(f"C{addr:08X}", timeout=2.0), "c")
            print(f"0x{addr:08x} returned 0x{body[8:16]}")
        elif a.cmd == "upload":
            image, at = Path(a.bin).read_bytes(), int(a.at, 0)
            upload(port, image, at)
            print(f"uploaded {len(image)} B at 0x{at:x}")
        elif a.cmd == "baud":
            brr = PCLK // (32 * a.rate) - 1
            if PCLK % (32 * a.rate) or not 0 < brr <= 0x9F:
                raise SystemExit(f"{a.rate} does not divide PCLK {PCLK} exactly")
            util = Path(__file__).resolve().parent.parent / "target/modules/build/baud.bin"
            image = util.read_bytes()
            if peek(port, UTIL_AT, len(image)) != image:
                upload(port, image, UTIL_AT)
            for param in BAUD_PARAMS:                       # harmless in either layout
                write_pool(port, param, bytes([brr]))
            old = port.baud
            os.write(port.fd, PREFIX + f"C{UTIL_AT:08X}".encode() + b"\xfd")
            time.sleep(0.05)
            port.switch(a.rate)
            reply = port.request("P", timeout=0.5, tries=6)
            if not (reply and reply.startswith("pNI7O")):
                raise SystemExit(f"no answer at {a.rate} (was {old}); power-cycle restores the stock rate")
            print(f"channel now at {a.rate} baud (BRR {brr}); power-cycle restores the stock rate")
        elif a.cmd == "tick":
            if "tick" not in port.layout:
                raise SystemExit("this build has no tick hook (protocol below v2)")
            t = port.layout["tick"]
            a0, t0 = int.from_bytes(peek(port, t, 4), "big"), time.monotonic()
            time.sleep(2)
            a1, t1 = int.from_bytes(peek(port, t, 4), "big"), time.monotonic()
            print(f"tick: {(a1 - a0) / (t1 - t0):.0f} passes/s (counter {a1})")
        elif a.cmd == "snap":
            addr, end = int(a.addr, 0), int(a.end, 0)
            total, t0 = 0, time.monotonic()
            Path(a.out).parent.mkdir(parents=True, exist_ok=True)
            have = 0
            if a.resume and Path(a.out).exists():
                have = Path(a.out).stat().st_size       # a stock job can block the link
                addr += have
                total = have
                print(f"# resuming at 0x{addr:08x} ({have} bytes already)", file=sys.stderr)
            with open(a.out, "r+b" if have else "wb") as f:   # written as it goes
                if have:
                    f.truncate(have)
                    f.seek(have)
                for cur in range(addr, end, 512):
                    chunk = peek(port, cur, min(512, end - cur))
                    f.write(chunk)
                    f.flush()
                    total += len(chunk)
                    done = total / (end - addr)
                    eta = (time.monotonic() - t0) * (1 - done) / done
                    print(f"\r# 0x{addr + total:08x}  {done:5.1%}  eta {eta:4.0f}s",
                          end="", file=sys.stderr, flush=True)
            print(file=sys.stderr)
            print(f"wrote {total} bytes 0x{addr:08x}-0x{end:08x} to {a.out}")
        elif a.cmd == "capture":
            ranges = []
            for spec in a.range:
                ad, _, n = spec.partition(":")
                ranges.append((int(ad, 0), int(n or "1", 0)))
            last: dict = {}
            out = open(a.output, "a", buffering=1) if a.output else sys.stdout
            out.write(f"# capture {time.strftime('%Y-%m-%d %H:%M:%S')} "
                      + " ".join(f"0x{ad:06x}+{n}" for ad, n in ranges) + "\n")
            done = 0
            try:
                while a.count == 0 or done < a.count:
                    for ad, n in ranges:
                        data = peek(port, ad, n)
                        if data != last.get((ad, n)):
                            stamp = time.strftime('%H:%M:%S') + f".{int(time.time() * 1000) % 1000:03d}"
                            out.write(f"{stamp} 0x{ad:06x} {data.hex(' ')}\n")
                            last[(ad, n)] = data
                    done += 1
                    time.sleep(a.every)
            except KeyboardInterrupt:
                pass
            out.write(f"# capture end {time.strftime('%Y-%m-%d %H:%M:%S')} ({done} samples)\n")
            if a.output:
                out.close()
        elif a.cmd == "watch":
            addr, n = int(a.addr, 0), int(a.n, 0)
            last = None
            while True:
                data = peek(port, addr, n)
                if data != last:
                    print(time.strftime("%H:%M:%S"), data.hex(" "), flush=True)
                    last = data
                time.sleep(a.every)
    except KeyboardInterrupt:
        pass
    finally:
        port.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
