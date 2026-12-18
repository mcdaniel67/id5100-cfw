"""Package a freshly built link module (link4) for the MAIN startup profile."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import dbg

BASE = 0x1D000
LIMIT = 0x1E448   # link4's transmit buffer starts here (link4.ld, notes/LINK.md)


def generate(image, symbols, rom=None):
    """C include for link_start.h. Refuses anything that would not start quiet:
    a nonzero mode byte, or remote input that is not off in the image itself."""
    page, tick = dbg.check_module(image, BASE, {"mod": (BASE, LIMIT)})
    expected = 0
    if rom is not None:
        expected = symbols["_app_page"]
        if not expected or not rom or len(rom) % 4 or len(rom) > 0x2400:
            raise ValueError("invalid launcher")
        for name in ("_link_tick", "_panel_page"):
            if not 0xfffcdd18 <= symbols[name] < 0xfffcdd18 + len(rom):
                raise ValueError("launcher target outside ROM")
    if page != expected or tick != symbols["_tick"] or not tick or len(image) % 4 or image[:8] != b"RMOD\0\0\0\1":
        raise ValueError("expected an RMOD v1 matching the ELF")
    mode = symbols["_link_mode"] - BASE
    if not 16 <= mode < len(image) or image[mode]:
        raise ValueError("expected a quiet link module")
    # Remote input must start off: no pending grant and no active state. The
    # debug cable grants it later (tools/link0.py remote-auth).
    for name, size in (("_remote_grant", 4), ("_rin", 36)):
        if name in symbols:
            at = symbols[name] - BASE
            if not 16 <= at <= len(image) - size or any(image[at:at + size]):
                raise ValueError(f"{name} is not zero in the image")
    lines = [f"#define LINK_PROBE_OFFSET {mode}u", "static const uint8_t link_image[] = {"]
    for i in range(0, len(image), 16):
        lines.append("    " + ",".join(f"0x{x:02x}" for x in image[i:i+16]) + ",")
    lines.append("};")
    if rom is not None:
        lines.append('static const uint8_t launcher_rom[] __attribute__((used,aligned(4),section(".launcher"))) = {')
        # Already in physical byte order. Compensate for the second RX
        # word reversal when .launcher is folded into integrated .text.
        rom = b"".join(rom[i:i+4][::-1] for i in range(0, len(rom), 4))
        for i in range(0, len(rom), 16):
            lines.append("    " + ",".join(f"0x{x:02x}" for x in rom[i:i+16]) + ",")
        lines.append("};")
    return "\n".join(lines + [""])


if __name__ == "__main__":
    nm, path, output = sys.argv[1:]
    binary = Path(path)
    listing = subprocess.check_output([nm, binary.with_suffix(".elf")], text=True)
    symbols = {name: int(addr, 16) for addr, _, name in
               (line.split() for line in listing.splitlines() if len(line.split()) == 3)}
    rom = binary.with_suffix(".rom").read_bytes() if binary.stem == "launcher" else None
    Path(output).write_text(generate(binary.read_bytes(), symbols, rom))
