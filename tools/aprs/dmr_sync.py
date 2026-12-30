"""Find candidate repeater SYNC fields in an offline DMR dibit stream.

Run python3 tools/aprs/dmr_sync.py < sliced.txt. Each character is a
hard-decision dibit (0..3 in air order), '?' is a missing symbol and
whitespace is ignored. Output offsets count dibits from zero including
gaps. This stage makes no claim about valid bursts, calls or identities.
"""

from __future__ import annotations

import argparse
import json
import sys
from collections.abc import Iterable, Iterator
from dataclasses import asdict, dataclass

# ETSI TS 102 361-1 V2.7.1, table 9.2, BS sourced SYNC, MSB first.
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf#page=91
# Reversing discriminator polarity flips each dibit's high bit. This
# exchanges the two words, so SYNC alone cannot choose the polarity.
VOICE = 0x755FD7DF75F7
DATA = 0xDFF57D75DF5D
WIDTH = 24
MASK = (1 << (2 * WIDTH)) - 1


@dataclass(frozen=True)
class Candidate:
    offset: int
    bit_errors: int
    normal: str
    inverted: str


def scan(dibits: Iterable[int | None], max_errors: int = 0) -> Iterator[Candidate]:
    """Slide by one symbol. None interrupts acquisition and consumes one offset."""
    if type(max_errors) is not int or not 0 <= max_errors <= 2:
        raise ValueError("allow 0, 1 or 2 bit errors")
    word = run = 0
    for index, symbol in enumerate(dibits):
        if symbol is None:
            word = run = 0
            continue
        if type(symbol) is not int or not 0 <= symbol <= 3:
            raise ValueError(f"invalid dibit at offset {index}")
        word = ((word << 2) | symbol) & MASK
        run = min(run + 1, WIDTH)
        if run < WIDTH:
            continue
        voice = (word ^ VOICE).bit_count()
        data = (word ^ DATA).bit_count()
        start = index + 1 - WIDTH
        if voice <= max_errors:
            yield Candidate(start, voice, "voice", "data")
        elif data <= max_errors:
            yield Candidate(start, data, "data", "voice")


def parse(chunks: Iterable[str]) -> Iterator[int | None]:
    for chunk in chunks:
        for ch in chunk:
            if ch in "0123":
                yield int(ch)
            elif ch == "?":
                yield None
            elif not ch.isspace():
                raise ValueError(f"invalid symbol {ch!r}, expected 0..3 or ?")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--max-errors", type=int, choices=(0, 1, 2), default=0,
                        help="maximum mismatched bits per 48-bit candidate")
    args = parser.parse_args()
    try:
        for hit in scan(parse(iter(lambda: sys.stdin.read(8192), "")), args.max_errors):
            print(json.dumps(asdict(hit)))
    except ValueError as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
