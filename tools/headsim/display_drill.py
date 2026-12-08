#!/usr/bin/env python3
"""Trace CONTROLLER rendering of a MAIN Version text frame in Unicorn."""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (
    UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP,
)

from sim import Head, ROOT

SIZE = 0x444
CLASS_OFFSET = 0x55
PAGE_OFFSET = 0x88
VISIBLE = 0x20001850
INTERMEDIATE = 0x20001C94
STAGING = 0x200020D8
RX_BYTE = 0x08031FE4
PUBLISH = 0x08031A32
PAINT = 0x0804C1B6
WAIT_EVENT = 0x0804C6EC
NOTIFY_EVENT = 0x08031488
TITLE_DRAW = 0x0804491A
TEXT_DRAW = 0x08040740
PAGE_ROW_CALLER = 0x080468EE
STACK = 0x20013000
RETURN = 0x20013400

ROWS, COLS = 7, 26
TITLES = {"version": 85, "information": 84, "aprs": 295}
STOCK_TEXT_CLASS = 0x1D
DEMO_CLASS = 0x27
HEAD_TABLE = 0x0804C42C
HEAD_TABLE_COUNT = 37
TEXT_PAINTER = 0x0803E9E9
LABEL_TABLE_POINTER = 0x0803F1F0
LABEL_TABLE = 0x0807B7F0
LABEL_BYTES = 20
LABEL_COUNT = 296
LABEL_COPY = 0x20010000
TITLE_COPY = LABEL_COPY + LABEL_BYTES * LABEL_COUNT


@dataclass(frozen=True)
class Row:
    x: int
    y: int
    width: int
    text: str


@dataclass(frozen=True)
class DisplayTrace:
    title: str
    rows: tuple[Row, ...]


def link_frame(offset: int, payload: bytes) -> bytes:
    """MAIN SCI1 encoding. Escape literal FD, FE and FF inside a frame."""
    body = offset.to_bytes(2, "big") + payload
    escaped = bytearray(b"\xfe")
    for byte in body:
        if byte >= 0xFD:
            escaped.extend((0xFF, byte - 0xF0))
        else:
            escaped.append(byte)
    escaped.append(0xFD)
    return bytes(escaped)


def version_block(rows: list[str], title: str) -> bytes:
    if len(rows) != ROWS or any(len(row) > COLS or not row.isascii() for row in rows):
        raise ValueError("expected seven ASCII rows of at most 26 characters")
    data = bytearray(SIZE)
    data[5] = 2  # publish flags for an ordinary operating-mode frame
    data[CLASS_OFFSET] = DEMO_CLASS if title == "aprs" else STOCK_TEXT_CLASS
    data[PAGE_OFFSET:PAGE_OFFSET + 9] = struct.pack("<BH6B", 9, TITLES[title], 1, 1, 0, 0, 0, 0)
    data[PAGE_OFFSET + 9:PAGE_OFFSET + 9 + ROWS * COLS] = b"".join(
        row.ljust(COLS).encode("ascii") for row in rows
    )
    data[0x440] = 1  # change marker, initially zero in the model
    return bytes(data)


class DisplayDrill:
    def __init__(self, image: bytes):
        self.head = Head(image, erase_trailer=False)
        self.head.uc.hook_add(UC_HOOK_CODE, self._event, begin=NOTIFY_EVENT, end=NOTIFY_EVENT)
        self.head.uc.hook_add(UC_HOOK_CODE, self._event, begin=WAIT_EVENT, end=WAIT_EVENT)
        self.head.uc.hook_add(UC_HOOK_CODE, self._title, begin=TITLE_DRAW, end=TITLE_DRAW)
        self.head.uc.hook_add(UC_HOOK_CODE, self._row, begin=TEXT_DRAW, end=TEXT_DRAW)
        self.titles = []
        self.rows = []

    def add_aprs_painter(self, painter):
        """Install an APRS class callback in the unused emulator dispatch record."""
        uc = self.head.uc
        table = bytes(uc.mem_read(HEAD_TABLE, HEAD_TABLE_COUNT * 8))
        records = list(struct.iter_unpack("<II", table))
        if ((STOCK_TEXT_CLASS, TEXT_PAINTER) not in records or
                any(key == DEMO_CLASS for key, _ in records) or
                records[-1] != (0, 0)):
            raise RuntimeError("unexpected stock CONTROLLER dispatcher")
        uc.mem_write(HEAD_TABLE + len(table) - 8, struct.pack("<II", DEMO_CLASS, painter))

    def add_simulated_aprs_route(self):
        """Model a distinct class and private title in emulator memory only."""
        uc = self.head.uc
        self.add_aprs_painter(TEXT_PAINTER)
        if bytes(uc.mem_read(LABEL_TABLE_POINTER, 4)) != struct.pack("<I", LABEL_TABLE):
            raise RuntimeError("unexpected stock text-painter label table")

        labels = bytes(uc.mem_read(LABEL_TABLE, LABEL_BYTES * LABEL_COUNT))
        uc.mem_write(LABEL_COPY, labels)
        uc.mem_write(TITLE_COPY, b"APRS\0")
        label = LABEL_COPY + TITLES["aprs"] * LABEL_BYTES
        # Keep the label's style bytes and supply the same title for every locale.
        uc.mem_write(label + 4, struct.pack("<4I", *([TITLE_COPY] * 4)))
        uc.mem_write(LABEL_TABLE_POINTER, struct.pack("<I", LABEL_COPY))

    def _event(self, uc, pc, size, user):
        # Provide task 10's wake event in place of running the stock scheduler.
        if pc == WAIT_EVENT:
            uc.mem_write(uc.reg_read(UC_ARM_REG_R1), struct.pack("<I", 0x10))
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def _title(self, uc, pc, size, user):
        ptr = uc.reg_read(UC_ARM_REG_R0)
        data = bytes(uc.mem_read(ptr, 32)).split(b"\0", 1)[0]
        self.titles.append(data.decode("ascii"))

    def _row(self, uc, pc, size, user):
        if uc.reg_read(UC_ARM_REG_LR) & ~1 != PAGE_ROW_CALLER:
            return
        rect = uc.reg_read(UC_ARM_REG_R0)
        style = uc.reg_read(UC_ARM_REG_R1)
        x, y, width = struct.unpack("<HBxH", uc.mem_read(rect, 6))
        ptr, length = struct.unpack("<IB", uc.mem_read(style + 4, 5))
        data = bytes(uc.mem_read(ptr, length))
        self.rows.append(Row(x, y, width, data.decode("ascii")))

    def _call(self, addr):
        uc = self.head.uc
        uc.reg_write(UC_ARM_REG_SP, STACK)
        uc.reg_write(UC_ARM_REG_LR, RETURN | 1)
        uc.emu_start(addr | 1, RETURN, count=1_200_000)
        if uc.reg_read(UC_ARM_REG_PC) != RETURN:
            raise RuntimeError(f"head routine {addr:#x} did not return")

    def feed(self, wire: bytes):
        for byte in wire:
            self.head.rx["USART3"].append(byte)
            self._call(RX_BYTE)
        if self.head.rx["USART3"]:
            raise RuntimeError("CONTROLLER parser left unread UART bytes")

    def publish(self, block: bytes):
        uc = self.head.uc
        previous = bytes(uc.mem_read(VISIBLE, SIZE))
        self.feed(link_frame(0, block))
        if bytes(uc.mem_read(STAGING, SIZE)) != block:
            raise RuntimeError("CONTROLLER receive buffer differs from sent block")
        if bytes(uc.mem_read(VISIBLE, SIZE)) != previous:
            raise RuntimeError("CONTROLLER changed the visible block before publishing")
        self._call(PUBLISH)
        for addr in (INTERMEDIATE, VISIBLE):
            if bytes(uc.mem_read(addr, SIZE)) != block:
                raise RuntimeError(f"CONTROLLER publish mismatch at {addr:#x}")

    def trace(self, block: bytes) -> DisplayTrace:
        self.publish(block)
        self._call(PAINT)
        if len(self.titles) != 1 or len(self.rows) != ROWS:
            raise RuntimeError("unexpected CONTROLLER text-painter trace")
        return DisplayTrace(self.titles[0], tuple(self.rows))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=ROOT / "work/images/F_app.bin")
    parser.add_argument("--title", choices=TITLES, default="version")
    parser.add_argument("--rows", type=Path, help="seven-line output from the host UI preview")
    args = parser.parse_args()
    rows = (args.rows.read_text().splitlines() if args.rows
            else [f"Platform row {i + 1}" for i in range(ROWS)])
    if all(row.startswith("|") and row.endswith("|") for row in rows):
        rows = [row[1:-1] for row in rows]
    drill = DisplayDrill(args.image.read_bytes())
    if args.title == "aprs":
        drill.add_simulated_aprs_route()
    result = drill.trace(version_block(rows, args.title))
    print(result.title)
    for row in result.rows:
        print(f"({row.x:3},{row.y:3}) width {row.width:3}  {row.text}")


if __name__ == "__main__":
    main()
