"""Check and unpack one DMR BPTC(196,96) data payload, offline.

decode() takes the 196 payload bits of a general data burst in air order,
with SLOT and SYNC already removed, in normal polarity. It detects errors
and never corrects them. Separate repair_one() is opt-in. The 12 bytes returned still carry their CRC or
Reed-Solomon parity and any data type CRC mask (clause B.3.12), unchecked.
Passing here does not identify the message type, its privacy or a caller.
"""

from __future__ import annotations

from collections.abc import Sequence

# ETSI TS 102 361-1 V2.7.1: clause B.1.1 (figure B.1, equation B.1, tables
# B.2-3), clause B.3.4 (equation B.7, tables B.14-15), clause 9.0 (MSB first)
# and table E.1 (air order).
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf
SIZE = 196
ROWS, COLUMNS = 13, 15
DATA_ROWS, DATA_COLUMNS = 9, 11
RESERVED = 4  # R(3)..R(0), matrix indices 0..3
GENERATOR = 0b10011  # x^4 + x + 1


def _valid(word: Sequence[int]) -> bool:
    """Hamming (15,11,3), or its shortened (13,9,3) form: zero remainder."""
    remainder = 0
    for bit in word:
        remainder = (remainder << 1) | bit
        if remainder & 0b10000:
            remainder ^= GENERATOR
    return remainder == 0


def decode(bits: list[int]) -> bytes | None:
    """Return I(95)..I(0) MSB first, or None unless every check passes."""
    if len(bits) != SIZE or any(type(b) is not int or b not in (0, 1) for b in bits):
        return None
    matrix = [bits[index * 181 % SIZE] for index in range(SIZE)]
    # The encoder sets these to zero. No Hamming check covers R(3).
    if any(matrix[:RESERVED]):
        return None
    # Index 0 is R(3), outside the 13 x 15 product code.
    rows = [matrix[1 + r * COLUMNS:1 + (r + 1) * COLUMNS] for r in range(ROWS)]
    if not all(_valid(row) for row in rows[:DATA_ROWS]):
        return None
    if not all(_valid(column) for column in zip(*rows)):
        return None
    value = 0
    for row in rows[:DATA_ROWS]:
        for bit in row[:DATA_COLUMNS]:
            value = (value << 1) | bit
    return value.to_bytes(12, "big")  # R(2)..R(0) lead and are zero


def repair_one(bits: list[int]) -> bytes | None:
    """Try only after strict decode fails. Require one exact bit repair.

    Each of the four row vectors formed by the column parity bits is a
    linear combination of the nine data rows. They obey the same row code.
    One flipped matrix bit therefore spoils exactly one row and one column.
    Revalidate the entire candidate, including the reserved bits.
    """
    if len(bits) != SIZE or any(type(b) is not int or b not in (0, 1) for b in bits):
        return None
    trial = bits.copy()
    if trial[0]:  # R(3) outside the matrix, always zero
        trial[0] = 0
    else:
        matrix = [bits[i * 181 % SIZE] for i in range(1, SIZE)]
        rows = [matrix[i:i+COLUMNS] for i in range(0, SIZE-1, COLUMNS)]
        bad_rows = [i for i, row in enumerate(rows) if not _valid(row)]
        bad_cols = [i for i, col in enumerate(zip(*rows)) if not _valid(col)]
        if len(bad_rows) != 1 or len(bad_cols) != 1:
            return None
        index = 1 + bad_rows[0] * COLUMNS + bad_cols[0]
        trial[index * 181 % SIZE] ^= 1
    return decode(trial)
