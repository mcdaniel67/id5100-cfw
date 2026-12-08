#!/usr/bin/env python3
"""Produce a headless-friendly copy of the ID-5100 updater.

The official updater requires an operator to click through two dialogs and
refuses synthetic input without real X focus. For capture work we patch a copy
so the boot-mode reply's model/region check cannot abort the sequence.

What is patched (E8 build, verified bytes):

    0x406492  c7 03 0c 00 00 00   mov dword [ebx], 0x0c
           -> c7 03 10 00 00 00   mov dword [ebx], 0x10    (BitRate_00_First)

So after the 32-byte boot reply the sequence jumps to `0x10` instead of the
model parser at `0x0c`.

KNOWN LIMITATION: state `0x0c` is also what populates the model-string buffer
that state `0x11` transmits, so with this patch the app reaches the CPU-selector
step and then goes quiet. The next step is to keep the parser and neutralise
only its comparison, rather than skipping it.

Usage:  ./patch_updater.py <official.exe> <patched.exe>
"""

import shutil
import sys


def va2off(va: int) -> int:
    # .text: VA 0x401000, raw 0x000600
    return 0x600 + (va - 0x401000)


def main(src: str, dst: str) -> int:
    shutil.copyfile(src, dst)
    with open(dst, "r+b") as fh:
        fh.seek(va2off(0x406492))
        cur = fh.read(6)
        if cur != bytes.fromhex("c7030c000000"):
            print(f"unexpected bytes at 0x406492: {cur.hex(' ')}", file=sys.stderr)
            return 1
        fh.seek(va2off(0x406492) + 2)
        fh.write(bytes([0x10]))
    print(f"wrote {dst}: state 0x0b now transitions to 0x10")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1], sys.argv[2]))
