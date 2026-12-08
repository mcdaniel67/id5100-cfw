#!/usr/bin/env python3
"""Drive-test coverage logger: GPS position + band RSSI over the debug link.

  coverage_log.py [--band A|B] [--interval 1.0] [--out work/coverage/NAME]

Read-only (peeks only; never transmits or writes the radio). Polls the live
GPS fix (13909/14D00/14D0F), the band frequency (670 + 20*band) and that
band's RSSI ADC input (band A AN13 = AD3.ADDRB 880A2, band B AN2 =
AD0.ADDRC 88044; service manual pins D7/B4). RSSI is the raw 10-bit ADC
value, uncalibrated: higher is stronger. Ctrl-C writes a KML next to the CSV.
Close other debug clients first; one driver per serial port.
"""
from __future__ import annotations

import argparse
import csv
import sys
import time
import types
from pathlib import Path

import dbg

ROOT = Path(__file__).resolve().parents[1]
RSSI = {"A": 0x880A2, "B": 0x88044}
FREQ = {"A": 0x670, "B": 0x684}


def coordinate(text: bytes, degree_digits: int) -> float | None:
    """'DDMMmmmmH' / 'DDDMMmmmmH' (stock live-GPS ASCII) -> signed degrees."""
    n = degree_digits
    if len(text) < n + 7:
        return None
    digits, hemi = text[:n + 6], chr(text[n + 6])
    if not digits.isdigit() or hemi not in "NSEW":
        return None
    value = int(digits[:n]) + int(digits[n:]) / 10000 / 60
    return -value if hemi in "SW" else value


def fix(port) -> tuple[float, float] | None:
    source = dbg.peek(port, 0x13909, 1)[0]
    flags = dbg.peek(port, 0x14D00, 1)[0]
    pos = dbg.peek(port, 0x14D0F, 19)
    if source not in (1, 2) or not flags & 0x20 or pos != dbg.peek(port, 0x14D0F, 19):
        return None
    lat, lon = coordinate(pos[:9], 2), coordinate(pos[9:], 3)
    return (lat, lon) if lat is not None and lon is not None else None


def kml(rows: list[dict], path: Path) -> None:
    values = [r["rssi"] for r in rows] or [0]
    lo, hi = min(values), max(values)
    marks = []
    for r in rows:
        t = (r["rssi"] - lo) / (hi - lo) if hi > lo else 0.5
        color = f"ff00{int(255 * t):02x}{int(255 * (1 - t)):02x}"   # aabbggrr: red weak, green strong
        marks.append(f"<Placemark><description>{r['time']} {r['freq_mhz']} MHz RSSI {r['rssi']}</description>"
                     f"<Style><IconStyle><color>{color}</color><scale>0.5</scale></IconStyle></Style>"
                     f"<Point><coordinates>{r['lon']:.6f},{r['lat']:.6f}</coordinates></Point></Placemark>")
    path.write_text('<?xml version="1.0" encoding="UTF-8"?>\n<kml xmlns="http://www.opengis.net/kml/2.2">'
                    f"<Document><name>{path.stem}</name>{''.join(marks)}</Document></kml>\n")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default=None)
    ap.add_argument("--band", choices="AB", default="A")
    ap.add_argument("--interval", type=float, default=1.0)
    ap.add_argument("--out", type=Path, default=None)
    a = ap.parse_args()
    out = a.out or ROOT / "work/coverage" / time.strftime("%Y%m%d-%H%M%S")
    out.parent.mkdir(parents=True, exist_ok=True)
    csv_path, rows = out.with_suffix(".csv"), []
    port = dbg.open_port(types.SimpleNamespace(port=a.port, baud=None))
    f = csv_path.open("w", newline="")
    writer = csv.DictWriter(f, ["time", "lat", "lon", "freq_mhz", "rssi"])
    writer.writeheader()
    print(f"logging band {a.band} to {csv_path}; Ctrl-C to stop", file=sys.stderr)
    try:
        while True:
            pos = fix(port)
            rssi = int.from_bytes(dbg.peek(port, RSSI[a.band], 2), "big") & 0x3FF
            hz = int.from_bytes(dbg.peek(port, FREQ[a.band], 4), "big")
            if pos:
                row = dict(time=time.strftime("%Y-%m-%dT%H:%M:%S"), lat=round(pos[0], 6),
                           lon=round(pos[1], 6), freq_mhz=f"{hz / 1e6:.4f}", rssi=rssi)
                writer.writerow(row); f.flush(); rows.append(row)
            print(f"\r{hz / 1e6:.4f} MHz  RSSI {rssi:4d}  "
                  f"{'%.5f,%.5f' % pos if pos else 'no GPS fix'}  points {len(rows)}   ",
                  end="", file=sys.stderr)
            time.sleep(a.interval)
    except KeyboardInterrupt:
        pass
    finally:
        f.close()
        port.close()
    kml(rows, out.with_suffix(".kml"))
    print(f"\n{len(rows)} points: {csv_path}, {out.with_suffix('.kml')}", file=sys.stderr)


if __name__ == "__main__":
    main()
