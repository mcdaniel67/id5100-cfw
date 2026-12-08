#!/usr/bin/env python3
"""Build a MAIN RAM touch map from the Ghidra exports and probe for free windows.

Answers one question the fixed-beacon work needs: *is this RAM window provably
untouched by stock code?* It never proves a window is unused in an absolute
sense — a base pointer plus a runtime index can reach anything — but it does
separate three tiers, which is what a decision needs:

* ``direct`` — an instruction carries the address itself (``MOV.L #imm,Rn`` or
  an absolute operand). Width is not decoded; the tool marks a small window
  (``--width``, default 4 bytes) at the address.
* ``base``   — the address appears as a base pointer, so ``[Rn+offset]`` may
  reach beyond it. Marked as ``base+window`` (``--window``, default 0x100) and
  reported separately, because this is the tier that turns a "gap" into an
  inference rather than a proof.
* ``untouched`` — no ``direct`` or ``base`` hit anywhere near the window.

Also reports the static stack floor evidence (``SUB #imm,SP`` frames and
``PUSHM``), because the stack is the other consumer of low RAM.

Usage:

    tools/rx/rx_rammap.py --ram 0x0:0x20000                 # gap report
    tools/rx/rx_rammap.py --probe 0x0000c2c4:32 --probe 0x0000c5d9:0x835
    tools/rx/rx_rammap.py --json work/target/rammap.json
"""

from __future__ import annotations

import argparse
import json
import re
import sys

LISTING = "work/rx/M_app.lst"
REFS = "work/rx/M_app.refs.tsv"

IMM_RAM = re.compile(r"#0x0*([0-9a-f]{1,4}|1[0-9a-f]{4}|0*[0-9a-f]{1,5})\b", re.I)
SUB_SP = re.compile(r"SUB #0x([0-9a-f]+),SP")
PUSHM = re.compile(r"PUSHM R(\d+)-R(\d+)")


def ram_hit(value: int, lo: int, hi: int) -> bool:
    return lo <= value < hi


def collect(lo: int, hi: int, listing: str):
    """Return (direct_addrs, max_sub_sp, max_pushm_regs)."""
    direct: set[int] = set()
    max_sub = 0
    max_push = 0
    for line in open(listing, errors="replace"):
        if "\t" not in line:
            continue
        left, right = line.split("\t", 1)
        for m in IMM_RAM.finditer(right):
            val = int(m.group(1), 16)
            if ram_hit(val, lo, hi):
                direct.add(val)
        m = SUB_SP.search(right)
        if m:
            max_sub = max(max_sub, int(m.group(1), 16))
        m = PUSHM.search(right)
        if m:
            max_push = max(max_push, int(m.group(2)) - int(m.group(1)) + 1)
    return direct, max_sub, max_push


def merge(intervals):
    out = []
    for a, b in sorted(intervals):
        if out and a <= out[-1][1]:
            out[-1][1] = max(out[-1][1], b)
        else:
            out.append([a, b])
    return out


def gaps(covered, lo, hi, min_size):
    holes = []
    cur = lo
    for a, b in covered:
        if a > cur:
            holes.append((cur, a))
        cur = max(cur, b)
    if cur < hi:
        holes.append((cur, hi))
    return [(a, b) for a, b in holes if b - a >= min_size]


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--listing", default=LISTING)
    ap.add_argument("--refs", default=REFS)
    ap.add_argument("--ram", default="0x0:0x20000", help="lo:hi of on-chip RAM")
    ap.add_argument("--probe", action="append", default=[], metavar="ADDR:SIZE")
    ap.add_argument("--width", default=4, type=int, help="direct-hit width (bytes)")
    ap.add_argument("--window", default=0x40, type=int,
                    help="base-pointer risk window (bytes)")
    ap.add_argument("--min-gap", default=0x20, type=int)
    ap.add_argument("--top", default=15, type=int, help="largest gaps to print")
    ap.add_argument("--json", metavar="PATH")
    args = ap.parse_args(argv[1:])

    lo, hi = (int(x, 0) for x in args.ram.split(":"))
    direct, max_sub, max_push = collect(lo, hi, args.listing)

    # refs.tsv adds targets Ghidra resolved as references (branch/data) that the
    # immediate scan can miss; treat them as direct hits too.
    for line in open(args.refs, errors="replace"):
        f = line.split("\t")
        if len(f) < 3 or f[0] == "target":
            continue
        try:
            t = int(f[0], 0)
        except ValueError:
            continue
        if ram_hit(t, lo, hi):
            direct.add(t)

    stack_top = max(direct) if direct else hi
    direct_iv = merge([[a, a + args.width] for a in direct])
    base_iv = merge([[a, a + args.window] for a in direct])
    holes = gaps(direct_iv, lo, hi, args.min_gap)
    broad = gaps(base_iv, lo, stack_top, args.min_gap)

    report = {
        "ram": [f"0x{lo:08X}", f"0x{hi:08X}"],
        "direct_hits": len(direct),
        "direct_coverage": sum(b - a for a, b in direct_iv),
        "base_window": args.window,
        "stack": {
            "highest_direct_hit": f"0x{stack_top:08X}",
            "risked_region": [f"0x{stack_top:08X}", f"0x{hi:08X}"],
            "static_max_sub_sp": f"0x{max_sub:X}",
            "static_max_pushm_regs": max_push,
            "note": "static only: deepest runtime stack is not provable from the "
                    "listing; ISP is 0x00020000 and the stack grows down",
        },
        "gaps_no_direct_hit": [
            {"start": f"0x{a:08X}", "size": b - a} for a, b in sorted(
                holes, key=lambda g: g[1] - g[0], reverse=True)[:args.top]],
        "gaps_no_base_pointer": [
            {"start": f"0x{a:08X}", "size": b - a} for a, b in sorted(
                broad, key=lambda g: g[1] - g[0], reverse=True)[:args.top]],
    }

    probes = []
    for p in args.probe:
        addr_s, size_s = p.split(":")
        addr, size = int(addr_s, 0), int(size_s, 0)
        end = addr + size
        direct_in = [a for a in direct if addr - args.width < a < end]
        base_in = [a for a in direct if addr - args.window < a < end]
        verdict = ("occupied" if direct_in else
                   "risky" if base_in else "untouched")
        probes.append({
            "probe": f"0x{addr:08X}:{size}",
            "verdict": verdict,
            "direct_hits": [f"0x{a:08X}" for a in sorted(direct_in)][:16],
            "base_pointers_that_could_reach_it": [f"0x{a:08X}" for a in sorted(base_in)][:16],
        })
    report["probes"] = probes

    if args.json:
        with open(args.json, "w") as fh:
            json.dump(report, fh, indent=2)
            fh.write("\n")
    print(f"RAM 0x{lo:08X}..0x{hi - 1:08X}: {len(direct)} direct hits, "
          f"{report['direct_coverage']} bytes covered (+{args.width - 1} each)")
    print(f"stack evidence: max SUB #imm,SP = {report['stack']['static_max_sub_sp']}, "
          f"max PUSHM regs = {max_push}; highest direct RAM hit 0x{stack_top:08X}, "
          f"so 0x{stack_top:08X}..0x{hi - 1:08X} is stack-grown-down risky")
    print("\nlargest gaps with no direct hit:")
    for g in report["gaps_no_direct_hit"][:args.top]:
        print(f"  {g['start']}  {g['size']:6d} B")
    print("\nlargest gaps with no base pointer within "
          f"0x{args.window:X}:")
    for g in report["gaps_no_base_pointer"][:args.top]:
        print(f"  {g['start']}  {g['size']:6d} B")
    for pr in probes:
        print(f"\nprobe {pr['probe']}: {pr['verdict']}")
        if pr["direct_hits"]:
            print(f"  direct hits: {', '.join(pr['direct_hits'])}")
        if pr["base_pointers_that_could_reach_it"]:
            print(f"  base pointers within reach: "
                  f"{', '.join(pr['base_pointers_that_could_reach_it'])}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
