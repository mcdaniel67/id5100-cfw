#!/usr/bin/env python3
"""Offline call-graph queries over the MAIN firmware exports.

No Ghidra, no radio: this reads the artefacts that ``tools/rx/rx_analyze.py``
already produced (``work/rx/M_app.decomp/`` + ``work/rx/M_app.lst``), so the
reverse-engineering loop stays cheap and reproducible:

    tools/rx/rx_xref.py callers 0xfff44506      # who calls this function
    tools/rx/rx_xref.py callees 0xfff45354      # what does it call
    tools/rx/rx_xref.py find DAT_000140a5       # which functions touch a symbol
    tools/rx/rx_xref.py show 0xfff45354         # decompiled body
    tools/rx/rx_xref.py asm 0xfff45354 40       # 40 instructions of listing

Addresses may be given with or without the ``0x`` prefix; ``FUN_fff45354`` and
``fff45354`` both work. The decompiler renames nothing here, so a symbol such as
``DAT_000140a5`` is also a valid search key.
"""

from __future__ import annotations

import glob
import os
import re
import sys

DECOMP = os.path.join("work", "rx", "M_app.decomp")
LISTING = os.path.join("work", "rx", "M_app.lst")


def norm(tok: str) -> str:
    """Normalise an address/function token to the 8-hex-digit form."""
    t = tok.strip().lower()
    t = re.sub(r"^fun_", "", t)
    t = t.replace("0x", "")
    return t


def func_file(addr: str) -> str | None:
    hits = glob.glob(os.path.join(DECOMP, f"{addr}_*.c"))
    return hits[0] if hits else None


def decomp_files():
    return sorted(glob.glob(os.path.join(DECOMP, "*.c")))


def cmd_callers(addr: str) -> int:
    pat = re.compile(rf"FUN_{addr}\b")
    found = 0
    for path in decomp_files():
        body = open(path, errors="replace").read()
        if not pat.search(body):
            continue
        here = os.path.basename(path).split("_")[0]
        if here == addr:
            continue
        for i, line in enumerate(body.splitlines(), 1):
            if pat.search(line):
                print(f"{here}:{i}: {line.strip()[:120]}")
                found += 1
    if not found:
        print(f"no callers of FUN_{addr} in {DECOMP} (may be reached via a pointer table)")
    return 0


def cmd_callees(addr: str) -> int:
    path = func_file(addr)
    if not path:
        print(f"no decompiled function at {addr}", file=sys.stderr)
        return 1
    body = open(path, errors="replace").read()
    callees = sorted(set(re.findall(r"FUN_([0-9a-f]{8})", body)) - {addr})
    print(f"{os.path.basename(path)} calls {len(callees)} distinct functions:")
    for c in callees:
        name = os.path.basename(func_file(c) or f"{c}_?")
        print(f"  FUN_{c}  {name}")
    return 0


def cmd_find(pattern: str) -> int:
    rx = re.compile(pattern)
    n = 0
    for path in decomp_files():
        body = open(path, errors="replace").read()
        if not rx.search(body):
            continue
        here = os.path.basename(path).split("_")[0]
        lines = [f"{i}:{l.strip()[:110]}" for i, l in enumerate(body.splitlines(), 1) if rx.search(l)]
        print(f"== {here} ({len(lines)} hits)")
        for l in lines[:12]:
            print("   " + l)
        n += 1
    print(f"\n{n} functions reference /{pattern}/")
    return 0


def cmd_show(addr: str) -> int:
    path = func_file(addr)
    if not path:
        print(f"no decompiled function at {addr}", file=sys.stderr)
        return 1
    print(open(path, errors="replace").read())
    return 0


def cmd_asm(addr: str, count: int) -> int:
    want = int(addr, 16)
    started = False
    n = 0
    for line in open(LISTING, errors="replace"):
        a = line.split(" ", 1)[0]
        try:
            cur = int(a, 16)
        except ValueError:
            continue
        if cur == want:
            started = True
        if started:
            print(line.rstrip())
            n += 1
            if n >= count:
                break
    if not n:
        print(f"address {addr} not found in {LISTING}", file=sys.stderr)
        return 1
    return 0


def main(argv: list[str]) -> int:
    if len(argv) < 3:
        print(__doc__)
        return 2
    cmd, arg = argv[1], argv[2]
    if cmd == "callers":
        return cmd_callers(norm(arg))
    if cmd == "callees":
        return cmd_callees(norm(arg))
    if cmd == "find":
        return cmd_find(arg)
    if cmd == "show":
        return cmd_show(norm(arg))
    if cmd == "asm":
        return cmd_asm(norm(arg), int(argv[3]) if len(argv) > 3 else 25)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
