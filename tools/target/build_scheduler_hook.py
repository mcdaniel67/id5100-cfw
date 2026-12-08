#!/usr/bin/env python3
"""Assemble the four-byte scheduler-site BSR against the linked cave symbol."""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import subprocess
import tempfile


HOOK_ADDRESS = 0xFFF63E2A


def output(*args: str) -> str:
    return subprocess.run(args, check=True, text=True, stdout=subprocess.PIPE).stdout


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--prefix", type=Path, required=True)
    parser.add_argument("--symbol", default="_aprs_scheduler_entry")
    args = parser.parse_args()

    nm = output(str(args.prefix) + "-nm", "-n", str(args.elf))
    match = re.search(rf"^([0-9a-fA-F]+)\s+\w\s+{re.escape(args.symbol)}$", nm, re.MULTILINE)
    if match is None:
        raise SystemExit(f"missing symbol: {args.symbol}")
    target = int(match.group(1), 16)

    with tempfile.TemporaryDirectory(prefix="id5100-hook-") as temporary:
        root = Path(temporary)
        source = root / "hook.S"
        script = root / "hook.ld"
        obj = root / "hook.o"
        elf = root / "hook.elf"
        source.write_text(
            ".section .text.hook,\"ax\"\n"
            ".global _scheduler_hook\n"
            "_scheduler_hook:\n"
            "    bsr.a aprs_scheduler_target\n"
        )
        script.write_text(
            'OUTPUT_FORMAT("elf32-rx-be-ns")\n'
            "OUTPUT_ARCH(rx)\n"
            "SECTIONS {\n"
            f"  .text 0x{HOOK_ADDRESS:08x} : {{ *(.text.hook) }}\n"
            '  ASSERT(SIZEOF(.text) == 4, "scheduler hook is not four bytes")\n'
            "  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }\n"
            "}\n"
        )
        subprocess.run(
            [str(args.prefix) + "-gcc", "-mbig-endian-data", "-mcpu=rx610",
             "-c", str(source), "-o", str(obj)],
            check=True,
        )
        subprocess.run(
            [str(args.prefix) + "-gcc", "-nostdlib", f"-Wl,-T,{script}",
             f"-Wl,--defsym,aprs_scheduler_target=0x{target:08x}",
             str(obj), "-o", str(elf)],
            check=True,
        )
        subprocess.run(
            [str(args.prefix) + "-objcopy", "-I", "elf32-rx-be-ns", "-O",
             "binary", str(elf), str(args.output)],
            check=True,
        )

    hook = args.output.read_bytes()
    if len(hook) != 4:
        raise SystemExit(f"scheduler hook is {len(hook)} bytes, expected 4")
    # The image stores each 32-bit code word byte-reversed (the patcher writes
    # these bytes verbatim; the CPU fetches and reverses them). objcopy leaves
    # this four-byte standalone section in CPU order, so swap it here and prove
    # the result decodes back to the intended target with the audited formula.
    swapped = bytes(reversed(hook))
    cpu = bytes(reversed(swapped))
    assert cpu[0] == 0x05, f"not a BSR.A: {cpu.hex(' ')}"
    got = HOOK_ADDRESS + int.from_bytes(cpu[1:], "little", signed=True)
    if got != target:
        raise SystemExit(f"self-check failed: {cpu.hex(' ')} -> 0x{got:08x}, want 0x{target:08x}")
    args.output.write_bytes(swapped)
    print(f"scheduler hook 0x{HOOK_ADDRESS:08x} -> 0x{target:08x}: image {swapped.hex(' ')} (cpu {cpu.hex(' ')})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
