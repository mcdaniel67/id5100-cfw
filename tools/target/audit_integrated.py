#!/usr/bin/env python3
"""Independently unpack and inspect a combined updater before owner flashing."""
import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OBJDUMP = Path.home() / "rx/bin/rx-elf-objdump"


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("exe", type=Path)
    a = ap.parse_args()
    out = ROOT / "work/integrated-audit"
    out.mkdir(parents=True, exist_ok=True)
    pinned = ROOT / "work/images/keystream.bin"
    unpack = subprocess.run([sys.executable, str(ROOT / "tools/unpack.py"), str(a.exe), str(out),
                             "--keystream", str(pinned)],
                            check=True, capture_output=True, text=True)
    (out / "unpack.log").write_text(unpack.stdout)
    stock = (ROOT / "work/images/M_app.bin").read_bytes()
    image = (out / "M_app.bin").read_bytes()
    assert len(image) == len(stock) == 0x100000
    assert image[0xfbf00:] == stock[0xfbf00:], "protected tail changed"
    assert image[0x63e2a:0x63e2e] == stock[0x63e2a:0x63e2e], "rejected scheduler hook changed"
    for name in ("F_app", "S_app", "D_app", "M_loader", "F_loader", "S_loader", "D_loader"):
        old, new = ROOT / f"work/images/{name}.bin", out / f"{name}.bin"
        if old.exists() and new.exists():
            assert old.read_bytes() == new.read_bytes(), f"unrelated image changed: {name}"

    def symbols(path):
        return {p[2]: int(p[0], 16) for line in path.read_text().splitlines()
                if len(p := line.split()) == 3}

    plat = symbols(ROOT / "work/platform-integrated/platform.syms")
    svc = symbols(ROOT / "work/integrated-build/integrated.syms")
    expected = {0xfff00070: svc["_aprs_clock_irq"], 0xfff001e8: 0xfffcdd00,
                0xfff0047c: plat["_plat_entry"], 0xfffa5278: plat["_page_entry"]}
    for address, pointer in expected.items():
        assert int.from_bytes(image[address-0xfff00000:address-0xfff00000+4], "big") == pointer

    def disasm(address, length):
        lo = address & ~3
        hi = (address + length + 3) & ~3
        raw = image[lo-0xfff00000:hi-0xfff00000]
        cpu = b"".join(raw[i:i+4][::-1] for i in range(0, len(raw), 4))
        path = out / f"hook-{address:x}.bin"
        path.write_bytes(cpu)
        return subprocess.check_output([str(OBJDUMP), "-D", "-b", "binary", "-m", "rx",
                                       f"--adjust-vma={lo:#x}", f"--start-address={address:#x}",
                                       f"--stop-address={address+length:#x}", str(path)], text=True)

    # Source-level host tests cannot detect a stale target object. Verify the
    # revision guard in the actual unpacked UI code before accepting an updater.
    header = (ROOT / "target/service/runner.h").read_text()
    revision = int(re.search(r"#define BEACON_STATUS_TIMED_REV (\d+)u", header)[1])
    ready = disasm(svc["_service_ready"], 0x3a)
    assert re.search(rf"cmp\s+#(?:0x{revision:x}|{revision}),\s*r1\b", ready), ready
    listings = [ready]

    hooks = {0xfff42c2a: "_dbg_entry", 0xfff63250: "_plat_arm",
             0xfff63c4f: "_tick_entry", 0xfff63d2d: "_tick_entry",
             0xfff3abf8: "_ui_key_entry"}
    for address, symbol in hooks.items():
        text = disasm(address, 4)
        assert re.search(rf"bsr\.a\s+0x{plat[symbol]:x}\b", text), text
        listings.append(text)
    ui = image[0x3abf8:0x3ac00]
    ui_cpu = b"".join(ui[i:i+4][::-1] for i in range(0, len(ui), 4))
    stock_ui = stock[0x3abf8:0x3ac00]
    stock_cpu = b"".join(stock_ui[i:i+4][::-1] for i in range(0, len(stock_ui), 4))
    assert ui_cpu[4] == 3 and ui_cpu[5:] == stock_cpu[5:], "UI hook filler or adjacent branch changed"
    for address, symbol in ((0xfffcdd00, "_aprs_tgi3a_entry"), (0xfffcdd04, "_integrated_tick"),
                            (0xfffcdd08, "_integrated_reset"), (0xfffcdd0c, "_integrated_page"),
                            (0xfffcdd10, "_aprs_ui_action")):
        text = disasm(address, 4)
        assert re.search(rf"bra\.a\s+0x{svc[symbol]:x}\b", text), text
        listings.append(text)
    (out / "hooks.txt").write_text("\n".join(listings))
    payload = (ROOT / "work/integrated-build/integrated.bin").read_bytes()
    assert image[0xcdd00:0xcdd00+len(payload)] == payload
    assert svc["__rx_data_start"] == 0x1e800 and svc["__rx_bss_end"] <= 0x1f800
    assert len(payload) == svc["__integrated_end"] - 0xfffcdd00
    report = dict(exe=str(a.exe), sha256=hashlib.sha256(a.exe.read_bytes()).hexdigest(),
                  trigger=image[0x480:0x488].decode("ascii"),
                  protected_tail_identical=True, other_images_identical=True, ui_status_revision=revision,
                  scheduler_stock=True, checked_hooks=len(hooks),
                  payload_bytes=len(payload), receiver_ram_bytes=svc["__rx_bss_end"]-0x1e800)
    (out / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
