#!/usr/bin/env python3
"""Time a web hard key from request to paint, stage by stage (notes/LINK.md).

    python3 tools/tap_latency.py --xiao <xiao-address> [--key menu] [--n 5]

Each trial presses KEY through the XIAO (/api/key, exactly what the web page
does) and then presses it again to undo, so MENU opens and closes the menu and
never selects anything. Needs link4 with remote-auth granted and the
renderer (tools/headsim/live.py) running. Stages, all on this machine's clock:

  applied  XIAO counted the input as applied (link RESULT back from MAIN)
  screen   the mirrored block's screen class (byte 0x55) changed on the XIAO
  painted  the first renderer framebuffer posted after that change

The web page polls the framebuffer every 150 ms, so a browser sees the paint
0-150 ms after "painted". The block sequence alone is no signal: MAIN repaints
parts of the screen every few ms.
"""
from __future__ import annotations

import argparse
import json
import statistics
import time
import urllib.request

CLASS = 0x55


def get(url: str) -> tuple[bytes, dict]:
    with urllib.request.urlopen(url, timeout=3) as r:
        return r.read(), dict(r.headers)


def screen(base: str) -> int:
    body, _ = get(f"{base}/api/head?since=0")
    block = json.loads(body).get("block", "")
    return int(block[2 * CLASS:2 * CLASS + 2], 16) if block else -1


def applied(base: str) -> int:
    return json.loads(get(f"{base}/api/status")[0])["remote"]["applied"]


def fb(base: str) -> tuple[int, float]:
    """(framebuffer count, local time it was posted)."""
    _, h = get(f"{base}/api/head/fb?since=4294967295")
    now = time.monotonic()
    return int(h.get("X-Fb", 0)), now - int(h.get("X-Fb-Age", 0)) / 1000


def trial(base: str, key: str, poll: float, limit: float) -> dict:
    before, n0 = screen(base), applied(base)
    t0 = time.monotonic()
    req = urllib.request.Request(f"{base}/api/key?k={key}", method="POST")
    with urllib.request.urlopen(req, timeout=3) as r:
        if r.status != 200:
            raise SystemExit(f"/api/key: {r.status}")
    out = {"from": before}
    while time.monotonic() - t0 < limit and not ("screen" in out and "applied" in out):
        now = time.monotonic()
        if "screen" not in out:
            cls = screen(base)
            if cls != before and cls > 0:
                out["screen"], out["to"] = now - t0, cls
        if "applied" not in out and applied(base) > n0:
            out["applied"] = time.monotonic() - t0
        time.sleep(poll)
    if "screen" in out:
        shown = t0 + out["screen"]
        while time.monotonic() - t0 < limit:
            count, posted = fb(base)
            if posted >= shown - poll:  # posted no earlier than our last look before the change
                out["painted"] = posted - t0
                break
            time.sleep(poll)
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--xiao", required=True, help="XIAO host or IP")
    ap.add_argument("--key", default="menu", choices=("menu",))
    ap.add_argument("--n", type=int, default=5, help="press/undo pairs")
    ap.add_argument("--poll", type=float, default=0.02)
    args = ap.parse_args()
    base = f"http://{args.xiao}"
    rows = []
    for i in range(2 * args.n):
        r = trial(base, args.key, args.poll, 4.0)
        rows.append(r)
        ms = {k: f"{1000 * r[k]:.0f}" for k in ("applied", "screen", "painted") if k in r}
        print(f"{i:2d} screen {r['from']:02x} -> {r.get('to', -1):02x}  "
              + "  ".join(f"{k} {v} ms" for k, v in ms.items()), flush=True)
        if "screen" not in r:
            print("no screen change within 4 s; stopping (is remote-auth still granted?)")
            break
        time.sleep(0.6)
    for k in ("applied", "screen", "painted"):
        v = [1000 * r[k] for r in rows if k in r]
        if v:
            print(f"{k:8s} median {statistics.median(v):.0f} ms  min {min(v):.0f}  max {max(v):.0f}  (n={len(v)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
