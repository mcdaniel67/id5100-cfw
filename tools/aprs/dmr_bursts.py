"""Find repeating repeater SYNC candidates on a 30 ms timing grid.

Run python3 -m tools.aprs.dmr_bursts < sliced.txt using dmr_sync input.
Each JSON line links two consecutive hits on one phase of the grid.
Timing alone cannot validate a burst, distinguish slots or identify calls.
Use '?' for each missing dibit of known duration. Start a new stream
after a gap of unknown duration.
"""

from __future__ import annotations

import argparse
import json
import sys
from collections.abc import Iterable, Iterator
from dataclasses import asdict, dataclass

from .dmr_sync import Candidate, parse, scan

# ETSI TS 102 361-1 V2.7.1, clauses 4.3 and 10.2. BS SYNC can occur
# 30 ms apart, or once per 360 ms on a voice channel. 4800 dibits/s.
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf
INTERVAL = 4800 * 30 // 1000
# Local expiry policy allows one missed 360 ms SYNC opportunity.
MAX_SEPARATION = 2 * 360 // 30


@dataclass(frozen=True)
class Alignment:
    previous: Candidate
    current: Candidate
    intervals: int
    hits: int


def aligned(dibits: Iterable[int | None], max_errors: int = 0) -> Iterator[Alignment]:
    """Require exact spacing on sliced input. Retain at most 144 phase tracks."""
    tracks: dict[int, tuple[Candidate, int]] = {}
    for hit in scan(dibits, max_errors):
        phase = hit.offset % INTERVAL
        count = 1
        if phase in tracks:
            previous, old_count = tracks[phase]
            separation = (hit.offset - previous.offset) // INTERVAL
            if separation <= MAX_SEPARATION:
                count += old_count
                yield Alignment(previous, hit, separation, count)
        tracks[phase] = (hit, count)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--max-errors", type=int, choices=(0, 1, 2), default=0,
                        help="maximum bit errors per SYNC candidate")
    args = parser.parse_args()
    try:
        for pair in aligned(parse(iter(lambda: sys.stdin.read(8192), "")), args.max_errors):
            print(json.dumps(asdict(pair)))
    except ValueError as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
