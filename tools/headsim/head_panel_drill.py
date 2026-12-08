#!/usr/bin/env python3
"""Run a MAIN UIKit frame through the packed head image's real dispatcher."""
import argparse
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3

from aprs_screen_drill import capture_raster
from display_drill import PAGE_OFFSET, PAINT, ROWS, TEXT_DRAW, DisplayDrill, version_block

FRAMEBUFFER = 0x20000008
WIDTH = 320
RAIL = 283
TOUCH = 0x080334F0
TOUCH_RESULT = 0x2000A000


def control_rail(panel):
    uc = panel.head.uc
    rail = [uc.mem_read(FRAMEBUFFER + y * WIDTH + RAIL, WIDTH - RAIL) for y in range(1, 16)]
    for i in range(len(rail[0])):
        rail[0][i] &= 0xc0  # Buttons start below the page count at y=14.
    return b"".join(rail)


def touch(panel, x, y):
    uc = panel.head.uc
    uc.mem_write(TOUCH_RESULT, b"\0\0\0")
    for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3),
                          (1, x, y, TOUCH_RESULT)):
        uc.reg_write(reg, value)
    panel._call(TOUCH)
    return bytes(uc.mem_read(TOUCH_RESULT, 3))


def exercise(image, page, raster, stock_raster=None):
    rows = [page[9 + index * 26:9 + (index + 1) * 26].rstrip() for index in range(ROWS)]
    expected = [text.lstrip(b" >") for index, text in enumerate(rows) if text and index != 1]
    action = (page[5] & 0x18) >> 3
    if action:
        expected.append((b"OK", b"Menu", b"Apply")[action - 1])
    block = bytearray(version_block([""] * ROWS, "version"))
    block[PAGE_OFFSET:PAGE_OFFSET + len(page)] = page
    panel = DisplayDrill(image)
    uc = panel.head.uc
    lines = []

    def text(uc, _pc, _size, _argument):
        if not 0x08084C58 <= uc.reg_read(UC_ARM_REG_LR) < 0x08085000:
            return
        style = uc.reg_read(UC_ARM_REG_R1)
        address, length = struct.unpack("<IB", uc.mem_read(style + 4, 5))
        lines.append(bytes(uc.mem_read(address, length)).lstrip(b" >"))

    uc.hook_add(UC_HOOK_CODE, text, begin=TEXT_DRAW, end=TEXT_DRAW)
    panel.publish(bytes(block))
    panel._call(PAINT)
    if lines != expected:
        raise RuntimeError(f"head layout did not draw the MAIN frame: {lines!r} != {expected!r}")
    capture_raster(uc, raster, check_layout=False)

    stock_panel = DisplayDrill(image)
    plain = bytearray(block)
    plain[PAGE_OFFSET + 5] = 0
    stock_panel.trace(bytes(plain))
    rail = control_rail(stock_panel)
    if not any(rail) or control_rail(panel) != rail:
        raise RuntimeError("the layout changed the stock Up/Down/Back pixels")
    for x, y, code in ((305, 32, 6), (305, 76, 7), (305, 116, 8)):
        if touch(panel, x, y) != bytes((0x1d, code, 0)):
            raise RuntimeError(f"stock touch at ({x},{y}) did not emit class 1D key {code:02x}")
    if touch(panel, 254, 114) != bytes((0x1d, 0x0c, 0)):
        raise RuntimeError("stock touch did not emit the panel confirmation key")
    if stock_raster is not None:
        capture_raster(stock_panel.head.uc, stock_raster, check_layout=False)

    stock = version_block(["Stock settings"] * ROWS, "version")
    restored = DisplayDrill(image).trace(stock)
    if restored.title != "VERSION" or any(row.text.rstrip() != "Stock settings" for row in restored.rows):
        raise RuntimeError("untagged stock Version did not fall back")
    block[PAGE_OFFSET + 5] = 0xff
    restored = DisplayDrill(image).trace(bytes(block))
    if len(restored.rows) != ROWS:
        raise RuntimeError("invalid kind did not fall back to the stock painter")
    print(f"Layout {page[5] & 7}: " + " | ".join(line.decode("ascii") for line in lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("head", type=Path)
    parser.add_argument("page", type=Path)
    parser.add_argument("raster", type=Path)
    parser.add_argument("--stock-raster", type=Path, help="save the stock fallback for visual comparison")
    args = parser.parse_args()
    page = args.page.read_bytes()
    if len(page) != 191:
        parser.error("expected a complete 191-byte format-9 layout")
    exercise(args.head.read_bytes(), page, args.raster, args.stock_raster)


if __name__ == "__main__":
    main()
