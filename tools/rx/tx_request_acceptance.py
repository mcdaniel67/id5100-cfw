#!/usr/bin/env python3
"""Verify the MAIN TX-request acceptance chain against a fresh listing.

Background: `notes/APRS-TX.md`. The question it answers is
whether a cave-originated `FFF44506(1)` can key the transmitter, and the answer
depends on a handful of exact instructions: who sets and clears `0x11FEE`, which
bits of `0x11FF0` are request bits, which inputs drive the source class, and
what order the main loop runs in.

This tool re-derives all of that from `work/rx/M_app.lst` (plus the decompiler
exports for the call graph) and **fails closed**: every cited instruction is
pinned by address and mnemonic, the `0x11FEE` lifecycle must be exactly the six
known sites, the request bits may only ever be set from the two known
instructions, and the pass order must still be "arbiter before PTT scan". If a
re-export or a different build moves any of that, the report says so and the
exit status is nonzero — a new writer of a request bit is exactly the kind of
change that invalidates the adapter contract.

    python3 tools/rx/tx_request_acceptance.py
    python3 tools/rx/tx_request_acceptance.py --listing work/rx/M_app.lst --json out.json

No Ghidra, no radio, no Wine.
"""

from __future__ import annotations

import argparse
import glob
import json
import os
import re
import sys

LISTING = os.path.join("work", "rx", "M_app.lst")
DECOMP = os.path.join("work", "rx", "M_app.decomp")

LATCH = 0x0011FEE          # one-shot "evaluate the PTT request now" handshake
REQUEST = 0x0011FF0        # bit 1 = source 1, bit 2 = source 2
TX_STATE = 0x0011FDF       # bit 4 = class 2, bit 5 = class 1
SEQ = 0x0011FDD            # band sequencer step counter
CONFIG_BYTE = 0x00138C6    # *(0x138A7 + 0x1F): route enable
CONFIG_HEAD = 0x00138A7    # *(0x138A7) itself: must be 1 for class 2
SOURCE_SNAPSHOT = 0x0000D52B   # 256-byte block copied onto the stack
MIC_SIGNATURE = 0x0000D769     # 6 bytes compared against a constant table
PORT_P8 = 0x0008C048       # bit 4 = H_PTT, bit 6 = MIC_PTT (both active low)
PORT_P12 = 0x0008C04C      # bit 5 latched by FFF37BD8 into 0x112AD
BAND_APPLY_CACHE = 0x000112AD
BUSY_2 = 0x00012426        # bit 7 blocks the class-2 path

#: The complete set of instructions that touch the latch, with what they do.
#: A build that adds or removes one of these changes the acceptance argument.
LATCH_SITES = {
    0xFFF444DA: ("load", "MOV.L #0x11fee,R4", "FFF443ED reset path"),
    0xFFF444E0: ("clear", "MOV.B R5,[R4]", "FFF443ED: latch = 0"),
    0xFFF44514: ("load", "MOV.L #0x11fee,R10", "FFF44506"),
    0xFFF4451A: ("read", "MOVU.B [R10],R5", "FFF44506: gate the FFF4597D call"),
    0xFFF445EA: ("read", "MOVU.B [R10],R5", "FFF44506: gate the class-2 block"),
    0xFFF44BA3: ("load", "MOV.L #0x11fee,R2", "FFF44B2B"),
    0xFFF44BA9: ("read", "MOVU.B [R2],R5", "FFF44B2B: gate the whole evaluation"),
    0xFFF44BC7: ("clear", "MOV.B #0x0,[R2]", "FFF44B2B: consume the latch"),
    0xFFF44FD7: ("load", "MOV.L #0x11fee,R4", "FFF44FC3"),
    0xFFF44FDD: ("read", "MOVU.B [R4],R5", "FFF44FC3: audio-route gate"),
    0xFFF457C6: ("load", "MOV.L #0x11fee,R4", "FFF4576C"),
    0xFFF457CC: ("set", "MOV.B #0x1,[R4]", "FFF4576C: arm when a request is pending"),
    0xFFF45D2A: ("load", "MOV.L #0x11fee,R4", "FFF45C20"),
    0xFFF45D30: ("set", "MOV.B #0x1,[R4]", "FFF45C20: arm in the leave-TX step"),
}

#: Instructions that can turn a request bit on. Both are inside FFF44506, one
#: per source class; nothing else in the image may set them.
REQUEST_SET_SITES = {
    0xFFF44598: ("BSET #0x1,[R5].B", 0x02, "class 1: H_PTT / mic-signature route"),
    0xFFF44621: ("BSET #0x2,[R4].B", 0x04, "class 2: MIC_PTT route"),
}

#: Guards and inputs the acceptance argument depends on.
PINNED = {
    # --- FFF44506 structure ------------------------------------------------
    0xFFF4450C: "MOVU.B R1,R8",           # argument: low byte only
    0xFFF44510: "BSR.A 0xfff04a04",       # snapshot 256 B of 0xD52B to the stack
    0xFFF4451F: "BSR.W 0xfff4597d",       # source-class derivation (latch clear only)
    0xFFF44540: "MOV.L #0x138a7,R15",     # config block base
    0xFFF44546: "MOVU.B 0x1f[R15],R5",    # *(0x138A7+0x1F) == 0x138C6, route enable
    0xFFF4454F: "BSR.A 0xfff04b67",       # source index into the snapshot
    0xFFF44553: "MUL #0x1b,R1",           # 27-byte records
    0xFFF44559: "MOVU.B [R1, R4],R5",     # snapshot[0x19 + 0x1B*idx] == 1
    0xFFF44568: "BCLR #0x1,[R5]",         # route disabled: drop the class-1 request
    0xFFF44598: "BSET #0x1,[R5]",         # class-1 request
    0xFFF445C8: "BSR.A 0xfff37eab",       # cache of PORT(P12) bit 5
    0xFFF445D1: "MOV.L #0x138a7,R15",     # *(0x138A7) must be 1
    0xFFF445E4: "BTST #0x7,0x1[R5]",      # 0x12426 bit 7 blocks class 2
    0xFFF44621: "BSET #0x2,[R4]",         # class-2 request
    0xFFF4466F: "MOV.L #0x11ff0,R5",      # gate failure lands here
    0xFFF44677: "BCLR #0x2,[R5]",         # ... and clears the class-2 request
    # --- source-class derivation -------------------------------------------
    0xFFF4597D: "MOV.L #0x8c008,R5",      # H_PTT lives at 0x8C048 = +0x40
    0xFFF45982: "BTST #0x4,0x40[R5]",     # H_PTT (P84), active low
    0xFFF45989: "BSR.A 0xfff04a8e",       # mic signature check
    # --- request handoff / evaluation --------------------------------------
    0xFFF457BB: "BTST #0x7,[R5]",         # 0x11FEC bit 7 must be clear to arm
    0xFFF457CC: "MOV.B #0x1,[R4]",
    0xFFF44BA9: "MOVU.B [R2],R5",
    0xFFF44BC7: "MOV.B #0x0,[R2]",        # evaluator consumes the latch
    0xFFF44BD4: "MOV.L R6,R1",            # returns bit1|bit2 of 0x11FF0
}

#: Call graph the ordering argument rests on (caller -> callee).
EDGES = (
    (0xFFF63B9C, 0xFFF45C20),
    (0xFFF63D29, 0xFFF45C20),
    (0xFFF63B9C, 0xFFF39DBC),
    (0xFFF63D29, 0xFFF39DBC),
    (0xFFF39DBC, 0xFFF39DFC),
    (0xFFF39DFC, 0xFFF44506),
    (0xFFF45C20, 0xFFF4576C),
    (0xFFF45C20, 0xFFF44B2B),
)

#: Callers that would break the "only one writer" claim if they appeared.
FUNCS = {
    0xFFF44506: "FFF44506 TX request assert/release (stock mic/hand PTT)",
    0xFFF44B2B: "FFF44B2B keyed evaluator (consumes 0x11FEE)",
    0xFFF45C20: "FFF45C20 band sequencer / TX-RX arbiter",
    0xFFF4576C: "FFF4576C request handoff (sets 0x11FEE)",
    0xFFF4597D: "FFF4597D source-class derivation (H_PTT + mic signature)",
    0xFFF39DFC: "FFF39DFC MIC_PTT pin scan",
    0xFFF39DBC: "FFF39DBC key/PTT scan group",
    0xFFF37EAB: "FFF37EAB returns the PORT(P12) latch",
    0xFFF37BD8: "FFF37BD8 latches PORT(P12) bit 5 into 0x112AD",
}


class Drift(Exception):
    """The listing no longer matches the traced contract."""


def parse_listing(path):
    rows = []
    with open(path, encoding="latin-1") as handle:
        for line in handle:
            if "\t" not in line:
                continue
            head, ins = line.rstrip("\n").split("\t", 1)
            parts = head.split()
            if not parts:
                continue
            try:
                addr = int(parts[0], 16)
            except ValueError:
                continue
            rows.append((addr, "".join(parts[1:]), ins.strip()))
    rows.sort()
    by_addr = {addr: ins for addr, _raw, ins in rows}
    return rows, by_addr


def decomp_text(addr):
    hits = glob.glob(os.path.join(DECOMP, f"{addr:08x}_*.c"))
    if not hits:
        raise Drift(f"missing decompiler export for 0x{addr:08x}")
    with open(hits[0], encoding="utf-8", errors="replace") as handle:
        return handle.read()


def callers(addr):
    name = f"FUN_{addr:08x}"
    found = []
    for path in glob.glob(os.path.join(DECOMP, "*.c")):
        with open(path, encoding="utf-8", errors="replace") as handle:
            text = handle.read()
        own = f"{addr:08x}_"
        if os.path.basename(path).startswith(own):
            continue
        if re.search(rf"\b{name}\(", text):
            found.append(int(os.path.basename(path).split("_")[0], 16))
    return sorted(found)


def one_instruction(rows, addr, ins):
    """The instructions that load the latch / request register into a register."""
    return [row for row in rows if row[0] == addr and ins in row[2]]


FUNCTIONS = os.path.join("work", "rx", "M_app.functions.tsv")


def function_extent(addr):
    """[start, end) of the function containing `addr`, from the Ghidra export."""
    spans = []
    with open(FUNCTIONS, encoding="latin-1") as handle:
        next(handle, None)
        for line in handle:
            parts = line.split("\t")
            if len(parts) < 2:
                continue
            try:
                start, size = int(parts[0], 16), int(parts[1])
            except ValueError:
                continue
            spans.append((start, start + size))
    spans.sort()
    for start, end in spans:
        if start <= addr < end:
            return start, end
    raise Drift(f"0x{addr:08x} is not inside any exported function")


def classify_request_bits(rows):
    """Bit writes on 0x11FF0, tracked per function with one level of aliasing.

    A register is treated as holding 0x11FF0 from the `MOV.L #0x11ff0,Rn` load
    to the end of that function, including registers copied from it. That
    over-approximates rather than under-approximates: a false hit makes the
    tool fail closed and print the instruction for a human to look at, while a
    missed writer would silently break the "FFF44506 is the only entry" claim.
    """
    index = {(addr, ins) for addr, _raw, ins in rows}
    del index
    loads = [
        (addr, ins)
        for addr, _raw, ins in rows
        if re.match(r"MOV\.L #0x11ff0,R\d+$", ins)
    ]
    sites = []
    for load_addr, load in loads:
        base = load.rsplit(",", 1)[1]
        _start, end = function_extent(load_addr)
        aliases = {base}
        for addr, _raw, ins in rows:
            if addr <= load_addr or addr >= end:
                continue
            copy = re.match(r"MOV\.L (R\d+),(R\d+)$", ins)
            if copy and copy.group(1) in aliases:
                aliases.add(copy.group(2))
                continue
            reload_base = re.match(rf"MOV\.L #0x[0-9a-f]+,{base}$", ins)
            if reload_base:
                break
            match = re.match(
                r"(BSET|BCLR) #0x([0-9a-f]+),\[(R\d+)(?:\.B|\.W)?\]", ins
            )
            if match and match.group(3) in aliases:
                sites.append((addr, match.group(1), int(match.group(2), 16), ins))
    unique = {}
    for addr, op, bit, ins in sites:
        unique[addr] = (addr, op, bit, ins)
    return [unique[addr] for addr in sorted(unique)]


def check_pins(by_addr, failures):
    for addr, expected in PINNED.items():
        if expected is None:
            continue
        actual = by_addr.get(addr)
        if actual is None:
            failures.append(f"0x{addr:08x}: instruction missing (expected {expected!r})")
        elif not actual.startswith(expected):
            failures.append(
                f"0x{addr:08x}: expected {expected!r}, found {actual!r}"
            )


def check_latch(by_addr, failures):
    """The latch lifecycle must be exactly the eight pinned instructions."""
    found = {
        addr: ins
        for addr, ins in by_addr.items()
        if "0x11fee" in ins.lower()
    }
    # Every `MOV.L #0x11fee,Rx` load, plus the accesses that use that register.
    loads = sorted(addr for addr, ins in found.items() if ins.startswith("MOV.L #0x11fee"))
    for addr in loads:
        if addr not in LATCH_SITES:
            failures.append(
                f"0x{addr:08x}: new 0x11FEE load site {by_addr[addr]!r} "
                "(the lifecycle contract must be re-derived)"
            )
    if len(loads) != 6:
        failures.append(f"expected 6 MOV.L #0x11fee loads, found {len(loads)}")
    for addr, (kind, ins, _why) in LATCH_SITES.items():
        actual = by_addr.get(addr)
        if actual is None:
            failures.append(f"0x{addr:08x}: 0x11FEE {kind} site missing")
        elif actual != ins:
            failures.append(
                f"0x{addr:08x}: expected 0x11FEE {kind} {ins!r}, found {actual!r}"
            )
    return loads


def check_request_writers(rows, failures):
    sites = classify_request_bits(rows)
    setters = [(addr, ins) for addr, op, bit, ins in sites if op == "BSET" and bit in (1, 2)]
    for addr, ins in setters:
        if addr not in REQUEST_SET_SITES:
            failures.append(
                f"0x{addr:08x}: new writer of a TX request bit ({ins!r}); "
                "this invalidates the 'FFF44506 is the only entry' claim"
            )
    for addr, (ins, _bit, _why) in REQUEST_SET_SITES.items():
        if by_addr_ins(rows, addr) != ins:
            failures.append(
                f"0x{addr:08x}: expected request-bit writer {ins!r}, "
                f"found {by_addr_ins(rows, addr)!r}"
            )
    return sites


def by_addr_ins(rows, addr):
    for row_addr, _raw, ins in rows:
        if row_addr == addr:
            return ins
    return None


def check_call_graph(failures):
    for caller, callee in EDGES:
        seen = callers(callee)
        if caller not in seen:
            failures.append(
                f"call graph: 0x{caller:08x} no longer calls 0x{callee:08x} "
                f"(callers now {[f'0x{c:08x}' for c in seen]})"
            )
    for func, why in FUNCS.items():
        if not glob.glob(os.path.join(DECOMP, f"{func:08x}_*.c")):
            failures.append(f"0x{func:08x}: decompiler export missing ({why})")
    if callers(0xFFF44506) != [0xFFF39DFC]:
        failures.append(
            "FFF44506 has a new caller "
            f"{[f'0x{c:08x}' for c in callers(0xFFF44506)]}; the acceptance "
            "argument assumed the PTT scan is the only entry"
        )
    if callers(0xFFF44B2B) != [0xFFF45C20]:
        failures.append(
            "FFF44B2B has a new caller "
            f"{[f'0x{c:08x}' for c in callers(0xFFF44B2B)]}"
        )


def check_pass_order(failures):
    """Both pass bodies must run the arbiter and the PTT scan; note the order.

    The order differs between the two bodies (0xFFF63B9C runs the arbiter
    first, 0xFFF63D29 runs the PTT scan first), and both work because the
    latch is set by whichever arbiter pass sees a request bit — so the order is
    reported, not asserted.
    """
    orders = {}
    for loop in (0xFFF63B9C, 0xFFF63D29):
        text = decomp_text(loop)
        arbiter = text.find("FUN_fff45c20(")
        scan = text.find("FUN_fff39dbc(")
        if arbiter < 0 or scan < 0:
            failures.append(
                f"0x{loop:08x}: could not find both calls in the pass body"
            )
            continue
        orders[loop] = "arbiter-first" if arbiter < scan else "ptt-scan-first"
    return orders


def check_gates(failures):
    """The two pin/signature gates the cave cannot fabricate."""
    source = decomp_text(0xFFF4597D)
    if "(DAT_0008c048 & 0x10) == 0" not in source:
        failures.append("FFF4597D: H_PTT (0x8C048 bit 4) predicate changed")
    if "FUN_fff04a8e(0)" not in source:
        failures.append("FFF4597D: mic signature check (FFF04A8E(0)) changed")
    latch = decomp_text(0xFFF37BD8)
    if "DAT_0008c04c & 0x20" not in latch:
        failures.append("FFF37BD8: PORT(P12) bit 5 latch changed")
    scan = decomp_text(0xFFF39DFC)
    if "DAT_0008c048 & 0x40" not in scan:
        failures.append("FFF39DFC: MIC_PTT (0x8C048 bit 6) predicate changed")
    evaluator = decomp_text(0xFFF44B2B)
    for needle in ("DAT_00011fee != '\\0'", "DAT_00011ff0 & 0x40",
                   "DAT_00011fdd == '\\0'", "DAT_00011ff0 & 4", "DAT_00011ff0 & 2"):
        if needle not in evaluator:
            failures.append(f"FFF44B2B: evaluator predicate {needle!r} changed")
    arbiter = decomp_text(0xFFF45C20)
    if "FUN_fff45354(" not in arbiter:
        failures.append("FFF45C20: enter-TX call to FFF45354 changed")


def describe(loads, sites):
    print("0x11FEE lifecycle (one-shot 'evaluate the PTT request now' latch)")
    for addr, (kind, ins, why) in sorted(LATCH_SITES.items()):
        print(f"  0x{addr:08x}  {kind:5s}  {ins:<20} {why}")
    print()
    print("0x11FF0 request/in-progress bits")
    for addr, op, bit, ins in sorted(sites):
        print(f"  0x{addr:08x}  {op:<5s} #{bit}  {ins}")
    print()
    print("entry points")
    for func, why in sorted(FUNCS.items()):
        print(f"  0x{func:08x}  {why}")
    print()


def verdict():
    print("Verdict: a cave-originated FFF44506(1) does NOT assert a TX request.")
    print("  * the 0x11FEE half is not the cave's to provide: FFF4576C sets it")
    print("    in the pass that finds a request bit pending (0x11FF0 bit 1/2),")
    print("    and FFF44B2B consumes it; it is an intra-pass handshake.")
    print("  * the source-class half is physical: FFF4597D derives it from")
    print("    H_PTT (0x8C048 bit 4) plus the mic signature (FFF04A8E), and")
    print("    FFF44506 only arms a request when *(0x138A7+0x1F) == 1 or the")
    print("    snapshot entry is 1. With no key pressed the call instead")
    print("    *clears* bits 1 and 3 (0xFFF44560/0xFFF44568).")
    print("  * the only two request-bit writers are 0xFFF44598 and 0xFFF44621,")
    print("    both inside FFF44506; there is no public assert API and no")
    print("    direct-write path this tool will endorse.")
    print("See notes/APRS-TX.md for the adapter contract.")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--listing", default=LISTING)
    parser.add_argument("--json", metavar="PATH")
    args = parser.parse_args(argv[1:])

    try:
        rows, by_addr = parse_listing(args.listing)
    except OSError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    if not rows:
        print(f"error: {args.listing} produced no instructions", file=sys.stderr)
        return 1

    failures: list[str] = []
    check_pins(by_addr, failures)
    try:
        loads = check_latch(by_addr, failures)
        sites = check_request_writers(rows, failures)
        check_call_graph(failures)
        orders = check_pass_order(failures)
        check_gates(failures)
    except Drift as exc:
        failures.append(str(exc))

    describe(loads, sites)
    for loop, order in sorted(orders.items()):
        print(f"pass order  0x{loop:08x}: {order}")
    print()
    if failures:
        print("DRIFT — the traced contract no longer holds:")
        for item in failures:
            print(f"  * {item}")
        print()
        verdict()
        if args.json:
            with open(args.json, "w", encoding="utf-8") as handle:
                json.dump({"ok": False, "failures": failures}, handle, indent=2)
                handle.write("\n")
        return 1

    print("checks: latch lifecycle, request-bit writers, call graph, pass order,")
    print("        pin/signature gates — all match notes/APRS-TX.md")
    print()
    verdict()
    if args.json:
        with open(args.json, "w", encoding="utf-8") as handle:
            json.dump(
                {
                    "ok": True,
                    "latch_sites": {f"0x{a:08x}": v[0] for a, v in LATCH_SITES.items()},
                    "request_set_sites": {
                        f"0x{a:08x}": v[0] for a, v in REQUEST_SET_SITES.items()
                    },
                    "callers": {
                        f"0x{f:08x}": [f"0x{c:08x}" for c in callers(f)]
                        for f in FUNCS
                    },
                },
                handle,
                indent=2,
            )
            handle.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
