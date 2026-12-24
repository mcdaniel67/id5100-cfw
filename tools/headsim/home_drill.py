#!/usr/bin/env python3
"""Render the stock dual-watch home screen in Unicorn and map what it reads.

The home painter (classes 1-4, 08038A78) draws from the published 0x444-byte
display block. This drill publishes a synthetic home block through the real
USART3 receiver, runs the head's paint dispatcher, saves the 1-bit
framebuffer and reports which block offsets the painter reads. The read map
is how the APRS-side record avoids bytes stock home uses.

    work/venv/bin/python tools/headsim/home_drill.py --raster work/aprs-side/home.pbm
"""
from __future__ import annotations

import argparse
from pathlib import Path

from unicorn import UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP

from aprs_screen_drill import capture_raster
from display_drill import CLASS_OFFSET, PAINT, RETURN, ROOT, SIZE, STACK, VISIBLE, DisplayDrill

HOME_CLASS = 3
DUALWATCH = 0x68      # bit 6 selects the dual-watch layout in 08038A78
DUALWATCH_BIT = 0x40


def home_block(dual=True, cls=HOME_CLASS, extra=None):
    block = bytearray(SIZE)
    block[5] = 2
    block[CLASS_OFFSET] = cls
    if dual:
        block[DUALWATCH] |= DUALWATCH_BIT
    for offset, value in (extra or {}).items():
        block[offset] = value
    block[0x440] = 1
    return bytes(block)


class HomeDrill(DisplayDrill):
    def __init__(self, image: bytes):
        super().__init__(image)
        # STM32 boots from flash, so address 0 aliases 0x08000000 on hardware.
        alias = bytes(image) + b"\xff" * (0x100000 - len(image))
        self.head.uc.mem_map(0, 0x100000)
        self.head.uc.mem_write(0, alias)
        self.reads: set[int] = set()
        self.head.uc.hook_add(UC_HOOK_MEM_READ, self._block_read,
                              begin=VISIBLE, end=VISIBLE + SIZE - 1)

    def _call(self, addr, count=40_000_000):
        uc = self.head.uc
        uc.reg_write(UC_ARM_REG_SP, STACK)
        uc.reg_write(UC_ARM_REG_LR, RETURN | 1)
        uc.emu_start(addr | 1, RETURN, count=count)
        if uc.reg_read(UC_ARM_REG_PC) != RETURN:
            raise RuntimeError(f"head routine {addr:#x} did not return")

    def _block_read(self, uc, access, address, size, value, user):
        for offset in range(address - VISIBLE, address - VISIBLE + size):
            if 0 <= offset < SIZE:
                self.reads.add(offset)

    def paint(self, block: bytes):
        self.publish(block)
        self.reads.clear()
        self._call(PAINT)
        return set(self.reads)


def runs(offsets):
    ordered = sorted(offsets)
    result = []
    for offset in ordered:
        if result and offset == result[-1][1] + 1:
            result[-1][1] = offset
        else:
            result.append([offset, offset])
    return result


TOUCH = 0x080334F0
TOUCH_RESULT = 0x2000A000


MAIN_IS_B = 0x80      # +0x68: the MAIN side is B
MODES = (0x90, 0x114)  # per side, bits 6-7: 2 = VFO


def touch_codes(image: bytes, cls=HOME_CLASS, step=4, main_b=False, vfo=False):
    """Key codes the stock head emits for taps on dual-watch home, per half."""
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
    drill = HomeDrill(image)
    drill.paint(home_block(True, cls, {DUALWATCH: DUALWATCH_BIT | (MAIN_IS_B if main_b else 0),
                                       **{at: 0x90 if vfo else 0x10 for at in MODES}}))
    uc = drill.head.uc
    halves = {"left": set(), "right": set()}
    for y in range(24, 108, step):            # below the chips, above the soft keys
        for x in range(0, 320, step):
            if 156 <= x <= 163:
                continue
            uc.mem_write(TOUCH_RESULT, b"\0\0\0")
            for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3),
                                  (1, x, y, TOUCH_RESULT)):
                uc.reg_write(reg, value)
            drill._call(TOUCH, count=5_000_000)
            result = bytes(uc.mem_read(TOUCH_RESULT, 3))
            if result[0] == cls and result[1] != 0xFF:
                halves["left" if x < 160 else "right"].add(result[1])
    return halves


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=ROOT / "work/images/F_app.bin")
    parser.add_argument("--raster", type=Path, help="save the dual-watch home framebuffer as PBM")
    parser.add_argument("--touch", action="store_true", help="print the touch codes per half, for each MAIN side")
    args = parser.parse_args()
    image = args.image.read_bytes()
    if args.touch:
        for cls, main_b, vfo in ((c, b, v) for c in (3, 4) for b in (False, True) for v in (False, True)):
            halves = touch_codes(image, cls, main_b=main_b, vfo=vfo)
            for half in ("left", "right"):
                side = "MAIN " if (half == "right") == main_b else "other"
                print(f"class {cls} {'VFO   ' if vfo else 'memory'} {half:5} {side}: " + " ".join(f"{code:02x}" for code in sorted(halves[half])))
        return
    union = set()
    for cls in (1, 2, 3, 4):
        for dual in (False, True):
            drill = HomeDrill(image)
            union |= drill.paint(home_block(dual, cls))
    drill = HomeDrill(image)
    drill.paint(home_block())
    if args.raster:
        capture_raster(drill.head.uc, args.raster, check_layout=False)
    print(f"home painter read {len(union)} distinct block bytes")
    for start, end in runs(union):
        print(f"  +{start:#05x}..+{end:#05x}")


if __name__ == "__main__":
    main()
