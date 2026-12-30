"""Recognize repeated DMR repeater SLOT headers in offline sliced dibits.

Run python3 -m tools.aprs.dmr_slot < sliced.txt. Each result describes the
second of two aligned data SYNC candidates. Neither SLOT nor SYNC verifies
the payload, its privacy status, a time slot number, or a caller.
"""

from __future__ import annotations

import argparse
import json
import sys
from collections.abc import Iterable, Iterator, Sequence
from dataclasses import asdict, dataclass

from .dmr_bursts import INTERVAL, MAX_SEPARATION, Alignment, aligned
from .dmr_sync import DATA, WIDTH, Candidate, parse

# ETSI TS 102 361-1 V2.7.1, clause 6.2 figure 6.5, table 9.4,
# clauses 9.3.6-7 and B.3.1, table B.11.
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf
# MSB first. Five SLOT dibits lie against each end of the 24-dibit SYNC.
FLANK = (98 + 10) // 2
HALF = 10 // 2
# Systematic shortened Golay (20,8) parity contributions, input bits 7..0.
PARITY = (0x3DA, 0xD99, 0x6CD, 0x367, 0xDC6, 0xA97, 0x93E, 0x8EB)


@dataclass(frozen=True)
class SlotType:
    offset: int  # SYNC start in dibits
    color_code: int
    data_type: int
    inverted: bool


def _header(dibits: Sequence[int | None], hit: Candidate) -> SlotType | None:
    start = hit.offset - FLANK
    stop = hit.offset + WIDTH + FLANK
    if start < 0 or stop > len(dibits) or hit.bit_errors:
        return None
    inverted = hit.inverted == "data"
    if inverted == (hit.normal == "data"):
        return None
    # Validate the observed burst even when the caller supplies alignments
    # separately. A truncated payload or a gap anywhere fails closed.
    sync = slot = 0
    for i in range(start, stop):
        symbol = dibits[i]
        if type(symbol) is not int or not 0 <= symbol <= 3:
            return None
        d = symbol ^ (2 if inverted else 0)
        pos = i - hit.offset
        if 0 <= pos < WIDTH:
            sync = (sync << 2) | d
        elif -HALF <= pos < WIDTH + HALF:
            slot = (slot << 2) | d
    if sync != DATA:
        return None

    # The first byte contains CC and data type, followed by 12 parity bits.
    # No correction. Data types 12..15 are reserved in table 9.22.
    info = slot >> 12
    parity = 0
    for index, mask in enumerate(PARITY):
        if info & (0x80 >> index):
            parity ^= mask
    if parity != (slot & 0xFFF) or (info & 15) >= 12:
        return None
    return SlotType(hit.offset, info >> 4, info & 15, inverted)


def validated_pairs(dibits: Sequence[int | None],
                    pairs: Iterable[Alignment] | None = None) -> Iterator[tuple[SlotType, SlotType]]:
    """Require a matching color code and polarity across consecutive grid hits."""
    for pair in aligned(dibits) if pairs is None else pairs:
        if not 1 <= pair.intervals <= MAX_SEPARATION:
            continue
        if pair.current.offset - pair.previous.offset != pair.intervals * INTERVAL:
            continue
        first = _header(dibits, pair.previous)
        second = _header(dibits, pair.current)
        if (first and second and first.color_code == second.color_code
                and first.inverted == second.inverted):
            yield first, second


def recognize(dibits: Sequence[int | None],
              pairs: Iterable[Alignment] | None = None) -> Iterator[SlotType]:
    for _, second in validated_pairs(dibits, pairs):
        yield second


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    try:
        dibits = list(parse(iter(lambda: sys.stdin.read(8192), "")))
        for slot in recognize(dibits):
            print(json.dumps(asdict(slot)))
    except ValueError as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
