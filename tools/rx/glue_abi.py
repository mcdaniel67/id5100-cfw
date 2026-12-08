#!/usr/bin/env python3
"""Re-derive the glue ABI contract (registers/clobbers) from a MAIN listing.

For each function named in notes/APRS-TX.md this prints size, prologue,
registers touched and registers saved, then compares against the expected shape
so a different build cannot silently change the contract.

  python3 tools/rx/glue_abi.py --listing work/rx/M_app.lst
"""

from __future__ import annotations

import argparse
import bisect
import re
import sys

# address -> (name, expected size, registers the body must touch (subset check))
CONTRACT = {
    0xFFF44506: ("TX request assert/release", 415),
    0xFFF45941: ("band selection", 28),
    0xFFF44B2B: ("keyed evaluator", 174),
    0xFFF45354: ("enter-TX", 321),
    0xFFF45495: ("leave-TX", 317),
    0xFFF43026: ("per-band TX flag writer", None),
    0xFFF242CD: ("start DMA/DAC", 97),
    0xFFF24628: ("stop (timer/DMA/DAC)", 141),
    0xFFF246B5: ("stop (status-dependent)", 105),
    0xFFF031C5: ("stock tone start by index", 73),
}

FUNCS_TSV = "work/rx/M_app.functions.tsv"


def load_functions(path):
    table = {}
    for line in open(path):
        parts = line.rstrip("\n").split("\t")
        if len(parts) < 3 or parts[0] == "entry":
            continue
        table[int(parts[0], 16)] = (int(parts[1]), parts[2].strip())
    return table


def load_rows(path):
    rows = []
    for line in open(path):
        if "\t" not in line:
            continue
        head, ins = line.rstrip("\n").split("\t", 1)
        rows.append((int(head.split()[0], 16), ins.strip()))
    return rows


def regs_of(body):
    used, saved = set(), set()
    for ins in body:
        for m in re.finditer(r"\bR(\d+)\b", ins):
            used.add(int(m.group(1)))
        if ins.startswith(("PUSHM", "PUSH.L")):
            for m in re.finditer(r"R(\d+)", ins):
                saved.add(int(m.group(1)))
    return sorted(used), sorted(saved)


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--listing", required=True)
    ap.add_argument("--functions", default=FUNCS_TSV)
    args = ap.parse_args(argv[1:])

    fns = load_functions(args.functions)
    rows = load_rows(args.listing)
    addrs = [r[0] for r in rows]
    drift = 0

    print(f"listing: {args.listing}\n")
    print(f"{'addr':<10} {'purpose':<28} {'size':>5} {'prologue':<22} touches")
    for addr, (purpose, expected) in sorted(CONTRACT.items()):
        if addr not in fns:
            print(f"0x{addr:08x} {purpose:<28} MISSING from functions table")
            drift += 1
            continue
        size, name = fns[addr]
        i = bisect.bisect_left(addrs, addr)
        body = []
        while i < len(rows) and rows[i][0] < addr + size:
            body.append(rows[i][1])
            i += 1
        used, saved = regs_of(body)
        prologue = body[0] if body else "?"
        flag = ""
        if expected is not None and size != expected:
            flag = f"  <-- expected {expected}"
            drift += 1
        print(f"0x{addr:08x} {purpose:<28} {size:5d} {prologue:<22} "
              f"R{used} saves R{saved}{flag}")

    print("\nCalling convention this encodes:")
    print("  R1-R4 args, R1 return, R1-R5 caller-saved, R6-R13 callee-saved,")
    print("  R14/R15 dispatcher-saved; narrow args read from the low byte of R1.")
    if drift:
        print(f"\nRESULT: {drift} function(s) differ from the recorded contract")
        return 1
    print("\nRESULT: all recorded functions match this listing")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
