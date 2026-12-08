#!/usr/bin/env python3
"""Pseudo-terminal harness for the ID-5100 updater.

Creates a pty, points a Wine prefix's COM1 at the slave end, runs the official
updater against it, and logs every byte the updater writes. The master side is
driven by a small state machine that plays the radio's part of the handshake.

Usage:
    python3 fakeradio.py --run            # run the updater, log to run.log
    python3 fakeradio.py --replay FILE    # re-check a capture against predictions
"""

import argparse
import os
import pty
import select
import subprocess
import sys
import time
import tty

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "tools"))

PREFIX = "/home/kyle/.cache/id5100-wine"
APP = "/home/kyle/Projects/Radio/id5100-cfw/extracted/5100_fu_release_e8.exe"
LOG = "/home/kyle/Projects/Radio/id5100-cfw/work/harness/run.log"

# Fake-radio behaviour. Answers are consumed in order as the updater talks.
MODEL_ACK = 0xAA
REPLY_SEED_INVERTED = True
ECHO_LENGTH_BYTES = True
REPLY_DELAY = 0.12


class FakeRadio:
    """Plays the radio. Replies follow the updater's own sequence."""

    def __init__(self, log):
        self.log = log
        self.state = "model"
        self.buf = bytearray()
        self.seed = None
        self.total = 0
        self.t0 = time.time()

    def note(self, msg, data=b""):
        dt = time.time() - self.t0
        line = f"[{dt:8.3f}] {self.state:9s} {msg}"
        if data:
            line += " " + data.hex(" ")
        print(line, file=self.log, flush=True)

    def feed(self, data: bytes) -> bytes:
        out = bytearray()
        for b in data:
            self.total += 1
            st = self.state
            if st == "model":
                self.buf.append(b)
                if len(self.buf) == 3:
                    self.note("frame", bytes(self.buf))
                    self.buf.clear()
                    self.state = "probe"
                    out.append(MODEL_ACK)
                    self.note("-> 0xaa", bytes([MODEL_ACK]))
            elif st == "probe":
                self.note("probe byte", bytes([b]))
                self.state = "seed"
                out.append(0x55)
                self.note("-> 0x55", bytes([0x55]))
            elif st == "seed":
                self.seed = b
                self.note("seed byte", bytes([b]))
                r = (b ^ 0xFF) & 0xFF
                self.state = "verack"
                out.append(r)
                self.note("-> echo seed", bytes([r]))
            elif st == "verack":
                self.note("post-seed byte", bytes([b]))
                self.state = "len_hi"
                out.append(0xAA)
                self.note("-> 0xaa", bytes([0xAA]))
            elif st == "len_hi":
                self.len_hi = b
                self.state = "len_lo"
                self.note("length hi", bytes([b]))
                out.append(b)
                self.note("-> echo hi", bytes([b]))
            elif st == "len_lo":
                self.len_lo = b
                self.total_len = (self.len_hi << 8) | b
                self.state = "data"
                self.note(f"length lo (total {self.total_len})", bytes([b]))
                out.append(b)
                self.note("-> echo lo", bytes([b]))
            elif st == "data":
                self.count = getattr(self, "count", 0) + 1
                if self.count % 256 == 1:
                    self.note(f"data byte #{self.count}", bytes([b]))
            else:
                self.note("?", bytes([b]))
        return bytes(out)


def make_pty():
    master, slave = pty.openpty()
    tty.setraw(slave)
    tty.setraw(master)
    path = os.ttyname(slave)
    return master, slave, path


def wine_setup(path: str):
    env = dict(os.environ, WINEPREFIX=PREFIX)
    subprocess.run(["wineboot", "-i"], env=env, check=False,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["wine", "reg", "add", r"HKCU\Software\Wine\Ports",
                    "/v", "COM1", "/d", path, "/f"], env=env, check=False,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return env


def run(seconds: float):
    os.makedirs(os.path.dirname(LOG), exist_ok=True)
    master, slave, path = make_pty()
    print(f"pty slave: {path}", file=sys.stderr)
    env = wine_setup(path)
    link = os.path.join(PREFIX, "dosdevices", "com1")
    try:
        if os.path.islink(link):
            os.unlink(link)
        os.symlink(path, link)
    except OSError as exc:
        print("symlink failed:", exc, file=sys.stderr)
    log = open(LOG, "w")
    radio = FakeRadio(log)
    radio.note("pty", path.encode())

    proc = subprocess.Popen(["wine", APP], env=env, cwd=os.path.dirname(APP),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    deadline = time.time() + seconds
    try:
        while time.time() < deadline:
            r, _, _ = select.select([master], [], [], 0.5)
            if master in r:
                try:
                    data = os.read(master, 4096)
                except OSError:
                    break
                if not data:
                    break
                reply = radio.feed(data)
                if reply:
                    # the updater purges the RX buffer right after a write; a
                    # reply sent in the same instant is discarded, so hold it
                    time.sleep(REPLY_DELAY)
                    os.write(master, reply)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        radio.note(f"done: {radio.total} bytes from updater")
        log.close()
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--run", action="store_true")
    ap.add_argument("--seconds", type=float, default=90)
    a = ap.parse_args()
    if a.run:
        run(a.seconds)
    else:
        ap.print_help()
