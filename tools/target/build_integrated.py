#!/usr/bin/env python3
"""Build the combined MAIN firmware updater; never opens a radio port."""
import argparse
import hashlib
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


# MENU > APRS (notes/MENU-NATIVE.md): the top MENU list (index record 0) is
# copied into erased cave A with one more item, {1, 0x56}, which opens the
# Version screen; MAIN adopts it on APRS Settings when opened from MENU and
# relabels that cell. Screen 1's page-handler word goes through the gated
# service entry. The stock list bytes come from the image at build time.
INDEX_RECORD0 = 0xFFFA8B6C          # {count, pad[3], list ptr BE, flags}
PAGE_SLOT_MENU = 0xFFFA4FD0         # screen 1: {handler BE, class, ...}
MENU_LIST = 0xFFFFAF00
MENU_ITEM = bytes([1, 0x00, 0x56])


def menu_patches(image: bytes, menu_entry: int):
    base = 0xFFF00000
    def at(address, n):
        return image[address - base:address - base + n]
    record = at(INDEX_RECORD0, 8)
    count, pointer = record[0], int.from_bytes(record[4:8], "big")
    if record != bytes([22, 0, 0, 0]) + (0xFFFBDFA3).to_bytes(4, "big"):
        raise SystemExit(f"top MENU index record is not stock: {record.hex(' ')}")
    items = at(pointer, 3 * count)
    if MENU_ITEM in [items[i:i + 3] for i in range(0, len(items), 3)]:
        raise SystemExit("stock top MENU already holds the Version item")
    new = items + MENU_ITEM
    if at(MENU_LIST, len(new)) != b"\xff" * len(new):
        raise SystemExit("APRS menu list area is not erased")
    slot = at(PAGE_SLOT_MENU, 4)
    if slot != (0xFFF2E062).to_bytes(4, "big"):
        raise SystemExit(f"screen 1 page handler is not stock: {slot.hex(' ')}")
    return (
        (MENU_LIST, b"\xff" * len(new), new, "payload",
         "top MENU list: the 22 stock items plus {1, 0x56} for MENU > APRS"),
        (INDEX_RECORD0, record, bytes([count + 1, 0, 0, 0]) + MENU_LIST.to_bytes(4, "big"), "payload",
         "top MENU index record 0: one more item, list moved to the copy"),
        (PAGE_SLOT_MENU, slot, menu_entry.to_bytes(4, "big"), "handler-vector",
         "screen 1 (top MENU) page builder -> gated integrated_menu_entry; labels the APRS cell"),
    )


def run(*args):
    subprocess.run(list(map(str, args)), cwd=ROOT, check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--trigger", required=True)
    ap.add_argument("--persistent-settings", action="store_true", help="stage 2: opt-in private data-flash backend; qualify UI-only stage first")
    ap.add_argument("--aprs-head-title", action="store_true", help="mark APRS pages for the optional head title patch")
    ap.add_argument("--aprs-head-panel", action="store_true", help="mark APRS pages with the shared head layout")
    ap.add_argument("--manifest", type=Path, default=ROOT / "patches/platform-integrated.toml")
    a = ap.parse_args()
    if len(a.trigger.encode("ascii")) != 8:
        ap.error("trigger must be eight ASCII bytes")
    defines = []
    if a.persistent_settings:
        defines.append("-DAPRS_STORAGE_ENABLE")
    if a.aprs_head_title or a.aprs_head_panel:
        defines.append("-DAPRS_HEAD_TITLE")
    if a.aprs_head_panel:
        defines.append("-DAPRS_HEAD_PANEL")
    run("make", "-B", "-C", "target/service", "-f", "firmware.mk", "EXTRA_CPPFLAGS=" + " ".join(defines), "all")
    run("make", "-B", "-C", "target/platform", "BUILD=../../work/platform-integrated",
        "CPPFLAGS=-DBEACON_BUILD -DINTEGRATED_BUILD", "VERIFY_FLAGS=--beacon --integrated", "check")
    folder = ROOT / "work/integrated-build"
    binary = folder / "integrated.bin"
    syms = {p[2]: int(p[0], 16) for line in (folder / "integrated.syms").read_text().splitlines()
            if len(p := line.split()) == 3}
    assert len(binary.read_bytes()) == syms["__integrated_end"] - 0xfffcdd00
    assert 0x1e800 <= syms["__rx_data_start"] <= syms["__rx_bss_end"] <= 0x1f800
    assert syms["_integrated_page_entry"] == 0xfffcdd0c
    assert syms["_integrated_ui_action_entry"] == 0xfffcdd10
    assert syms["_integrated_menu_entry"] == 0xfffcdd14
    assert syms["__integrated_end"] <= MENU_LIST
    manifest = a.manifest.resolve()
    manifest.parent.mkdir(parents=True, exist_ok=True)
    run(sys.executable, "tools/target/build_platform_hooks.py", "--image", "work/images/M_app.bin",
        "--syms", "work/platform-integrated/platform.syms", "--bin", "work/platform-integrated/platform.bin",
        "--trigger", a.trigger, "-o", manifest)
    digest = hashlib.sha256(binary.read_bytes()).hexdigest()
    with manifest.open("a") as out:
        out.write(f'''\n[[patch]]
image = "M_app"
at = "0xfffcdd00"
file = "{os.path.relpath(binary, manifest.parent)}"
sha256 = "{digest}"
role = "cave-payload"
reason = "permanent RX, timed measured-fix TX, status and private RAM initializer"
''')
        for address, expected, value, role, reason in menu_patches(
                (ROOT / "work/images/M_app.bin").read_bytes(), syms["_integrated_menu_entry"]):
            out.write(f'''\n[[patch]]
image = "M_app"
at = "0x{address:08x}"
expect = "{expected.hex(' ')}"
replace = "{value.hex(' ')}"
role = "{role}"
reason = "{reason}"
''')
        for address, expected, value, reason in (
            (0xfff001e8, 0xfff2451b, 0xfffcdd00, "TPU3 refill through existing platform gate"),
            (0xfff00070, 0xfff64467, syms["_aprs_clock_irq"], "CMT0 100 Hz service clock; resident wrapper unchanged"),
        ):
            out.write(f'''\n[[patch]]
image = "M_app"
at = "0x{address:08x}"
expect = "{expected.to_bytes(4, 'big').hex(' ')}"
replace = "{value.to_bytes(4, 'big').hex(' ')}"
role = "handler-vector"
reason = "{reason}"
''')
    stem = ROOT / "work/patcher" / ("platform-integrated-" + a.trigger[:4])
    run(sys.executable, "tools/patcher.py", "build", "extracted/5100_fu_release_e8.exe", manifest,
        "-o", str(stem) + ".exe", "--report", str(stem) + ".json")


if __name__ == "__main__":
    main()
