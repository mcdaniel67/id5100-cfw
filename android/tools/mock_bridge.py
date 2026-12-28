#!/usr/bin/env python3
"""A pretend modchip for trying the app without a radio. Synthetic packets only; standard library only.

    python3 tools/mock_bridge.py [--port 8100] [--every 5] [--main live|never|quiet] [--remote]

Point an emulator at 10.0.2.2:8100. Stop and start it to see a drop and a restart: numbering begins at 1 again.
"""
import argparse, itertools, json, time
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, urlparse

from mock_radio import SETTINGS, Radio

START = time.monotonic()
uptime = lambda: int((time.monotonic() - START) * 1000)
BEACONS = [("NI7O-9", "=4736.00N/12219.00W>On the road"), ("NI7O-1", ">Synthetic status"),
           ("NI7O-7", "=4736.50N/12220.00W[Walking"), ("NI7O-9", "=4737.00N/12221.00W>077/030On the road"),
           ("AIS", ")477553000!4734.97N/12220.75Ws051/000Ship moored")]


def ax25(src, info):
    calls = ["APRS", src, "NOGATE" if src == "AIS" else "WIDE1-1"]
    out = bytearray()
    for i, call in enumerate(calls):
        name, _, ssid = call.partition("-")
        out += bytes(ord(c) << 1 for c in name.ljust(6)) + bytes([0x60 | int(ssid or 0) << 1 | (i == len(calls) - 1)])
    return (bytes(out) + b"\x03\xf0" + info.encode("latin-1")).hex()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=8100)
    ap.add_argument("--host", default="127.0.0.1", help="0.0.0.0 lets a phone on this network reach it")
    ap.add_argument("--every", type=float, default=5, help="seconds between packets")
    ap.add_argument("--main", choices=("live", "never", "quiet"), default="live")
    ap.add_argument("--remote", action="store_true", help="remote control is on: a pretend radio can be tuned and edited")
    a = ap.parse_args()
    frames, source, radio = [], itertools.cycle(BEACONS), Radio(a.remote)

    def catch_up():
        while a.every * 1000 * len(frames) <= uptime():
            frames.append({"s": len(frames) + 1, "t": int(a.every * 1000 * len(frames)), "h": ax25(*next(source))})

    def reply(path, query):
        catch_up()
        if path == "/api/frames":
            since = int(query.get("since", ["0"])[0])
            return {"now": uptime(), "seq": len(frames), "frames": [f for f in frames[-128:] if f["s"] > since]}
        if path == "/api/status":
            seen, age = {"live": (9, 700), "never": (0, 0), "quiet": (9, uptime() + 60000)}[a.main]
            return {"uptime_ms": uptime(), "version": "mock", "rssi": -55, "ble_subscribed": 0, "frames": len(frames),
                    "link": {"radio": {"seen": seen, "age_ms": age}}, "return_path": {"receipts": seen, "age_ms": age},
                    "remote": {"granted": int(a.remote)}}
        if path == "/api/radio":
            return radio.ask("status")
        if path == "/settings.json":
            return json.loads(SETTINGS.read_text())

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            url = urlparse(self.path)
            if url.path == "/api/apps":
                return self.picture()
            if url.path == "/api/head/fb":
                self.send_response(204)
                return self.end_headers()
            self.answer(reply(url.path, parse_qs(url.query)))

        def do_POST(self):
            text = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("latin-1")
            self.answer(radio.ask(text) if self.path == "/api/radio" and self.headers.get("X-Radio") else None)

        def picture(self):
            """A checked pattern in place of a companion app."""
            data = bytes(0x0f if x // 4 % 2 else 0xf0 for _ in range(16) for x in range(320))
            self.send_response(200)
            self.send_header("X-App-State", "0,0,0,0")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def answer(self, body):
            data = json.dumps(body).encode()
            self.send_response(200 if body else 404)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    print(f"pretend bridge on {a.host}:{a.port}, Ctrl-C stops it", flush=True)
    HTTPServer((a.host, a.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
