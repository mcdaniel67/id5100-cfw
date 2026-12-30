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
sys.path.insert(0, str(ROOT / "tools"))
import cfw_build  # noqa: E402

OBJDUMP = Path.home() / "opt/rx/bin/rx-elf-objdump"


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
    swap = "_f_home_row" in svc
    assert swap == ("_f_list_row" in svc)
    for site, name in ((0xfff39bc5, "_f_home_row"), (0xfff41e86, "_f_list_row")):
        lo = (site & ~3) - 0xfff00000
        off = site & 3
        def window(data):
            return data[lo:lo+4][::-1] + data[lo+4:lo+8][::-1]
        old, new = window(stock), window(image)
        if swap:
            assert old[:off] == new[:off] and old[off+4:] == new[off+4:]
            assert new[off] == 4 and site + int.from_bytes(new[off+1:off+4], "little", signed=True) == svc[name]
            listings.append(disasm(site, 4))
        else:
            assert old == new
    dial_site = 0xfff3b6e5
    dial_lo = (dial_site - 0xfff00000) & ~3
    dial_hi = dial_lo + 8
    native_dial = "_aprs_dial_entry" in svc
    if native_dial:
        text = disasm(dial_site, 5)
        assert re.search(rf"bsr\.a\s+0x{svc['_aprs_dial_entry']:x}\b", text), text
        assert re.search(r"fff3b6e9:.*\bnop\b", text), text
        listings.append(text)
        # The hook's aligned words include three bytes of adjoining code.
        def cpu_words(raw):
            return b"".join(raw[i:i+4][::-1] for i in range(0, len(raw), 4))
        old = cpu_words(stock[dial_lo:dial_hi])
        new = cpu_words(image[dial_lo:dial_hi])
        assert old[1:6] == bytes.fromhex("5b7139091c")
        assert new[:1] == old[:1] and new[6:] == old[6:]
        start = svc["_aprs_dial_entry"]
        gate = disasm(start, svc["_aprs_dial_entry_end"] - start)
        for literal in (0x1c000, 0x4e49374f, svc["_aprs_dial_owner"], 0x13983, 0x139d7,
                        0xacfc, 0xcfc, 0xce9, 0x12005, svc["_aprs_dial_steps"], 0xfff3d2f0):
            assert f"0x{literal:x}" in gate, gate
        assert re.search(r"movu\.b\s+r7, r1.*\n.*0xfff3d2f0, r14.*\n.*jmp\s+r14", gate), gate
        listings.append(gate)
    else:
        assert image[dial_lo:dial_hi] == stock[dial_lo:dial_hi], "stock dial path changed"
    ui = image[0x3abf8:0x3ac00]
    ui_cpu = b"".join(ui[i:i+4][::-1] for i in range(0, len(ui), 4))
    stock_ui = stock[0x3abf8:0x3ac00]
    stock_cpu = b"".join(stock_ui[i:i+4][::-1] for i in range(0, len(stock_ui), 4))
    assert ui_cpu[4] == 3 and ui_cpu[5:] == stock_cpu[5:], "UI hook filler or adjacent branch changed"
    for address, symbol in ((0xfffcdd00, "_aprs_tgi3a_entry"), (0xfffcdd04, "_integrated_tick"),
                            (0xfffcdd08, "_integrated_reset"), (0xfffcdd0c, "_integrated_page"),
                            (0xfffcdd10, "_aprs_ui_action"), (0xfffcdd14, "_integrated_menu_gate")):
        text = disasm(address, 4)
        assert re.search(rf"bra\.a\s+0x{svc[symbol]:x}\b", text), text
        listings.append(text)
    gate = disasm(svc["_integrated_menu_gate"], 0x18)
    assert re.search(r"jmp\s+r14", gate) and "0xfff2e062" in gate and \
        re.search(rf"bra\.a\s+0x{svc['_aprs_menu_page']:x}\b", gate), gate
    listings.append(gate)
    # MENU > APRS (and MENU > Modchip) data: top list copy, index record 0,
    # screen 1's page slot and, for Modchip, screen 36's record.
    base = 0xFFF00000
    modchip = "_modchip_render" in svc
    stock_list = stock[0xFFFBDFA3 - base:0xFFFBDFA3 - base + 66]
    ours = bytes([1, 0, 0x56]) + (bytes([1, 0, 0x24]) if modchip else b"")
    end = 0xFFFFAF00 - base + 66 + len(ours)
    assert image[0xFFFFAF00 - base:end] == stock_list + ours
    assert image[end:0xFFFFB000 - base] == stock[end:0xFFFFB000 - base]
    assert image[0xFFFA8B6C - base:0xFFFA8B74 - base] == bytes([22 + len(ours) // 3, 0, 0, 0, 0xff, 0xff, 0xaf, 0])
    version = 0xFFFA5278 - base                    # screen 0x56: the platform's page_entry
    screen36 = 0xFFFA4FD0 + 8 * 35 - base
    if modchip:
        assert image[screen36:screen36 + 4] == image[version:version + 4] != stock[version:version + 4]
        assert image[screen36 + 4:screen36 + 8] == stock[screen36 + 4:screen36 + 8] == bytes([0x1D, 0, 0, 0])
    else:
        assert image[screen36:screen36 + 8] == stock[screen36:screen36 + 8]
    assert image[0xFFFA8B74 - base:0xFFFA8B78 - base] == stock[0xFFFA8B74 - base:0xFFFA8B78 - base]
    assert image[0xFFFA4FD0 - base:0xFFFA4FD4 - base] == (0xfffcdd14).to_bytes(4, "big")
    assert image[0xFFFA4FD4 - base:0xFFFA4FD8 - base] == stock[0xFFFA4FD4 - base:0xFFFA4FD8 - base]
    (out / "hooks.txt").write_text("\n".join(listings))
    payload = (ROOT / "work/integrated-build/integrated.bin").read_bytes()
    assert image[0xcdd00:0xcdd00+len(payload)] == payload
    assert svc["__rx_data_start"] == 0x1e800 and svc["__rx_bss_end"] <= 0x1f800
    assert len(payload) == svc["__integrated_end"] - 0xfffcdd00
    report = dict(exe=str(a.exe), sha256=hashlib.sha256(a.exe.read_bytes()).hexdigest(),
                  trigger=image[0x480:0x488].decode("ascii"),
                  protected_tail_identical=True, other_images_identical=True, ui_status_revision=revision,
                  scheduler_stock=True, checked_hooks=len(hooks) + int(native_dial) + 2*swap, f_swap=swap,
                  native_dial_hook=native_dial,
                  modchip_menu=modchip,
                  payload_bytes=len(payload), receiver_ram_bytes=svc["__rx_bss_end"]-0x1e800)
    assert svc["_cfw_build_id"] == cfw_build.RECORD_AT
    build = cfw_build.decode(image[0xcdd18:0xcdd38])
    assert build and image[0xcdd18:0xcdd38] == payload[0x18:0x38], "missing build record"
    report.update(build)
    if "_link_image" in svc:
        built = ROOT / "work/integrated-build/autoload/link4flash.bin"
        module = built.read_bytes()
        offset = svc["_link_image"] - base
        assert 16 < len(module) <= 0x1448 and module[:8] == b"RMOD" + (1).to_bytes(4, "big")
        assert 0x1d010 <= int.from_bytes(module[12:16], "big") < 0x1d000 + len(module)
        assert image[offset:offset + len(module)] == module, "embedded link4 differs from loader image"
        nm = subprocess.check_output([str(OBJDUMP.with_name("rx-elf-nm")), str(built.with_suffix(".elf"))], text=True)
        msym = {p[2]: int(p[0], 16) for line in nm.splitlines() if len(p := line.split()) == 3}
        assert int.from_bytes(module[12:16], "big") == msym["_tick_ram"]
        code = built.with_suffix(".code").read_bytes()
        offset = svc["_link_code"] - base
        assert svc["_link_code"] == msym["_link_tag"] == 0xfffcdd40, "link code moved"
        assert image[offset:offset + len(code)] == code, "embedded link code differs"
        assert msym["_link_tag"] < msym["_tick"] < msym["_link_tag"] + len(code)
        report["link4_code_bytes"] = len(code)
        assert int.from_bytes(module[8:12], "big") == 0
        for name, size in (("_remote_grant", 4), ("_rin", 36), ("_link_mode", 1)):
            at = msym[name] - 0x1d000
            assert not any(module[at:at + size]), f"embedded {name} is not zero: remote input must start off"
        assert int.from_bytes(module[0x3a0:0x3a4], "big") == msym["_txrec"], "TXI4 DTC vector"
        report["link4_sha256"] = hashlib.sha256(module).hexdigest()
        report["link4_bytes"] = len(module)
    (out / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
