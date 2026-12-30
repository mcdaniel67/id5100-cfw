"""Report verified clear group voice headers and terminators in one offline clip.

python3 -m tools.aprs.dmr_calls < snapshot.wav
python3 -m tools.aprs.dmr_calls --dibits < sliced.txt

Offsets are dibits from the start of the sliced stream to the SYNC field.
Each event is self-contained. A terminator never implies a currently active call.
"""
from __future__ import annotations

import argparse
import json
import sys
from collections.abc import Iterator, Sequence
from dataclasses import asdict, dataclass

from . import dmr_bptc, dmr_lc
from .dmr_bursts import INTERVAL
from .dmr_slice import acquire, read_clip
from .dmr_slot import FLANK, HALF, SlotType, validated_pairs
from .dmr_sync import WIDTH, parse

# ETSI TS 102 361-1 V2.7.1, 6.2-6.3, TC (p.102), table B.17, figure B.9.
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf
CACH = INTERVAL - (2 * FLANK + WIDTH)


@dataclass(frozen=True)
class Event:
    offset: int
    event: str
    slot: int
    color_code: int
    source: int
    talkgroup: int
    corrected: bool = False


def _slot(stream: Sequence[int | None], offset: int, inverted: bool) -> int | None:
    """Validate the preceding CACH's TACT word without correcting any bits."""
    start = offset - FLANK - CACH
    if start < 0 or start + CACH > len(stream):
        return None
    symbols = stream[start:start + CACH]
    if any(type(d) is not int or not 0 <= d <= 3 for d in symbols):
        return None
    # All seven TACT bits are the high bits of their dibits.
    at, tc, ls1, ls0, p2, p1, p0 = (
        (symbols[i] >> 1) ^ int(inverted) for i in (0, 2, 4, 6, 7, 9, 11)
    )
    if (p2, p1, p0) != (at ^ tc ^ ls1, tc ^ ls1 ^ ls0, at ^ tc ^ ls0):
        return None
    return tc + 1


def _decode(stream: Sequence[int | None], header: SlotType, slot: int, repair: bool) -> Event | None:
    if header.data_type not in (1, 2):
        return None
    pos = header.offset
    # validated_pairs already checked the complete burst, including both halves.
    payload = (*stream[pos-FLANK:pos-HALF], *stream[pos+WIDTH+HALF:pos+WIDTH+FLANK])
    bits = [bit for d in payload for bit in ((d >> 1) ^ int(header.inverted), d & 1)]
    block = dmr_bptc.decode(bits)
    corrected = block is None
    if corrected and repair:
        block = dmr_bptc.repair_one(bits)
    if block is None:
        return None
    call = dmr_lc.decode(block, header.data_type)
    if call is None:
        return None
    return Event(pos, "header" if header.data_type == 1 else "terminator",
                 slot, header.color_code, call.source, call.talkgroup, corrected)


def events(stream: Sequence[int | None], *, repair: bool = False) -> Iterator[Event]:
    """Confirm slot numbering against the next burst. Keep the first LC too."""
    verified = {}
    for first, second in validated_pairs(stream):
        # Conservative policy: never bridge a gap or infer the slot by timing alone.
        if second.offset - first.offset != INTERVAL:
            continue
        a = _slot(stream, first.offset, first.inverted)
        b = _slot(stream, second.offset, second.inverted)
        if a is None or b is None or a == b:
            continue
        verified[first.offset] = (first, a)
        verified[second.offset] = (second, b)
    for offset in sorted(verified):
        event = _decode(stream, *verified[offset], repair)
        if event is not None:
            yield event


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dibits", action="store_true", help="read digits 0..3, ? for a gap")
    parser.add_argument("--repair-one", action="store_true",
                        help="allow one BPTC bit repair per burst, marked in JSON")
    args = parser.parse_args()
    try:
        if args.dibits:
            stream = list(parse(sys.stdin))
        else:
            result = acquire(*read_clip(sys.stdin.buffer.read()))
            if result is None:
                parser.exit(1, "no repeated repeater SYNC found\n")
            stream = result.dibits
        found = False
        for event in events(stream, repair=args.repair_one):
            record = asdict(event)
            if not args.repair_one:
                del record["corrected"]
            print(json.dumps(record))
            found = True
        if not found:
            parser.exit(1, "no verified group voice LC found\n")
    except ValueError as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
