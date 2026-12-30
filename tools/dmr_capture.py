#!/usr/bin/env python3
"""Record one DMR discriminator clip from a bench build into a WAV file.

    python3 -m tools.dmr_capture -o clip.wav
    python3 -m tools.aprs.dmr_calls < clip.wav

First select APRS channel 6 (DMR RX, 440.725 MHz) on side A by hand and leave
TX disarmed. This tool never tunes, arms or keys the radio. Its only write is
the capture request byte. The radio records 2560 samples (267 ms at 9600 Hz)
and holds them until the next request or receiver reset. The clip is read twice and saved only
if both reads agree and nothing interrupted the capture. Reading takes several
seconds at 9600 baud. An existing file is never replaced.
"""
from __future__ import annotations

import argparse
import struct
import sys
import time
import wave
from dataclasses import dataclass
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dbg  # noqa: E402

# Receiver control block, target/modules/aprsrx/aprsrx.c and dmr_capture.h.
BLK, BLK_SIZE = 0x1B700, 0x70
REQUEST_AT, REQUEST = BLK + 0x47, 0xD1
IDLE, RECORDING, READY = 4, 5, 6
SAMPLES, RATE = 2560, 9600
RX_LO, RX_HI = 0x1E800, 0x1F800

# rev, active, side A, channel index 5, not pending, not restoring,
# confirmed on side A, profile_flags (target/ui/aprs_target.c).
SESSION_AT, SESSION = 0x1C3C8, bytes((1, 1, 0, 5, 0, 0, 0, 4))
FREQUENCY = 440725000
RUNNER_AT, RUNNER_REV = 0x1C310, 4
QUEUED = 0x10 | 0x80 | 0x200                # pending, manual, phone message


class CaptureError(Exception):
    pass


@dataclass(frozen=True)
class Block:
    ctl: int
    state: int
    fault: int
    overruns: int
    frames_addr: int
    addr: int
    pos: int
    capture: int
    request: int
    count: int


def read(p, addr: int, n: int) -> bytes:
    data = dbg.peek(p, addr, n)
    if len(data) != n:
        raise CaptureError(f"short read at 0x{addr:X}")
    return data


def read_block(p) -> Block:
    """One read request, so all fields come from the same firmware pass."""
    raw = read(p, BLK, BLK_SIZE)
    if raw[:4] != b"ARX1":
        raise CaptureError("no receiver control block")

    def u32(offset):
        return int.from_bytes(raw[offset:offset + 4], "big")
    b = Block(raw[4], raw[5], raw[7], u32(0x10), u32(0x24), u32(0x40),
              int.from_bytes(raw[0x44:0x46], "big"), raw[0x46], raw[0x47], u32(0x4C))
    if (b.ctl, b.state, b.fault) != (1, 1, 0):
        raise CaptureError(f"receiver is not running (state {b.state}, fault {b.fault})")
    if (b.capture not in (IDLE, RECORDING, READY) or b.frames_addr
            or not RX_LO <= b.addr <= RX_HI - SAMPLES):
        raise CaptureError("DMR capture is not active; is this the DMR bench build?")
    if b.pos > SAMPLES or (b.capture == READY and b.pos != SAMPLES):
        raise CaptureError(f"inconsistent capture position {b.pos}")
    return b


def check_radio(p) -> None:
    """Require the confirmed DMR channel on side A and an idle, disarmed TX."""
    if read(p, 0x1C000, 4) != b"NI7O" or read(p, 0x1C3F0, 4) != b"SVC1":
        raise CaptureError("the integrated APRS service is not running")
    if read(p, SESSION_AT, len(SESSION)) != SESSION:
        raise CaptureError("select APRS channel 6 (DMR RX) on side A and wait for it to settle")
    run = read(p, RUNNER_AT, 80)
    if run[:4] != b"RUN1" or int.from_bytes(run[52:54], "big") != RUNNER_REV:
        raise CaptureError("unknown transmitter status")
    if any(run[8:12]):
        raise CaptureError("TX is armed; disarm it on the radio first")
    if run[28] or int.from_bytes(run[48:50], "big") & QUEUED:
        raise CaptureError("the packet transmitter is not idle")
    band = read(p, 0x670, 0x26)             # live frequency and both keyed flags
    if (read(p, 0x12422, 1)[0] | band[5] | band[0x25]) & 0x80 or read(p, 0x11FDD, 1)[0]:
        raise CaptureError("the radio is transmitting")
    if int.from_bytes(band[:4], "big") != FREQUENCY:
        raise CaptureError("side A is not receiving 440.725 MHz")


def request(p) -> None:
    reply = p.request(f"W{REQUEST_AT:08X}{REQUEST:02X}")    # dbg never retries a write
    if reply is None:
        raise CaptureError("request not acknowledged; it may still have run. Try again")
    if reply.upper() != f"W{REQUEST_AT:08X}01":
        raise CaptureError(f"request refused: {reply!r}")


def wait_ready(p, before: Block, timeout: float) -> Block:
    """Follow request -> recording -> ready for exactly one capture."""
    deadline = time.monotonic() + timeout
    accepted, pos = False, 0
    while True:
        b = read_block(p)
        if (b.addr, b.overruns) != (before.addr, before.overruns):
            raise CaptureError("receiver restarted or lost samples during the capture")
        pending = b.request == REQUEST and not accepted
        if pending:
            if (b.capture, b.count) != (before.capture, before.count):
                raise CaptureError("capture state changed before the request was accepted")
        elif b.request:
            raise CaptureError("another capture was requested")
        elif b.capture == READY and b.count == (before.count + 1) & 0xFFFFFFFF:
            return b
        elif b.capture != RECORDING or b.count != before.count or b.pos < pos:
            raise CaptureError("capture was interrupted")
        else:
            accepted, pos = True, b.pos
        if time.monotonic() >= deadline:
            raise CaptureError("the radio did not accept the request in time; it is still pending"
                               if pending else "recording did not finish in time")
        time.sleep(0.05)


def wait_busy(p, seconds: float) -> None:
    """Side A squelch is only a capture hint. It cannot identify a signal."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if read(p, 0x685, 1)[0] & 0x80:
            return
        time.sleep(0.1)
    raise CaptureError("no side A busy indication before timeout")


def capture(p, timeout: float = 5.0, *, busy_wait: float = 0) -> tuple[int, bytes]:
    """Return (capture count, 2560 unsigned samples centered on 128)."""
    if p.layout.get("ui_abi") != 1:
        raise CaptureError("requires debug protocol NI7O4")
    check_radio(p)
    if busy_wait:
        wait_busy(p, busy_wait)
        check_radio(p)
    before = read_block(p)
    if before.request:
        raise CaptureError("a capture request is already pending")
    if before.capture == RECORDING:
        raise CaptureError("a recording is already in progress")
    request(p)
    ready = wait_ready(p, before, timeout)
    data = read(p, ready.addr, SAMPLES)
    # Debug replies carry no checksum, so compare two complete reads.
    if read(p, ready.addr, SAMPLES) != data:
        raise CaptureError("two reads of the clip differ; nothing saved")
    after = read_block(p)
    if (after.capture, after.count, after.addr, after.request) != (READY, ready.count, ready.addr, 0):
        raise CaptureError("capture changed while it was being read")
    check_radio(p)
    return ready.count, data


def save(path: Path, data: bytes) -> None:
    """Write 16-bit mono WAV for tools.aprs.dmr_calls. Never replace a file."""
    pcm = struct.pack(f"<{len(data)}h", *((v - 128) * 256 for v in data))
    with path.open("xb") as f:
        try:
            with wave.open(f, "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(RATE)
                w.writeframes(pcm)
        except BaseException:
            path.unlink()
            raise


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-o", "--output", required=True, type=Path, help="new WAV file")
    ap.add_argument("--port", help="serial port (default: same as tools/dbg.py)")
    ap.add_argument("--baud", type=int, help="skip baud detection")
    ap.add_argument("--timeout", type=float, default=5.0,
                    help="seconds to wait for the recording (default 5)")
    ap.add_argument("--wait-busy", type=float, default=0, metavar="SECONDS",
                    help="wait up to 600 seconds for side A squelch to open before capture")
    a = ap.parse_args(argv)
    if not 0 <= a.wait_busy <= 600:
        ap.error("--wait-busy must be between 0 and 600 seconds")
    if not 0 < a.timeout <= 60:
        ap.error("--timeout must be above 0 and at most 60")
    if a.output.exists() or not a.output.parent.is_dir():
        ap.error("output must be a new file in an existing directory")
    try:
        p = dbg.open_port(SimpleNamespace(port=a.port, baud=a.baud))
        try:
            count, data = capture(p, a.timeout, busy_wait=a.wait_busy)
        finally:
            p.close()
        save(a.output, data)
    except (CaptureError, OSError, ValueError) as exc:      # ValueError: garbled reply
        raise SystemExit(f"dmr_capture: {exc}") from exc
    clipped = sum(v in (0, 255) for v in data)
    print(f"capture {count}: {len(data)} samples -> {a.output} "
          f"(range {min(data) - 128}..{max(data) - 128}, {clipped} at the limits)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
