#!/usr/bin/env python3
"""Roadmap B bench helper: MAIN watchdog read and foreground-hang test.

  hang_bench.py watchdog                 read WDT registers (read-only)
  hang_bench.py spin [--units N]         unkeyed hang: times it, checks for reset
  hang_bench.py keyed --units N --dummy-load --authorized-by NAME
                                         keyed hang into a dummy load (TRANSMITS)
  hang_bench.py release                  ask the module to drop its TX request

Load the module first (radio at Home, APRS disarmed, no other module):
  make -C target/modules && python3 tools/dbg.py load target/modules/build/hangtest.bin

On 1.59+ a keyed hang of 1 s or more should end in a dead-man reset.
The debug link is serviced from the main loop, so it is silent while the module
spins; the silent gap is the hang duration. A gap followed by a cleared module
pointer means the radio reset instead. Receipts go to work/hangtest/.
Design and expectations: target/modules/hangtest/hangtest.c, notes/ROADMAP.md (B).
"""
from __future__ import annotations

import argparse
import json
import struct
import subprocess
import sys
import time
import types
from pathlib import Path

import dbg

ROOT = Path(__file__).resolve().parents[1]
ELF = ROOT / "target/modules/build/hangtest.elf"
NM = str(Path.home() / "rx/bin/rx-elf-nm")
RECEIPTS = ROOT / "work/hangtest"

WDT = 0x88028                    # TCSR 88028, TCNT 88029, RSTCSR 8802B (read side)
OUTCOMES = {0: "none", 1: "spun (unkeyed)", 2: "refused: not unlocked",
            3: "refused: APRS armed, busy or absent", 4: "refused: stock TX busy",
            5: "enter-TX never started; released", 6: "keyed hang completed; released",
            7: "released (command or failsafe)", 8: "refused: units out of range",
            9: "STUCK: stock still keyed 2 s after release; power cycle now"}
RESULT = struct.Struct(">8B3I")  # struct result in hangtest.c (big-endian data)


def symbols() -> dict[str, int]:
    out = subprocess.check_output([NM, "-n", str(ELF)], text=True)
    return {p[2].lstrip("_"): int(p[0], 16) for line in out.splitlines()
            if len(p := line.split()) == 3}


def open_port(a) -> dbg.Port:
    return dbg.open_port(types.SimpleNamespace(port=a.port, baud=a.baud))


def decode_wdt(raw: bytes) -> dict:
    tcsr, rstcsr = raw[0], raw[3]
    return {"TCSR": f"{tcsr:02X}", "TCNT": f"{raw[1]:02X}", "RSTCSR": f"{rstcsr:02X}",
            "watchdog_mode": bool(tcsr & 0x40), "timer_enabled": bool(tcsr & 0x20),
            "clock_select": tcsr & 0x07, "reset_enabled": bool(rstcsr & 0x40),
            "overflowed_since_clear": bool(rstcsr & 0x80)}


def watchdog(a) -> dict:
    port = open_port(a)
    try:
        samples = []
        for _ in range(6):
            samples.append(decode_wdt(dbg.peek(port, WDT, 4)))
            time.sleep(0.05)
    finally:
        port.close()
    first = samples[0]
    counting = len({s["TCNT"] for s in samples}) > 1
    resets = first["watchdog_mode"] and first["timer_enabled"] and first["reset_enabled"]
    verdict = ("reset watchdog RUNNING: a hang should reset the radio" if resets and counting
               else "watchdog NOT running as a reset timer: a hang will not reset the radio")
    return {"samples": samples, "tcnt_changes": counting, "verdict": verdict}


def check_loaded(port: dbg.Port, syms: dict[str, int]) -> None:
    ptr = struct.unpack(">I", dbg.peek(port, dbg.MOD_PTR, 4))[0]
    if ptr != syms["header"] or dbg.peek(port, ptr, 4) != b"RMOD":
        raise SystemExit("hangtest module is not the loaded module; run dbg.py load first")
    image = (ROOT / "target/modules/build/hangtest.bin").read_bytes()
    tick = struct.unpack(">I", image[12:16])[0]
    if struct.unpack(">I", dbg.peek(port, ptr + 12, 4))[0] != tick:
        raise SystemExit("loaded module does not match build/hangtest.bin; rebuild and reload")


def read_result(port: dbg.Port, syms: dict[str, int]) -> dict:
    v = RESULT.unpack(dbg.peek(port, syms["hangtest_result"], RESULT.size))
    return {"cmd": v[0], "outcome": OUTCOMES.get(v[1], v[1]), "units": v[2],
            "txpath_before": f"{v[3]:02X}", "txpath_after": f"{v[4]:02X}",
            "req_before": f"{v[5]:02X}", "req_after": f"{v[6]:02X}",
            "keyed_flags_after": v[7], "passes_during_spin": v[9] - v[8], "count": v[10]}


def run(a, command: int) -> dict:
    syms = symbols()
    port = open_port(a)
    try:
        check_loaded(port, syms)
        before = read_result(port, syms)["count"]
        wdt_before = decode_wdt(dbg.peek(port, WDT, 4))
        dbg.write_pool(port, syms["hangtest_spin_units"], bytes([a.units]))
        if command == 2:
            dbg.write_pool(port, syms["hangtest_unlock"], b"\x5a")
        dbg.write_pool(port, syms["hangtest_cmd"], bytes([command]))
        sent = time.monotonic()
        last_ok, gap_start, gap = sent, None, None
        deadline = sent + a.timeout
        while time.monotonic() < deadline:
            reply = port.request("P", timeout=0.15, tries=1)
            t = time.monotonic()
            if reply and reply.startswith("pNI7O"):
                if gap_start is not None:
                    gap = t - gap_start
                    break
                last_ok = t
            elif gap_start is None:
                gap_start = last_ok
            time.sleep(0.02)
        settle = time.monotonic() + 3.0           # keyed outcome lands after stock releases
        while True:
            ptr = struct.unpack(">I", dbg.peek(port, dbg.MOD_PTR, 4))[0]
            reset = ptr != syms["header"]
            if reset or read_result(port, syms)["count"] > before or time.monotonic() > settle:
                break
            time.sleep(0.1)
        result = {"command": command, "units": a.units,
                  "silent_gap_s": round(gap, 2) if gap is not None else None,
                  "radio_reset": reset, "wdt_before": wdt_before,
                  "wdt_after": decode_wdt(dbg.peek(port, WDT, 4))}
        if not reset:
            result["module"] = read_result(port, syms)
            result["module_completed"] = result["module"]["count"] > before
        if gap is None:
            result["note"] = "no gap seen within timeout: refused, never spun, or still hung"
    finally:
        port.close()
    return result


def save(name: str, data: dict) -> Path:
    RECEIPTS.mkdir(parents=True, exist_ok=True)
    path = RECEIPTS / f"{time.strftime('%Y%m%d-%H%M%S')}-{name}.json"
    path.write_text(json.dumps(data, indent=2) + "\n")
    return path


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default=None)
    ap.add_argument("--baud", type=int, default=9600)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("watchdog")
    s = sub.add_parser("spin")
    s.add_argument("--units", type=int, default=16)
    k = sub.add_parser("keyed")
    k.add_argument("--units", type=int, required=True)
    k.add_argument("--dummy-load", action="store_true")
    k.add_argument("--authorized-by", required=True, help="owner's TX authorization, recorded in the receipt")
    sub.add_parser("release")
    for p in (s, k):
        p.add_argument("--timeout", type=float, default=30.0)
    a = ap.parse_args()
    a.port = a.port or dbg.update_probe.DEFAULT_PORT

    if a.cmd == "watchdog":
        data = watchdog(a)
    elif a.cmd == "release":
        syms = symbols()
        port = open_port(a)
        try:
            check_loaded(port, syms)
            dbg.write_pool(port, syms["hangtest_cmd"], b"\x03")
            time.sleep(0.2)
            data = read_result(port, syms)
        finally:
            port.close()
    else:
        if not 1 <= a.units <= 64:
            raise SystemExit("--units must be 1..64")
        if a.cmd == "keyed":
            if not a.dummy_load:
                raise SystemExit("keyed transmits: connect a dummy load and pass --dummy-load")
            print(f"KEYED HANG: transmits on the current TX band for ~{a.units} units "
                  f"(calibrate with 'spin' first). Authorized by {a.authorized_by}.", file=sys.stderr)
        data = run(a, 2 if a.cmd == "keyed" else 1)
        if a.cmd == "keyed":
            data["authorized_by"] = a.authorized_by
            data["dummy_load"] = True
    print(json.dumps(data, indent=2))
    print(f"receipt: {save(a.cmd, data)}", file=sys.stderr)


if __name__ == "__main__":
    main()
