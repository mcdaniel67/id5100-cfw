#!/usr/bin/env python3
"""PC side of the aprsrx RAM module (target/modules/aprsrx, notes/APRS-RX.md).

    tools/aprsrx.py status            # one look at the control block
    tools/aprsrx.py monitor [--secs N] # print decoded packets as TNC2 lines
    tools/aprsrx.py snap -o x.wav     # freeze the ring, dump 1024 samples as WAV
    tools/aprsrx.py stop | run        # stop the sampler (CMT/DMA off) or restart it

Reads the fixed control block at 0x1B700; no symbol table needed.
"""
from __future__ import annotations

import argparse
import struct
import sys
import time
import types
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dbg  # noqa: E402

BLK, RING, RING_N = 0x1B700, 0x1B800, 1024
SLOTS, SLOT_SIZE = 8, 334
STATES = ["OFF", "RUN", "BUSY", "HOLD", "FAULT", "TX"]


def read_blk(p) -> dict:
    """Control block at 0x1B700. The fields after max_backlog were appended in
    later builds, so a v1 block still parses."""
    b = dbg.peek(p, BLK, 0x70)
    if b[:4] != b"ARX1":
        raise SystemExit("no aprsrx control block (module not loaded?)")
    f = struct.unpack(">IBBBBIIIIIHHHHIIIIIHHI", b[:0x40])
    keys = ("magic ctl state adcsr fault ticks rearms overruns elapsed delivered lvl_min lvl_max "
            "lvl_mean lvl_dev frames_addr wr frames crc_bad flags ridx widx max_backlog").split()
    d = dict(zip(keys, f))
    cyc_sum, cyc_max, gate_mode, cyc_n, busy_hits, busy_seen, busy_now, gate_state, gate_opens,         gate_skipped = struct.unpack(">IHHIIIBBHI", b[0x50:0x6C])
    d.update(cyc_sum=cyc_sum, cyc_max=cyc_max, gate_mode=gate_mode, cyc_n=cyc_n,
             busy_hits=busy_hits, busy_seen=busy_seen, busy_now=busy_now,
             gate_state=gate_state, gate_opens=gate_opens, gate_skipped=gate_skipped,
             tx_stops=struct.unpack(">I", b[0x6C:0x70])[0])
    return d


def poke_blk(p, off: int, data: bytes) -> None:
    dbg.check(p.request(f"W{BLK + off:08X}{data.hex().upper()}"), "w")


def ax25_tnc2(d: bytes) -> str:
    def call(a: bytes) -> str:
        s = "".join(chr(c >> 1) for c in a[:6]).strip()
        ssid = (a[6] >> 1) & 15
        return f"{s}-{ssid}" if ssid else s
    addrs, i = [], 0
    while i + 7 <= len(d):
        addrs.append(d[i:i + 7]); i += 7
        if addrs[-1][6] & 1:
            break
    if len(addrs) < 2:
        return d.hex()
    path = [call(a) + ("*" if k >= 2 and a[6] & 0x80 else "") for k, a in enumerate(addrs)]
    info = d[i + 2:] if len(d) >= i + 2 else b""
    text = "".join(chr(c) if 32 <= c < 127 else f"<0x{c:02x}>" for c in info)
    return f"{path[1]}>{path[0]}{''.join(',' + x for x in path[2:])}:{text}"


def read_frame(p, base: int, slot: int) -> tuple[int, bytes]:
    hdr = dbg.peek(p, base + slot * SLOT_SIZE, 4)
    n, seq = struct.unpack(">HH", hdr)
    if not 0 < n <= 330:
        return seq, b""
    return seq, dbg.peek(p, base + slot * SLOT_SIZE + 4, n)


def snapshot(p) -> tuple[int, ...]:
    """Freeze only the standalone module. The integrated service bypasses tick()."""
    if "rx" in p.layout:
        raise SystemExit("integrated receiver does not support HOLD; no snapshot taken")
    before = read_blk(p)
    if (before["ctl"], before["state"], before["fault"]) != (1, 1, 0):
        raise SystemExit("snapshot requires a healthy running receiver")
    if before["elapsed"] < RING_N:
        raise SystemExit("receiver ring has not filled yet")
    try:
        poke_blk(p, 4, b"\x02")
        for _ in range(20):
            held = read_blk(p)
            if held["ctl"] == 2 and held["state"] == 3:
                break
            time.sleep(0.05)
        else:
            raise SystemExit("receiver did not acknowledge HOLD")
        widx = held["widx"]
        if widx >= RING_N or held["fault"]:
            raise SystemExit("invalid receiver snapshot state")
        raw = dbg.peek(p, RING, RING_N * 2)
        after = read_blk(p)
        if any(after[k] != held[k] for k in ("ctl", "state", "fault", "widx", "elapsed")):
            raise SystemExit("receiver changed during snapshot")
    finally:
        # A lost acknowledgement can still mean the HOLD request arrived.
        poke_blk(p, 4, b"\x01")
    for _ in range(20):
        resumed = read_blk(p)
        if resumed["ctl"] == resumed["state"] == 1 and not resumed["fault"]:
            break
        time.sleep(0.05)
    else:
        raise SystemExit("receiver did not resume after HOLD; check status")
    samples = struct.unpack(f">{RING_N}H", raw)
    return samples[widx:] + samples[:widx]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", default=None, help="serial port (default: $ID5100_PORT or the RTS05 cable)")
    ap.add_argument("--baud", type=int, default=0)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status")
    m = sub.add_parser("monitor"); m.add_argument("--secs", type=float, default=0)
    m.add_argument("--log", help="append TNC2 lines here too")
    s = sub.add_parser("snap"); s.add_argument("-o", required=True)
    g = sub.add_parser("gate", help="squelch gate: gate off|on")
    g.add_argument("mode", choices=["off", "on"])
    sub.add_parser("stop"); sub.add_parser("run")
    a = ap.parse_args()
    p = dbg.open_port(types.SimpleNamespace(port=a.port, baud=a.baud or None))

    if a.cmd == "status":
        b = read_blk(p)
        b["state"] = STATES[b["state"]] if b["state"] < len(STATES) else b["state"]
        for k, v in b.items():
            print(f"{k:12} {hex(v) if k in ('magic', 'frames_addr', 'adcsr') else v}")
        if b["cyc_n"]:
            print(f"{'cycles/smp':12} {b['cyc_sum'] / b['cyc_n']:.0f} mean, {b['cyc_max']} max "
                  f"({b['cyc_sum'] / b['cyc_n'] / 49.152:.2f} us mean)")
        if b["busy_seen"]:
            print(f"{'busy gate':12} {b['busy_hits']}/{b['busy_seen']} frames arrived with "
                  f"0x685 bit 7 set ({100.0 * b['busy_hits'] / b['busy_seen']:.1f}%)")
        print(f"{'gate':12} {'off' if not b['gate_mode'] else ('open' if b['gate_state'] else 'closed')}"
              f", opens {b['gate_opens']}, skipped {b['gate_skipped']} samples")
    elif a.cmd == "gate":
        poke_blk(p, 0x56, bytes([1 if a.mode == "on" else 0, 0]))
        time.sleep(0.3)
        print(f"gate_mode {read_blk(p)['gate_mode']}")
    elif a.cmd in ("stop", "run"):
        poke_blk(p, 4, bytes([0 if a.cmd == "stop" else 1]))
        time.sleep(0.3)
        print("state", STATES[read_blk(p)["state"]])
    elif a.cmd == "snap":
        s = snapshot(p)
        mean = sum(x & 0x3FF for x in s) / len(s)
        with wave.open(a.o, "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(9600)
            w.writeframes(b"".join(struct.pack("<h", int(((x & 0x3FF) - mean) * 32)) for x in s))
        print(f"{RING_N} samples -> {a.o} (mean {mean:.1f}, min {min(s)}, max {max(s)})")
    elif a.cmd == "monitor":
        b = read_blk(p)
        base, seen = b["frames_addr"], b["wr"]
        print(f"# monitoring: base 0x{base:x}, {seen} frames already decoded; level {b['lvl_mean']}±{b['lvl_dev']}",
              file=sys.stderr)
        t0, last_stat = time.monotonic(), 0.0
        log = open(a.log, "a") if a.log else None
        while not a.secs or time.monotonic() - t0 < a.secs:
            b = read_blk(p)
            while seen < b["wr"]:
                if b["wr"] - seen > SLOTS:
                    print(f"# {b['wr'] - seen - SLOTS} frames overwritten before read", file=sys.stderr)
                    seen = b["wr"] - SLOTS
                seq, d = read_frame(p, base, seen % SLOTS)
                line = f"{time.strftime('%H:%M:%S')} {ax25_tnc2(d)}" if d else f"# slot {seen % SLOTS} empty"
                print(line, flush=True)
                if log:
                    log.write(line + "\n"); log.flush()
                seen += 1
            if time.monotonic() - last_stat > 30:
                last_stat = time.monotonic()
                print(f"# {STATES[b['state']]} frames {b['frames']} crc_bad {b['crc_bad']} flags {b['flags']} "
                      f"lvl {b['lvl_min']}..{b['lvl_max']} dev {b['lvl_dev']} overruns {b['overruns']} "
                      f"rearms {b['rearms']} slip {b['elapsed'] - b['delivered']}", file=sys.stderr, flush=True)
            time.sleep(0.5)
    return 0


if __name__ == "__main__":
    sys.exit(main())
