#!/usr/bin/env python3
"""Offline link/space spike for permanent TX + RX + status; NOT an updater.

Does not edit the RX lane, generate hooks, open serial, or emit a flash binary.
The ELF deliberately has no boot-time RAM initialization or service wiring.
Run from any directory; outputs live under ignored work/integrated-spike.
"""
from pathlib import Path
import hashlib
import json
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "work/integrated-spike"
PREFIX = Path.home() / "rx/bin/rx-elf-"
FLAGS = "-mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin -fno-pic -fno-pie -fdata-sections -ffunction-sections -Wall -Wextra -Werror -std=c99".split()


def run(tool, *args):
    result = subprocess.run([str(PREFIX) + tool, *map(str, args)], cwd=ROOT,
                            capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(result.stderr or result.stdout)
    return result.stdout


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = []

    def compile_(source, name, *defines):
        path = ROOT / source
        sources.append(path)
        obj = OUT / (name + ".o")
        run("gcc", *FLAGS, *defines, "-c", path, "-o", obj)
        return obj

    common = ["-DBEACON_BUILD", "-DBEACON_AUTO", "-DAPRS_STATE_ADDRESS=0x1c400u"]
    objects = [compile_("target/beacon/entry.S", "entry", *common)]
    for name in ("rx_target", "aprs_fixed", "aprs_packet", "beacon_run"):
        objects.append(compile_(f"target/{name}.c", name, *common))
    objects.append(compile_("target/modules/aprsrx/aprsrx.c", "receiver",
                            "-Dpage=integrated_rx_page", "-Dtick=integrated_rx_tick",
                            "-Dheader=integrated_rx_header"))
    objects.append(compile_("target/modules/aprsrx/afsk.c", "afsk"))
    objects.append(compile_("target/modules/status/status.c", "status",
                            "-Dpage=integrated_status_page", "-Dheader=integrated_status_header"))

    # The legacy runner references a RAM status blob. Disable that publication
    # for this space-only link, rather than embedding a second UI implementation.
    stub = OUT / "no_status_blob.S"
    stub.write_text('.section .rodata.empty_blob,"a"\n'
                    '.global _status_blob_start, _status_blob_end\n'
                    '_status_blob_start:\n_status_blob_end:\n')
    run("gcc", *FLAGS, "-c", stub, "-o", OUT / "no_status_blob.o")
    objects.append(OUT / "no_status_blob.o")
    linker = OUT / "integrated.ld"
    linker.write_text('''OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_beacon_isr_entry)
SECTIONS {
 .text 0xfffcdd00 : ALIGN(4) {
  KEEP(*(.text.api)) KEEP(*(.text.isr)) *(.text .text.*) . = ALIGN(4);
 }
 .rodata : ALIGN(4) { *(.rodata .rodata.* C C_*) . = ALIGN(4); }
 __flash_end = .;
 .data 0x1d800 : AT(__flash_end) { *(.data .data.*) . = ALIGN(4); }
 __data_start = ADDR(.data); __data_end = .;
 .bss (NOLOAD) : ALIGN(4) { *(.bss .bss.* COMMON) . = ALIGN(4); }
 __ram_end = .;
 ASSERT(__ram_end <= 0x1f800, "RX state exceeds 8 KiB reservation")
 ASSERT(__flash_end + SIZEOF(.data) <= 0xffffb000, "overlaps debug platform")
 ASSERT(_beacon_isr_entry == 0xfffcdd00, "ISR API moved")
 ASSERT(_beacon_tick_entry == 0xfffcdd04, "tick API moved")
 ASSERT(_beacon_reset_entry == 0xfffcdd08, "reset API moved")
 /DISCARD/ : { *(.modhdr) *(.comment) *(.note*) *(.eh_frame*) }
}
''')
    elf = OUT / "integrated.elf"
    run("gcc", *FLAGS, "-nostdlib", "-Wl,--gc-sections",
        "-Wl,--undefined=_integrated_rx_tick",
        "-Wl,--undefined=_integrated_rx_page",
        "-Wl,--undefined=_integrated_status_page",
        f"-Wl,-T,{linker}", f"-Wl,-Map,{OUT / 'integrated.map'}",
        *objects, "-o", elf)
    symbols = run("nm", "-n", elf)
    (OUT / "integrated.syms").write_text(symbols)
    values = {p[2]: int(p[0], 16) for line in symbols.splitlines()
              if len(p := line.split()) == 3}
    report = {
        "qualification": "offline space/link only; not installable",
        "flash_bytes": values["__flash_end"] - 0xfffcdd00
                       + values["__data_end"] - values["__data_start"],
        "rx_ram_bytes": values["__ram_end"] - 0x1d800,
        "ram_end": hex(values["__ram_end"]),
        "sources": {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
                    for p in sources},
    }
    (OUT / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "sources"}, indent=2))
    print(run("size", "-A", elf))


if __name__ == "__main__":
    main()
