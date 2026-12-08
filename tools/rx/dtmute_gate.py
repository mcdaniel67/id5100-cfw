#!/usr/bin/env python3
"""Model and offline verifier for the MAIN firmware's DTMUTE tone gate.

`DTMUTE` (net C9 = `PG3` = `DR(PG)` bit 3, `0x8C030`) is the only gate between
the RX610 tone DAC and the modulator. In the stock image exactly one function
writes that bit: `FUN_FFF1B1F6`, the periodic tone/DV arbiter. This tool models
its decision and can check a RAM dump against it, so a bench observation or a
patched run can be explained instead of guessed.

The predicate, taken verbatim from `FUN_FFF1B1F6` (decompiled in
`work/rx/M_app.decomp`, same shape as the tone-stop guard `FFF03212`):

    unmute = (0x12422 & 0x80) == 0                    # not in the TX path
             or ( FFF1B11B() == 0                      # no DV/data activity
                  and ( 0xACFC == 0 or (0x12429 & 0x40) == 0 ) )
    PG3    = 0 if unmute else 1                       # bit 3 of DR(PG)

    FFF1B11B() = (0xE686 & 0xF1) | (0xE687 & 0x40)     # any bit -> "busy"

Polarity note: PG3 low is a measured pin state, not proof of RF unmute.
The manual says L = Mute. A locally audible beep does not establish that its
RF modulation path is open. See notes/APRS-TX.md section 5.

Usage:

    python3 tools/rx/dtmute_gate.py --self-test
    python3 tools/rx/dtmute_gate.py --ram work/recovery/main-ram.bin --base 0
    python3 tools/rx/dtmute_gate.py --ram dump.bin --json
"""

from __future__ import annotations

import argparse
import json
import sys
from dataclasses import dataclass

ADDR_TX_FLAGS = 0x12422      # bit 7: TX path active (set by FFF45354, cleared by FFF455D2/FFF62FE8)
ADDR_DV_A = 0xE686           # bits 0,4,5,6,7 feed FFF1B11B
ADDR_DV_B = 0xE687           # bit 6 feeds FFF1B11B
ADDR_ACFC = 0xACFC           # FFF025F4's return value
ADDR_TF = 0x12429            # bit 6: shared with the tone-stop guard
ADDR_DR_PG = 0x8C030         # DR(PG); bit 3 is DTMUTE
ADDR_TONE_STATE = 0xAD09     # bit 4 cleared by the stock tone stop (observable only)

DV_A_MASK = 0xF1             # bits 7,6,5,4,0: callers pinned in M_app.lst
DV_B_MASK = 0x40             # bit 6
TX_MASK = 0x80
TF_MASK = 0x40
PG3_MASK = 0x08


def fff1b11b(dv_a: int, dv_b: int) -> bool:
    """FUN_FFF1B11B: true when a DV/data activity flag is set."""
    return bool((dv_a & DV_A_MASK) or (dv_b & DV_B_MASK))


@dataclass(frozen=True)
class Gate:
    tx: bool
    busy: bool
    acfc: int
    tf: int

    @property
    def unmute_branch(self) -> bool:
        if not self.tx:
            return True
        return (not self.busy) and (self.acfc == 0 or (self.tf & TF_MASK) == 0)

    @property
    def pg3(self) -> int:
        """Predicted DTMUTE bit the gate writes (0 or 1)."""
        return 0 if self.unmute_branch else 1

    def reasons(self) -> list[str]:
        out = []
        out.append(f"TX path (0x12422 b7) {'set' if self.tx else 'clear'}")
        out.append(f"FFF1B11B()={int(self.busy)} "
                   f"(0xE686 bits 7/5/4, 0xE687 bit 6)")
        out.append(f"0xACFC={self.acfc:#04x}")
        out.append(f"0x12429 b6 {'set' if self.tf & TF_MASK else 'clear'}")
        if not self.tx:
            out.append("-> PG3 low branch: not in the TX path")
        elif not self.busy and (self.acfc == 0 or not (self.tf & TF_MASK)):
            out.append("-> PG3 low branch: TX active, no DV/data activity")
        elif self.busy:
            out.append("-> PG3 high branch: DV/data activity during TX")
        else:
            out.append("-> PG3 high branch: 0xACFC set and 0x12429 b6 set")
        return out


def gate_from_state(tx_flags: int, dv_a: int, dv_b: int, acfc: int, tf: int) -> Gate:
    return Gate(tx=bool(tx_flags & TX_MASK),
                busy=fff1b11b(dv_a, dv_b),
                acfc=acfc & 0xFF,
                tf=tf & 0xFF)


def read_state(ram: bytes, base: int, dr_pg: int | None = None) -> dict:
    """Read the gate inputs out of a RAM dump.

    DR(PG) at 0x8C030 is a peripheral register, so it is not part of a RAM dump;
    pass the observed byte with --dr-pg instead when a scope/log has it.
    """
    def byte(addr: int) -> int:
        off = addr - base
        if off < 0 or off >= len(ram):
            raise SystemExit(f"RAM dump does not cover 0x{addr:08X} "
                             f"(size {len(ram)}, base 0x{base:08X})")
        return ram[off]

    return {
        "tx_flags": byte(ADDR_TX_FLAGS),
        "dv_a": byte(ADDR_DV_A),
        "dv_b": byte(ADDR_DV_B),
        "acfc": byte(ADDR_ACFC),
        "tf": byte(ADDR_TF),
        "tone_state": byte(ADDR_TONE_STATE),
        "dr_pg_observed": dr_pg,
    }


SELF_TEST_ROWS = [
    # (tx_flags, dv_a, dv_b, acfc, tf, expected_pg3, why)
    (0x00, 0x00, 0x00, 0, 0x00, 0, "idle receive, no activity: stock beeps audible"),
    (0x80, 0x00, 0x00, 0, 0x00, 0, "keyed TX, no activity: PG3 low"),
    (0x80, 0x80, 0x00, 0, 0x00, 1, "keyed TX, 0xE686 b7: PG3 high"),
    (0x80, 0x40, 0x00, 0, 0x00, 1, "0xE686 b6: PG3 high"),
    (0x80, 0x01, 0x00, 0, 0x00, 1, "0xE686 b0: PG3 high"),
    (0x80, 0x20, 0x00, 0, 0x00, 1, "0xE686 b5: PG3 high"),
    (0x80, 0x10, 0x00, 0, 0x00, 1, "0xE686 b4: PG3 high"),
    (0x80, 0x00, 0x40, 0, 0x00, 1, "0xE687 b6: PG3 high"),
    (0x80, 0x00, 0x00, 1, 0x00, 0, "0xACFC set, 0x12429 b6 clear: second term true"),
    (0x80, 0x00, 0x00, 1, 0x40, 1, "0xACFC set and 0x12429 b6 set: PG3 high"),
    (0xC0, 0x00, 0x00, 0, 0x00, 0, "other 0x12422 bits do not affect the gate"),
]


def self_test() -> int:
    failures = 0
    for tx, dva, dvb, acfc, tf, want, why in SELF_TEST_ROWS:
        g = gate_from_state(tx, dva, dvb, acfc, tf)
        ok = g.pg3 == want
        if not ok:
            failures += 1
            print(f"FAIL pg3={g.pg3} want={want} :: {why}")
        else:
            print(f"ok   pg3={g.pg3} :: {why}")
    return 0 if failures == 0 else 1


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--ram", help="raw RAM dump containing the gate inputs")
    ap.add_argument("--base", default="0", help="address of byte 0 of the dump")
    ap.add_argument("--dr-pg", metavar="0xNN",
                    help="observed DR(PG) byte (0x8C030) from a scope/log; it is "
                         "a peripheral register and never part of a RAM dump")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args(argv[1:])

    if args.self_test:
        return self_test()
    if not args.ram:
        ap.print_help()
        return 2

    base = int(args.base, 0)
    with open(args.ram, "rb") as fh:
        ram = fh.read()
    dr_pg = int(args.dr_pg, 0) if args.dr_pg else None
    st = read_state(ram, base, dr_pg)
    g = gate_from_state(st["tx_flags"], st["dv_a"], st["dv_b"], st["acfc"], st["tf"])
    observed = (None if st["dr_pg_observed"] is None
                else (st["dr_pg_observed"] & PG3_MASK) >> 3)
    result = {
        "inputs": {
            "0x12422": f"0x{st['tx_flags']:02X}",
            "0xE686": f"0x{st['dv_a']:02X}",
            "0xE687": f"0x{st['dv_b']:02X}",
            "0xACFC": f"0x{st['acfc']:02X}",
            "0x12429": f"0x{st['tf']:02X}",
            "0xAD09": f"0x{st['tone_state']:02X}",
        },
        "predicted_pg3": g.pg3,
        "predicted_dtmute_bit": f"0x{PG3_MASK if g.pg3 else 0:02X}",
        "observed_dr_pg": (None if st["dr_pg_observed"] is None
                           else f"0x{st['dr_pg_observed']:02X}"),
        "observed_pg3": observed,
        "agrees": (None if observed is None else observed == g.pg3),
        "reasons": g.reasons(),
        "note": "agrees=False is normal if the dump was taken between the state "
                "change and the next FUN_FFF1B1F6 pass (it runs once per main-loop "
                "iteration)",
    }
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        for k, v in result["inputs"].items():
            print(f"{k} = {v}")
        print(f"predicted PG3      : {g.pg3} "
              f"({'PG3 low branch' if g.unmute_branch else 'PG3 high branch'})")
        if observed is None:
            print("observed  PG3      : not supplied (use --dr-pg 0xNN)")
        else:
            print(f"observed  PG3      : {observed} "
                  f"(DR(PG)={result['observed_dr_pg']})")
        print(f"agrees             : {result['agrees']}")
        for r in result["reasons"]:
            print(f"  {r}")
        print(f"  {result['note']}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
