#!/usr/bin/env python3
"""Generate work/platform-dbg.toml from the platform build and the stock image.

Code bytes in the MAIN image are stored word-swapped (RX big-endian mode), so
a hook is computed in CPU order, spliced into the affected aligned words and
swapped back. Each hook patch covers whole words: the untouched bytes in those
words are rewritten with their stock values. Every hook is checked by
disassembling the patched window back.

    python3 tools/target/build_platform_hooks.py \
        --image work/images/M_app.bin --syms target/platform/build/platform.syms \
        --bin target/platform/build/platform.bin -o work/platform-dbg.toml
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

IMAGE_BASE = 0xFFF00000
OBJDUMP = str(Path.home() / "opt/rx/bin/rx-elf-objdump")

# (name, CPU address, stock CPU bytes it replaces, symbol, why)
# A 5-byte stock sequence becomes `bsr.a` + nop; a 4-byte `bsr.a` is retargeted in place.
HOOKS = [
    ("tick-a", 0xFFF63C4F, bytes.fromhex("05a3f2fd"), "_tick_entry",
     "operating-loop bsr.a fff42ef2 (SCI5 service) -> bsr.a tick_entry"),
    ("tick-b", 0xFFF63D2D, bytes.fromhex("05c5f1fd"), "_tick_entry",
     "second-mode loop bsr.a fff42ef2 (SCI5 service) -> bsr.a tick_entry"),
    ("arm", 0xFFF63250, bytes.fromhex("3973fc6116"), "_plat_arm",
     "bsr.w fff62ec3; cmp #1,r6 -> bsr.a plat_arm; nop (plat_arm replays the cmp)"),
    ("dbg", 0xFFF42C2A, bytes.fromhex("ef713940fe"), "_dbg_entry",
     "mov.l r7,r1; bsr.w fff42a6c -> bsr.a dbg_entry; nop (dbg_entry does the mov)"),
]
SLOT = 0xFFF0047C
SLOT_STOCK = bytes.fromhex("fff024d3")
PAGE_SLOT = 0xFFFA5278                      # page-handler table entry (8-byte records)
PAGE_SLOT_STOCK = bytes.fromhex("fff335d5")  # fff335d5: sets r8 = 0xD1C and builds the version page
# CPU address of each `mov.l #0xc9c,r1` that starts a display-block rebuild clear.
BLOCK_CLEARS = (0xFFF14FC6, 0xFFF15035, 0xFFF150BD, 0xFFF17007)


def swap(b: bytes) -> bytes:
    return b"".join(b[i:i + 4][::-1] for i in range(0, len(b), 4))


def cpu_window(image: bytes, lo: int, hi: int) -> bytearray:
    return bytearray(swap(image[lo - IMAGE_BASE:hi - IMAGE_BASE]))


def bsr_a(site: int, target: int) -> bytes:
    disp = target - site
    if not -0x800000 <= disp < 0x800000:
        raise SystemExit(f"bsr.a from 0x{site:08x} cannot reach 0x{target:08x}")
    return bytes([0x05]) + (disp & 0xFFFFFF).to_bytes(3, "little")


def disasm(cpu: bytes, base: int) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        p = Path(tmp) / "w.bin"
        p.write_bytes(cpu)
        return subprocess.run(
            [OBJDUMP, "-D", "-b", "binary", "-m", "rx", f"--adjust-vma=0x{base:x}", str(p)],
            check=True, capture_output=True, text=True).stdout


def hook(image: bytes, name: str, site: int, stock: bytes, target: int) -> tuple[int, bytes, bytes]:
    lo, hi = site & ~3, (site + len(stock) + 3) & ~3
    cpu = cpu_window(image, lo, hi)
    off = site - lo
    if bytes(cpu[off:off + len(stock)]) != stock:
        raise SystemExit(f"{name}: stock bytes at 0x{site:08x} are "
                         f"{bytes(cpu[off:off + len(stock)]).hex(' ')}, expected {stock.hex(' ')}")
    new = bsr_a(site, target) + (b"\x03" if len(stock) == 5 else b"")   # + nop if 5
    row_copy = {0xfff39bc5: bytes.fromhex("ef717f8f"), 0xfff41e86: bytes.fromhex("66537f8f")}
    branch = row_copy.get(site) == stock
    if branch:
        new = bytes([4]) + new[1:]  # bra.a, no return address on the stock stack
    if len(stock) == 4 and stock[0] != 0x05 and not branch:
        raise SystemExit(f"{name}: a 4-byte hook must replace a bsr.a")
    cpu[off:off + len(new)] = new
    text = disasm(bytes(cpu[off:off + len(new)]), site)     # from the site, not the word
    rows = re.findall(r"^\s*([0-9a-f]+):\s+(?:[0-9a-f]{2} )+\s*\t(\S+)\s*(.*)$", text, re.M)
    want = [(f"{site:x}", "bra.a" if branch else "bsr.a", f"0x{target:08x}")]
    if len(stock) == 5:
        want.append((f"{site + 4:x}", "nop", ""))
    if [(r[0], r[1], r[2].strip()) for r in rows] != want:
        raise SystemExit(f"{name}: patched bytes do not disassemble to {want}:\n{text}")
    expect = image[lo - IMAGE_BASE:hi - IMAGE_BASE]
    replace = swap(bytes(cpu))
    return lo, expect, replace


def block_clear(image: bytes, site: int) -> tuple[int, bytes, bytes]:
    """Shorten a stock display-block rebuild clear so it stops below the draw list.

    Each site is `mov.l #0xc9c,r1; mov.l #0x438,r3; mov.l #0,r2; sstr.b`
    (FUN_fff14fa4, fff15035, fff150b8, fff16feb). The rebuild runs right before
    the delta sender in the main loop, so a cleared draw list always reached
    the head before MAIN could restore it.
    """
    stock = bytes.fromhex("fb129c0c0000fb3a3804")      # mov.l #0xc9c,r1; mov.l #0x438,r3
    lo, hi = site + 9 & ~3, site + 10 + 3 & ~3            # only the word holding the imm16 high byte
    start = site & ~3
    cpu = cpu_window(image, start, site + len(stock) + 3 & ~3)[site - start:site - start + len(stock)]
    if bytes(cpu) != stock:
        raise SystemExit(f"block clear at 0x{site:08x} is {bytes(cpu).hex(' ')}")
    cpu[9] = 0x03                                         # imm16 0x0438 -> 0x0338
    text = disasm(bytes(cpu), site)
    ops = [(m[0], m[1].strip()) for m in
           re.findall(r"^\s*[0-9a-f]+:\s+(?:[0-9a-f]{2} )+\s*\t(\S+)\s*(.*)$", text, re.M)]
    if ops != [("mov.l", "#0xc9c, r1"), ("mov.l", "#824, r3")]:
        raise SystemExit(f"block clear at 0x{site:08x} does not disassemble as expected:\n{text}")
    word = cpu_window(image, lo, hi)
    word[site + 9 - lo] = 0x03
    return lo, image[lo - IMAGE_BASE:hi - IMAGE_BASE], swap(bytes(word))


def hexs(b: bytes) -> str:
    return " ".join(f"{x:02x}" for x in b)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--image", type=Path, required=True)
    ap.add_argument("--syms", type=Path, required=True)
    ap.add_argument("--bin", type=Path, required=True)
    ap.add_argument("-o", "--output", type=Path, required=True)
    ap.add_argument("--trigger", default="1.25-E00",
                    help="MAIN version the build reports; must differ from the radio's")
    a = ap.parse_args(argv)
    image = a.image.read_bytes()
    syms = {}
    for line in a.syms.read_text().splitlines():
        parts = line.split()
        if len(parts) == 3:
            syms[parts[2]] = int(parts[0], 16)
    payload = a.bin.read_bytes()
    digest = hashlib.sha256(payload).hexdigest()
    if image[SLOT - IMAGE_BASE:SLOT - IMAGE_BASE + 4] != SLOT_STOCK:
        raise SystemExit("descriptor slot is not stock")
    if image[PAGE_SLOT - IMAGE_BASE:PAGE_SLOT - IMAGE_BASE + 4] != PAGE_SLOT_STOCK:
        raise SystemExit("page-handler table entry is not stock")

    lines = [
        "# GENERATED by tools/target/build_platform_hooks.py; do not edit by hand.",
        "# Platform layer + debug channel (notes/DEBUG-CHANNEL.md), with the NI7O",
        "# version-page and banner markers and the --trigger install version.",
        "schema = 1",
        f'name = "platform-dbg-ni7o-{a.trigger[:4]}"',
        'description = """',
        "Arm point after the QUICK+power update check, a reset-time pool clear, and",
        "a peek/poke debug channel on the SCI5 data jack (FE FE 7E 7E frames). All",
        "hooks are gated on the armed flag, so a radio held in update mode runs",
        "stock code only.",
        '"""',
        'base_sha256 = "081f1148391b8a6c219dbf762d236101b3c164fb9da65a77303b905914f0aa4f"',
        "",
        "[[patch]]",
        'image = "M_app"',
        'at = "0xf00480"',
        'expect = "31 2e 32 32 2d 45 30 30"',
        f'replace = "{hexs(a.trigger.encode("ascii"))}"',
        'role = "install-trigger"',
        'reason = "complete MAIN version field: differs from stock 1.22-E00"',
        "",
        "[[patch]]",
        'image = "M_app"',
        'at = "0xffffb000"',
        f'file = "{os.path.relpath(a.bin.resolve(), a.output.parent.resolve())}"',
        f'sha256 = "{digest}"',
        'role = "cave-payload"',
        'reason = "platform layer: plat_entry, plat_arm, dbg_entry + C (verify_platform.py)"',
        "",
        "[[patch]]",
        'image = "M_app"',
        f'at = "0x{SLOT:08x}"',
        f'expect = "{hexs(SLOT_STOCK)}"',
        f'replace = "{hexs(syms["_plat_entry"].to_bytes(4, "big"))}"',
        'role = "handler-vector"',
        'reason = "boot descriptor slot +0x7C (read only by Reset): clear the pool header, then stock entry"',
    ]
    lines += [
        "",
        "[[patch]]",
        'image = "M_app"',
        f'at = "0x{PAGE_SLOT:08x}"',
        f'expect = "{hexs(PAGE_SLOT_STOCK)}"',
        f'replace = "{hexs(syms["_page_entry"].to_bytes(4, "big"))}"',
        'role = "handler-vector"',
        'reason = "page-handler table: fff335d5 (version page builder) -> page_entry; gated, then the overlay"',
    ]
    hooks = list(HOOKS)
    if "_ui_key_entry" in syms:
        hooks.append(("ui-key", 0xfff3abf8, bytes.fromhex("3979f7ef15"), "_ui_key_entry",
                      "stock key mapper call plus mov r1,r5 -> gated APRS input wrapper; all unclaimed actions preserved"))
    for name, site, stock, sym, why in hooks:
        lo, expect, replace = hook(image, name, site, stock, syms[sym])
        lines += [
            "",
            "[[patch]]",
            'image = "M_app"',
            f'at = "0x{lo:08x}"',
            f'expect = "{hexs(expect)}"',
            f'replace = "{hexs(replace)}"',
            'role = "code-hook"',
            "displaced_in_payload = false",
            f'reason = "{why}; whole words, stored (word-swapped) order"',
        ]
    lines += [
        "",
        "[[patch]]",
        'image = "M_app"',
        'at = "0xfca6e3"',
        'expect = "31 2e 32 32"',
        'replace = "4e 49 37 4f"',
        'role = "payload"',
        "reason = \"FUN_fff0375b's 38-char version line at RAM 0xC9D (not the front panel)\"",
        "",
        "[[patch]]",
        'image = "M_app"',
        'at = "0xfcb98f"',
        'expect = "31 2e 32 32"',
        'replace = "4e 49 37 4f"',
        'role = "payload"',
        "reason = \"the front-panel version page: FUN_fff327a4 copies these 4 bytes before the 'CPU M  ' label (0xfffcb997); confirmed by the RAM page buffer at 0xD1C\"",
        "",
        "[[patch]]",
        'image = "M_app"',
        'at = "0xf004d2"',
        'expect = "20 20 20 20 20 20 20 20 20"',
        'replace = "20 4e 49 37 4f 20 20 20 20"',
        'role = "payload"',
        'reason = "build banner marker"',
        "",
    ]
    for site in BLOCK_CLEARS:
        lo, expect, replace = block_clear(image, site)
        lines += [
            "[[patch]]",
            'image = "M_app"',
            f'at = "0x{lo:08x}"',
            f'expect = "{hexs(expect)}"',
            f'replace = "{hexs(replace)}"',
            'role = "payload"',
            f'reason = "screen rebuild at 0x{site:08x}: memset(0xC9C, 0, 0x438) -> 0x338, leaving the '
            'APRS draw list at block +0x340..+0x43F to MAIN (stock never fills it); stored (word-swapped) order"',
            "",
        ]
    a.output.write_text("\n".join(lines))
    print(f"wrote {a.output} (payload {len(payload)} B, sha256 {digest[:16]}…)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
