"""Package a freshly built link module (link4) for the MAIN startup profile."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import dbg

BASE = 0x1D000
CODE = 0xFFFCDD40  # integrated.ld .linkcode
LIMIT = 0x1E448   # link4's transmit buffer starts here (link4.ld, notes/LINK.md)


def generate(image, symbols, code=b""):
    """C include for link_start.h. Refuses anything that would not start quiet:
    a nonzero mode byte, or remote input that is not off in the image itself."""
    hook = symbols["_tick_ram" if code else "_tick"]   # flash code: RAM holds only an entry
    if code and (symbols["_link_tag"] != CODE or not CODE < symbols["_tick"] < CODE + len(code) or len(code) % 4):
        raise ValueError("flash code is not linked for its slot")
    page, tick = dbg.check_module(image, BASE, {"mod": (BASE, LIMIT)})
    if page or tick != hook or not tick or len(image) % 4 or image[:8] != b"RMOD\0\0\0\1":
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
    if code:
        lines.append('__attribute__((section(".linkcode"), used)) static const uint8_t link_code[] = {')
        lines += ["    " + ",".join(f"0x{x:02x}" for x in code[i:i+16]) + "," for i in range(0, len(code), 16)]
        lines.append("};")
    return "\n".join(lines + [""])


if __name__ == "__main__":
    nm, path, output = sys.argv[1:]
    binary = Path(path)
    listing = subprocess.check_output([nm, binary.with_suffix(".elf")], text=True)
    symbols = {name: int(addr, 16) for addr, _, name in
               (line.split() for line in listing.splitlines() if len(line.split()) == 3)}
    Path(output).write_text(generate(binary.read_bytes(), symbols, binary.with_suffix(".code").read_bytes()))
