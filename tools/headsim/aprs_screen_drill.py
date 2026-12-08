#!/usr/bin/env python3
"""Run the dedicated APRS prototype on an emulated Cortex-M3 and stock head RX."""
from __future__ import annotations

import argparse
from pathlib import Path
import struct
import subprocess

from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1
from display_drill import CLASS_OFFSET, PAGE_OFFSET, PAINT, ROOT, ROWS, SIZE, VISIBLE, DisplayDrill, version_block

SCRATCH = 0x2000B000  # Private to the simulation.
PAGE_CLASS = 0x27
TRACE_OP_BYTES = 32


def build(folder: Path, raster=False):
    folder.mkdir(parents=True, exist_ok=True)
    elf, blob = folder / "aprs-probe.elf", folder / "aprs-probe.bin"
    backend = ["-DAPRS_HEAD_RASTER", str(ROOT / "target/ui/aprs_head_draw.c")] if raster else []
    subprocess.run([
        "arm-none-eabi-gcc", "-mcpu=cortex-m3", "-mthumb", "-Os", "-std=c99",
        "-Wall", "-Wextra", "-Werror", "-ffreestanding", "-fno-builtin",
        "-ffunction-sections", "-fdata-sections", "-nostdlib",
        "-Wl,--gc-sections,-e,probe_page,-u,probe_tap",
        f"-Wl,-Ttext={SCRATCH:#x}",
        str(ROOT / "tools/headsim/aprs_probe.c"), str(ROOT / "target/ui/aprs_screen.c"),
        *backend, "-lgcc", "-o", str(elf),
    ], check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", str(elf), str(blob)], check=True)
    symbols = {}
    order = subprocess.check_output(["arm-none-eabi-nm", str(elf)], text=True)
    for line in order.splitlines():
        parts = line.split()
        if len(parts) == 3:
            address, _, name = parts
            symbols[name] = int(address, 16)
    return blob.read_bytes(), symbols


def exercise(image, payload, blob, syms, raster=None):
    panel = DisplayDrill(image)
    settings = bytearray(SIZE)
    settings[5] = 2
    settings[CLASS_OFFSET] = PAGE_CLASS
    settings[PAGE_OFFSET:PAGE_OFFSET + len(payload)] = payload
    settings[0x440] = 1
    panel.publish(bytes(settings))
    uc = panel.head.uc
    uc.mem_write(SCRATCH, blob)
    panel.add_aprs_painter(syms["probe_page"] | 1)

    def tap(x, y):
        uc.reg_write(UC_ARM_REG_R0, x)
        uc.reg_write(UC_ARM_REG_R1, y)
        panel._call(syms["probe_tap"])
        return uc.reg_read(UC_ARM_REG_R0)

    panel._call(PAINT)
    trace = syms["trace"]
    rects, count, fallback = struct.unpack("<III", uc.mem_read(trace, 12))
    if not rects or not count or fallback:
        raise RuntimeError("unexpected Cortex-M3 rendering trace")
    labels = []
    for i in range(count):
        op = bytes(uc.mem_read(trace + 12 + i * TRACE_OP_BYTES, TRACE_OP_BYTES))
        labels.append(op[4:31].split(b"\0", 1)[0].decode("ascii"))
    if "APRS" not in labels:
        raise RuntimeError("head omitted the dedicated APRS title")
    if tap(12, 113) != 1:
        raise RuntimeError("head Back target failed")
    if tap(290, 89) != (3 if payload[6] == 0 else 0):
        raise RuntimeError("head scroll hit test failed")
    if raster:
        capture_raster(uc, raster)

    # Corrupt the published buffer after the accepted frame, then repaint.
    byte = payload[-1] ^ 1
    uc.mem_write(VISIBLE + PAGE_OFFSET + len(payload) - 1, bytes([byte]))
    panel._call(PAINT)
    if tap(12, 113):
        raise RuntimeError("corrupt frame retained dedicated UI ownership")
    if struct.unpack("<III", uc.mem_read(trace, 12)) != (0, 0, 1):
        raise RuntimeError("corrupt frame did not route to the stock fallback")

    stock_rows = [f"Stock row {index + 1}" for index in range(ROWS)]
    stock = bytearray(version_block(stock_rows, "version"))
    stock[0x440] = 2
    result = panel.trace(bytes(stock))
    if result.title != "VERSION" or [row.text.rstrip() for row in result.rows] != stock_rows:
        raise RuntimeError("stock Version did not render after the malformed APRS frame")
    if tap(12, 113):
        raise RuntimeError("stock Version retained dedicated touch ownership")
    return labels


def capture_raster(uc, output, *, check_layout=True):
    width, height = 320, 128
    columns = uc.mem_read(0x20000008, width * height // 8)

    def pixel(x, y):
        return (columns[y // 8 * width + x] >> (y % 8)) & 1

    if check_layout and (not pixel(0, 0) or pixel(0, 25)):
        raise RuntimeError("stock framebuffer is missing the filled header or cleared body")
    if check_layout and not any(not pixel(x, y) for x in range(8, 40) for y in range(6, 18)):
        raise RuntimeError("stock framebuffer is missing the inverse APRS title glyphs")
    if check_layout and not any(pixel(x, y) for x in range(8, 120) for y in range(27, 40)):
        raise RuntimeError("stock framebuffer is missing the body glyphs")
    rows = bytes(sum(pixel(x + column, y) << (7 - column) for column in range(8))
                 for y in range(height) for x in range(0, width, 8))
    output.write_bytes(f"P4\n{width} {height}\n".encode("ascii") + rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("payload", type=Path)
    parser.add_argument("--image", type=Path, default=ROOT / "work/images/F_app.bin")
    parser.add_argument("--build", type=Path, default=ROOT / "work/head-bench/aprs-screen")
    parser.add_argument("--raster", type=Path, help="save a PBM rendered through the stock head framebuffer")
    args = parser.parse_args()
    payload = args.payload.read_bytes()
    if len(payload) != 101:
        parser.error("dedicated APRS page payload must be 101 bytes")
    labels = exercise(args.image.read_bytes(), payload, *build(args.build, raster=args.raster is not None),
                      raster=args.raster)
    print("Stock USART3 RX and publish → Cortex-M3 APRS renderer")
    print(" | ".join(labels))
    print("Touch mapping and malformed-frame stock fallback passed. Stock Version rendered again.")


if __name__ == "__main__":
    main()
