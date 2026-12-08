#!/usr/bin/env python3
"""Verify the platform build (target/platform) against its contract.

notes/DEBUG-CHANNEL.md. Checks, in order:

1. layout: _plat_entry is the first byte at 0xFFFFB000, everything ends
   below 0xFFFFBE00, and there is no .data/.bss;
2. the three hand-written stubs match their pinned instruction streams
   exactly (plat_entry runs before the update check, so it is the one piece
   that must be perfect);
3. every absolute address constant anywhere in the code is on an allow-list:
   our pool, the stock SCI5 TX state, the stock entry points we call, and the
   address-policy bounds. A new constant fails the build until reviewed;
4. every direct branch/call target stays inside the payload.

Exit 0 verified, 1 contract violation, 2 bad input.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

BASE = 0xFFFFB000
LIMIT = 0xFFFFBE00

STUBS = {
    "_plat_entry": [
        ("mov.l", "#0x1c000, r5"),
        ("mov.l", "#0, [r5]"),
        ("mov.l", "#0, 4[r5]"),
        ("mov.l", "#0, 8[r5]"),
        ("mov.l", "#0, 12[r5]"),
        ("mov.l", "#0xfff024d3, r5"),
        ("jmp", "r5"),
    ],
    "_plat_arm": [
        ("mov.l", "#0xfff62ec3, r14"),
        ("jsr", "r14"),
        ("mov.l", "#0x1c260, r14"),
        ("mov.l", "#0, [r14]"),
        ("mov.l", "#0x1c000, r14"),
        ("mov.l", "#0x4e49374f, r15"),
        ("mov.l", "r15, [r14]"),
        ("cmp", "#1, r6"),
        ("rts", ""),
    ],
    "_page_entry": [
        ("mov.l", "#0x1c000, r14"),
        ("mov.l", "[r14], r14"),
        ("cmp", "#0x4e49374f, r14"),
        ("beq.s", None),
        ("mov.l", "#0xfff335d5, r14"),
        ("jmp", "r14"),
        ("bra.a", None),          # -> _page_wrap
    ],
    "_tick_entry": [
        ("mov.l", "#0x1c000, r14"),
        ("mov.l", "[r14], r14"),
        ("cmp", "#0x4e49374f, r14"),
        ("beq.s", None),
        ("mov.l", "#0xfff42ef2, r14"),
        ("jmp", "r14"),
        ("bra.a", None),          # -> _tick_wrap
    ],
    "_dbg_entry": [
        ("mov.l", "r7, r1"),
        ("mov.l", "#0x1c000, r14"),
        ("mov.l", "[r14], r14"),
        ("cmp", "#0x4e49374f, r14"),
        ("beq.s", None),          # target checked separately
        ("mov.l", "#0xfff42a6c, r14"),
        ("jmp", "r14"),
        ("bra.a", None),          # -> _dbg_on_byte
    ],
}

#: Absolute constants the code may contain (value -> why).
ALLOWED = {
    0x0001C000: "RAM pool (plat.h)",
    0x4E49374F: "PLAT_MAGIC",
    0xFFF024D3: "stock app entry",
    0xFFF62EC3: "stock QUICK+power check",
    0xFFF42A6C: "stock SCI5 byte parser",
    0x00002234: "stock SCI5 TX pointer",
    0x00002238: "stock SCI5 TX index",
    0x00002304: "stock SCI5 TX length",
    0x000870EC: "IR for TXI5",
    0x0008721D: "IER for SCI5",
    0x0008826A: "SCR5",
    0x0008826B: "TDR5",
    0xFFF335D5: "stock version/info page builder (fff335d5)",
    0x0001C200: "overlay settings (OVL_ADDR, v2 layout)",
    0x0001C090: "pool + offsetof(tx) (16-byte header + 128-byte rx, v2)",
    0x0001C300: "tick state (TICK_ADDR)",
    0xFFF42EF2: "stock SCI5 service FUN_fff42ef2 (tick wrapper target)",
    0x0001C008: "pool header spare[0] (overlay init word)",
    0x4F564C31: "OVL_INIT_MAGIC",
    0x0200001A: "overlay defaults packed by the compiler: mode 2, row 0, col 0, width 26",
    0x20544943: "text ' TIC' packed into an immediate store (OVL_TICKS label)",
    0x00004B20: "text 'K ' packed into an immediate store (OVL_TICKS label)",
    0x0001D000: "RAM module region start (MOD_LO)",
    0x524D4F44: "MOD_MAGIC 'RMOD'",
    0xFFFE3000: "-MOD_LO, as compiled (ptr - 0x1D000)",
    0xFFFE2FF0: "-(MOD_LO + 16), as compiled (fn - 0x1D010)",
    0x00002FF0: "module header range MOD_HI - 16 - MOD_LO",
    0x00002FEF: "module code range MOD_HI - (MOD_LO + 16) - 1",
    0x00020000: "policy: RAM end",
    0x0001C260: "debug transport watchdog state",
    0x444C4B31: "debug watchdog magic DLK1",
    0x0008826C: "SCI5 SSR error flags",
    0x00010000: "PSW interrupt-enable mask for atomic SCI5 TX publication",
    0x00080000: "policy: I/O start",
    0x00090000: "policy: I/O end",
    0xFFF00000: "policy: flash start",
    0xFFEFFFFF: "policy: flash start, as compiled (> 0xFFEFFFFF)",
    0x0007FFFF: "policy: I/O start, as compiled (> 0x7FFFF)",
}
#: Constants below this are treated as small numbers, not addresses.
SMALL = 0x1000


class Fail(Exception):
    pass


def run(cmd: list[str]) -> str:
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def symbols(nm: str, elf: Path) -> dict[str, int]:
    out = {}
    for line in run([nm, str(elf)]).splitlines():
        parts = line.split()
        if len(parts) == 3:
            out[parts[2]] = int(parts[0], 16)
    return out


def disassembly(objdump: str, elf: Path) -> list[tuple[int, str, str]]:
    rows = []
    for line in run([objdump, "-d", "--no-show-raw-insn", str(elf)]).splitlines():
        m = re.match(r"\s*([0-9a-f]{8}):\s+(\S+)\s*(.*)$", line)
        if m:
            ops = re.sub(r"\s*<.*>$", "", m.group(3)).strip()
            rows.append((int(m.group(1), 16), m.group(2), ops))
    return rows


def sections(objdump: str, elf: Path) -> dict[str, int]:
    out = {}
    for line in run([objdump, "-h", str(elf)]).splitlines():
        m = re.match(r"\s*\d+\s+(\S+)\s+([0-9a-f]+)\s", line)
        if m:
            out[m.group(1)] = int(m.group(2), 16)
    return out


def verify(elf: Path, binary: Path, objdump: str, nm: str, beacon: bool = False, integrated: bool = False) -> dict:
    syms = symbols(nm, elf)
    for name in ("_plat_entry", "_plat_arm", "_dbg_entry", "_dbg_on_byte",
                 "_page_entry", "_page_wrap", "_tick_entry", "_tick_wrap", "__plat_end"):
        if name not in syms:
            raise Fail(f"missing symbol {name}")
    if syms["_plat_entry"] != BASE:
        raise Fail(f"_plat_entry at 0x{syms['_plat_entry']:08x}, must be 0x{BASE:08x}")
    if syms["__plat_end"] > LIMIT:
        raise Fail(f"image ends at 0x{syms['__plat_end']:08x}, past 0x{LIMIT:08x}")
    size = binary.stat().st_size
    if BASE + size > LIMIT:
        raise Fail(f"binary is {size} bytes, past 0x{LIMIT:08x}")
    secs = sections(objdump, elf)
    for s in (".data", ".bss"):
        if secs.get(s, 0):
            raise Fail(f"{s} is {secs[s]} bytes; all state must live in the pool")

    rows = disassembly(objdump, elf)
    by_addr = {a: (mn, ops) for a, mn, ops in rows}
    addrs = sorted(by_addr)

    stubs = dict(STUBS)
    allowed = dict(ALLOWED)
    if integrated:
        allowed.update({0xFFFCDD0C: "permanent integrated status page API",
                        0xFFFCDD10: "permanent APRS input mapper API",
                        0xFFF3A371: "stock semantic key mapper",
                        0x17F0: "v3 module header range",
                        0x17EF: "v3 module code range"})
        stubs["_ui_key_entry"] = [
            ("mov.l", "#0x1c000, r14"), ("mov.l", "[r14], r14"),
            ("cmp", "#0x4e49374f, r14"), ("beq.s", None),
            ("mov.l", "#0xfff3a371, r14"), ("bra.b", None),
            ("mov.l", "#0xfffcdd10, r14"), ("jsr", "r14"),
            ("mov.l", "r1, r5"), ("rts", "")]
    if beacon:
        stubs["_plat_arm"] = (STUBS["_plat_arm"][:4] +
            [("mov.l", "#0xfffcdd08, r14"), ("jsr", "r14")] +
            STUBS["_plat_arm"][4:])
        allowed.update({0xFFFCDD08: "beacon reset after QUICK check",
                        0xFFFCDD04: "beacon tick API (idle until command)"})
    for name, want in stubs.items():
        start = syms[name]
        i = addrs.index(start)
        got = [by_addr[a] for a in addrs[i:i + len(want)]]
        for k, ((gm, go), (wm, wo)) in enumerate(zip(got, want)):
            if gm != wm or (wo is not None and go != wo):
                raise Fail(f"{name}[{k}]: got {gm} {go!r}, want {wm} {wo!r}")
    if integrated:
        i = addrs.index(syms["_ui_key_entry"])
        if int(by_addr[addrs[i+3]][1], 16) != addrs[i+6] or int(by_addr[addrs[i+5]][1], 16) != addrs[i+7]:
            raise Fail("UI key gate must select the integrated API or the stock call")
    # the two branch targets inside _dbg_entry
    i = addrs.index(syms["_dbg_entry"])
    beq_ops, bra_ops = by_addr[addrs[i + 4]][1], by_addr[addrs[i + 7]][1]
    if int(beq_ops, 16) != addrs[i + 7]:
        raise Fail(f"_dbg_entry beq lands at {beq_ops}, not the armed branch")
    if int(bra_ops, 16) != syms["_dbg_on_byte"]:
        raise Fail(f"_dbg_entry bra.a lands at {bra_ops}, not _dbg_on_byte")
    i = addrs.index(syms["_tick_entry"])
    if int(by_addr[addrs[i + 3]][1], 16) != addrs[i + 6]:
        raise Fail("_tick_entry beq does not land on the armed branch")
    if int(by_addr[addrs[i + 6]][1], 16) != syms["_tick_wrap"]:
        raise Fail("_tick_entry bra.a does not land on _tick_wrap")
    i = addrs.index(syms["_page_entry"])
    if int(by_addr[addrs[i + 3]][1], 16) != addrs[i + 6]:
        raise Fail("_page_entry beq does not land on the armed branch")
    if int(by_addr[addrs[i + 6]][1], 16) != syms["_page_wrap"]:
        raise Fail("_page_entry bra.a does not land on _page_wrap")

    unexpected = {}
    for a, mn, ops in rows:
        for m in re.finditer(r"#(-?0x[0-9a-f]+|-?\d+)\b", ops):
            s = m.group(1)
            v = int(s, 16) if "0x" in s else int(s)
            v &= 0xFFFFFFFF
            if v < SMALL or v >= 0xFFFFF000:   # small numbers and small negatives
                continue
            if BASE <= v < LIMIT:
                continue
            if v not in allowed:
                unexpected.setdefault(f"0x{v:08x}", []).append(f"0x{a:08x}")
        if mn.startswith(("bsr", "bra", "b")) and re.fullmatch(r"[0-9a-f]{8}", ops):
            t = int(ops, 16)
            if not BASE <= t < LIMIT:
                raise Fail(f"0x{a:08x}: {mn} leaves the payload to 0x{t:08x}")
    if unexpected:
        raise Fail(f"unreviewed absolute constants: {unexpected}")
    return {
        "size": size,
        "end": f"0x{syms['__plat_end']:08x}",
        "entry": f"0x{syms['_plat_entry']:08x}",
        "arm": f"0x{syms['_plat_arm']:08x}",
        "dbg_entry": f"0x{syms['_dbg_entry']:08x}",
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--elf", type=Path, required=True)
    ap.add_argument("--binary", type=Path, required=True)
    ap.add_argument("--objdump", default=str(Path.home() / "rx/bin/rx-elf-objdump"))
    ap.add_argument("--nm", default=str(Path.home() / "rx/bin/rx-elf-nm"))
    ap.add_argument("--beacon", action="store_true", help="verify combined beacon platform")
    ap.add_argument("--integrated", action="store_true", help="verify integrated service/module profile")
    a = ap.parse_args(argv)
    if not a.elf.exists() or not a.binary.exists():
        print("error: build first (make -C target/platform)", file=sys.stderr)
        return 2
    try:
        report = verify(a.elf, a.binary, a.objdump, a.nm, a.beacon, a.integrated)
    except Fail as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1
    print("platform verified:", report)
    return 0


if __name__ == "__main__":
    sys.exit(main())
