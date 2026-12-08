#!/usr/bin/env python3
"""Read-only verification of recovery flash reads (ID-5100 MAIN / CONTROLLER).

Before a dump is trusted as a recovery baseline, prove four things offline:

1. every read has the *expected* region size for the device it claims to be;
2. duplicate reads of the same region hash independently and agree
   byte-for-byte — the actual integrity claim behind "read it twice";
3. where a read differs from the official extracted firmware, the differing
   *address ranges* are reported so each difference can be explained, without
   copying vendor bytes into anything this tool writes;
4. the option/security metadata that decides whether a bench read or restore is
   even possible is recorded in a manifest.

This tool never opens a device, never writes flash and never invokes a
debugger. It reads local files, and its outputs (stdout and the optional JSON
manifest) contain paths, sizes, hashes, offsets, lengths and derived verdicts —
no firmware byte content.

Region facts (sources in notes/BOOT-BLOCK.md):

* MAIN — Renesas RX610 `R5F56106WNBG`, 1 MB user flash at
  `0xFFF00000..0xFFFFFFFF`; the E8 updater addresses the same window as
  `0x00F00000..0x00FFFFFF`.
* CONTROLLER — STM32F101VFT6, flash at `0x08000000`, 768 KB. The updater's used
  window ends at `0x080BF81F`, so either the used-window length (`0xBF820`) or
  the full flash length (`0xC0000`) is accepted.

Exit codes: 0 = verified, 1 = verification failed, 2 = input refused / usage.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
import time
from dataclasses import dataclass
from pathlib import Path

TOOL = "tools/recovery/verify_dump.py"
SCHEMA = "id5100-recovery-dump/1"
CHUNK = 1 << 20
MAX_RANGES = 64
REPO = Path(__file__).resolve().parents[2]


def image_dir() -> Path:
    """Where the official extracted images live (overridable for tests/CI)."""
    return Path(os.environ.get("ID5100_IMAGE_DIR", REPO / "work" / "images"))


@dataclass(frozen=True)
class Device:
    key: str
    name: str
    base: int
    sizes: tuple[int, ...]
    official_name: str
    metadata: str


DEVICES = {
    "main": Device(
        key="main",
        name="MAIN RX610 (IC300, R5F56106WNBG)",
        base=0xFFF00000,
        sizes=(0x100000,),
        official_name="M_app.bin",
        metadata="rx610",
    ),
    "controller": Device(
        key="controller",
        name="CONTROLLER STM32F101VFT6 (IC2)",
        base=0x08000000,
        sizes=(0xBF820, 0xC0000),
        official_name="F_app.bin",
        metadata="stm32f1",
    ),
}

# RX610 ROM security words, absolute device addresses (RX610 manual §26.12,
# §26.13). MAIN runs in big-endian data mode, so these words are read big-endian.
RX_ROM_CODE_ADDR = 0xFFFFFF9C
RX_CONTROL_CODE_ADDR = 0xFFFFFFA0
RX_ID_CODE_ADDR = 0xFFFFFFA1
RX_ID_CODE_LEN = 15

# STM32F101xF XL-density option bytes (ST PM0068 Tables 3–5).
# Each little-endian halfword holds the value followed by its complement.
STM32_OPTION_ADDR = 0x1FFFF800
STM32_RDP_KEY = 0xA5
STM32_OPTION_NAMES = ("rdp", "user", "data0", "data1", "wrp0", "wrp1", "wrp2", "wrp3")


class Refused(Exception):
    """Input is missing, unusable or ambiguous: no verdict can be produced."""


def hexaddr(dev: Device, offset: int) -> str:
    return f"0x{dev.base + offset:08X}"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(CHUNK), b""):
            h.update(chunk)
    return h.hexdigest()


def fill_summary(buf: bytes) -> dict:
    total = len(buf)
    zeros = buf.count(0x00)
    ones = buf.count(0xFF)
    return {
        "size": total,
        "all_00": zeros == total,
        "all_ff": ones == total,
        "byte_00": zeros,
        "byte_ff": ones,
    }


def scan_ranges(dump: bytes, other: bytes, limit: int = MAX_RANGES):
    """Return (diff_byte_count, [(start, length)], truncated).

    One streaming pass: memory stays O(ranges), not O(differences).
    """
    if len(dump) != len(other):
        raise Refused("internal: range scan of unequal buffers")
    count = 0
    ranges: list[tuple[int, int]] = []
    truncated = False
    cur_start = -1
    cur_len = 0
    for i, (a, b) in enumerate(zip(dump, other)):
        if a == b:
            if cur_len:
                if len(ranges) < limit:
                    ranges.append((cur_start, cur_len))
                else:
                    truncated = True
                cur_len = 0
            continue
        count += 1
        if cur_len and i == cur_start + cur_len:
            cur_len += 1
        else:
            if cur_len:
                if len(ranges) < limit:
                    ranges.append((cur_start, cur_len))
                else:
                    truncated = True
            cur_start, cur_len = i, 1
    if cur_len:
        if len(ranges) < limit:
            ranges.append((cur_start, cur_len))
        else:
            truncated = True
    return count, ranges, truncated


def classify(dump: bytes, start: int, length: int) -> str:
    window = dump[start:start + length]
    if window.count(0xFF) == len(window):
        return "erased-in-dump"
    if window.count(0x00) == len(window):
        return "zero-in-dump"
    return "content-differs"


def range_report(dev: Device, dump: bytes, other: bytes) -> dict:
    count, ranges, truncated = scan_ranges(dump, other)
    return {
        "diff_bytes": count,
        "range_count": len(ranges) + (1 if truncated else 0),
        "ranges": [
            {
                "start": hexaddr(dev, s),
                "start_offset": s,
                "length": n,
                "class": classify(dump, s, n),
            }
            for s, n in ranges
        ],
        "ranges_truncated": truncated,
    }


def peek(dev: Device, dump: bytes, addr: int, length: int) -> bytes:
    if not (dev.base <= addr and addr + length <= dev.base + len(dump)):
        raise Refused(
            f"{dev.name}: metadata address 0x{addr:08X} (+{length}) is outside "
            f"the read region 0x{dev.base:08X}..0x{dev.base + len(dump) - 1:08X}"
        )
    off = addr - dev.base
    return dump[off:off + length]


def rx610_metadata(dev: Device, dump: bytes) -> dict:
    rom = int.from_bytes(peek(dev, dump, RX_ROM_CODE_ADDR, 4), "big")
    if rom == 0:
        rom_state, reading_prohibited = "enabled-1", True
    elif rom == 1:
        rom_state, reading_prohibited = "enabled-2", True
    else:
        rom_state, reading_prohibited = "disabled", False

    ctrl = peek(dev, dump, RX_CONTROL_CODE_ADDR, 1)[0]
    if ctrl == 0x45:
        id_state, id_method = "enabled", "1"
    elif ctrl == 0x52:
        id_state, id_method = "enabled", "2"
    else:
        id_state, id_method = "disabled", None

    idcode = peek(dev, dump, RX_ID_CODE_ADDR, RX_ID_CODE_LEN)
    return {
        "endianness": "big",
        "rom_code": {
            "address": f"0x{RX_ROM_CODE_ADDR:08X}",
            "value": f"0x{rom:08X}",
            "state": rom_state,
            "reading_from_user_mat_prohibited": reading_prohibited,
            "source": "RX610 manual 26.12, Table 26.19",
        },
        "id_protection": {
            "address": f"0x{RX_CONTROL_CODE_ADDR:08X}",
            "control_code": f"0x{ctrl:02X}",
            "state": id_state,
            "method": id_method,
            "id_code_length": RX_ID_CODE_LEN,
            "id_code_sha256": hashlib.sha256(idcode).hexdigest(),
            "id_code_bytes_not_ff": sum(1 for b in idcode if b != 0xFF),
            "id_code_value_included": False,
            "source": "RX610 manual 26.13, Table 26.11",
        },
        "notes": [
            "The 15 ID-code bytes are deliberately not reproduced; read them "
            "from the image at 0xFFFFFFA1..0xFFFFFFAF if the bench needs them.",
        ],
    }


def stm32_options(path: Path | None) -> dict:
    if path is None:
        return {
            "provided": False,
            "note": "no option-byte read supplied; RDP/WRP state unverified",
        }
    raw = path.read_bytes()
    size = len(raw)
    if size not in (2, 16):
        raise Refused(
            f"option-byte read {path} has {size} bytes; the STM32F101 option "
            f"block is 16 bytes from 0x{STM32_OPTION_ADDR:08X} "
            "(2 bytes = RDP and its complement)"
        )
    values = dict(zip(STM32_OPTION_NAMES, raw[::2]))
    complements = dict(zip(STM32_OPTION_NAMES, raw[1::2]))
    errors = [name for name, value in values.items()
              if (value, complements[name]) != (0xFF, 0xFF)
              and complements[name] != (0xFF ^ value)]
    rdp = values["rdp"]
    read_allowed = rdp == STM32_RDP_KEY and "rdp" not in errors
    out = {
        "provided": True,
        "path": str(path),
        "size": size,
        "address": f"0x{STM32_OPTION_ADDR:08X}",
        "rdp": {
            "raw": f"0x{rdp:02X}",
            "level": "0 (no read protection)" if read_allowed else "1 (read protection set)",
            "read_allowed": read_allowed,
        },
        "source": "ST PM0068 Tables 3–5 (STM32F101xF/G XL-density)",
        "complements_match": {
            f"n{name}": complements[name] == (0xFF ^ value)
            for name, value in values.items()
        },
        "option_errors": errors,
    }
    if size == 16:
        out["user"] = f"0x{values['user']:02X}"
        out["wrp"] = [f"0x{value:02X}" for value in raw[8::2]]
        if not any(name.startswith("wrp") for name in errors):
            bits = int.from_bytes(raw[8::2], "little")
            protected = []
            # Two 2 KiB pages per bit, except bit 31 covers the tail.
            for bit in range(32):
                if bits & (1 << bit):
                    continue
                start = bit * 2
                end = start + 1 if bit < 31 else 383  # 768 KiB STM32F101xF
                if protected and protected[-1][1] + 1 == start:
                    protected[-1][1] = end
                else:
                    protected.append([start, end])
            out["write_protected_pages"] = protected
    return out


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description="Read-only verification of ID-5100 recovery flash reads",
    )
    ap.add_argument("--device", required=True, choices=sorted(DEVICES))
    ap.add_argument("--read", action="append", default=[], metavar="PATH",
                    help="dump file; give at least two independent reads")
    ap.add_argument("--official", metavar="PATH",
                    help="official extracted image to diff against "
                         "(default: the work/images file for --device, if present)")
    ap.add_argument("--options", metavar="PATH",
                    help="separate option-byte read (controller: 16 bytes at 0x1FFFF800)")
    ap.add_argument("--expect-hash", metavar="SHA256",
                    help="require this sha256 for read 1 (e.g. a pinned build)")
    ap.add_argument("--manifest", metavar="PATH", help="write a JSON manifest here")
    ap.add_argument("--allow-blank", action="store_true",
                    help="accept all-00/all-FF reads (erased-part checks)")
    ap.add_argument("--require-official-match", action="store_true",
                    help="fail unless read 1 equals the official image exactly")
    ap.add_argument("--quiet", action="store_true", help="suppress the human report")
    return ap


def verify(args) -> tuple[int, dict]:
    dev = DEVICES[args.device]

    if len(args.read) < 2:
        raise Refused("need at least two independent reads of the same region; "
                      "one read cannot be verified against anything")
    default_official = image_dir() / dev.official_name
    if args.require_official_match and not args.official and \
            not default_official.exists():
        raise Refused("--require-official-match needs an official image")

    resolved: list[Path] = []
    for raw in args.read:
        path = Path(raw)
        if not path.exists():
            raise Refused(f"read does not exist: {path}")
        rp = path.resolve()
        st = rp.stat()
        for prev in resolved:
            pst = prev.stat()
            if rp == prev or (st.st_dev, st.st_ino) == (pst.st_dev, pst.st_ino):
                raise Refused(
                    f"the same file was given twice ({path} and {prev}); duplicate "
                    "reads must be independent captures")
        resolved.append(rp)

    sizes = []
    for path in resolved:
        size = path.stat().st_size
        if size not in dev.sizes:
            allowed = ", ".join(f"{s} (0x{s:X})" for s in dev.sizes)
            raise Refused(f"{path}: {size} bytes is not a valid {dev.name} "
                          f"region size; expected {allowed}")
        sizes.append(size)
    if len(set(sizes)) != 1:
        raise Refused(f"reads disagree on length ({sizes}); they cannot be "
                      "duplicates of one region")
    size = sizes[0]

    bufs = [p.read_bytes() for p in resolved]
    reads = []
    for path, buf in zip(resolved, bufs):
        reads.append({
            "path": str(path),
            "sha256": sha256_file(path),
            "fill": fill_summary(buf),
        })

    if args.expect_hash:
        want = args.expect_hash.lower().strip()
        if reads[0]["sha256"] != want:
            return 1, {"refusal": None, "fail": f"read 1 sha256 "
                                                f"{reads[0]['sha256']} != expected {want}"}

    if not args.allow_blank and any(r["fill"]["all_00"] or r["fill"]["all_ff"]
                                    for r in reads):
        raise Refused("a read is entirely 0x00 or 0xFF: that is an erased/blank "
                      "dump, not a firmware image (use --allow-blank if that is "
                      "genuinely expected)")

    dup = {"agree": True, "pairs": []}
    for i in range(1, len(bufs)):
        if bufs[0] == bufs[i]:
            dup["pairs"].append({"a": 1, "b": i + 1, "agree": True})
            continue
        dup["agree"] = False
        dup["pairs"].append({"a": 1, "b": i + 1, "agree": False,
                             **range_report(dev, bufs[0], bufs[i])})

    official_path = Path(args.official) if args.official else None
    official_source = "explicit"
    skipped_default = None
    if official_path is None and default_official.exists():
        # A convenience default must never refuse a legitimate run: if it is a
        # different region length, skip it and say so.
        if default_official.stat().st_size == size:
            official_path = default_official
            official_source = "default path"
        else:
            skipped_default = {
                "path": str(default_official),
                "reason": f"size {default_official.stat().st_size} != read size "
                          f"{size}; not used",
            }
    official: dict = {"provided": False}
    if skipped_default:
        official["skipped_default"] = skipped_default
    if official_path is not None:
        if not official_path.exists():
            raise Refused(f"official image does not exist: {official_path}")
        osize = official_path.stat().st_size
        if osize != size:
            raise Refused(f"official image is {osize} bytes but the reads are "
                          f"{size}; refusing to diff different regions")
        official_buf = official_path.read_bytes()
        rep = range_report(dev, bufs[0], official_buf)
        official = {
            "provided": True,
            "path": str(official_path),
            "source": official_source,
            "sha256": sha256_file(official_path),
            "identical_to_read1": rep["diff_bytes"] == 0,
            "fill": fill_summary(official_buf),
            **rep,
        }

    if dev.metadata == "rx610":
        metadata = rx610_metadata(dev, bufs[0])
        if args.options:
            metadata["options_file"] = {
                "path": str(args.options),
                "ignored": True,
                "note": "RX610 keeps its ROM security words inside the flash "
                        "read, so a separate option file is not used",
            }
    else:
        metadata = {
            "endianness": "little",
            "options": stm32_options(Path(args.options) if args.options else None),
        }

    notes: list[str] = []
    status = "verified"
    if args.expect_hash and reads[0]["sha256"] == args.expect_hash.lower().strip():
        notes.append("read 1 matches the pinned sha256")
    if not dup["agree"]:
        status = "failed"
        notes.append("duplicate reads disagree; the capture is not reproducible")
    if official.get("provided") and args.require_official_match and \
            not official["identical_to_read1"]:
        status = "failed"
        notes.append("reads differ from the official image and "
                     "--require-official-match was given")
    if dev.metadata == "rx610":
        rom = metadata["rom_code"]
        if rom["reading_from_user_mat_prohibited"]:
            notes.append(
                f"ROM code {rom['value']} ({rom['state']}): this image declares "
                "that reading from the user mat is prohibited for a "
                "PROM-programmer/boot-mode connection")
        idp = metadata["id_protection"]
        if idp["state"] != "disabled":
            notes.append(f"ID-code protection {idp['state']} (control code "
                         f"{idp['control_code']}): an SCI/boot-mode connection "
                         "needs the 15-byte ID code")
    opts = metadata.get("options") or {}
    if opts.get("option_errors"):
        status = "failed"
        notes.append("STM32 option bytes have invalid complements: " +
                     ", ".join(opts["option_errors"]))
    elif opts.get("provided") and not opts["rdp"]["read_allowed"]:
        notes.append("STM32 read protection is enabled; clearing it can mass erase flash")


    manifest = {
        "schema": SCHEMA,
        "tool": TOOL,
        "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "device": {"key": dev.key, "name": dev.name,
                   "base": f"0x{dev.base:08X}", "size": size},
        "reads": reads,
        "duplicates": dup,
        "official": official,
        "metadata": metadata,
        "verdict": {"status": status, "notes": notes},
        "policy": {
            "vendor_bytes_included": False,
            "note": "paths, sizes, hashes and address ranges only; no firmware "
                    "byte content and no vendor-derived range digest",
        },
    }
    return 0 if status == "verified" else 1, {"manifest": manifest,
                                              "fail": None,
                                              "refusal": None}


def report(manifest: dict) -> None:
    dev = manifest["device"]
    print(f"device   : {dev['name']}")
    print(f"region   : {dev['base']} .. "
          f"0x{int(dev['base'], 16) + dev['size'] - 1:08X} ({dev['size']} bytes)")
    for i, r in enumerate(manifest["reads"], 1):
        print(f"read {i}   : {r['path']}")
        print(f"           {r['sha256']}")
    dup = manifest["duplicates"]
    if dup["agree"]:
        print("duplicates: identical across all reads")
    else:
        for pair in dup["pairs"]:
            if pair["agree"]:
                continue
            print(f"duplicates: read{pair['a']} vs read{pair['b']} differ in "
                  f"{pair['diff_bytes']} bytes "
                  f"({pair['range_count']} ranges)")
            for rng in pair["ranges"]:
                print(f"    {rng['start']}  len {rng['length']:<6} {rng['class']}")
    off = manifest["official"]
    if off.get("provided"):
        if off["identical_to_read1"]:
            print(f"official : {off['path']} (identical to read 1)")
        else:
            print(f"official : {off['path']} "
                  f"({off['diff_bytes']} bytes differ, {off['range_count']} ranges)")
            for rng in off["ranges"]:
                print(f"    {rng['start']}  len {rng['length']:<6} {rng['class']}")
            if off["ranges_truncated"]:
                print(f"    … ranges truncated at {MAX_RANGES}; counts are exact")
    meta = manifest["metadata"]
    if manifest["device"]["key"] == "main":
        print(f"rom code : {meta['rom_code']['value']} -> "
              f"{meta['rom_code']['state']}")
        idp = meta["id_protection"]
        print(f"id code  : control {idp['control_code']} -> {idp['state']} "
              f"(method {idp['method']}), "
              f"sha256 {idp['id_code_sha256'][:16]}…")
    else:
        opts = meta["options"]
        if opts.get("provided"):
            print(f"options  : RDP {opts['rdp']['raw']} -> {opts['rdp']['level']}")
        else:
            print("options  : not supplied")
    print(f"verdict  : {manifest['verdict']['status']}")
    for note in manifest["verdict"]["notes"]:
        print(f"  note: {note}")


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        rc, result = verify(args)
    except Refused as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return 2

    if result.get("fail"):
        print(f"fail: {result['fail']}", file=sys.stderr)
        return rc

    manifest = result["manifest"]
    if not args.quiet:
        report(manifest)
    if args.manifest:
        path = Path(args.manifest)
        path.parent.mkdir(parents=True, exist_ok=True)
        with open(path, "w") as fh:
            json.dump(manifest, fh, indent=2)
            fh.write("\n")
        if not args.quiet:
            print(f"manifest : {path}")
    return rc


if __name__ == "__main__":
    sys.exit(main())
