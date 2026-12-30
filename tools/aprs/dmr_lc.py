"""Decode a clear DMR group voice Full LC from one 12-byte burst payload.

decode(block, data_type) takes the 96 information bits left after
deinterleaving and BPTC(196,96), packed MSB first, and the SLOT data type.
It checks parity exactly and corrects nothing. Anything other than a
standard clear group voice call returns None. A result describes one burst:
it does not show that a call is still active, since a repeater may repeat
terminators during hang time.
"""

from __future__ import annotations

from dataclasses import dataclass

# ETSI TS 102 361-1 V2.7.1: clauses 7.1, 7.1.1, 7.1.2 and 9.1.6 (Full LC,
# header, terminator), table 9.22 (data types), B.3.6 (RS(12,9)), B.3.12
# table B.21 (masks), annex A table A.1 (addresses).
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf
# ETSI TS 102 361-2 V2.5.1: clause 7.1.1.1 table 7.1 (group voice LC),
# clause 7.2.1 table 7.11 (service options).
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236102/02.05.01_60/ts_10236102v020501p.pdf
MASKS = {1: 0x96, 2: 0x99}  # one value for all three parity bytes
GENERATOR = (0x0E, 0x38, 0x40)  # x^3 + 0e x^2 + 38 x + 40, equation B.10
FIELD = 0x11D  # x^8 + x^4 + x^3 + x^2 + 1, reproduces table B.18
# Privacy and the two reserved bits. Emergency, broadcast, OVCM and priority
# do not change who is calling whom.
UNSUPPORTED = 0x70


@dataclass(frozen=True)
class GroupCall:
    source: int
    talkgroup: int


def _multiply(a: int, b: int) -> int:
    product = 0
    while b:
        if b & 1:
            product ^= a
        a <<= 1
        if a & 0x100:
            a ^= FIELD
        b >>= 1
    return product


def _parity(message: bytes) -> bytes:
    """Remainder of message(x) * x^3 divided by the generator, p2 first."""
    p2 = p1 = p0 = 0
    for byte in message:
        lead = byte ^ p2
        p2 = p1 ^ _multiply(lead, GENERATOR[0])
        p1 = p0 ^ _multiply(lead, GENERATOR[1])
        p0 = _multiply(lead, GENERATOR[2])
    return bytes((p2, p1, p0))


def _is_talkgroup(address: int) -> bool:
    # Table A.1: talkgroups, then the unaddressed and all-talkgroup IDs.
    return 0x000001 <= address <= 0xFFFCDF or address >= 0xFFFFE0


def _is_source(address: int) -> bool:
    # Table A.1: units, then gateway and custom IDs. "All unit" is not a caller.
    return 0x000001 <= address <= 0xFFFCDF or 0xFFFEE0 <= address <= 0xFFFFEF


def decode(block: bytes, data_type: int) -> GroupCall | None:
    """Return the call for a voice LC header (1) or terminator with LC (2)."""
    if type(data_type) is not int or data_type not in MASKS or len(block) != 12:
        return None
    mask = MASKS[data_type]
    if _parity(block[:9]) != bytes(b ^ mask for b in block[9:]):
        return None
    # Octet 0 is PF, reserved and FLCO; octet 1 is FID. All must be zero.
    if block[0] or block[1] or block[2] & UNSUPPORTED:
        return None
    talkgroup = int.from_bytes(block[3:6], "big")
    source = int.from_bytes(block[6:9], "big")
    if not _is_talkgroup(talkgroup) or not _is_source(source):
        return None
    return GroupCall(source, talkgroup)
