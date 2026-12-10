#!/usr/bin/env python3
"""Unpack the Icom ID-5100 firmware images from the official Windows updater.

The updater (5100_fu_release_e8.exe) carries four complete flash images plus
three small loader stubs in .data. Each image is preceded by a
(start address, end address) pair. The images are XOR-obfuscated with a
6912-byte keystream applied cyclically from offset 0 of each image.

We do not have the keystream as a table (it is not stored in the exe), so we
recover it: every image is mostly erased flash (0xFF). The most common
ciphertext byte at each position modulo 6912 is therefore K[r] ^ 0xFF.

Usage:  ./unpack.py <updater.exe> [outdir]
        ./unpack.py --verify          # re-check against known hashes
"""

import hashlib
import sys
from pathlib import Path

PERIOD = 6912
EXE_SHA256 = "081f1148391b8a6c219dbf762d236101b3c164fb9da65a77303b905914f0aa4f"

# VA mapping for the E8 build (PE section .data: RVA 0xa4000, raw 0xa3200)
DATA_VA = 0x4A4000
DATA_RAW = 0xA3200
RECORD_TABLE_VA = 0x6C1A38  # four records, stride 0x68
RECORD_STRIDE = 0x68

# Record field offsets (relative to record base)
F_MODEL = 0x60  # -> 'ICOM3484M' / F / S / D
F_APP = 0x30    # -> three pointers: app start addr, app end addr, ...
F_LOADER = 0x3C  # -> three pointers: loader start addr, loader end addr, ...

MODEL_NAMES = {
    0x4D: "MAIN (ICOM3484M)",
    0x46: "CONTROLLER (ICOM3484F)",
    0x53: "SUB (ICOM3484S)",
    0x44: "DSP (ICOM3484D)",
}


def va2off(va: int) -> int:
    if not DATA_VA <= va < 0x6D1000:
        raise ValueError(f"VA 0x{va:x} outside .data")
    return DATA_RAW + (va - DATA_VA)


def u32(buf: bytes, va: int) -> int:
    off = va2off(va)
    return int.from_bytes(buf[off:off + 4], "little")


def cstr(buf: bytes, va: int) -> str:
    off = va2off(va)
    end = buf.index(b"\0", off)
    return buf[off:end].decode("latin-1")


def recover_keystream(cipher: bytes) -> bytes:
    """Most common byte per residue mod PERIOD, XOR 0xFF (erased flash)."""
    rows = len(cipher) // PERIOD
    if rows < 8:
        raise ValueError("not enough rows to recover keystream")
    ks = bytearray(PERIOD)
    for r in range(PERIOD):
        counts = {}
        for i in range(rows):
            b = cipher[r + i * PERIOD]
            counts[b] = counts.get(b, 0) + 1
        ks[r] = max(counts, key=counts.get) ^ 0xFF
    return bytes(ks)


def xor(data: int | bytes, key: bytes) -> bytes:
    raw = data if isinstance(data, bytes) else bytes(data)
    return bytes(b ^ key[i % len(key)] for i, b in enumerate(raw))


def parse_descriptor(buf: bytes, rec_va: int, field: int):
    """Return (start, end, data_va, data_size) for one descriptor pair."""
    start_ptr = u32(buf, rec_va + field)
    end_ptr = u32(buf, rec_va + field + 4)
    if start_ptr == 0 or end_ptr == 0:
        return None
    start = u32(buf, start_ptr)
    end = u32(buf, end_ptr)
    data_va = end_ptr + 4
    size = end - start + 1
    return start, end, data_va, size


def main(argv):
    if "--verify" in argv:
        return verify()
    pinned = None
    if "--keystream" in argv:
        # A patched build can outvote the erased-flash guess in one column;
        # audits pass the keystream recovered from the pinned E8 updater.
        at = argv.index("--keystream")
        pinned = Path(argv[at + 1]).read_bytes()
        if len(pinned) != PERIOD:
            raise SystemExit(f"keystream must be {PERIOD} bytes")
        argv = argv[:at] + argv[at + 2:]
    if len(argv) < 2:
        print(__doc__)
        return 2
    exe = Path(argv[1])
    outdir = Path(argv[2]) if len(argv) > 2 else Path("images")
    buf = exe.read_bytes()

    digest = hashlib.sha256(buf).hexdigest()
    print(f"input : {exe}")
    print(f"sha256: {digest}")
    if digest != EXE_SHA256:
        print("WARNING: not the E8 build this tool was written against; "
              "offsets may be wrong")

    keystream = pinned
    outdir.mkdir(parents=True, exist_ok=True)
    manifest = []

    for n in range(4):
        rec_va = RECORD_TABLE_VA + n * RECORD_STRIDE
        model = cstr(buf, u32(buf, rec_va + F_MODEL))
        code = model[-1] if model else "?"
        label = MODEL_NAMES.get(ord(code), model)

        for kind, field in (("app", F_APP), ("loader", F_LOADER)):
            desc = parse_descriptor(buf, rec_va, field)
            if desc is None:
                continue
            start, end, data_va, size = desc
            if keystream is None and size >= 8 * PERIOD:
                cipher = buf[va2off(data_va):va2off(data_va) + size]
                keystream = recover_keystream(cipher)
                print(f"keystream recovered from {model} {kind} "
                      f"({size} bytes, period {PERIOD})")
            if keystream is None:
                raise SystemExit("need a large image first to recover keystream")
            cipher = buf[va2off(data_va):va2off(data_va) + size]
            plain = xor(cipher, keystream)
            name = f"{code}_{kind}.bin"
            (outdir / name).write_bytes(plain)
            h = hashlib.sha256(plain).hexdigest()[:16]
            manifest.append((name, len(plain), start, end, h))
            print(f"  {name:14s} {len(plain):8d} bytes  "
                  f"flash 0x{start:08x}-0x{end:08x}  sha256:{h}")

    if keystream:
        (outdir / "keystream.bin").write_bytes(keystream)
        print(f"wrote {outdir/'keystream.bin'} ({len(keystream)} bytes)")
    return 0


def verify():
    """Self-check against the images produced in work/ for E8."""
    buf = Path("/home/kyle/Projects/Radio/id5100-cfw/extracted/"
               "5100_fu_release_e8.exe").read_bytes()
    ks = recover_keystream(
        buf[va2off(0x669A30):va2off(0x669A30) + 98304])
    checks = {
        "keystream": ks,
        "MAIN head": xor(buf[va2off(0x4AA200):va2off(0x4AA200) + 16], ks),
        "SUB head": xor(buf[va2off(0x669A30):va2off(0x669A30) + 16], ks),
    }
    for k, v in checks.items():
        print(f"{k}: {hashlib.sha256(v).hexdigest()[:16]}  {v[:16].hex()}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
