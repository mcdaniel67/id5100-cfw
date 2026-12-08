#!/usr/bin/env python3
"""Fail closed if the RX cave ELF/binary violates its offline contract.

The linker deliberately emits two sections:

    .text     device-order RX instructions (word-swapped storage)
    .rodata   normal-order constant bytes (packed NRZI stream, sine table)

The elf32-rx-be-ns writer word-swaps executable sections, so merging .rodata
into .text would corrupt the packed u8 table.  The raw binary must therefore be
the concatenation of the ELF's .text storage and .rodata storage, in address
order, with no gap bytes.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from target.gen_fixed_beacon import fixed_beacon, pack_levels


CAVE_START = 0xFFFCDD00
CAVE_END = 0xFFFFBF00  # cave A: 738 x 256-byte blocks


def run(tool: Path, *arguments: str) -> str:
    return subprocess.run(
        [str(tool), *arguments],
        check=True,
        text=True,
        stdout=subprocess.PIPE,
    ).stdout


def require(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(message)


def section(readelf_output: str, name: str):
    # [ 1] .text PROGBITS fffcdd00 000d00 000110 00 AX ...
    match = re.search(
        rf"\[\s*\d+\]\s+{re.escape(name)}\s+PROGBITS\s+"
        r"([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)",
        readelf_output,
    )
    if match is None:
        return None
    address, offset, size = (int(value, 16) for value in match.groups())
    return address, offset, size


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--readelf", type=Path, required=True)
    parser.add_argument("--objdump", type=Path)
    args = parser.parse_args()

    header = run(args.readelf, "-hW", str(args.elf))
    require("Renesas RX" in header, "ELF machine is not Renesas RX")
    require("2's complement, big endian" in header, "ELF data mode is not big-endian")
    entry_match = re.search(r"Entry point address:\s*(0x[0-9a-fA-F]+)", header)
    require(entry_match is not None, "ELF entry point is missing")
    require(int(entry_match.group(1), 16) == CAVE_START,
            "entry is not the first cave address")

    sections = run(args.readelf, "-SW", str(args.elf))
    text = section(sections, ".text")
    rodata = section(sections, ".rodata")
    require(text is not None, "ELF has no .text section")
    text_address, text_offset, text_size = text
    require(text_address == CAVE_START, ".text is not linked at the cave start")
    require(text_size > 0, "ELF .text is empty")

    image_end = text_address + text_size
    chunks = [(text_address, text_offset, text_size)]
    if rodata is not None:
        rodata_address, rodata_offset, rodata_size = rodata
        require(rodata_address >= image_end,
                ".rodata overlaps .text")
        require(rodata_size > 0, "ELF .rodata is empty")
        chunks.append((rodata_address, rodata_offset, rodata_size))
        image_end = rodata_address + rodata_size

    require(image_end <= CAVE_END, "module exceeds verified cave")
    require(not re.search(r"\s\.(?:data|bss)\s+\S+\s+\S+\s+\S+\s+0*[^0\s]",
                          sections),
            "ELF contains writable allocated storage")

    relocations = run(args.readelf, "-rW", str(args.elf))
    require("There are no relocations in this file." in relocations,
            "ELF still contains relocations")

    elf_bytes = args.elf.read_bytes()
    expected = bytearray(image_end - CAVE_START)
    occupied = []
    for address, offset, size in chunks:
        chunk = elf_bytes[offset:offset + size]
        require(len(chunk) == size, "ELF section is truncated")
        start = address - CAVE_START
        end = start + size
        require(all(end <= a or start >= b for a, b in occupied),
                "ELF sections overlap")
        occupied.append((start, end))
        expected[start:end] = chunk

    binary = args.binary.read_bytes()
    require(len(binary) == len(expected),
            "raw binary length differs from .text + .rodata")
    require(binary == bytes(expected),
            "raw binary differs from ELF .text/.rodata storage bytes")

    _, levels = fixed_beacon()
    packed = pack_levels(levels)
    require(binary.count(packed) == 1,
            "packed NRZI stream is absent, duplicated, or byte-reordered")
    require((packed[0] & 1) == levels[0],
            "packed stream is not LSB-first")

    symbols = run(args.readelf, "-sW", str(args.elf))
    # GNU RX prepends an underscore to C symbols; the stock/Ghidra names do
    # not.  Accept either spelling, because the hook is installed by address.
    for name in ("aprs_tgi3a_entry", "aprs_scheduler_entry",
                 "aprs_ptt_poc_step", "aprs_fixed_begin", "aprs_fixed_abort"):
        match = re.search(
            rf"\b([0-9a-fA-F]{{8}})\s+\d+\s+FUNC\s+\S+\s+\S+\s+\d+\s+_?{name}$",
            symbols,
            re.MULTILINE,
        )
        require(match is not None, f"required symbol is missing: {name}")
        value = int(match.group(1), 16)
        require(CAVE_START <= value < CAVE_END, f"symbol outside cave: {name}")

    if args.objdump:
        file_info = run(args.objdump, "-f", str(args.elf))
        require("file format elf32-rx-be" in file_info,
                "BFD format is not an RX big-endian format")
        disassembly = run(args.objdump, "-d", str(args.elf))
        require(re.search(rf"{CAVE_START:08x} <_?aprs_tgi3a_entry>:",
                          disassembly) is not None,
                "objdump cannot decode entry from stored instruction bytes")

    print(f"verified RX cave module: {image_end - CAVE_START} bytes, "
          f"0x{CAVE_START:08x}-0x{image_end:08x}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
