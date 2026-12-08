#!/usr/bin/env python3
"""Wire codec for the ID-5100 update protocol.

Three layers travel on the line, in this order from the image outward:

1. **Chain transform** (``FUN_00408c6c``).  Every byte of the loader and of
   the framed application stream is transformed individually:

       encoded = ((prev + counter) & 0xFF) ^ plain
       prev    = plain          # previous *plaintext* byte
       counter = (counter + 1) & 0xFF

   ``prev``/``counter`` are seeded per CPU image by ``FUN_00408c58`` with
   ``prev = outcome ^ seed_byte`` and ``counter = 0x54`` (record field
   ``+0x64``).  ``seed_byte`` comes from the random exchange in states
   ``0x14``/``0x15``; the radio echoes ``seed_byte ^ 0xFF``.  The state is
   continuous across the whole write session: the 860-byte MAIN loader is sent
   first, then the application stream, without re-seeding.

2. **Escaping** (``FUN_00408c9c``).  Inside a frame, bytes ``0xFA``-``0xFF``
   are sent as ``0xFF`` followed by the low nibble (``0xFA`` -> ``FF 0A``,
   ``0xFF`` -> ``FF 0F``).  The sync words and the terminating ``0xFD`` are not
   escaped, so they stay unambiguous.

3. **Block framing** (``FUN_00408ce4``/``FUN_00408da0``/``FUN_00408e14``).
   Both application frame types carry a 3-byte big-endian address and a
   256-byte payload, both escaped, between a literal sync and ``0xFD``:

       addressed:  FE FE 08 <addr24> <256 bytes> FD
       bulk:       FE FE 00 <addr24> <256 bytes> FD

   The byte after ``FE FE`` is the frame type; for addressed frames the
   first address byte is ``0xFF`` and is therefore escaped to ``FF 0F`` --
   ``FE FE 08 FF 0F C0 00`` is type ``08`` + address ``0xFFC000``, not a
   four-byte sync word.  Both types carry the **absolute** flash address in
   the CPU's window, so for MAIN (window 0xF00000..0xFFFFFF) the image offset
   is always ``addr24 - 0xF00000``.  Addressed frames cover
   0xFFC000..0xFFFFFF (the last 16 KiB of the image), bulk frames
   0xF00000..0xFFBF00.  Bulk addresses have a zero low byte and a stride of
   0x100 per block.

   The updater omits bulk blocks whose payload is entirely erased (0xFF);
   addressed blocks are sent unconditionally.  On the captured MAIN stream the
   two types together cover all 4096 blocks of the 1 MiB image, with the last
   16 KiB sent first as addressed frames.

The handshake frames themselves are *not* transformed; only firmware data is.

    >>> import wirecodec as w
    >>> s = w.Session(prev=0x1E ^ 0x42)
    >>> c = s.encode(b"\\x00\\x10\\xff")
    >>> s2 = w.Session(prev=0x1E ^ 0x42)
    >>> s2.decode(c)
    b'\\x00\\x10\\xff'
"""

from __future__ import annotations

import hashlib
import re
from pathlib import Path
from typing import NamedTuple

COUNTER_SEED = 0x54
OUTCOME_OK = 0x0A
OUTCOMES = (0x0A, 0x1E, 0x28)

# Main CPU application window, from the record table (notes/CONTAINER.md).
MAIN_APP_BASE = 0x00F00000
MAIN_APP_SIZE = 0x00100000

# One frame payload.  The MAIN/SUB/DSP records use 256; CONTROLLER uses 128.
BLOCK = 256
ERASED = 0xFF


def checksum_byte(r: int) -> int:
    """The byte the updater sends in the 'checksum' step (state 0x14)."""
    v = (r & 0x7FFFFFFF) & 0x8000FFFF
    return (v // 0xFF + v % 0xFF) & 0xFF


class Session:
    """One firmware-write session: chain state for a single CPU image."""

    def __init__(self, prev: int, counter: int = COUNTER_SEED) -> None:
        self.prev = prev & 0xFF
        self.counter = counter & 0xFF

    @classmethod
    def from_handshake(cls, outcome: int, seed_byte: int) -> "Session":
        return cls(outcome ^ seed_byte)

    def _step(self, value: int) -> int:
        return (self.prev + self.counter) & 0xFF

    def encode(self, data: bytes) -> bytes:
        out = bytearray(len(data))
        for i, p in enumerate(data):
            out[i] = self._step(None) ^ p
            self.prev = p
            self.counter = (self.counter + 1) & 0xFF
        return bytes(out)

    def decode(self, data: bytes) -> bytes:
        out = bytearray(len(data))
        for i, c in enumerate(data):
            p = c ^ self._step(None)
            out[i] = p
            self.prev = p
            self.counter = (self.counter + 1) & 0xFF
        return bytes(out)


# --- plain (non-transformed) handshake frames, verified from the disassembly --

CPU_CODE = {1: 0x00, 2: 0x02, 3: 0x01, 4: 0x03}  # M, F, S, D -> frame byte
BOOT_MODE_ON = bytes((0x34, 0x84, 0x04))   # state 0x0b, hardcoded 04
WAKE_MODE_OFF = bytes((0x34, 0x84, 0x05))  # state 0x29, hardcoded 05


def model_frame(cpu: int) -> bytes:
    """State 0x10: sends 34 84 <cpu>, expects 0xAA."""
    return bytes((0x34, 0x84, CPU_CODE[cpu]))


def length_frame(size: int) -> bytes:
    """State 0x1a: two bytes, big-endian; 0x1b/0x1c expect high then low echo."""
    if not 0 <= size <= 0xFFFF:
        raise ValueError("protocol announces the length in 16 bits")
    return bytes(((size >> 8) & 0xFF, size & 0xFF))


# --- escaping (FUN_00408c9c) -------------------------------------------------

ESCAPED = range(0xFA, 0x100)
_ESCAPE_MARK = 0xFF
_ESCAPE_NIBBLES = range(0x0A, 0x10)


def escape(data: bytes) -> bytes:
    """Escape bytes 0xFA..0xFF as (0xFF, low nibble)."""
    out = bytearray()
    for b in data:
        if b in ESCAPED:
            out += bytes((_ESCAPE_MARK, b & 0x0F))
        else:
            out.append(b)
    return bytes(out)


def unescape(data: bytes) -> bytes:
    """Inverse of escape().  A 0xFF not followed by 0x0A..0x0F is literal."""
    return unescape_n(data, 0, len(data))[0]


def unescape_n(data: bytes, offset: int, count: int):
    """Read `count` unescaped bytes from `data` starting at `offset`.

    Returns (bytes, next_offset).  Stops early if `data` runs out, so callers
    can tell a truncated frame from a complete one.
    """
    out = bytearray()
    j = offset
    while len(out) < count and j < len(data):
        c = data[j]
        if c == _ESCAPE_MARK and j + 1 < len(data) and data[j + 1] in _ESCAPE_NIBBLES:
            out.append(0xF0 | data[j + 1])
            j += 2
        else:
            out.append(c)
            j += 1
    return bytes(out), j


# --- application block framing ----------------------------------------------

SYNC = b"\xfe\xfe"
ADDRESSED_TYPE = 0x08
BULK_TYPE = 0x00
SUM_SYNC = b"\xfe\xfe\x01"
END_FRAME = b"\xfe\xfe\x0f\x01\xfd"
FRAME_END = 0xFD
FRAME_TYPES = {"addressed": ADDRESSED_TYPE, "bulk": BULK_TYPE}


class Frame(NamedTuple):
    kind: str         # "addressed" or "bulk"
    address: int      # the 24-bit field exactly as sent
    offset: int       # image offset it resolves to
    payload: bytes    # 256 unescaped bytes
    start: int        # offset of the leading FE in the chain-decoded stream
    end: int          # offset just past the FD terminator


def frame_prefix(kind: str) -> bytes:
    """`FE FE <type>`; the address and payload that follow are escaped."""
    try:
        return SYNC + bytes((FRAME_TYPES[kind],))
    except KeyError:
        raise ValueError(f"unknown frame kind: {kind!r}") from None


def frame_offset(kind: str, address: int, window_base: int = MAIN_APP_BASE) -> int:
    """Resolve a frame address to an image offset.

    Measured on the captured MAIN stream: both frame types carry the absolute
    flash address (addressed 0xFFC000..0xFFFFFF, bulk 0xF00000..0xFFBF00), so
    the image offset is always ``address - window_base``.
    """
    if kind not in FRAME_TYPES:
        raise ValueError(f"unknown frame kind: {kind!r}")
    return address - window_base


def build_frame(kind: str, address: int, payload: bytes) -> bytes:
    """Build a chain-decoded frame (escape applied, chain transform not).

    Useful for tests and for a future host-side writer.  Pass the result
    through ``Session.encode`` to obtain the wire bytes.
    """
    if not 0 <= address <= 0xFFFFFF:
        raise ValueError("frame address is 24 bits")
    return (
        frame_prefix(kind)
        + escape(address.to_bytes(3, "big"))
        + escape(payload)
        + bytes((FRAME_END,))
    )


def deframe_stream(data: bytes, block: int = BLOCK, window_base: int = MAIN_APP_BASE):
    """Parse a chain-decoded application stream.

    Returns (frames, stop) where `stop` is the offset of the first byte that
    is not part of an address/data frame -- normally the closing-sum frame.
    Address and payload are parsed escape-aware, so a 0xFA..0xFF address byte
    (sent as ``FF 0A``..``FF 0F``) does not desynchronise the parser.
    """
    frames: list[Frame] = []
    i = 0
    while i + 3 <= len(data) and data[i:i + 2] == SYNC:
        kind = {ADDRESSED_TYPE: "addressed", BULK_TYPE: "bulk"}.get(data[i + 2])
        if kind is None:
            break
        j = i + 3
        address, j = unescape_n(data, j, 3)
        payload, j = unescape_n(data, j, block)
        if len(address) != 3 or len(payload) != block:
            break
        if data[j:j + 1] != bytes((FRAME_END,)):
            break
        addr = int.from_bytes(address, "big")
        frames.append(
            Frame(kind, addr, frame_offset(kind, addr, window_base),
                  payload, i, j + 1)
        )
        i = j + 1
    return frames, i


def deframe(data: bytes, block: int = BLOCK):
    """Split an addressed-only stream into (address, payload) blocks.

    Kept for the earlier loader/address-only callers; for the mixed
    application stream use `deframe_stream`.
    """
    frames, stop = deframe_stream(data, block=block)
    return [(f.address, f.payload) for f in frames if f.kind == "addressed"], stop


def reconstruct_image(frames, size: int = MAIN_APP_SIZE, fill: int = ERASED) -> bytes:
    """Place every frame payload at its resolved offset.

    Blocks the updater omitted (all-0xFF payloads) stay at the erased value.
    """
    image = bytearray(bytes((fill,)) * size)
    for f in frames:
        end = f.offset + len(f.payload)
        if f.offset < 0 or end > size:
            raise ValueError(
                f"{f.kind} frame at {f.address:#08x} resolves to "
                f"{f.offset:#x}..{end:#x}, outside a {size:#x}-byte image"
            )
        image[f.offset:end] = f.payload
    return bytes(image)


def image_checksum(image: bytes) -> int:
    """The 16-bit sum the updater sends in the closing `FE FE 01` frame."""
    return sum(image) & 0xFFFF


def parse_closing(data: bytes, offset: int = 0):
    """Parse the closing packets after the last data frame.

        FE FE 01 <escaped sum16, big-endian> FD
        FE FE 0F 01 FD

    `data` must already be chain-decoded.  Returns (sum16, offset_after_end).
    """
    i = offset
    if data[i:i + 3] != SUM_SYNC:
        raise ValueError(f"no closing-sum frame at offset {i}")
    body, j = unescape_n(data, i + 3, 2)
    if len(body) != 2:
        raise ValueError("truncated closing-sum frame")
    if data[j:j + 1] != bytes((FRAME_END,)):
        raise ValueError("closing-sum frame is missing its FD terminator")
    j += 1
    if data[j:j + len(END_FRAME)] != END_FRAME:
        raise ValueError("closing-sum frame is not followed by FE FE 0F 01 FD")
    return int.from_bytes(body, "big"), j + len(END_FRAME)


# --- capture verification ---------------------------------------------------

CAPTURE_STREAM = "work/private-harness/capture-main-app.stream"
CAPTURE_LOG = "work/private-harness/capture-main-app.log"
CAPTURE_LOADER = "work/images/M_loader.bin"
CAPTURE_IMAGE = "work/images/M_app.bin"


def handshake_from_log(path: str):
    """Read the random seed and version-outcome byte from a harness log."""
    text = Path(path).read_text(encoding="ascii", errors="replace")
    seed = re.search(r"app: seed ([0-9a-fA-F]{2})", text)
    ver = re.search(r"app: verchk ([0-9a-fA-F]{2})", text)
    if not seed or not ver:
        raise ValueError(f"{path}: no 'app: seed' / 'app: verchk' lines")
    return int(ver.group(1), 16), int(seed.group(1), 16)


def decode_capture(stream: bytes, loader: bytes, outcome: int, seed: int) -> bytes:
    """Chain-decode an application stream captured after the loader upload.

    The chain state is continuous across the session, and the loader is sent
    first, un-framed.  Replaying its plaintext advances the session to the
    application stream's first byte.
    """
    session = Session.from_handshake(outcome, seed)
    session.encode(loader)
    return session.decode(stream)


def verify_capture(
    stream_path: str = CAPTURE_STREAM,
    loader_path: str = CAPTURE_LOADER,
    image_path: str = CAPTURE_IMAGE,
    log_path: str = CAPTURE_LOG,
) -> dict:
    """Reconstruct the captured MAIN image and check every available invariant.

    Requires the git-ignored ``work/images`` plaintext image, so it is an
    offline evidence step, not a hermetic unit test.
    """
    stream = Path(stream_path).read_bytes()
    loader = Path(loader_path).read_bytes()
    image = Path(image_path).read_bytes()
    outcome, seed = handshake_from_log(log_path)

    decoded = decode_capture(stream, loader, outcome, seed)
    frames, stop = deframe_stream(decoded)
    rebuilt = reconstruct_image(frames, size=len(image))
    checksum, tail_end = parse_closing(decoded, stop)

    addressed = [f for f in frames if f.kind == "addressed"]
    bulk = [f for f in frames if f.kind == "bulk"]
    addressed_offsets = {f.offset for f in addressed}
    bulk_offsets = {f.offset for f in bulk}
    all_blocks = set(range(0, len(image), BLOCK))
    skipped = sorted(all_blocks - addressed_offsets - bulk_offsets)
    addressed_floor = min(addressed_offsets) if addressed_offsets else len(image)

    evidence = {
        "outcome": outcome,
        "seed": seed,
        "stream_bytes": len(stream),
        "decoded_bytes": len(decoded),
        "frames": len(frames),
        "addressed": len(addressed),
        "bulk": len(bulk),
        "stop": stop,
        "tail_end": tail_end,
        "addressed_floor": addressed_floor,
        "first_addressed": addressed[0].address if addressed else None,
        "last_addressed": addressed[-1].address if addressed else None,
        "first_bulk": bulk[0].address if bulk else None,
        "last_bulk": bulk[-1].address if bulk else None,
        "skipped_blocks": len(skipped),
        "skipped_first": skipped[0] if skipped else None,
        "skipped_last": skipped[-1] if skipped else None,
        "checksum": checksum,
        "image_checksum": image_checksum(image),
        "sha256": hashlib.sha256(rebuilt).hexdigest(),
        "image_sha256": hashlib.sha256(image).hexdigest(),
        "raw_tail": stream[-3:].hex(),
        "decoded_tail": decoded[tail_end:].hex(),
        "first_escaped_bulk": next(
            ((f.start, f.address) for f in bulk if f.address >= 0xFA0000), None
        ),
    }

    # Invariants proven by this capture.
    assert rebuilt == image, "reconstruction differs from M_app"
    assert checksum == image_checksum(image), "closing sum does not match image"
    assert all(f.address & 0xFF == 0 for f in bulk), "bulk address low byte not zero"
    assert [f.address for f in bulk] == sorted(f.address for f in bulk)
    assert addressed_offsets | bulk_offsets | set(skipped) == all_blocks
    assert addressed_offsets == set(range(addressed_floor, len(image), BLOCK))
    addressed_addresses = [f.address for f in addressed]
    assert addressed_addresses == list(
        range(MAIN_APP_BASE + addressed_floor, MAIN_APP_BASE + len(image), BLOCK)
    ), "addressed addresses are not contiguous absolute MAIN addresses"
    assert bulk_offsets == {
        o for o in range(0, addressed_floor, BLOCK)
        if image[o:o + BLOCK] != bytes((ERASED,)) * BLOCK
    }, "bulk set is not exactly the non-erased blocks below the addressed region"
    assert all(image[o:o + BLOCK] == bytes((ERASED,)) * BLOCK for o in skipped)
    assert stream[-3:] == BOOT_MODE_ON, "capture does not end with 34 84 04"
    assert decoded[tail_end:] != BOOT_MODE_ON, "restart frame was chain-encoded"
    return evidence


def _print_evidence(ev: dict) -> None:
    print(f"session            verchk={ev['outcome']:#04x} seed={ev['seed']:#04x}")
    print(f"stream/decoded     {ev['stream_bytes']} / {ev['decoded_bytes']} bytes")
    print(f"frames             {ev['frames']} "
          f"({ev['addressed']} addressed + {ev['bulk']} bulk)")
    print(f"addressed region   0x{ev['first_addressed']:06x}..0x{ev['last_addressed']:06x} "
          f"(offsets 0x{ev['addressed_floor']:06x}..0x{ev['addressed_floor'] + ev['addressed'] * BLOCK - 1:06x})")
    print(f"bulk addresses     0x{ev['first_bulk']:06x} .. 0x{ev['last_bulk']:06x}")
    print(f"first escaped bulk offset={ev['first_escaped_bulk'][0]} "
          f"address=0x{ev['first_escaped_bulk'][1]:06x}")
    print(f"omitted blocks     {ev['skipped_blocks']} "
          f"(0x{ev['skipped_first']:06x}..0x{ev['skipped_last'] + BLOCK - 1:06x}), all erased")
    print(f"closing sum        0x{ev['checksum']:04x} "
          f"(image sum 0x{ev['image_checksum']:04x})")
    print(f"reconstructed      sha256 {ev['sha256']}")
    print(f"M_app              sha256 {ev['image_sha256']}")
    print(f"end of stream      data frames stop at {ev['stop']}, closing packets end "
          f"at {ev['tail_end']}, decoded tail {ev['decoded_tail']}, "
          f"raw tail {ev['raw_tail']} (34 84 04)")
    print("capture verify: ok -- 1 MiB reconstruction is byte-identical")


def _selftest() -> None:
    for seed in (0x00, 0x42, 0xFF):
        for outcome in OUTCOMES:
            plain = bytes(range(256)) * 3
            enc = Session.from_handshake(outcome, seed).encode(plain)
            dec = Session.from_handshake(outcome, seed).decode(enc)
            assert dec == plain, (seed, outcome)
    assert model_frame(1) == b"\x34\x84\x00"
    assert model_frame(2) == b"\x34\x84\x02"
    assert model_frame(3) == b"\x34\x84\x01"
    assert model_frame(4) == b"\x34\x84\x03"
    assert length_frame(0x4AA2) == b"\x4a\xa2"
    assert checksum_byte(0) == 0
    probe = bytes(range(256))
    assert unescape(escape(probe)) == probe
    assert escape(b"\xfa\xfb\xff") == b"\xff\x0a\xff\x0b\xff\x0f"

    # Both frame types, including addresses whose high byte must be escaped.
    payload = bytes(range(0xF8, 0x100)) * 32
    assert len(payload) == BLOCK
    cases = [
        ("addressed", 0xFFC000),
        ("addressed", 0xFFFFFF),
        ("bulk", 0xF00000),
        ("bulk", 0xFA0000),
        ("bulk", 0xFA0100),
        ("bulk", 0xFFBF00),
    ]
    for kind, address in cases:
        frame = build_frame(kind, address, payload)
        if address >= 0xFA0000:
            assert b"\xff\x0a" in frame or b"\xff\x0b" in frame or b"\xff\x0f" in frame
        if kind == "addressed":
            # The 0x08 type byte is followed by an escaped address; the first
            # addressed address 0xFFC000 starts with FF, sent as FF 0F.
            assert frame.startswith(b"\xfe\xfe\x08\xff\x0f")
        frames, stop = deframe_stream(frame)
        assert stop == len(frame), (kind, hex(address), stop, len(frame))
        assert len(frames) == 1
        f = frames[0]
        assert (f.kind, f.address, f.payload) == (kind, address, payload)
        assert f.offset == address - MAIN_APP_BASE

    # Escaped address regression: 0xFA0000 must not be mistaken for two bytes.
    frames, _ = deframe_stream(build_frame("bulk", 0xFA0000, payload))
    assert frames[0].address == 0xFA0000 and frames[0].offset == 0x0A0000

    # Rebuild with omitted erased blocks, both frame types.
    image = bytearray(b"\xff" * (4 * BLOCK))
    image[0:BLOCK] = bytes(range(BLOCK))          # sent as bulk
    image[3 * BLOCK:4 * BLOCK] = bytes(range(BLOCK))  # sent as addressed
    frames = [
        Frame("bulk", MAIN_APP_BASE, 0, bytes(image[0:BLOCK]), 0, 0),
        Frame("addressed", MAIN_APP_BASE + 3 * BLOCK, 3 * BLOCK,
              bytes(image[3 * BLOCK:4 * BLOCK]), 0, 0),
    ]
    assert reconstruct_image(frames, size=len(image)) == bytes(image)

    # Closing packets, including a sum whose bytes must be escaped.
    for checksum in (0x0000, 0x1EC4, 0xFFFA):
        closing = (SUM_SYNC + escape(checksum.to_bytes(2, "big")) + b"\xfd"
                   + END_FRAME)
        got, end = parse_closing(closing)
        assert got == checksum and end == len(closing)

    print("wirecodec selftest: ok")


if __name__ == "__main__":
    import doctest
    import sys

    if "--selftest" in sys.argv:
        _selftest()
    elif "--verify-capture" in sys.argv:
        _print_evidence(verify_capture())
    else:
        doctest.testmod(verbose=True)
