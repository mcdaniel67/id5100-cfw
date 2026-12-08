#!/usr/bin/env python3
"""Exercise tagged APRS and ordinary stock pages against an unpacked head image."""
import argparse
from pathlib import Path
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP

from display_drill import PAGE_OFFSET, ROOT, ROWS, STACK, DisplayDrill, version_block


def runtime_version(image):
    panel = DisplayDrill(image)
    uc = panel.head.uc
    uc.reg_write(UC_ARM_REG_SP, STACK)
    uc.emu_start(0x080325EC | 1, 0x08032604, count=20)
    if uc.reg_read(UC_ARM_REG_PC) != 0x08032604:
        raise RuntimeError("head version initialization did not return to the expected instruction")
    return bytes(uc.mem_read(STACK + 16, 6))


def exercise(stock, candidate):
    rows = [f"APRS test row {index + 1}" for index in range(ROWS)]
    plain = version_block(rows, "version")
    aprs = bytearray(plain)
    aprs[PAGE_OFFSET + 6:PAGE_OFFSET + 8] = b"AP"
    single_marker = bytearray(aprs)
    single_marker[PAGE_OFFSET + 7] = 0
    other_title = bytearray(aprs)
    other_title[PAGE_OFFSET + 1] = 84
    expected = DisplayDrill(stock).trace(plain)
    for image, block, title in (
        (stock, aprs, "VERSION"),       # MAIN-only intermediate installation
        (candidate, plain, "VERSION"),
        (candidate, single_marker, "VERSION"),
        (candidate, other_title, "INFORMATION"),
        (candidate, aprs, "APRS"),
    ):
        trace = DisplayDrill(image).trace(bytes(block))
        if trace.title != title or trace.rows != expected.rows:
            raise RuntimeError(f"expected {title} and the stock row geometry, saw {trace}")
    print("Unmodified VERSION, INFORMATION, partial marker and both MAIN/head combinations passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--stock", type=Path, default=ROOT / "work/images/F_app.bin")
    parser.add_argument("--expect-version", help="expected six startup version bytes, e.g. 122000")
    args = parser.parse_args()
    candidate = args.candidate.read_bytes()
    exercise(args.stock.read_bytes(), candidate)
    actual = runtime_version(candidate)
    if args.expect_version and actual != args.expect_version.encode("ascii"):
        raise RuntimeError(f"expected startup version {args.expect_version}, saw {actual!r}")
    print(f"Startup version bytes: {actual.decode('ascii')}")


if __name__ == "__main__":
    main()
