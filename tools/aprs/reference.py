#!/usr/bin/env python3
"""Small, dependency-free AX.25/APRS/Bell 202 reference implementation.

This is executable test evidence and a specification for the eventual radio
code. It is not yet wired to firmware or a transmitter.
"""

from __future__ import annotations

from dataclasses import dataclass
import math
import struct
from typing import Iterable, Sequence


FLAG = 0x7E
CONTROL_UI = 0x03
PID_NO_LAYER_3 = 0xF0


@dataclass(frozen=True)
class Address:
    callsign: str
    ssid: int = 0
    repeated: bool = False

    @classmethod
    def parse(cls, value: str, *, repeated: bool = False) -> "Address":
        call, separator, raw_ssid = value.upper().partition("-")
        ssid = int(raw_ssid) if separator else 0
        return cls(call, ssid, repeated)

    def encode(self, *, last: bool, command: bool = False) -> bytes:
        call = self.callsign.upper()
        if not 1 <= len(call) <= 6 or not call.isalnum():
            raise ValueError(f"invalid AX.25 callsign: {self.callsign!r}")
        if not 0 <= self.ssid <= 15:
            raise ValueError(f"invalid AX.25 SSID: {self.ssid}")
        encoded = bytes(ord(ch) << 1 for ch in call.ljust(6))
        high_bit = command or self.repeated
        ssid = 0x60 | (0x80 if high_bit else 0) | (self.ssid << 1)
        if last:
            ssid |= 1
        return encoded + bytes([ssid])


def crc16_x25(data: bytes) -> int:
    """AX.25 FCS: reflected CRC-16/X.25, returned as a host integer."""
    crc = 0xFFFF
    for value in data:
        crc ^= value
        for _ in range(8):
            crc = (crc >> 1) ^ (0x8408 if crc & 1 else 0)
    return crc ^ 0xFFFF


def ax25_ui_frame(
    source: Address | str,
    destination: Address | str,
    info: bytes | str,
    *,
    path: Sequence[Address | str] = (),
) -> bytes:
    """Build an AX.25 UI frame from destination through little-endian FCS."""
    source = Address.parse(source) if isinstance(source, str) else source
    destination = (
        Address.parse(destination) if isinstance(destination, str)
        else destination
    )
    digis = [Address.parse(item) if isinstance(item, str) else item for item in path]
    payload = info.encode("ascii") if isinstance(info, str) else bytes(info)

    addresses = [destination, source, *digis]
    encoded = bytearray()
    for index, address in enumerate(addresses):
        # An outbound UI frame is an AX.25 command: destination C=1 and
        # source C=0.  Digipeater high bits retain their independent H-bit
        # meaning through Address.repeated.
        encoded.extend(address.encode(
            last=index == len(addresses) - 1,
            command=index == 0,
        ))
    encoded.extend((CONTROL_UI, PID_NO_LAYER_3))
    encoded.extend(payload)
    encoded.extend(struct.pack("<H", crc16_x25(encoded)))
    return bytes(encoded)


def _lsb_bits(data: Iterable[int]) -> list[int]:
    return [(value >> bit) & 1 for value in data for bit in range(8)]


def bit_stuff(bits: Iterable[int]) -> list[int]:
    out: list[int] = []
    ones = 0
    for raw in bits:
        bit = int(raw)
        if bit not in (0, 1):
            raise ValueError(f"not a bit: {raw!r}")
        out.append(bit)
        if bit:
            ones += 1
            if ones == 5:
                out.append(0)
                ones = 0
        else:
            ones = 0
    return out


def frame_bits(frame: bytes, *, preamble_flags: int = 40,
               tail_flags: int = 3) -> list[int]:
    """Return HDLC bits; flags are not subjected to bit stuffing."""
    if preamble_flags < 1 or tail_flags < 1:
        raise ValueError("at least one opening and closing flag is required")
    flag = _lsb_bits([FLAG])
    return flag * preamble_flags + bit_stuff(_lsb_bits(frame)) + flag * tail_flags


def nrzi_encode(bits: Iterable[int], *, initial: int = 1) -> list[int]:
    """AX.25 NRZI: zero changes level; one leaves it unchanged."""
    if initial not in (0, 1):
        raise ValueError("initial NRZI level must be zero or one")
    level = initial
    out: list[int] = []
    for raw in bits:
        bit = int(raw)
        if bit not in (0, 1):
            raise ValueError(f"not a bit: {raw!r}")
        if bit == 0:
            level ^= 1
        out.append(level)
    return out


def afsk_pcm16(
    levels: Iterable[int],
    *,
    sample_rate: int = 48_000,
    baud: int = 1_200,
    mark_hz: int = 1_200,
    space_hz: int = 2_200,
    amplitude: float = 0.75,
) -> bytes:
    """Render NRZI levels as phase-continuous signed 16-bit mono PCM.

    Level 1 is mark (1200 Hz); level 0 is space (2200 Hz). The reference keeps
    an integer number of samples per symbol so firmware comparisons are exact.
    """
    if sample_rate % baud:
        raise ValueError("sample_rate must be an integer multiple of baud")
    if not 0 < amplitude <= 1:
        raise ValueError("amplitude must be in (0, 1]")
    samples_per_symbol = sample_rate // baud
    scale = round(32767 * amplitude)
    phase = 0.0
    out = bytearray()
    for raw in levels:
        level = int(raw)
        if level not in (0, 1):
            raise ValueError(f"not an NRZI level: {raw!r}")
        frequency = mark_hz if level else space_hz
        step = math.tau * frequency / sample_rate
        for _ in range(samples_per_symbol):
            out.extend(struct.pack("<h", round(math.sin(phase) * scale)))
            phase = (phase + step) % math.tau
    return bytes(out)


def _degrees_minutes(value: float, *, degree_width: int,
                     positive: str, negative: str) -> str:
    if not math.isfinite(value):
        raise ValueError("coordinate must be finite")
    hemisphere = positive if value >= 0 else negative
    absolute = abs(value)
    degrees = int(absolute)
    minutes = (absolute - degrees) * 60
    # APRS uncompressed position has hundredths of a minute. Carry a rounded
    # 60.00 into the degree field instead of emitting an invalid coordinate.
    minutes = round(minutes, 2)
    if minutes >= 60:
        degrees += 1
        minutes = 0.0
    return f"{degrees:0{degree_width}d}{minutes:05.2f}{hemisphere}"


def position_info(latitude: float, longitude: float, *,
                  symbol_table: str = "/", symbol: str = ">",
                  comment: str = "") -> str:
    """Build an APRS uncompressed position payload without a timestamp."""
    if not -90 <= latitude <= 90 or not -180 <= longitude <= 180:
        raise ValueError("coordinate out of range")
    if len(symbol_table) != 1 or len(symbol) != 1:
        raise ValueError("symbol table and symbol must be one character")
    lat = _degrees_minutes(latitude, degree_width=2, positive="N", negative="S")
    lon = _degrees_minutes(longitude, degree_width=3, positive="E", negative="W")
    return f"!{lat}{symbol_table}{lon}{symbol}{comment}"
