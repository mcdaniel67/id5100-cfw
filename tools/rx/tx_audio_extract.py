#!/usr/bin/env python3
"""Locate the TX-audio-relevant service data inside a decrypted MAIN image.

Reports:
  * the service-mode strings ("DX-3484 DV Check" / "DX-3484 Adjust")
  * the adjuster item-name table (NUL-separated codes such as FMS / MCT / MDT)

Usage:  tx_audio_extract.py <M_app.bin> [--hexdump N]

The table's item names are the ones the service manual refers to: FMS (FM
deviation), FMB (FM modulation balance), MCT (CTCSS deviation), MDT (DTCS
deviation), MDS/MDB (DV). Values themselves are stored in the radio's EEPROM,
not in the image, so this helper only proves where the *definitions* live.

Background: notes/APRS-TX.md.
"""

import argparse
import re
import sys

SERVICE_STRINGS = (b"DX-3484 DV Check", b"DX-3484 Adjust")
TABLE_ANCHOR = b"\x00REF\x00PHL\x00PHH\x00"
# Codes worth flagging when they appear in the table.
TX_INTEREST = {"FMS", "FMB", "MDS", "MDB", "MCT", "MDT", "MDM", "MET"}


def read_table(data: bytes, offset: int, limit: int = 96):
    """Read NUL-separated printable codes starting just after `offset`."""
    items = []
    i = offset
    while len(items) < limit and i < len(data):
        end = data.find(b"\x00", i)
        if end < 0:
            break
        chunk = data[i:end]
        if not chunk:
            i += 1
            continue
        if not re.fullmatch(rb"[A-Z0-9\-]{2,12}", chunk):
            break
        items.append(chunk.decode("ascii"))
        i = end + 1
    return items


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--hexdump", type=int, default=0,
                    help="also dump N bytes of context before the table")
    args = ap.parse_args(argv[1:])

    data = open(args.image, "rb").read()
    print(f"image : {args.image}  ({len(data)} bytes)")

    for s in SERVICE_STRINGS:
        hits = [m.start() for m in re.finditer(re.escape(s), data)]
        print(f"{s.decode():18s} at " +
              (", ".join(f"0x{h:06x}" for h in hits[:4]) if hits else "not found"))

    anchor = data.find(TABLE_ANCHOR)
    if anchor < 0:
        print("adjuster table: not found (unexpected image?)")
        return 1
    start = anchor + 1  # skip the NUL before "REF"
    items = read_table(data, start)
    print(f"\nadjuster table at 0x{start:06x}  ({len(items)} codes)")
    for i in range(0, len(items), 8):
        row = items[i:i + 8]
        print("  " + " ".join(f"{c:6s}" for c in row))
    flagged = [c for c in items if c in TX_INTEREST]
    print("\nTX-audio items present: " + (" ".join(flagged) if flagged else "none"))

    if args.hexdump:
        lo = max(0, start - args.hexdump)
        for off in range(lo, start, 16):
            chunk = data[off:off + 16]
            print(f"0x{off:06x} {chunk.hex(' ')}  "
                  f"|{''.join(chr(c) if 32 <= c < 127 else '.' for c in chunk)}|")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
