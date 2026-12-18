#!/usr/bin/env python3
"""Framebuffer mode drill: FBZ screen updates over the MAIN->head link, in Unicorn.

    work/venv/bin/python tools/headsim/fb_drill.py --out work/fb-drill

Builds the draw-list head image (as build_aprs_head.py --adl) plus the two
framebuffer hooks from target/ui/head_fb.S, then drives the real head code:

  * target/ui/fbz.c (built for the host, called through ctypes) encodes
    screen updates; the frames go through the stock USART3 byte handler and
    the decoder leaves exactly the new screen in the framebuffer, staging
    untouched; only each update's last frame sets the pending byte;
  * every frame's decoder run stays within the instruction count fbz.h
    budgets (FBZ_COST, as the encoder models it);
  * frames below 0x444 still reach staging; a malformed frame cannot start
    a run past the framebuffer's end;
  * stock publish turns the pending byte into the display task's redraw
    request (20002B37);
  * with 0xFB at block +0x43F the display call pushes the framebuffer
    untouched: the LCD controller, modelled from its command stream
    (B1 page, 13 column, 1D data) on FSMC, receives exactly the sent image;
  * without the marker the stock display function runs (clears and paints).
"""
from __future__ import annotations

import argparse
import ctypes
from pathlib import Path
import random
import subprocess
import sys
from tempfile import TemporaryDirectory

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_R5

from adl_drill import adl_image
from display_drill import STAGING, version_block, link_frame
from home_drill import HomeDrill

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/controller"))
import build_aprs_head  # noqa: E402

FB, FB_BYTES, FB_LINK = 0x20000008, 0x1400, 0x1000
PENDING, REDRAW = 0x20002B36, 0x20002B37
LCD_CMD, LCD_DATA = 0x6000FFFF, 0x60010000
PUBLISH = 0x08031A32
BLOCK = 0x20001850                                      # r5 in the display task (080310D4)
MARK, MARK_FB = 0x43F, 0xFB
W, H = 320, 128
FBZ_FRAME, FBZ_COST = 1024, 1300


class Fbz(ctypes.Structure):
    _fields_ = [("pos", ctypes.c_uint16), ("start", ctypes.c_uint16), ("len", ctypes.c_uint16),
                ("cost", ctypes.c_uint16), ("open", ctypes.c_uint8), ("ready", ctypes.c_uint8),
                ("buf", ctypes.c_uint8 * FBZ_FRAME)]


def fbz_library(directory: Path):
    so = directory / "fbz.so"
    subprocess.run(["cc", "-std=c99", "-O2", "-shared", "-fPIC", str(ROOT / "target/ui/fbz.c"),
                    "-o", str(so)], check=True)
    lib = ctypes.CDLL(str(so))
    lib.fbz_feed.argtypes = [ctypes.POINTER(Fbz), ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint]
    return lib


def fbz_frames(lib, old: bytes, new: bytes):
    """[(link offset, tokens)] for one update, fed a page at a time as MAIN does."""
    s, frames = Fbz(), []
    lib.fbz_begin(ctypes.byref(s))
    while s.pos < FB_BYTES or s.ready:
        if s.ready:
            frames.append((FB_LINK + s.start, bytes(s.buf[:s.len])))
            lib.fbz_sent(ctypes.byref(s))
            continue
        n = min(320, FB_BYTES - s.pos)
        lib.fbz_feed(ctypes.byref(s), old[s.pos:s.pos + n], new[s.pos:s.pos + n], n)
    return frames


def fb_image(stock: bytes, directory: Path):
    """The draw-list head plus build_aprs_head's framebuffer entries."""
    image = bytearray(adl_image(stock, directory))
    _hook, shim, _targets = build_aprs_head.assemble(directory, False, True)
    entries = build_aprs_head.fb_entries(directory, shim)
    for address, stock_bytes, data, _role, _reason in entries:
        offset = address - build_aprs_head.BASE
        if bytes(image[offset:offset + len(data)]) != stock_bytes:
            raise RuntimeError(f"unexpected bytes at {address:#x}")
        image[offset:offset + len(data)] = data
    *_parts, entry = build_aprs_head.assemble_fb(directory)
    return bytes(image), entry, len(entries[2][2])


class Lcd:
    """The panel controller as the push drives it: B1 page, 13 col, 1D data."""

    def __init__(self, uc):
        self.ram = bytearray(FB_BYTES)
        self.page = self.col = 0
        self.cmd = None
        self.args = []
        self.writes = 0
        uc.hook_add(UC_HOOK_MEM_WRITE, self._write, begin=LCD_CMD, end=LCD_DATA)

    def _write(self, uc, access, address, size, value, user):
        value &= 0xFF
        if address == LCD_CMD:
            self.cmd, self.args = value, []
        elif address == LCD_DATA:
            self.writes += 1
            if self.cmd == 0x1D:
                if self.page < 16 and self.col < W:
                    self.ram[self.page * W + self.col] = value
                self.col += 1
                return
            self.args.append(value)
            if self.cmd == 0xB1 and len(self.args) == 1:
                self.page = value
            elif self.cmd == 0x13 and len(self.args) == 2:
                self.col = self.args[0] | self.args[1] << 8


def test_image() -> bytes:
    """A frame with structure everywhere: border, diagonals, a dithered disc, text-free."""
    frame = bytearray(FB_BYTES)
    for y in range(H):
        for x in range(W):
            dx, dy = x - 230, y - 64
            on = (x in (0, W - 1) or y in (0, H - 1) or
                  abs(x - y * 2.5) < 1.5 or abs((W - x) - y * 2.5) < 1.5 or
                  (dx * dx + dy * dy < 50 * 50 and (x + y) % 2 == 0) or
                  (20 <= x < 120 and 20 <= y < 108 and (x // 10 + y // 11) % 2 == 0))
            if on:
                frame[y // 8 * W + x] |= 1 << (y % 8)
    return bytes(frame)


def to_png(frame: bytes, path: Path):
    path.parent.mkdir(parents=True, exist_ok=True)
    pbm = path.with_suffix(".pbm")
    rows = bytearray()
    for y in range(H):
        for xb in range(0, W, 8):
            byte = 0
            for bit in range(8):
                if (frame[y // 8 * W + xb + bit] >> (y % 8)) & 1:
                    byte |= 0x80 >> bit
            rows.append(byte)
    pbm.write_bytes(b"P4\n%d %d\n" % (W, H) + bytes(rows))
    subprocess.run(["magick", str(pbm), "-filter", "point", "-resize", "300%", str(path)], check=True)
    pbm.unlink()


def updates():
    """(name, old, new) screen pairs: UI-like, motion, and worst cases."""
    blank, frame = bytes(FB_BYTES), test_image()
    rng = random.Random(5100)
    moved = bytearray(frame)
    for x in range(100, 140):
        moved[2 * W + x] ^= 0x7E                        # a line of "text" changes
    ball = bytearray(frame)
    for page in (7, 8):
        ball[page * W + 160:page * W + 164] = b"\xff" * 4
    noise = bytes(rng.randrange(256) for _ in range(FB_BYTES))
    return (("blank to test image", blank, frame), ("one text line", frame, bytes(moved)),
            ("ball", bytes(moved), bytes(ball)), ("noise", bytes(ball), noise),
            ("clear", noise, blank), ("test image again", blank, frame))


def run(image: bytes, entry: int, lib, out: Path | None, screens=None):
    drill = HomeDrill(image)
    uc = drill.head.uc
    lcd = Lcd(uc)
    block = bytearray(version_block([""] * 7, "version"))
    block[MARK] = MARK_FB
    drill.publish(bytes(block))
    staging = bytes(uc.mem_read(STAGING, 0x444))
    code_start, code_end = build_aprs_head.FB_CODE, build_aprs_head.LABEL_STRINGS
    count = [0]
    uc.hook_add(UC_HOOK_CODE, lambda *_: count.__setitem__(0, count[0] + 1), begin=code_start, end=code_end - 1)
    worst, report = 0, []

    for name, old, new in (updates() if screens is None else screens):
        # A transport drill can supply its actual fragments instead of re-encoding.
        frames = fbz_frames(lib, old, new) if isinstance(old, bytes) else old
        for i, (offset, tokens) in enumerate(frames):
            uc.mem_write(PENDING, b"\0")
            count[0] = 0
            drill.feed(link_frame(offset, tokens))
            worst = max(worst, count[0])
            last = i == len(frames) - 1
            assert uc.mem_read(PENDING, 1)[0] == last, f"{name}: frame {i} redraw request {not last}"
        assert bytes(uc.mem_read(FB, FB_BYTES)) == new, f"{name}: framebuffer differs"
        assert bytes(uc.mem_read(STAGING, 0x444)) == staging, f"{name}: touched staging"
        report.append(f"{name} {len(frames)}f/{sum(len(t) + 5 for _o, t in frames)}B")
    assert worst <= FBZ_COST, f"decoder ran {worst} instructions in one frame"
    frame = new

    # Malformed: a skip to the end then a literal starts nothing; below the
    # window but above 0x444 is dropped by stock.
    for offset, data in ((FB_LINK + FB_BYTES - 1, b"\x00\x81\x55\x55"), (0x0800, b"\x11")):
        drill.feed(link_frame(offset, data))
    assert bytes(uc.mem_read(FB, FB_BYTES)) == frame and bytes(uc.mem_read(STAGING, 0x444)) == staging

    uc.mem_write(REDRAW, b"\0")
    drill._call(PUBLISH)
    assert uc.mem_read(REDRAW, 1)[0] == 1 and uc.mem_read(PENDING, 1)[0] == 0, "publish did not request a redraw"

    uc.reg_write(UC_ARM_REG_R5, BLOCK)
    drill._call(entry)                                  # the display task's call, marker set
    assert lcd.ram == frame, "LCD did not receive the framebuffer"
    assert bytes(uc.mem_read(FB, FB_BYTES)) == frame, "framebuffer mode repainted the framebuffer"
    pushed = lcd.writes
    # Stock offsets still reach staging (a one-byte change at +4).
    drill.feed(link_frame(4, bytes([block[4] ^ 1])))
    assert uc.mem_read(STAGING + 4, 1)[0] == block[4] ^ 1
    drill.feed(link_frame(4, bytes([block[4]])))
    if out:
        to_png(bytes(lcd.ram), out / "fb-lcd.png")

    # Marker cleared: the stock display function clears and paints again.
    block[MARK] = 0
    block[0x440] = (block[0x440] + 1) & 0xFF
    drill.publish(bytes(block))
    uc.reg_write(UC_ARM_REG_R5, BLOCK)
    drill._call(entry)
    assert bytes(uc.mem_read(FB, FB_BYTES)) != frame and lcd.ram != frame, "stock display did not repaint"
    if out:
        to_png(bytes(lcd.ram), out / "stock-lcd.png")
    return pushed, worst, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=ROOT / "work/images/F_app.bin")
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        image, entry, size = fb_image(args.image.read_bytes(), Path(tmp))
        lib = fbz_library(Path(tmp))
        writes, worst, report = run(image, entry, lib, args.out)
    print(f"framebuffer mode passed: {size} code bytes; " + ", ".join(report))
    print(f"exact screens, one redraw per update, worst frame {worst} decoder instructions "
          f"(budget {FBZ_COST}); LCD matched ({writes} data writes); bounds, stock offsets, "
          f"publish redraw, stock fallback")


if __name__ == "__main__":
    main()
