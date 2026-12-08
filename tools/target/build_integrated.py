#!/usr/bin/env python3
"""Build the combined MAIN firmware updater; never opens a radio port."""
import argparse
import hashlib
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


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
