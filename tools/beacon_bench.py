#!/usr/bin/env python3
"""Bench the autonomous runner's gates (dummy load, owner-authorized).

The runner lives in flash and only transmits when: platform armed, a held key
armed it, the selected band is on the APRS channel, the channel is clear, and a
measured fix exists. Each of those is a separate skip path, and each one must be
observed as "nothing keyed".

Arming needs a physical key hold, which this tool cannot press, so it writes the
status block's `armed`/`next_slot` fields directly. That exercises exactly the
same gate code the key path arms; only the key watch itself is bypassed (that is
covered by the host tests and by the operator's MENU hold).

    tools/beacon_bench.py status
    tools/beacon_bench.py slot --expect clear      # arms + one slot, waits it out
    tools/beacon_bench.py slot --expect wrongfreq  # operator: select the other band
    tools/beacon_bench.py slot --expect busy       # operator: hold MONI
    tools/beacon_bench.py fix poke                 # DUMMY LOAD ONLY: synthetic fix
    tools/beacon_bench.py fix restore

Use the same radio for poke and restore. Restore puts flags in no-fix state.
Every command prints the status block before and after, so the receipt shows the
gate that fired: `skipped_freq`, `skipped_busy`, `skipped`, `frames`.
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import dbg  # noqa: E402

STATUS = 0x1C310
PASSES, ARMED, NEXT = STATUS + 4, STATUS + 8, STATUS + 12
PHASE, FAULT, FRAMES, SKIPPED = STATUS + 0x1C, STATUS + 0x1D, STATUS + 0x18, STATUS + 0x1A
SKIPPED_FREQ, SKIPPED_BUSY = STATUS + 0x24, STATUS + 0x26
FIX_STATE, FIX_MODE = 0x13909, 0x13B7E
FIX_AGE_SLOT, FIX_AGE = 0x13B7F, 0x13B80
FIX_RECORD = 0x13B8A
FIX_AUX = 0x13B92
# Keep the original record private and refuse to overwrite a pending restore.
BACKUP = ROOT / "work/private-notes/bench-fix.bin"
TEST_RECORD = bytes.fromhex("0c75304e7b3a985700000fa0")


class Port:
    port = dbg.update_probe.DEFAULT_PORT
    baud = 9600


def u16(p, a):
    return int.from_bytes(dbg.peek(p, a, 2), "big")


def u32(p, a):
    return int.from_bytes(dbg.peek(p, a, 4), "big")


def status(p):
    return {
        "magic": hex(u32(p, STATUS)),
        "rev": u16(p, STATUS + 0x34),
        "passes": u32(p, PASSES),
        "armed": u32(p, ARMED),
        "next_slot": u32(p, NEXT),
        "phase": dbg.peek(p, STATUS + 0x1C, 1)[0],
        "fault": dbg.peek(p, FAULT, 1)[0],
        "frames": u16(p, FRAMES),
        "skipped": u16(p, SKIPPED),
        "skipped_freq": u16(p, SKIPPED_FREQ),
        "skipped_busy": u16(p, SKIPPED_BUSY),
        "band0_hz": u32(p, 0x670),
        "band1_hz": u32(p, 0x690),
        "busy_bytes": {f"0x{a:06x}": dbg.peek(p, a, 1)[0] for a in (0x666, 0x685, 0x686, 0x6A5)},
        "fix_state": dbg.peek(p, FIX_STATE, 1)[0],
        "tx_path": dbg.peek(p, 0x12422, 1)[0],
    }


def poke_fix(p):
    """Set a measured fix AND the container.

    Poking only the flags is not enough: the stock fix path then copies its own
    (empty) GGA over the container, which zeroes the position and leaves the
    0x7FFFFFFF invalid sentinel, so the verdict refuses as bad-container.
    """
    original = dbg.peek(p, FIX_RECORD, 12)
    if len(original) != 12:
        raise SystemExit("Incomplete position record")
    BACKUP.parent.mkdir(parents=True, exist_ok=True)
    with BACKUP.open("xb") as backup:
        backup.write(original)
    dbg.write_pool(p, FIX_RECORD, TEST_RECORD)
    dbg.write_pool(p, FIX_AUX, TEST_RECORD[8:12])
    dbg.write_pool(p, FIX_STATE, b"\x03")
    dbg.write_pool(p, FIX_MODE, b"\x02")
    dbg.write_pool(p, FIX_AGE_SLOT, b"\x01")
    dbg.write_pool(p, FIX_AGE, b"\x00\x30")


def restore_fix(p):
    original = BACKUP.read_bytes()
    if len(original) != 12 or dbg.peek(p, FIX_RECORD, 12) != TEST_RECORD:
        raise SystemExit("Check the radio and saved record before restoring a changed position")
    dbg.write_pool(p, FIX_RECORD, original)
    dbg.write_pool(p, FIX_AUX, original[8:12])
    dbg.write_pool(p, FIX_STATE, b"\x01")
    dbg.write_pool(p, FIX_MODE, b"\x00")
    dbg.write_pool(p, FIX_AGE_SLOT, b"\xff")
    dbg.write_pool(p, FIX_AGE, b"\xff\xff")
    if dbg.peek(p, FIX_RECORD, 12) != original:
        raise SystemExit("Restore verification failed. Backup retained.")
    BACKUP.unlink()


def wait_slot(p, before, timeout=8.0):
    """Wait until the slot has been *consumed*: a skip counter or `frames` moved,
    or the FSM left and returned to idle. Waiting only for `next_slot` to move
    returned mid-burst and reported frames before the burst finished."""
    deadline = time.monotonic() + timeout
    saw_phase = False
    while time.monotonic() < deadline:
        now = status(p)
        if now["phase"] != 0:
            saw_phase = True
        moved = (now["frames"] != before["frames"] or now["skipped"] != before["skipped"]
                 or now["skipped_freq"] != before["skipped_freq"]
                 or now["skipped_busy"] != before["skipped_busy"])
        if moved and (now["phase"] == 0 or not saw_phase):
            time.sleep(0.2)                     # let the release settle
            return status(p)
        time.sleep(0.05)
    return status(p)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status")
    slot = sub.add_parser("slot")
    slot.add_argument("--expect", choices=("clear", "wrongfreq", "busy", "nofix"), default="clear")
    slot.add_argument("--poke-fix", action="store_true",
                      help="poke the synthetic measured fix in this same session, then arm")
    fix = sub.add_parser("fix")
    fix.add_argument("action", choices=("poke", "restore"))
    args = ap.parse_args()

    p = dbg.open_port(Port())
    try:
        version = dbg.peek(p, 0xFFF00480, 8).decode()
        if args.cmd == "status":
            print(json.dumps({**status(p), "version": version}, indent=1))
            return 0
        if version not in ("1.33-E00", "1.34-E00"):
            raise SystemExit(f"this bench needs an autonomous build; radio says {version}")
        if args.cmd == "fix":
            if args.action == "poke":
                poke_fix(p)
                print("SYNTHETIC FIX POKED (flags AND container) - dummy load only; "
                      "restore with `fix restore`")
            else:
                restore_fix(p)
                print("fix block restored: no-fix flags and the radio's own record")
            print(json.dumps(status(p), indent=1))
            return 0
        if args.poke_fix:
            poke_fix(p)            # same session: the stock task must not get a chance to rewrite it
        before = status(p)
        # Software arm: the gate/FSM path is identical, only key_watch is bypassed.
        dbg.write_pool(p, ARMED, max(before["passes"], 1).to_bytes(4, "big"))
        dbg.write_pool(p, NEXT, before["passes"].to_bytes(4, "big"))
        after = wait_slot(p, before)
        print(json.dumps({"expect": args.expect, "before": before, "after": after}, indent=1))
        cheap = {
            "wrongfreq": "skipped_freq",
            "busy": "skipped_busy",
            "nofix": "skipped",
            "clear": "frames",
        }[args.expect]
        moved = after[cheap] > before[cheap]
        print(f"{'PASS' if moved else 'FAIL'}: expected {cheap} to increment")
        return 0 if moved else 1
    finally:
        p.close()


if __name__ == "__main__":
    raise SystemExit(main())
