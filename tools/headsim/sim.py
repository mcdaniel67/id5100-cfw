#!/usr/bin/env python3
"""Head (CONTROLLER, STM32F101VF) emulator on Unicorn, the first harness for
notes/HEAD-UI.md: run the real firmware with peripherals under our control.

Model: flash 0x08000000 (F_app image), SRAM 0x20000000 (80 KB), peripherals
0x40000000-0x40030000 and the system block 0xE0000000 with access hooks,
FSMC banks 0x60000000/0xA0000000. Peripherals are minimal: RCC reports every
ready flag set, the flash controller is idle, USARTs report TX empty and
receive from per-port byte queues (RX), and every access is logged.

    work/venv/bin/python tools/headsim/sim.py --erase-trailer --steps 2000000
"""
from __future__ import annotations

import argparse
import collections
import struct
import sys
from pathlib import Path

from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, \
    UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_R0

ROOT = Path(__file__).resolve().parents[2]
FLASH, FLASH_SZ = 0x08000000, 0x00100000
SRAM, SRAM_SZ = 0x20000000, 0x00020000
PERIPH, PERIPH_SZ = 0x40000000, 0x00030000
SYS, SYS_SZ = 0xE0000000, 0x00100000
FSMC_BANKS = ((0x60000000, 0x10000000), (0xA0000000, 0x00001000))
TRAILER_APP_PTR = 0x080BF7FC

USARTS = {0x40013800: "USART1", 0x40004400: "USART2", 0x40004800: "USART3",
          0x40004C00: "UART4", 0x40005000: "UART5"}
RCC = 0x40021000
FLASH_IF = 0x40022000


class Head:
    def __init__(self, image: bytes, erase_trailer: bool):
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        self.uc.mem_map(FLASH, FLASH_SZ)
        img = bytearray(image) + b"\xff" * (FLASH_SZ - len(image))
        if erase_trailer:
            o = TRAILER_APP_PTR - FLASH
            img[o:o + 4] = b"\xff\xff\xff\xff"
        self.uc.mem_write(FLASH, bytes(img))
        self.uc.mem_map(SRAM, SRAM_SZ)
        self.uc.mem_map(PERIPH, PERIPH_SZ)
        self.uc.mem_map(SYS, SYS_SZ)
        for base, size in FSMC_BANKS:
            self.uc.mem_map(base, size)
        self.access = collections.Counter()          # (region, offset, R/W) -> count
        self.rx = collections.defaultdict(collections.deque)
        self.tx = collections.defaultdict(bytearray)
        self.uc.hook_add(UC_HOOK_MEM_READ, self._read, begin=PERIPH, end=PERIPH + PERIPH_SZ - 1)
        self.uc.hook_add(UC_HOOK_MEM_WRITE, self._write, begin=PERIPH, end=PERIPH + PERIPH_SZ - 1)
        self.pcs = collections.Counter()

    def _usart(self, addr):
        base = addr & ~0x3FF
        return (base, USARTS[base]) if base in USARTS else (None, None)

    def _read(self, uc, access, addr, size, value, user):
        base, name = self._usart(addr)
        off = addr & 0x3FF
        if name:
            self.access[(name, off, "R")] += 1
            if off == 0x00:                          # SR: TXE|TC always, RXNE if data
                sr = 0x80 | 0x40 | (0x20 if self.rx[name] else 0)
                uc.mem_write(addr, struct.pack("<I", sr)[:size])
            elif off == 0x04:                        # DR
                b = self.rx[name].popleft() if self.rx[name] else 0
                uc.mem_write(addr, struct.pack("<I", b)[:size])
            return
        if (addr & ~0x3FF) == RCC:
            self.access[("RCC", addr - RCC, "R")] += 1
            if addr - RCC == 0x00:                   # CR: HSIRDY HSERDY PLLRDY
                uc.mem_write(addr, struct.pack("<I", 0x03030083)[:size])
            elif addr - RCC == 0x04:                 # CFGR: SWS mirrors SW (PLL)
                uc.mem_write(addr, struct.pack("<I", 0x0000000A)[:size])
            return
        if (addr & ~0x3FF) == FLASH_IF:
            self.access[("FLASH", addr - FLASH_IF, "R")] += 1
            if addr - FLASH_IF == 0x0C:              # SR: not busy
                uc.mem_write(addr, b"\x00" * size)
            return
        self.access[(f"0x{addr & ~0x3FF:08x}", addr & 0x3FF, "R")] += 1

    def _write(self, uc, access, addr, size, value, user):
        base, name = self._usart(addr)
        if name:
            off = addr & 0x3FF
            self.access[(name, off, "W")] += 1
            if off == 0x04:
                self.tx[name].append(value & 0xFF)
            return
        region = "RCC" if (addr & ~0x3FF) == RCC else f"0x{addr & ~0x3FF:08x}"
        self.access[(region, addr & 0x3FF, "W")] += 1

    def reset(self):
        sp, pc = struct.unpack("<II", self.uc.mem_read(FLASH, 8))
        self.uc.reg_write(UC_ARM_REG_SP, sp)
        return pc

    def exchange(self, port: str, data: bytes, want: int, budget: int = 4_000_000,
                 chunk: int = 20_000) -> bytes:
        """Queue `data` on `port` RX, run until `want` new TX bytes appear."""
        start = len(self.tx[port])
        self.rx[port].extend(data)
        spent = 0
        while len(self.tx[port]) - start < want and spent < budget:
            pc = self.uc.reg_read(UC_ARM_REG_PC)
            try:
                self.uc.emu_start(pc | 1, 0, count=chunk)
            except UcError as exc:
                raise RuntimeError(f"{exc} at pc 0x{self.uc.reg_read(UC_ARM_REG_PC):08x}")
            spent += chunk
        return bytes(self.tx[port][start:start + want])

    def run(self, pc: int, steps: int, trace_pcs: bool = True):
        if trace_pcs:
            self.uc.hook_add(UC_HOOK_CODE, lambda uc, a, s, u: self.pcs.update([a]))
        try:
            self.uc.emu_start(pc | 1, 0, count=steps)
        except UcError as exc:
            return f"stopped: {exc} at pc 0x{self.uc.reg_read(UC_ARM_REG_PC):08x}"
        return f"ran {steps} steps, pc 0x{self.uc.reg_read(UC_ARM_REG_PC):08x}"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--image", type=Path, default=ROOT / "work/images/F_app.bin")
    ap.add_argument("--erase-trailer", action="store_true", help="simulate a blank/interrupted app")
    ap.add_argument("--steps", type=int, default=2_000_000)
    a = ap.parse_args(argv)
    head = Head(a.image.read_bytes(), a.erase_trailer)
    print(head.run(head.reset(), a.steps))
    hot = head.pcs.most_common(12)
    print("hottest PCs:", ", ".join(f"0x{p:08x}×{n}" for p, n in hot))
    print("peripheral accesses:")
    for (reg, off, rw), n in sorted(head.access.items(), key=lambda kv: -kv[1])[:30]:
        print(f"  {reg:>12} +0x{off:03x} {rw} ×{n}")
    for name, data in head.tx.items():
        print(f"{name} TX {len(data)} B: {bytes(data[:64]).hex(' ')}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
