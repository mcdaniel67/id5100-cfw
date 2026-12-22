#!/usr/bin/env python3
"""Pack the head title or layout renderer with its matching MAIN image."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import patcher

BASE = 0x08000000
HOOK = 0x0803EA3C
CAVE = 0x08084C58
PAINTER = 0x08048CBE
PANEL_VECTOR = 0x0804C4E0
STOCK_PAGE = 0x0803E9E9
HOME_VECTORS = tuple(0x0804C430 + 8 * index for index in range(4))  # classes 1-4
STOCK_HOME = 0x08038A79
VERSION = 0x08084C04
RUNTIME_VERSION = 0x080325EC
RUNTIME_VERSION_STOCK = bytes.fromhex("31 20 8d f8 10 00 04 a8 32 21 41 70 31 21 81 70 30 21 c1 70 01 71 41 71")
ORIGINAL_CALL = bytes.fromhex("0a f0 3f f9")
TRAILER = 0xBF000
STOCK = ROOT / "extracted/5100_fu_release_e8.exe"
# MENU > APRS label (notes/MENU-NATIVE.md): MAIN points the APRS cell of the
# top MENU at label row 1 (stock: blank, all four strings ""). Row records
# are 20 bytes: flags, English upper, English mixed (leading icon byte),
# Japanese upper, Japanese mixed. Icon 0x0D is the stock GPS icon.
LABEL_TABLE = 0x0807B7F0
LABEL_ROW = 1
LABEL_ROW_STOCK = bytes.fromhex("00 01 01 00") + bytes.fromhex("48 9f 07 08") * 4
# One string serves both columns: mixed is "\x0dAPRS" (GPS icon, text),
# upper is the same bytes from +1. Six bytes at the very end of the cave.
LABEL_STRINGS = 0x08084FFA
LABEL_TEXT = b"\x0dAPRS\0"


def menu_label_entries():
    upper, mixed = LABEL_STRINGS + 1, LABEL_STRINGS
    row = bytes.fromhex("01 01 01 00") + b"".join(a.to_bytes(4, "little") for a in (upper, mixed, upper, mixed))
    return ((LABEL_TABLE + 20 * LABEL_ROW, LABEL_ROW_STOCK, row, "payload", "menu label row 1 -> APRS (top MENU entry)"),
            (LABEL_STRINGS, b"\xff" * len(LABEL_TEXT), LABEL_TEXT, "payload", "APRS menu label strings"))


def command(*args):
    return subprocess.check_output([str(arg) for arg in args], text=True, cwd=ROOT)


def assemble(directory, panel, adl=False):
    elf = directory / "aprs-title.elf"
    sources = []
    if panel:
        sources = ["-Wl,-u,aprs_panel_paint", ROOT / "target/ui/head_panel.c", ROOT / "target/ui/aprs_head_draw.c"]
    if adl:
        sources = ["-Wl,-u,adl_panel_paint,-u,adl_home_paint", ROOT / "target/ui/head_adl.c"]
    command("arm-none-eabi-gcc", "-mcpu=cortex-m3", "-mthumb", "-nostdlib", "-Os", "-ffreestanding",
            "-fno-builtin", "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra", "-Werror",
            "-Wl,--gc-sections,-u,title_hook",
            "-Wl,-e,aprs_title", f"-Wl,-Ttext={CAVE:#x},--section-start=.head_hook={HOOK:#x}",
            f"-Wl,--defsym=stock_title={PAINTER:#x}", ROOT / "target/ui/aprs_head_title.S", *sources, "-o", elf)
    listing = command("arm-none-eabi-objdump", "-d", elf)
    (directory / "head-hooks.txt").write_text(listing)
    if not (re.search(rf"{HOOK:x}:.*\bbl\s+{CAVE:x}\b", listing) and
            re.search(rf"\bb\.w\s+{PAINTER:x}\b", listing)):
        raise ValueError("controller hook or stock tail branch did not assemble as expected")
    result = []
    for sections, name in ((("-j", ".head_hook"), "head-hook"), (("-j", ".text", "-j", ".rodata"), "head-title")):
        binary = directory / f"{name}.bin"
        command("arm-none-eabi-objcopy", "-O", "binary", *sections, elf, binary)
        result.append(binary.read_bytes())
    hook, shim = result
    if len(hook) != len(ORIGINAL_CALL) or not 0 < len(shim) <= 0x08085000 - CAVE:
        raise ValueError("controller hook or shim extends beyond its verified bounds")
    def linked(name):
        match = re.search(rf"^([0-9a-f]+) <{name}>:", listing, re.MULTILINE)
        if not match or not CAVE <= int(match[1], 16) < CAVE + len(shim):
            raise ValueError(f"head callback {name} was not linked into the audited payload")
        return int(match[1], 16) | 1

    target = None
    if panel:
        target = linked("aprs_panel_paint")
    if adl:
        target = (linked("adl_panel_paint"), linked("adl_home_paint"))
    return hook, shim, target


# Top-MENU slots (head 1.28, target/ui/menu_slots.h): three stock-blank label
# rows whose four string pointers aim into the head's published copy of the
# display block, where MAIN writes each slot's text while the top MENU shows.
# Data only: no head code changes.
def menu_slots():
    text = (ROOT / "target/ui/menu_slots.h").read_text()
    value = {m[1]: int(m[2], 0) for m in re.finditer(r"#define (MENU_SLOT_\w+) (0x[0-9a-f]+|\d+)u", text)}
    rows = [value[f"MENU_SLOT_ROW{k}"] for k in range(value["MENU_SLOT_COUNT"])]
    return rows, value


def menu_slot_entries():
    rows, v = menu_slots()
    entries = []
    for k, row in enumerate(rows):
        upper = v["MENU_SLOT_HEAD_BLOCK"] + v["MENU_SLOT_OFFSET"] + k * v["MENU_SLOT_BYTES"]
        mixed = upper + v["MENU_SLOT_TEXT"]
        record = bytes.fromhex("01 01 01 00") + b"".join(a.to_bytes(4, "little") for a in (upper, mixed, upper, mixed))
        entries.append((LABEL_TABLE + 20 * row, LABEL_ROW_STOCK, record, "payload",
                        f"menu label row {row} -> MENU slot {k} text in the display block"))
    return tuple(entries)


# Framebuffer mode (head 1.30, target/ui/head_fb.S, notes/HEAD-UI.md):
# FBZ-coded frames at link offsets 0x1000..0x23FF update the head
# framebuffer; while MAIN's block has 0xFB at +0x43F the display task only
# pushes it. Two hooks plus 120 bytes in the cave between the draw-list shim
# and the label strings.
FB_CODE = 0x08084F7E                    # 2 erased bytes after the shim: the patcher wants separate runs
FB_RX_HOOK, FB_RX_STOCK = 0x08032060, bytes.fromhex("40 f2 44 41")        # movw r1, #0x444
FB_REDRAW_HOOK, FB_REDRAW_STOCK = 0x08031116, bytes.fromhex("00 f0 6f fb")  # bl 080317F8
FB_PUSH, FB_DISPLAY = 0x08031362, 0x080317F8


def assemble_fb(directory):
    """Return (rx hook, redraw hook, code, fb_redraw address) and check the listing."""
    elf = directory / "head-fb.elf"
    command("arm-none-eabi-gcc", "-mcpu=cortex-m3", "-mthumb", "-nostdlib",
            f"-Wl,-Ttext={FB_CODE:#x},--section-start=.fb_rx_hook={FB_RX_HOOK:#x}",
            f"-Wl,--section-start=.fb_redraw_hook={FB_REDRAW_HOOK:#x},-e,fb_rx",
            f"-Wl,--defsym=stock_push={FB_PUSH:#x},--defsym=stock_display={FB_DISPLAY:#x}",
            ROOT / "target/ui/head_fb.S", "-o", elf)
    listing = command("arm-none-eabi-objdump", "-d", elf)
    (directory / "head-fb.txt").write_text(listing)
    parts = []
    for section in (".fb_rx_hook", ".fb_redraw_hook", ".text"):
        binary = directory / f"head-fb{section.replace('.', '-')}.bin"
        command("arm-none-eabi-objcopy", "-O", "binary", "-j", section, elf, binary)
        parts.append(binary.read_bytes())
    rx, redraw, code = parts
    symbol = {m[2]: int(m[1], 16) for m in re.finditer(r"^([0-9a-f]+) <(\w+)>:", listing, re.MULTILINE)}
    if not (len(rx) == len(redraw) == 4 and symbol.get("fb_rx") == FB_CODE and
            re.search(rf"{FB_RX_HOOK:x}:.*\bbl\s+{FB_CODE:x} <fb_rx>", listing) and
            re.search(rf"{FB_REDRAW_HOOK:x}:.*\bbl\s+{symbol.get('fb_redraw', 0):x} <fb_redraw>", listing) and
            re.search(rf"\bb\.w\s+{FB_PUSH:x}\b", listing) and
            re.search(rf"\bb\.w\s+{FB_DISPLAY:x}\b", listing)):
        raise ValueError("framebuffer hooks did not assemble as expected")
    if FB_CODE + len(code) > LABEL_STRINGS:
        raise ValueError("framebuffer code reaches the menu label strings")
    return rx, redraw, code, symbol["fb_redraw"]


def fb_entries(directory, shim):
    if CAVE + len(shim) > FB_CODE:
        raise ValueError("draw-list shim reaches the framebuffer code")
    rx, redraw, code, _entry = assemble_fb(directory)
    return ((FB_RX_HOOK, FB_RX_STOCK, rx, "payload", "framebuffer window in the USART3 receiver bound check"),
            (FB_REDRAW_HOOK, FB_REDRAW_STOCK, redraw, "payload", "display task: push only while block +0x43F is 0xFB"),
            (FB_CODE, b"\xff" * len(code), code, "payload", "framebuffer mode code after the draw-list shim"))


# Start-up logo (`--splash`). The stock painter 0803E288 draws one image record
# {u16 width, u16 pages, u32 pixels} at (116, 29); 0803E2B6 draws the model name
# under it. Both serve the start-up screen (080317F8) and class 22 (0803E30C),
# whose text begins at row 105. The logo and three model-name bitmaps are one
# 944-byte run that nothing else points into (searched the whole image).
SPLASH_AT, SPLASH_END, SPLASH_TEXT_ROW = 0x08067814, 0x08067BC4, 105
SPLASH_LITERAL, SPLASH_RECORD = 0x0803ECEC, 0x080679B0
SPLASH_X, SPLASH_Y, SPLASH_MODEL = 0x0803E292, 0x0803E298, 0x0803E2B6


def read_pbm(path):
    """Plain PBM -> (width, height, column bytes: one byte = 8 rows, low bit on top)."""
    words = re.sub(r"#.*", "", path.read_text()).split()
    if words[:1] != ["P1"]:
        raise ValueError("splash must be a plain PBM (P1)")
    width, height, bits = int(words[1]), int(words[2]), "".join(words[3:])
    if len(bits) != width * height or set(bits) - set("01") or height % 8 or not width:
        raise ValueError("splash needs whole 8-row pages and one digit per pixel")
    return width, height, bytes(
        sum((bits[(page * 8 + row) * width + x] == "1") << row for row in range(8))
        for page in range(height // 8) for x in range(width))


def splash_entries(path, stock_head):
    width, height, pixels = read_pbm(path)
    x, y = (320 - width) // 2, (SPLASH_TEXT_ROW - 2 - height) // 2
    data = width.to_bytes(2, "little") + (height // 8).to_bytes(2, "little") + \
        (SPLASH_AT + 8).to_bytes(4, "little") + pixels
    if SPLASH_AT + len(data) > SPLASH_END or not 0 <= x < 256 or y < 0:
        raise ValueError(f"splash is limited to {SPLASH_END - SPLASH_AT - 8} bytes above row {SPLASH_TEXT_ROW - 2}")
    old = stock_head[SPLASH_AT - BASE:SPLASH_AT - BASE + len(data)]
    return ((SPLASH_X, bytes.fromhex("74 20"), bytes((x, 0x20)), "payload", "splash column"),
            (SPLASH_Y, bytes.fromhex("1d 20"), bytes((y, 0x20)), "payload", "splash row"),
            (SPLASH_MODEL, bytes.fromhex("00 b5"), bytes.fromhex("70 47"), "payload", "no model name under the splash"),
            (SPLASH_LITERAL, SPLASH_RECORD.to_bytes(4, "little"), SPLASH_AT.to_bytes(4, "little"),
             "payload", "splash image record"),
            (SPLASH_AT, old, data, "payload", "splash image over the stock logo and model names"))


def extract(path):
    raw, build, official = patcher.load_artifact(path)
    return patcher.extract(raw, build, verify_hashes=official)


def build(main_artifact, main_manifest, output, trigger, panel=False, adl=False, slots=False, fb=False,
          splash=None):
    if main_artifact.resolve() == output.resolve():
        raise ValueError("choose a different path for the combined image")
    if panel and adl:
        raise ValueError("choose either the 1.25 panel painter or the draw-list executor")
    output.parent.mkdir(parents=True, exist_ok=True)
    hook, shim, target = assemble(output.parent, panel, adl)
    if not re.fullmatch(r"[0-9]\.[0-9]{2}-000", trigger):
        raise ValueError("head version must have the stock regional suffix -000")
    runtime = bytearray(RUNTIME_VERSION_STOCK)
    runtime[0], runtime[8], runtime[12] = (ord(trigger[index]) for index in (0, 2, 3))
    manifest = main_manifest.with_name(output.stem + ".toml")
    entries = ((HOOK, ORIGINAL_CALL, hook, "payload", "call the APRS title shim"),
               (CAVE, b"\xff" * len(shim), shim, "payload", "head rendering in verified controller cave"),
               (VERSION, b"1.21-000", trigger.encode("ascii"), "install-trigger", "controller updater version"),
               (RUNTIME_VERSION, RUNTIME_VERSION_STOCK, bytes(runtime), "payload", "controller startup serial version"))
    if panel:
        entries += ((PANEL_VECTOR, STOCK_PAGE.to_bytes(4, "little"), target.to_bytes(4, "little"),
                     "payload", "use shared layout renderer for tagged Version pages"),)
    if adl:
        panel_paint, home_paint = target
        entries += ((PANEL_VECTOR, STOCK_PAGE.to_bytes(4, "little"), panel_paint.to_bytes(4, "little"),
                     "payload", "draw-list executor after the stock Version painter"),)
        entries += tuple((vector, STOCK_HOME.to_bytes(4, "little"), home_paint.to_bytes(4, "little"),
                          "payload", f"draw-list executor after the stock home painter (class {index + 1})")
                         for index, vector in enumerate(HOME_VECTORS))
        if CAVE + len(shim) > LABEL_STRINGS:
            raise ValueError("head cave code reaches the menu label strings")
        entries += menu_label_entries()
    if slots:
        if not adl:
            raise ValueError("menu slots ship with the draw-list head")
        entries += menu_slot_entries()
    if fb:
        if not adl:
            raise ValueError("framebuffer mode ships with the draw-list head")
        entries += fb_entries(output.parent, shim)
    if splash:
        entries += splash_entries(splash, extract(STOCK).plaintext["F_app"])
    with manifest.open("w") as file:
        file.write(main_manifest.read_text())
        for address, stock, replacement, role, reason in entries:
            file.write(f'''\n[[patch]]
image = "F_app"
at = "{address:#010x}"
expect = "{stock.hex(' ')}"
replace = "{replacement.hex(' ')}"
role = "{role}"
reason = "{reason}"
''')

    (output.parent / "head-install-check.json").write_text(command(
        sys.executable, ROOT / "tools/patcher.py", "install-check", STOCK, manifest))
    # Compare the independently unpacked release to both of its inputs.
    before = extract(main_artifact)
    stock = extract(STOCK)
    with TemporaryDirectory(dir=output.parent) as directory:
        candidate = Path(directory) / output.name
        report = patcher.build_artifact(STOCK, manifest, candidate)
        head = audit(before, stock, extract(candidate), entries)
        candidate.replace(output)

    report["output"]["path"] = str(output)
    output.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n")
    (output.parent / "candidate-head.bin").write_bytes(head)
    (output.parent / "head-diff.json").write_text(json.dumps({
        "unchanged_images": sorted(name for name in before.plaintext if name != "F_app"),
        "head_boot_and_trailer_identical": True,
        "head_patches": [{"address": hex(address), "size": len(replacement), "reason": reason}
                         for address, _old, replacement, _role, reason in entries],
        "sha256": patcher.sha256(output.read_bytes()),
    }, indent=2) + "\n")


def audit(before, stock, after, entries):
    for name, body in before.plaintext.items():
        if name != "F_app" and body != after.plaintext[name]:
            raise ValueError(f"combined release changed unrelated image {name}")
    if before.plaintext["F_app"] != stock.plaintext["F_app"]:
        raise ValueError("MAIN input must contain the stock controller")
    head = after.plaintext["F_app"]
    expected = bytearray(stock.plaintext["F_app"])
    for address, _old, replacement, _role, _reason in entries:
        offset = address - BASE
        expected[offset:offset + len(replacement)] = replacement
    stock_head = stock.plaintext["F_app"]
    if (head != expected or head[:0x4000] != stock_head[:0x4000] or
            head[TRAILER:] != stock_head[TRAILER:]):
        raise ValueError("controller differs outside the audited patch, or recovery data changed")
    return head


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("main_artifact", type=Path)
    parser.add_argument("main_manifest", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--head-trigger", required=True)
    parser.add_argument("--panel", action="store_true", help="add dashboard, list, detail and editor rendering")
    parser.add_argument("--adl", action="store_true",
                        help="draw-list executor for the Version panel and the home APRS side")
    parser.add_argument("--menu-slots", action="store_true",
                        help="head 1.28: three top-MENU label rows named by MAIN (MENU > Modchip)")
    parser.add_argument("--fb", action="store_true",
                        help="framebuffer mode: FBZ frames at link offsets 0x1000..0x23FF, 0xFB at block +0x43F")
    parser.add_argument("--splash", type=Path, help="start-up logo from a plain PBM, e.g. target/ui/splash.pbm")
    args = parser.parse_args()
    build(args.main_artifact.resolve(), args.main_manifest.resolve(), args.output.resolve(), args.head_trigger,
          args.panel, args.adl, args.menu_slots, args.fb, args.splash)


if __name__ == "__main__":
    main()
