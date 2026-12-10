#!/usr/bin/env python3
"""Render MAIN draw lists through the draw-list head image and check it.

    work/venv/bin/python tools/headsim/adl_drill.py BLOCKDIR --out work/aprs-side/png \
        --reference work/releases/panel-1.59/candidate-head.bin

BLOCKDIR holds display blocks from target/ui/adl_preview. For each block the
drill publishes it through the real USART3 receiver and runs the paint
dispatcher on a head image patched exactly as tools/controller/build_aprs_head.py
--adl patches it. Checks:

  * panel-*.blk: pixels equal the 1.25 head painter (the reference image) for
    the same page; a corrupted record falls back to the stock Version painter;
  * home-*.blk: the half the APRS side does not own equals stock home pixels;
    a corrupted record leaves stock home untouched;
  * the draw-list image never changes the stock touch decoder's answers.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import struct
import subprocess
import sys

from aprs_screen_drill import capture_raster
from home_drill import HomeDrill

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/controller"))
sys.path.insert(0, str(ROOT / "tools"))
import build_aprs_head  # noqa: E402

FRAMEBUFFER = 0x20000008
ADL_OFFSET = 0x340
PAINT = 0x0804C1B6
TOUCH = 0x080334F0
TOUCH_RESULT = 0x2000A000
PANEL_CONTENT_WIDTH = 283
# Panel kinds whose geometry is unchanged since the 1.25 head painter.
SAME_AS_125 = {"panel-editor", "panel-detail"}


def adl_image(stock: bytes, build: Path, vectors=True) -> bytes:
    hook, shim, (panel, home) = build_aprs_head.assemble(build, False, True)
    image = bytearray(stock)

    def put(address, data):
        offset = address - build_aprs_head.BASE
        image[offset:offset + len(data)] = data

    put(build_aprs_head.HOOK, hook)
    put(build_aprs_head.CAVE, shim)
    if vectors:
        put(build_aprs_head.PANEL_VECTOR, panel.to_bytes(4, "little"))
        for vector in build_aprs_head.HOME_VECTORS:
            put(vector, home.to_bytes(4, "little"))
        for address, _stock, data, _role, _reason in build_aprs_head.menu_label_entries():
            put(address, data)
    return bytes(image)


def render(image: bytes, block: bytes):
    drill = HomeDrill(image)
    drill.paint(block)
    return drill, bytes(drill.head.uc.mem_read(FRAMEBUFFER, 320 * 128 // 8))


def pixel(frame: bytes, x: int, y: int) -> int:
    return (frame[y // 8 * 320 + x] >> (y % 8)) & 1


def differing(a: bytes, b: bytes, xs: range):
    return sum(pixel(a, x, y) != pixel(b, x, y) for x in xs for y in range(128))


def touches(drill):
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
    uc = drill.head.uc
    out = []
    for x, y in ((80, 60), (240, 60), (240, 8), (290, 118), (305, 32), (254, 114)):
        uc.mem_write(TOUCH_RESULT, b"\0\0\0")
        for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3),
                              (1, x, y, TOUCH_RESULT)):
            uc.reg_write(reg, value)
        drill._call(TOUCH, count=5_000_000)
        out.append(bytes(uc.mem_read(TOUCH_RESULT, 3)))
    return out


def corrupt(block: bytes) -> bytes:
    data = bytearray(block)
    data[ADL_OFFSET + 6] ^= 0x5A
    return bytes(data)


def without_record(block: bytes) -> bytes:
    data = bytearray(block)
    data[ADL_OFFSET:ADL_OFFSET + 0x100] = bytes(0x100)
    return bytes(data)


def png(drill, path: Path):
    pbm = path.with_suffix(".pbm")
    capture_raster(drill.head.uc, pbm, check_layout=False)
    subprocess.run(["magick", str(pbm), "-filter", "point", "-resize", "300%", str(path)], check=True)
    pbm.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("blocks", type=Path)
    parser.add_argument("--image", type=Path, default=ROOT / "work/images/F_app.bin")
    parser.add_argument("--reference", type=Path, default=ROOT / "work/releases/panel-1.59/candidate-head.bin")
    parser.add_argument("--build", type=Path, default=ROOT / "work/aprs-side/asm")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--head", type=Path, help="packed candidate-head.bin to check instead of patching here")
    args = parser.parse_args()
    stock = args.image.read_bytes()
    reference = args.reference.read_bytes()
    image = adl_image(stock, args.build)
    if args.head:
        packed = args.head.read_bytes()
        versions = [(build_aprs_head.VERSION - build_aprs_head.BASE, 8),
                    (build_aprs_head.RUNTIME_VERSION - build_aprs_head.BASE, 24)]
        stray = [i for i in range(min(len(packed), len(image))) if packed[i] != image[i] and
                 not any(start <= i < start + size for start, size in versions)]
        if len(packed) != len(image) or stray:
            raise SystemExit(f"packed head differs from the audited draw-list patch at {len(stray)} bytes")
        image = packed
    title_only = adl_image(stock, args.build, vectors=False)  # stock painters + APRS title
    if args.out:
        args.out.mkdir(parents=True, exist_ok=True)
    failures = 0
    for path in sorted(args.blocks.glob("*.blk")):
        block = path.read_bytes()
        drill, frame = render(image, block)
        if args.out:
            png(drill, args.out / (path.stem + ".png"))
        if path.name.startswith("panel-"):
            _, fallback = render(image, corrupt(block))
            _, stock_frame = render(title_only, without_record(block))
            safe = fallback == stock_frame
            # The rail (Back) right of the content area always stays stock.
            rail_ok = all(pixel(frame, x, y) == pixel(stock_frame, x, y)
                          for x in range(PANEL_CONTENT_WIDTH, 320) for y in range(14, 128))
            if path.stem in SAME_AS_125:
                _, old = render(reference, without_record(block))
                same = frame == old
                print(f"{path.name:22} matches 1.25 head: {same}  rail stock: {rail_ok}  corrupt record -> stock: {safe}")
                failures += not same
                if not same:
                    print(f"    {differing(frame, old, range(320))} pixels differ")
            else:
                print(f"{path.name:22} new layout          rail stock: {rail_ok}  corrupt record -> stock: {safe}")
            failures += (not safe) + (not rail_ok)
        else:
            _, stock_frame = render(stock, without_record(block))
            _, fallback = render(image, corrupt(block))
            side = 1 if block[ADL_OFFSET + 8 + 1] >= 160 else 0
            other = range(0, 159) if side else range(160, 320)
            kept = differing(frame, stock_frame, other) == 0
            changed = differing(frame, stock_frame, range(160, 320) if side else range(0, 159)) > 0
            safe = fallback == stock_frame
            print(f"{path.name:22} side {'AB'[side]} drawn: {changed}  other half stock: {kept}  "
                  f"corrupt record -> stock: {safe}")
            failures += (not kept) + (not changed) + (not safe)
            stock_drill, _ = render(stock, without_record(block))
            if touches(drill) != touches(stock_drill):
                print("    touch decoder answers changed")
                failures += 1
    print("PASS" if not failures else f"FAIL ({failures})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
