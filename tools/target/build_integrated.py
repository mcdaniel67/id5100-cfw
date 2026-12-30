#!/usr/bin/env python3
"""Build the combined MAIN firmware updater; never opens a radio port."""
import argparse
import hashlib
import os
import subprocess
import sys
from pathlib import Path
from build_platform_hooks import hook

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import cfw_build  # noqa: E402


# MENU > APRS (notes/MENU-NATIVE.md): the top MENU list (index record 0) is
# copied into erased cave A with one more item, {1, 0x56}, which opens the
# Version screen; MAIN adopts it on APRS Settings when opened from MENU and
# relabels that cell. Screen 1's page-handler word goes through the gated
# service entry. The stock list bytes come from the image at build time.
INDEX_RECORD0 = 0xFFFA8B6C          # {count, pad[3], list ptr BE, flags}
PAGE_SLOT_MENU = 0xFFFA4FD0         # screen 1: {handler BE, class, ...}
MENU_LIST = 0xFFFFAF00
MENU_ITEM = bytes([1, 0x00, 0x56])
# MENU > Modchip (--companion, notes/MENU-NATIVE.md "Slots"): one more item
# for free stock screen 36, whose empty page record (handler 0, class 1D)
# becomes a copy of Version's: the gated platform page_entry.
MODCHIP_SCREEN = 0x24
MODCHIP_ITEM = bytes([1, 0x00, MODCHIP_SCREEN])
PAGE_TABLE = 0xFFFA4FD0             # record for screen n at PAGE_TABLE + 8 * (n - 1)
FREE_SCREEN_RECORD = bytes([0, 0, 0, 0, 0x1D, 0, 0, 0])
DIAL_SITE = 0xFFF3B6E5
DIAL_STOCK = bytes.fromhex("5b7139091c")


def menu_patches(image: bytes, menu_entry: int, page_entry: int | None = None):
    base = 0xFFF00000
    def at(address, n):
        return image[address - base:address - base + n]
    record = at(INDEX_RECORD0, 8)
    count, pointer = record[0], int.from_bytes(record[4:8], "big")
    if record != bytes([22, 0, 0, 0]) + (0xFFFBDFA3).to_bytes(4, "big"):
        raise SystemExit(f"top MENU index record is not stock: {record.hex(' ')}")
    items = at(pointer, 3 * count)
    present = [items[i:i + 3] for i in range(0, len(items), 3)]
    if MENU_ITEM in present or MODCHIP_ITEM in present:
        raise SystemExit("stock top MENU already holds the Version or screen-36 item")
    new = items + MENU_ITEM + (MODCHIP_ITEM if page_entry is not None else b"")
    if at(MENU_LIST, len(new)) != b"\xff" * len(new):
        raise SystemExit("APRS menu list area is not erased")
    slot = at(PAGE_SLOT_MENU, 4)
    if slot != (0xFFF2E062).to_bytes(4, "big"):
        raise SystemExit(f"screen 1 page handler is not stock: {slot.hex(' ')}")
    added = len(new) // 3 - count
    patches = (
        (MENU_LIST, b"\xff" * len(new), new, "payload",
         "top MENU list: the 22 stock items plus {1, 0x56} for MENU > APRS" +
         (" and {1, 0x24} for MENU > Modchip" if added == 2 else "")),
        (INDEX_RECORD0, record, bytes([count + added, 0, 0, 0]) + MENU_LIST.to_bytes(4, "big"), "payload",
         f"top MENU index record 0: {added} more item(s), list moved to the copy"),
        (PAGE_SLOT_MENU, slot, menu_entry.to_bytes(4, "big"), "handler-vector",
         "screen 1 (top MENU) page builder -> gated integrated_menu_entry; labels the APRS cell"),
    )
    if page_entry is None:
        return patches
    free = PAGE_TABLE + 8 * (MODCHIP_SCREEN - 1)
    if at(free, 8) != FREE_SCREEN_RECORD:
        raise SystemExit(f"screen 36 page record is not the free stock one: {at(free, 8).hex(' ')}")
    # Only the handler word changes; the class byte is already Version's (1D).
    return patches + (
        (free, FREE_SCREEN_RECORD[:4], page_entry.to_bytes(4, "big"), "handler-vector",
         "screen 36 (free, class 1D like Version) -> gated platform page_entry: MENU > Modchip"),
    )


def run(*args):
    subprocess.run(list(map(str, args)), cwd=ROOT, check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--trigger", default=cfw_build.FAMILY,
                    help="updater version of this MAIN family; builds are told apart by the build record")
    ap.add_argument("--final", action="store_true", help="name the release without ' test' (needs a clean tree)")
    ap.add_argument("--dmr-capture", action="store_true",
                    help="bench only, append side A receive-only DMR recorder")
    ap.add_argument("--f-layout", action="store_true",
                    help="experimental persistent multi-key picker, includes --f-swap")
    ap.add_argument("--f-swap", action="store_true",
                    help="experimental F-1..3 APRS swap with stock mode filtering")
    ap.add_argument("--home-key-trial", action="store_true",
                    help="enable experimental APRS Home key selection on F-1 through F-3")
    ap.add_argument("--companion", action="store_true",
                    help="XIAO link module (starts quiet, remote input off until granted), phone KISS TNC "
                         "and MENU > Modchip, whose label needs head 1.28; without it, a standalone build "
                         "leaves SCI4 alone")
    ap.add_argument("--manifest", type=Path, default=ROOT / "work/platform-integrated/main.toml")
    ap.add_argument("--repeater-csv", type=Path, help="private Icom-format PNW repeater directory")
    ap.add_argument("--memory-file", type=Path, help="owner RT Systems ID-5100 receive labels")
    ap.add_argument("--aprs-bank", type=Path, help="optional APRS memory-bank CSV (RX only)")
    ap.add_argument("--reuse-generated", action="store_true",
                    help="link the memory-label and PNW includes already in work/integrated-build "
                         "(as 1.83 reused 1.82's) instead of regenerating them from private files")
    a = ap.parse_args()
    if len(a.trigger.encode("ascii")) != 8:
        ap.error("trigger must be eight ASCII bytes")
    release, commit = cfw_build.from_git(a.final)
    a.f_swap = a.f_swap or a.f_layout
    defines = ["-DAPRS_HOME_KEY_TRIAL"] if a.home_key_trial or a.f_swap else []
    if a.dmr_capture:
        if a.final or a.aprs_bank:
            ap.error("--dmr-capture requires a bench build with the standard channel list")
        defines.append("-DDMR_CAPTURE")
    if a.f_swap:
        if a.final:
            ap.error("--f-swap is bench only")
        defines.append("-DAPRS_F_SWAP")
        if a.f_layout:
            defines.append("-DAPRS_F_LAYOUT")
    if a.reuse_generated:
        folder = ROOT / "work/integrated-build"
        missing = [n for n in ("memory_names.inc", "pnw_records.inc") if not (folder / n).is_file()]
        if missing or a.memory_file or a.repeater_csv:
            ap.error("--reuse-generated needs work/integrated-build/{memory_names,pnw_records}.inc "
                     "and excludes --memory-file/--repeater-csv")
        defines.extend(["-DAPRS_MEMORY_NAMES", "-DAPRS_PNW_DIRECTORY", "-I../../work/integrated-build"])
    if a.companion:
        defines.append("-DCOMPANION")
    if a.aprs_bank:
        from aprs_bank import generate as generate_bank
        if generate_bank(a.aprs_bank, ROOT / "work/integrated-build/aprs_bank.inc"):
            defines.extend(["-DAPRS_BANK", "-I../../work/integrated-build"])
    if a.memory_file:
        from pnw_directory import generate_memories
        folder = ROOT / "work/integrated-build"
        folder.mkdir(parents=True, exist_ok=True)
        generate_memories(a.memory_file, folder / "memory_names.inc")
        defines.extend(["-DAPRS_MEMORY_NAMES", "-I../../work/integrated-build"])
    if a.repeater_csv:
        from pnw_directory import generate
        folder = ROOT / "work/integrated-build"
        folder.mkdir(parents=True, exist_ok=True)
        generate(a.repeater_csv, folder / "pnw_records.inc")
        defines.extend(["-DAPRS_PNW_DIRECTORY", "-I../../work/integrated-build"])
    run("make", "-B", "-C", "target/service", "-f", "firmware.mk", "EXTRA_CPPFLAGS=" + " ".join(defines),
        f"CFW_RELEASE={release}", f"CFW_COMMIT={commit}", "all")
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
        stock = (ROOT / "work/images/M_app.bin").read_bytes()
        page_entry = None
        if a.companion:
            plat = {p[2]: int(p[0], 16) for line in
                    (ROOT / "work/platform-integrated/platform.syms").read_text().splitlines()
                    if len(p := line.split()) == 3}
            page_entry = plat["_page_entry"]
        for address, expected, value, role, reason in menu_patches(stock, syms["_integrated_menu_entry"], page_entry):
            out.write(f'''\n[[patch]]
image = "M_app"
at = "0x{address:08x}"
expect = "{expected.hex(' ')}"
replace = "{value.hex(' ')}"
role = "{role}"
reason = "{reason}"
''')
        if a.f_swap:
            if hashlib.sha256(stock).hexdigest() != "c69ea05a03ff9fad80c96e3259d877d8f4127afbaf9e8d85071124e53f1b4c9e":
                raise SystemExit("unqualified F-list source image")
            for site, before, symbol in ((0xfff39bc5, "ef717f8f", "_f_home_row"),
                                         (0xfff41e86, "66537f8f", "_f_list_row")):
                addr, old, new = hook(stock, symbol, site, bytes.fromhex(before), syms[symbol])
                out.write(f'\n[[patch]]\nimage = "M_app"\nat = "0x{addr:08x}"\n'
                          f'expect = "{old.hex(" ")}"\nreplace = "{new.hex(" ")}"\n'
                          'role = "code-hook"\ndisplaced_in_payload = false\n'
                          'reason = "exchange F keys before stock mode filtering"\n')
        address, expected, value = hook(stock, "APRS dial", DIAL_SITE, DIAL_STOCK,
                                        syms["_aprs_dial_entry"])
        out.write(f'\n[[patch]]\nimage = "M_app"\nat = "0x{address:08x}"\n'
                  f'expect = "{expected.hex(" ")}"\nreplace = "{value.hex(" ")}"\n'
                  'role = "code-hook"\ndisplaced_in_payload = false\n'
                  'reason = "stock dial tune call uses a gated APRS hook with stock argument replay"\n')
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
    stem = ROOT / "work/patcher" / ("platform-integrated-" + commit.replace("+", "-dirty"))
    run(sys.executable, "tools/patcher.py", "build", "extracted/5100_fu_release_e8.exe", manifest,
        "-o", str(stem) + ".exe", "--report", str(stem) + ".json")


if __name__ == "__main__":
    main()
