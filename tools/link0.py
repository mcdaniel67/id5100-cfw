#!/usr/bin/env python3
"""Manage link0 through link4 RAM modules over RTS05 (notes/LINK.md).

    python3 tools/link0.py status
    python3 tools/link0.py status --image target/modules/build/link4.bin

For link4, keep the matching .bin and .elf together. Pass the installed
build to status, remote-auth, remote-revoke and unload. Before switching
builds, revoke remote control and unload using the old image. Load replaces
the running tick module. Unload stops link4 DTC transfers and SCI4 before
the update-entry utility can reuse the RAM. Use one serial owner at a time.

remote-auth grants web head input for an approximate duration. msg-auth
separately permits phone message transmission. msg-revoke also disarms AUTO.
"""
from __future__ import annotations

import argparse
import hashlib
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import cfw_build
import dbg  # noqa: E402

BASE = 0x1D000
SHADOW, SHADOW_END = 0x1E000, 0x1E444
LINK4_LIMIT = 0x1E448   # link4 keeps no shadow; its transmit buffer starts here
# I/O registers read little-endian byte-wise: MSTPCRB bit 27 (SCI4) is bit 3 of 0x80017.
MSTPB_SCI4_BYTE, MSTPB_SCI4_BIT = 0x80017, 0x08
SCI4_SCR = 0x88262
# Phone messaging (target/link_msg.h; LINK_MSG resident + link2 module).
MSG_BOX, MSG_BOX_MAGIC = 0x1E700, b"LMB1"
MSG_STATE, MSG_STATE_MAGIC = 0x1C4C0, b"MSG1"
COMMAND = 0x1C3F8
MSG_RESULTS = ("ok", "unauthorized", "invalid", "identity", "duplicate", "rate", "busy",
               "cancelled", "interrupted")
MSG_BOX_STATES = ("empty", "offered", "accepted", "rejected", "sent", "failed")
# Remote head input (link3 and link4, notes/LINK.md "Remote head input").
HEAD_EVT = 0x12046
PASSES_PER_S = 1130                   # main-loop passes per second (approximate)
REMOTE_MINUTES_MAX = 240              # the module compares until-passes as signed 32-bit
RIN_ON, RIN_ACTIVE, RIN_CLS = 28, 29, 30   # offsets in struct rin (link0.c)
# link4 (notes/LINK.md "link4"): TXI4 drives the DTC, vector table at BASE.
DTCST, DTCVBR, ISELR232, IR232, IER1D = 0x8740C, 0x87404, 0x871E8, 0x870E8, 0x8721D
ISELR231, IR231, IER1C = 0x871E7, 0x870E7, 0x8721C   # RXI4: the launcher's receive ring
MSTPA_DTC_BYTE, MSTPA_DTC_BIT = 0x80013, 0x08   # MSTPCRA bit 27, byte-wise little-endian
SCI4_BRR = 0x88261
LINK4_TX_ROUTING = (ISELR232, IER1D)            # set by link4 while a DTC frame is out
IDLE = [  # address, expected bytes (MAIN 1.82, disarmed, no TX, no command queued)
    (0x1C318, bytes(4)), (0x8C000, b"\0"), (0x8C060, b"\0"), (0x871E8, b"\0"),
    (0x8721D, b"\x0c"), (0x1C32C, bytes(2)), (0x11D3B, bytes(1)), (0x1C3F8, bytes(1)),
]


def open_port(dev: str) -> dbg.Port:
    p = dbg.Port(dev, 9600)
    r = p.request("P")
    if r != "pNI7O4":
        p.close()
        raise SystemExit(f"expected pNI7O4, got {r!r}")
    p.learn_version(r)
    p.layout = dict(p.layout, read=32, write=16)
    return p


def constant_ranges(elf: Path) -> list[tuple[int, int]]:
    """Address ranges of the ELF's allocated, read-only sections (module header,
    code, rodata, DTC vector): what an installed copy must match byte for byte.
    Writable .data/.bss change at run time and are skipped."""
    import struct
    try:
        b = elf.read_bytes()
    except OSError:
        return []
    if b[:4] != b"\x7fELF" or b[4] != 1:
        return []
    e = ">" if b[5] == 2 else "<"
    shoff, = struct.unpack_from(e + "I", b, 0x20)
    shentsize, shnum = struct.unpack_from(e + "HH", b, 0x2E)
    out = []
    for i in range(shnum):
        _, kind, flags, addr, _, size = struct.unpack_from(e + "IIIIII", b, shoff + i * shentsize)
        if kind == 1 and flags & 2 and not flags & 1 and size:   # PROGBITS, ALLOC, not WRITE
            out.append((addr, addr + size))
    return sorted(out)


def installed_is(p: dbg.Port, image: Path | None) -> bool:
    """The module at BASE is exactly this image: header and every read-only
    section read back from MAIN. The 32-byte tick signature alone cannot tell
    builds apart (link4 rx3, rx4 and rx5 share it)."""
    if image is None or not image.is_file():
        return False
    data = image.read_bytes()
    ranges = constant_ranges(image.with_suffix(".elf"))
    _, tick = dbg.check_module(data, BASE, p.layout)
    if not ranges or ranges[0] != (BASE, BASE + 16) or \
            not any(lo <= tick < hi for lo, hi in ranges):
        return False
    if data[16:20] == b"LROM":
        if (BASE + 16, BASE + 52) not in ranges:
            return False
        # The immutable RAM stamp identifies the linked code in MAIN flash.
        ranges = [(lo, hi) for lo, hi in ranges if not (0xfffcdd18 <= lo < hi <= 0xfffd0118)]
    if any(lo < BASE or hi > BASE + len(data) for lo, hi in ranges):
        return False
    if dbg.peek(p, dbg.MOD_PTR, 4) != BASE.to_bytes(4, "big"):
        return False
    return all(dbg.peek(p, lo, hi - lo) == data[lo - BASE:hi - BASE] for lo, hi in ranges)


def matches_link1(p: dbg.Port, image: Path | None) -> bool:
    """Only release P05 for the duplex image we can identify on the device."""
    if image is None or not image.is_file():
        return False
    elf = image.with_suffix(".elf")
    if not symbol(elf, "_peer"):
        return False
    _, tick = dbg.check_module(image.read_bytes(), BASE, p.layout)
    if not tick or tick != symbol(elf, "_tick"):
        return False
    return installed_is(p, image)


SERVICE_COOKIE = 0x1C3F0   # "SVC1" once the integrated service has started


def integrated_layout(ver: bytes) -> bool:
    """Our static name, or MAIN 1.82-E00 or later: the RAM layout this tool assumes."""
    if ver == cfw_build.FAMILY.encode("ascii"):
        return True
    try:
        major, minor = ver.decode("ascii").removesuffix("-E00").split(".")
        return ver.endswith(b"-E00") and (int(major), int(minor)) >= (1, 82)
    except (UnicodeDecodeError, ValueError):
        return False


def idle_checks(p: dbg.Port, want_ptr: bool | None = None, image: Path | None = None) -> None:
    # Gate on what the radio reports, not a version list: the integrated
    # layout (1.82 on) and a started service. Module images carry their own
    # link-time bounds, and load/remote commands compare the installed bytes.
    ver = dbg.peek(p, 0xFFF00480, 8)
    if not integrated_layout(ver):
        raise SystemExit(f"MAIN is {ver!r}; expected an integrated MAIN 1.82-E00 or later")
    if dbg.peek(p, SERVICE_COOKIE, 4) != b"SVC1":
        raise SystemExit("integrated service not running (no SVC1 cookie at 0x1C3F0)")
    for addr, want in IDLE:
        got = dbg.peek(p, addr, len(want))
        if addr == 0x8C060 and got == b"\x20" and want_ptr is not False:
            if matches_link1(p, image):
                continue
        if addr in LINK4_TX_ROUTING and want_ptr is not False and link4_owns_dtc(p):
            continue  # link4's own TXI4 routing, not a stranger's
        if got != want:
            raise SystemExit(f"not idle: 0x{addr:x} = {got.hex()} (want {want.hex()})")
    if dbg.peek(p, 0x12422, 1)[0] & 0x80:
        raise SystemExit("not idle: TX path active (0x12422 bit 7)")
    ptr = int.from_bytes(dbg.peek(p, dbg.MOD_PTR, 4), "big")
    if want_ptr is not None and bool(ptr) != want_ptr:
        raise SystemExit(f"module pointer is 0x{ptr:x}")


def link4_owns_dtc(p: dbg.Port) -> bool:
    """The DTC runs with its vector table at the module base: a loaded link4."""
    return bool(dbg.peek(p, DTCST, 1)[0] & 1) and \
        int.from_bytes(dbg.peek(p, DTCVBR, 4), "little") == BASE


def stop_link4_dtc(p: dbg.Port) -> None:
    """After the module pointer is cleared: TXI4 routing off, DTC stopped and
    back in module stop (stock never runs it), so a new image can replace the
    vector table. The last frame (<= 664 bytes at 153,600) has long finished."""
    dbg.write_pool(p, SCI4_SCR, b"\0")
    dbg.write_pool(p, IER1D, bytes([dbg.peek(p, IER1D, 1)[0] & 0xFE]))
    dbg.write_pool(p, ISELR232, b"\0")
    dbg.write_pool(p, IR232, b"\0")
    if dbg.peek(p, ISELR231, 1) != b"\0":
        dbg.write_pool(p, IER1C, bytes([dbg.peek(p, IER1C, 1)[0] & 0x7F]))
        dbg.write_pool(p, ISELR231, b"\0")
        dbg.write_pool(p, IR231, b"\0")
    dbg.write_pool(p, DTCST, b"\0")
    dbg.write_pool(p, MSTPA_DTC_BYTE, bytes([dbg.peek(p, MSTPA_DTC_BYTE, 1)[0] | MSTPA_DTC_BIT]))
    if dbg.peek(p, DTCST, 1)[0] & 1:
        raise SystemExit("DTC still running after the link4 stop")
    print("link4 DTC stopped (TXI4 routing cleared, DTC back in module stop)")


def sci4_state(p: dbg.Port) -> tuple[bool, int]:
    stopped = dbg.peek(p, MSTPB_SCI4_BYTE, 1)[0] & MSTPB_SCI4_BIT
    return not stopped, dbg.peek(p, SCI4_SCR, 1)[0]


def release_remote_press(p: dbg.Port, image: Path | None) -> None:
    """The remote module releases its own presses on a timer; once unloaded it can't. Clear a
    press it still holds, only if the event bytes are still the ones it wrote."""
    rin = symbol(image.with_suffix(".elf"), "_rin") if image else None
    if not rin or dbg.peek(p, dbg.MOD_PTR, 4) != BASE.to_bytes(4, "big"):
        return
    if not installed_is(p, image):
        print("installed module differs from --image: held remote press not checked")
        return
    state = dbg.peek(p, rin + RIN_ON, 4)
    if state[1] and dbg.peek(p, HEAD_EVT, 2) == state[2:4]:
        dbg.write_pool(p, HEAD_EVT, bytes(2))
        print("released a remote press still held")


def unload(p: dbg.Port, image: Path | None = None) -> None:
    release_input = dbg.peek(p, 0x8C060, 1) == b"\x20"
    if release_input and not matches_link1(p, image):
        raise SystemExit("P05 owner unknown; supply the installed link1 --image")
    ptr = int.from_bytes(dbg.peek(p, dbg.MOD_PTR, 4), "big")
    if ptr == BASE and image:
        panel = symbol(image.with_suffix(".elf"), "_app_panel")
        if panel and installed_is(p, image) and dbg.peek(p, panel + 26, 1) != b"\x02":
            raise SystemExit("App display session still live. Leave Version before unload.")
    release_remote_press(p, image)
    if dbg.peek(p, MSG_BOX, 4) == MSG_BOX_MAGIC:
        # Invalidate the phone-message mailbox first: nothing may read a stale
        # request from the window once a utility (update-entry) can own it.
        dbg.write_pool(p, MSG_BOX, bytes(4))
        print("message mailbox invalidated")
    if ptr and link4_owns_dtc(p):
        # link4: stop the tick first so it cannot restart a frame, then the DTC.
        dbg.write_pool(p, dbg.MOD_PTR, bytes(4))
        print(f"module at 0x{ptr:x} disabled")
        time.sleep(0.2)
        stop_link4_dtc(p)
    elif ptr:
        dbg.require_dtc_idle(p)
        dbg.write_pool(p, dbg.MOD_PTR, bytes(4))
        print(f"module at 0x{ptr:x} disabled")
    time.sleep(0.2)  # no tick can run now
    on, scr = sci4_state(p)
    if on:
        # Left mid-burst. Stop the transmitter, then put SCI4 back in module stop.
        dbg.write_pool(p, SCI4_SCR, b"\0")
        b = dbg.peek(p, MSTPB_SCI4_BYTE, 1)[0] | MSTPB_SCI4_BIT
        dbg.write_pool(p, MSTPB_SCI4_BYTE, bytes([b]))
        print(f"SCI4 was enabled (SCR {scr:02x}); stopped")
    if release_input and dbg.peek(p, 0x8C060, 1) == b"\x20":
        dbg.write_pool(p, 0x8C060, bytes(1))
    on, _ = sci4_state(p)
    if on:
        raise SystemExit("SCI4 still enabled after unload")


def symbol_size(elf: Path, name: str) -> int | None:
    nm = Path.home() / "opt/rx/bin/rx-elf-nm"
    try:
        out = subprocess.run([str(nm), "-S", str(elf)], capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[3] == name:
            return int(parts[1], 16)
    return None


# struct fast in link0.c: u32 counters, then on/due/offered/... bytes. Keyed by
# (size, has the _stall snapshot): f35e1e3 is 32 bytes (on +28); f094c7e is
# 40 bytes with nudges +28 (on +32); later builds add _stall, stalls +28 (on +32).
FAST_LAYOUTS = {(32, False): (None, None, 28), (40, False): ("nudges", 28, 32),
                (40, True): ("stalls", 28, 32)}


def symbol(elf: Path, name: str) -> int | None:
    nm = Path.home() / "opt/rx/bin/rx-elf-nm"
    try:
        out = subprocess.run([str(nm), str(elf)], capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == name:
            return int(parts[0], 16)
    return None


def image_limit(path: Path) -> int:
    """End of the room an image may use: link4 (DTC vector symbol) has no shadow."""
    return LINK4_LIMIT if symbol(path.with_suffix(".elf"), "_dtc_vector_txi4") else SHADOW


def load(p: dbg.Port, path: Path) -> None:
    image = path.read_bytes()
    dbg.require_standalone_module(image)
    page, tick = dbg.check_module(image, BASE, p.layout)
    limit = image_limit(path)
    if BASE + len(image) > limit:
        raise SystemExit(f"image ends at 0x{BASE + len(image):x}, past 0x{limit:x}")
    idle_checks(p, image=path)
    unload(p, path)
    idle_checks(p, want_ptr=False)
    print(f"writing {len(image)} bytes at 0x{BASE:x} (sha256 {hashlib.sha256(image).hexdigest()[:16]})")
    # Block by block: a lost reply (the link's stall watchdog needs ~2 s to
    # recover) costs one block retry, not the load. The pointer is still 0,
    # so a partial image never runs.
    retries = 0
    for off in range(0, len(image), 32):
        want = image[off:off + 32]
        for attempt in range(6):
            try:
                if dbg.peek(p, BASE + off, len(want)) == want:
                    break
                dbg.write_pool(p, BASE + off, want)
            except SystemExit as e:
                retries += 1
                print(f"0x{BASE + off:x}: {e}; retrying", flush=True)
                time.sleep(2.5)
        else:
            raise SystemExit(f"block 0x{BASE + off:x} would not verify; module pointer left at 0")
    if retries:
        print(f"{retries} lost replies recovered")
    idle_checks(p, want_ptr=False)
    dbg.write_pool(p, dbg.MOD_PTR, BASE.to_bytes(4, "big"))
    time.sleep(0.5)
    print(f"enabled (tick 0x{tick:x}); ping {p.request('P')}")


def status(p: dbg.Port, elf: Path) -> None:
    if dbg.peek(p, MSG_STATE, 4) == MSG_STATE_MAGIC:
        print(msg_state(p))
    ptr = int.from_bytes(dbg.peek(p, dbg.MOD_PTR, 4), "big")
    on, scr = sci4_state(p)
    print(f"module pointer 0x{ptr:x}  SCI4 {'on' if on else 'stopped'} (SCR {scr:02x})")
    if ptr != BASE:
        return
    tick = symbol(elf, "_tick")
    if not tick or int.from_bytes(dbg.peek(p, BASE + 12, 4), "big") != tick:
        print("different module loaded; supply its --image to decode counters")
        return
    k = symbol(elf, "_k")
    if ptr == BASE and k:
        raw = dbg.peek(p, k, 76)
        u = lambda o: int.from_bytes(raw[o:o + 4], "big")  # noqa: E731
        print(f"passes {u(40)}  ax sent/lost {u(56)}/{u(52)}  runs {u(60)}  commits {u(64)}  "
              f"refreshes {u(68)}  wire_lost {u(72)}  gen {raw[28]}")

    panel = symbol(elf, "_app_panel")
    if panel:
        raw = dbg.peek(p, panel, 33)
        state = {0: "waiting", 1: "running", 2: "stopped"}.get(raw[26], "unknown")
        print(f"apps {state}  updates {int.from_bytes(raw[12:16], 'big')}  "
              f"fragments {int.from_bytes(raw[16:20], 'big')}  pos {int.from_bytes(raw[20:22], 'big')}  "
              f"marker {raw[28]}  pending {raw[29]}  queued bytes {raw[32]}")

    fast = symbol(elf, "_fast")
    if ptr == BASE and fast:
        size = symbol_size(elf, "_fast")
        layout = (size, symbol(elf, "_stall") is not None)
        if layout not in FAST_LAYOUTS:
            print(f"link4 state: unknown layout {layout} in this --image; not decoding")
        else:
            extra, extra_at, on_at = FAST_LAYOUTS[layout]
            raw = dbg.peek(p, fast, size)
            u = lambda o: int.from_bytes(raw[o:o + 4], "big")  # noqa: E731
            brr = dbg.peek(p, SCI4_BRR, 1)[0]
            speed = {9: "153600", 159: "9600"}.get(brr, f"BRR {brr}")
            more = f"  {extra} {u(extra_at)}" if extra else ""
            print(f"link4 {'fast' if raw[on_at] else 'slow'} ({speed} baud)  switches {u(8)}  "
                  f"fallbacks {u(12)}  DTC frames {u(16)}{more}  refused {u(20)}  "
                  f"unanswered offers {u(24)}  DTC {'ours' if link4_owns_dtc(p) else 'off'}")
            snap = symbol(elf, "_stall")
            if extra == "stalls" and u(28) and snap and symbol_size(elf, "_stall") == 24:
                s = dbg.peek(p, snap, 24)
                v = lambda o, n: int.from_bytes(s[o:o + n], "big")  # noqa: E731
                print(f"last stall: pass {v(0, 4)}  frame {v(14, 2)} B  SAR 0x{v(4, 4):x}  CRA {v(12, 2)}  "
                      f"kick {v(8, 4)}  SSR {s[16]:02x} SCR {s[17]:02x} IER1D {s[18]:02x} "
                      f"ISELR232 {s[19]:02x} IR232 {s[20]:02x} DTCST {s[21]:02x}")

    peer = symbol(elf, "_peer")
    if ptr == BASE and peer:
        state = dbg.peek(p, peer, 23)
        print("return accepted/errors/invalid", *(int.from_bytes(state[i:i+4], "big")
              for i in (4, 8, 12)), "phone", state[22])


MODES = {"quiet": 0, "mirror": 1, "probe": 2}


def msg_state(p: dbg.Port) -> str:
    raw = dbg.peek(p, MSG_STATE, 48)
    if raw[:4] != MSG_STATE_MAGIC:
        return "phone messaging: not present (MAIN without LINK_MSG, or runner not started)"
    until = int.from_bytes(raw[4:8], "big")
    now = int.from_bytes(dbg.peek(p, 0x1C310 + 56, 4), "big")  # RUN1 now_ms
    left = (until - now) & 0xFFFFFFFF
    auth = raw[42] and left < 0x80000000
    text = (f"phone messaging: {'authorized, %d s left' % (left // 1000) if auth else 'not authorized'}, "
            f"in flight {raw[43]}, tokens {raw[44]}, sent {raw[46]}, rejected {raw[47]}")
    box = dbg.peek(p, MSG_BOX, 8)
    if box[:4] == MSG_BOX_MAGIC:
        state, result = box[6], box[7]
        text += (f"; mailbox req {int.from_bytes(box[4:6], 'big')} "
                 f"{MSG_BOX_STATES[state] if state < len(MSG_BOX_STATES) else state}"
                 f" ({MSG_RESULTS[result] if result < len(MSG_RESULTS) else result})")
    return text


def msg_command(p: dbg.Port, cmd: bytes) -> None:
    """'M' authorizes phone messages for 30 minutes; 'D' revokes (and disarms AUTO).
    Both are the runner's own local commands; the phone or module cannot send them."""
    if dbg.peek(p, COMMAND, 1) != bytes(1):
        raise SystemExit("a runner command is still pending; retry in a moment")
    dbg.write_pool(p, COMMAND, cmd)
    time.sleep(0.3)
    print(msg_state(p))
    if cmd == b"M" and ": authorized," not in msg_state(p):
        print("not authorized: needs a LINK_MSG MAIN, APRS on a TX channel, valid station "
              "settings and no latched fault")


def remote_command(p: dbg.Port, image: Path, on: bool, minutes: int = 30) -> None:
    """Local authorization for web control of the head: link3 and link4 accept taps for
    `minutes` (default 30) after remote-auth; remote-revoke ends it and releases
    any press. The grant counts main-loop passes, so its length is approximate."""
    if on and not 1 <= minutes <= REMOTE_MINUTES_MAX:
        raise SystemExit(f"--minutes must be 1..{REMOTE_MINUTES_MAX}")
    idle_checks(p, want_ptr=True, image=image)
    elf = image.with_suffix(".elf")
    grant, rin = symbol(elf, "_remote_grant"), symbol(elf, "_rin")
    end = BASE + image.stat().st_size
    if not grant or not rin or not (BASE + 16 <= grant < end and BASE + 16 <= rin < end):
        raise SystemExit("this image has no remote input (requires link3 or link4)")
    if not installed_is(p, image):
        raise SystemExit("installed module differs from --image; pass the image that is loaded")
    if on:
        dbg.write_pool(p, grant, (minutes * 60 * PASSES_PER_S).to_bytes(4, "big"))
        time.sleep(0.3)
        ok = dbg.peek(p, grant, 4) == bytes(4) and dbg.peek(p, rin + RIN_ON, 1) == b"\x01"
        print(f"remote control authorized for ~{minutes} minutes" if ok else "grant not taken; is the remote module running?")
    else:
        dbg.write_pool(p, rin + RIN_ON, b"\0")
        release_remote_press(p, image)
        print("remote control revoked")


def set_mode(p: dbg.Port, image: Path, mode: str) -> None:
    idle_checks(p, want_ptr=True, image=image)
    if not matches_link1(p, image):
        raise SystemExit("installed module differs from --image")
    addr = symbol(image.with_suffix(".elf"), "_link_mode")
    if not addr or not BASE + 16 <= addr < min(image_limit(image), BASE + image.stat().st_size):
        raise SystemExit("no valid mode selector in this build")
    dbg.write_pool(p, addr, bytes([MODES[mode]]))
    time.sleep(0.8 if mode == "probe" else 0.1)
    want = MODES[mode] if mode != "probe" else 0
    if dbg.peek(p, addr, 1) != bytes([want]):
        raise SystemExit("mode did not settle; inspect status before retrying")
    print("probe consumed; quiet" if mode == "probe" else mode)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=("status", "load", "unload", "msg-auth", "msg-revoke",
                                       "remote-auth", "remote-revoke", *MODES))
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--minutes", type=int, default=30,
                    help=f"remote-auth grant length, 1..{REMOTE_MINUTES_MAX} (default 30)")
    ap.add_argument("--image", type=Path, default=ROOT / "work/link0/link0.bin",
                    help="module .bin with matching .elf (default: work/link0/link0.bin)")
    args = ap.parse_args()
    p = open_port(args.port)
    try:
        if args.action in MODES:
            set_mode(p, args.image, args.action)
        elif args.action == "msg-auth":
            msg_command(p, b"M")
        elif args.action == "msg-revoke":
            msg_command(p, b"D")
        elif args.action in ("remote-auth", "remote-revoke"):
            remote_command(p, args.image, args.action == "remote-auth", args.minutes)
        elif args.action == "load":
            load(p, args.image)
        elif args.action == "unload":
            idle_checks(p, image=args.image)
            unload(p, args.image)
        status(p, args.image.with_suffix(".elf"))
    finally:
        p.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
