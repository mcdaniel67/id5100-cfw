#!/usr/bin/env python3
"""Summarise the RX ABI and hook-instruction evidence in M_app.lst.

This is evidence gathering, not a disassembler: it reads the Ghidra listing and
reports the conventions the firmware actually uses, so a hook stub can be
written against observed code rather than guessed GCC flags.

    python3 tools/target/rx_abi_report.py
    python3 tools/target/rx_abi_report.py --json work/target/abi.json
"""

from __future__ import annotations

import argparse
import collections
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
DEFAULT_LISTING = "work/rx/M_app.lst"

PUSHM = re.compile(r"^PUSHM R(\d+)-R(\d+)$")
PUSHL = re.compile(r"^PUSH\.L R(\d+)$")
Branches = ("BRA.B", "BRA.W", "BRA.A", "BSR.B", "BSR.W", "BSR.A")


def parse_listing(path: Path):
    for line in path.read_text(encoding="latin-1").splitlines():
        parts = line.split("\t")
        if len(parts) < 2:
            continue
        head = parts[0].split()
        if len(head) < 2:
            continue
        try:
            addr = int(head[0], 16)
        except ValueError:
            continue
        yield addr, len(head) - 1, parts[1].strip()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--listing", default=DEFAULT_LISTING)
    ap.add_argument("--json", help="write the report as JSON")
    args = ap.parse_args()
    path = Path(args.listing)
    if not path.is_absolute():
        path = ROOT / path

    pushm = collections.Counter()
    pushl = collections.Counter()
    branch_len = collections.Counter()
    branch_examples = collections.defaultdict(list)
    mov_imm_len = collections.Counter()
    mov_imm_examples = []
    sub_sp = collections.Counter()
    max_branch_distance = 0
    max_branch_example = None

    for addr, nbytes, mnem in parse_listing(path):
        m = PUSHM.match(mnem)
        if m:
            pushm[(int(m.group(1)), int(m.group(2)))] += 1
        m = PUSHL.match(mnem)
        if m:
            pushl[int(m.group(1))] += 1
        op = mnem.split()[0] if mnem else ""
        if op in Branches:
            branch_len[(op, nbytes)] += 1
            if len(branch_examples[op]) < 3:
                branch_examples[op].append((addr, mnem))
            m2 = re.search(r"0x([0-9a-fA-F]+)$", mnem)
            if m2:
                target = int(m2.group(1), 16)
                # Only flash-to-flash branches matter for cave reachability;
                # the image also calls RAM/loader addresses.
                if 0xFFF00000 <= target < 0x100000000:
                    dist = abs(target - addr)
                    if dist > max_branch_distance:
                        max_branch_distance = dist
                        max_branch_example = (addr, mnem)
        if mnem.startswith("MOV.L #") and ",R" in mnem:
            mov_imm_len[nbytes] += 1
            if len(mov_imm_examples) < 3:
                mov_imm_examples.append((addr, mnem))
        if mnem.startswith("SUB #") and ",SP" in mnem:
            sub_sp[mnem] += 1

    print("== observed callee-save / push ranges ==")
    for (lo, hi), n in pushm.most_common(12):
        print(f"  PUSHM R{lo}-R{hi}: {n}")
    print("  PUSH.L registers:", ", ".join(f"R{r}({n})" for r, n in pushl.most_common()))
    print("\n== observed stack adjustments ==")
    for mnem, n in sub_sp.most_common(8):
        print(f"  {mnem}: {n}")
    print("\n== branch encodings (opcode, stored byte length) ==")
    for (op, n), count in sorted(branch_len.items()):
        print(f"  {op} {n} bytes: {count}")
    for op, ex in branch_examples.items():
        for addr, mnem in ex[:2]:
            print(f"    {addr:08x}  {mnem}")
    if max_branch_example:
        print(f"\n  max observed flash-to-flash branch distance: "
              f"{max_branch_distance:#x} at {max_branch_example[0]:08x} "
              f"({max_branch_example[1]})")
    print("\n== MOV.L #imm32,Rn (absolute address materialisation) ==")
    for n, count in mov_imm_len.items():
        print(f"  {n} stored bytes: {count}")
    for addr, mnem in mov_imm_examples:
        print(f"    {addr:08x}  {mnem}")

    print("\nABI reading used for hooks:")
    print("  * R1-R4 are the first argument registers and R1 the return register")
    print("    (Ghidra rx62t.cspec default __fastcall).")
    print("  * R6-R13 are callee-saved; prologues push R6-Rn, so a stub that")
    print("    touches R6-R13 must preserve them.  R14/R15 are also worth")
    print("    preserving; the corpus uses PUSHM R14-R15 in ISR-like code.")
    print("  * R1-R5 are caller-saved scratch; the stack is 4-byte aligned.")
    print("  * BSR.A/BRA.A are 4-byte stored instructions with a 24-bit PC")
    print("    displacement (RX SLEIGH: pcdsp24), so a hook anywhere in the")
    print("    1 MiB window is reachable without a register trampoline.")
    print("  * MOV.L #imm32,Rn is 6 stored bytes; JSR/JMP Rn are 2 bytes.")
    print("    A register trampoline is 8 stored bytes, but remember the")
    print("    RX:BE image stores each instruction word byte-reversed (A^3).")

    if args.json:
        out = Path(args.json)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps({
            "pushm": {f"R{lo}-R{hi}": n for (lo, hi), n in pushm.items()},
            "push_l": {f"R{r}": n for r, n in pushl.items()},
            "branch_len": {f"{op}:{n}": c for (op, n), c in branch_len.items()},
            "branch_examples": {op: [{"addr": hex(a), "mnemonic": m} for a, m in ex]
                                for op, ex in branch_examples.items()},
            "mov_imm_len": {str(n): c for n, c in mov_imm_len.items()},
            "sub_sp": dict(sub_sp),
            "max_branch_distance": max_branch_distance,
            "max_branch_example": {"addr": hex(max_branch_example[0]),
                                   "mnemonic": max_branch_example[1]},
        }, indent=2) + "\n")
        print(f"\nwrote {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
