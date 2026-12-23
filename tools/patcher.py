#!/usr/bin/env python3
"""Deterministic offline patcher for the ID-5100 E8 updater container.

The official Icom updater (`5100_fu_release_e8.exe`) is the only input. This
tool pipes it through five evidence-backed steps and nothing else:

    verify SHA-256  ->  locate images  ->  decrypt (XOR keystream)
                    ->  apply declarative patch manifest
                    ->  re-encrypt + reinsert at the same file offsets

There is no compression, no length change and no container checksum, so a
no-op manifest reproduces the official EXE byte for byte. Every rebuild asserts
that the only bytes that moved in the output are the ones the manifest named;
anything else is a hard failure, not a warning.

Facts this tool relies on (see notes/UPDATER.md):

* The four per-CPU records start at VA 0x6c1a38 in `.data`, stride 0x68.
* Each record points at a `{start, end}` dword pair; the stored image begins
  immediately after the pair and is `end - start + 1` bytes long.
* The image transforms are `plain[i] = stored[i] ^ K[i mod 6912]`, and K is
  generated in place by `FUN_0040597c` from a 27-byte ASCII table at VA
  0x4a67d0 ("printf.sprintf.fopen.fclose"):

      acc = 0
      for i: acc = (acc + table[i % 27]) & 0xFF;  K[i] = acc

  Each image starts at phase 0. The 6912-byte period is not stored: it falls
  out of 27 * 256 because sum(table) is odd. `recover_keystream()` below
  re-derives K from the erased-flash statistics as an independent check.
* The PE optional-header CheckSum is 0x00000000, so splicing image bytes needs
  no PE resealing.

Usage:

    ./patcher.py inspect   <updater.exe> [--json reports/container.json]
    ./patcher.py external-rom <updater.exe>   # is a *.mot path wired? (no)
    ./patcher.py install-check <exe> <manifest.toml>  # compared-byte overlap audit
    ./patcher.py install-select <exe> [--identity a,b,c,d]  # which CPU it picks
    ./patcher.py build     <updater.exe> <manifest.toml> -o <out.exe> [--report r.json]
    ./patcher.py roundtrip <updater.exe> [--out-dir work/patcher]
    ./patcher.py selftest
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import tomllib
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, Mapping, Sequence

# --- E8 container constants -------------------------------------------------

PERIOD = 6912

#: 27-byte generator table, VA 0x4a67d0 in the E8 `.data` section. Also the
#: guard that proves we mapped the right bytes before encrypting anything.
KEYSTREAM_TABLE_VA = 0x4A67D0
KEYSTREAM_TABLE = b"printf.sprintf.fopen.fclose"
KEYSTREAM_SHA256 = "38052853cac1a36db368dcc2ea3f4d1ee82aa5a821be726371ee477b780300a6"

RECORD_TABLE_VA = 0x6C1A38
RECORD_STRIDE = 0x68
RECORD_CPU_ORDER = ("M", "F", "S", "D")

FIELD_APP = 0x30       # -> {start, end} dwords for the application image
FIELD_LOADER = 0x3C    # -> same for the loader stub, or NULLS when absent
FIELD_MODEL = 0x60     # -> "ICOM3484M" / F / S / D

EXE_SHA256 = "081f1148391b8a6c219dbf762d236101b3c164fb9da65a77303b905914f0aa4f"
EXE_SIZE = 3_194_368

# Decrypted image hashes for the build this tool was validated against. They
# are the expected result of the pipeline, not a trust anchor for the input
# (the input anchor is EXE_SHA256).
IMAGE_SHA256 = {
    "M_app": "c69ea05a03ff9fad80c96e3259d877d8f4127afbaf9e8d85071124e53f1b4c9e",
    "M_loader": "483b17f2ff0c84068d4466c79e91f736405d88559a57515c2bc1c3a0151fa90e",
    "F_app": "976440304d6bb84128b34387ad5c9b98fc0ac8f47ce9f9dc10405e9e7d5208df",
    "F_loader": "5a19ea35f0cb3f4e62b5bb048ba2f80914aa741e9cda9e3d86a103ab1654d15b",
    "S_app": "adc325ce74bde0535f8c2a053a7a1acc634de75ac350d835e740fb4c2f9854c4",
    "S_loader": "4418e6a15ce95a13ee1d599d05d6440a08677ea7d3f1821660b825244fd1b498",
    "D_app": "4983182336d011ee8c3a056833d36c8acc9ca7783fe7b93e05d11aee560bac32",
}

#: Names are `<cpu>_<app|loader>`; the four app images stream to the radio.
IMAGE_NAMES = tuple(IMAGE_SHA256)
SCHEMA_VERSION = 1


# --- errors ----------------------------------------------------------------


class PatcherError(Exception):
    """Base class for every refusal-to-continue in this tool."""


class UnsupportedBuild(PatcherError):
    """The input EXE is not a build this patcher has been validated against."""


class ContainerError(PatcherError):
    """The EXE does not match the E8 layout, or an image is inconsistent."""


class ManifestError(PatcherError):
    """The patch manifest is malformed, ambiguous or out of range."""


class IdentityError(PatcherError):
    """An identity record the updater's parser would reject."""


class PatchError(PatcherError):
    """A patch's guard bytes did not match the image."""


# --- small helpers ---------------------------------------------------------


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def xor(data: bytes, key: bytes) -> bytes:
    """XOR `data` with `key`, repeating the key from its first byte.

    Done in whole-key blocks through int XOR so multi-megabyte images stay
    fast; the trailing partial block is sized by its own length.
    """
    if len(key) < PERIOD:
        raise ValueError("keystream is shorter than the 6912-byte period")
    out = bytearray(len(data))
    for start in range(0, len(data), len(key)):
        chunk = data[start:start + len(key)]
        mixed = int.from_bytes(chunk, "little") ^ int.from_bytes(
            key[:len(chunk)], "little"
        )
        out[start:start + len(chunk)] = mixed.to_bytes(len(chunk), "little")
    return bytes(out)


def generate_keystream(table: bytes = KEYSTREAM_TABLE, length: int = PERIOD) -> bytes:
    """Reproduce `FUN_0040597c`: cumulative byte sum over a 27-byte table.

    The updater decrypts each image in place with this running accumulator,
    reset to 0 at the start of each image. Because `sum(table) & 0xFF` is odd
    the sequence only closes after 27 * 256 = 6912 bytes.
    """
    if not table:
        raise ValueError("empty keystream table")
    out = bytearray(length)
    acc = 0
    for i in range(length):
        acc = (acc + table[i % len(table)]) & 0xFF
        out[i] = acc
    return bytes(out)


def recover_keystream(cipher: bytes, period: int = PERIOD, min_rows: int = 8) -> bytes:
    """Derive the keystream from a mostly-erased-flash image.

    Erased flash dominates each residue class, so the most common ciphertext
    byte in a class is `K[r] ^ 0xFF`. Dense images (notably F_app) violate that
    assumption; callers must treat disagreement as information, not an error.
    """
    rows = len(cipher) // period
    if rows < min_rows:
        raise ValueError(f"{len(cipher)} bytes is under {min_rows} periods")
    key = bytearray(period)
    for residue in range(period):
        counts: dict[int, int] = {}
        for row in range(rows):
            b = cipher[residue + row * period]
            counts[b] = counts.get(b, 0) + 1
        key[residue] = max(counts, key=counts.get) ^ 0xFF
    return bytes(key)


def changed_ranges(left: bytes, right: bytes) -> list[tuple[int, int]]:
    """Coalesced (offset, length) runs where two byte strings differ."""
    if len(left) != len(right):
        raise ValueError(f"length mismatch: {len(left)} != {len(right)}")
    ranges: list[tuple[int, int]] = []
    start = -1
    for i, (a, b) in enumerate(zip(left, right)):
        if a != b:
            if start < 0:
                start = i
        elif start >= 0:
            ranges.append((start, i - start))
            start = -1
    if start >= 0:
        ranges.append((start, len(left) - start))
    return ranges


def parse_hex(field: str, value: object, where: str) -> bytes:
    if not isinstance(value, str):
        raise ManifestError(f"{where}: expected a hex string, got {type(value).__name__}")
    compact = "".join(value.split()).replace("_", "")
    if not compact or len(compact) % 2:
        raise ManifestError(f"{where}: '{value}' is not an even-length hex string")
    try:
        return bytes.fromhex(compact)
    except ValueError as exc:
        raise ManifestError(f"{where}: '{value}' is not hex ({exc})") from None


# --- PE parsing ------------------------------------------------------------


@dataclass(frozen=True)
class Section:
    name: str
    va: int
    vsize: int
    raw_off: int
    raw_size: int


def parse_sections(buf: bytes) -> tuple[Section, ...]:
    """Read the PE section table; only what is needed to map VA to file offset."""
    if len(buf) < 0x40 or buf[:2] != b"MZ":
        raise ContainerError("not a PE image (no MZ signature)")
    e_lfanew = struct.unpack_from("<I", buf, 0x3C)[0]
    if e_lfanew + 0x18 > len(buf) or buf[e_lfanew:e_lfanew + 4] != b"PE\0\0":
        raise ContainerError("not a PE image (no PE signature)")
    machine, nsec, _ts, _sym, _nsym, opt_size, _chars = struct.unpack_from(
        "<HHIIIHH", buf, e_lfanew + 4
    )
    if machine != 0x14C:
        raise ContainerError(f"expected i386 PE, machine=0x{machine:04x}")
    opt = e_lfanew + 0x18
    if opt + 0x60 > len(buf) or struct.unpack_from("<H", buf, opt)[0] != 0x10B:
        raise ContainerError("expected PE32 optional header (magic 0x10b)")
    if nsec == 0 or nsec > 32:
        raise ContainerError(f"implausible section count {nsec}")
    # ImageBase is 0x400000 in this build. Notes and manifests use absolute
    # VAs (0x4a4000 for .data), while PE headers store RVAs, so add it back.
    image_base = struct.unpack_from("<I", buf, opt + 28)[0]
    table = opt + opt_size
    sections = []
    for i in range(nsec):
        off = table + i * 40
        if off + 40 > len(buf):
            raise ContainerError("section table runs past EOF")
        name = buf[off:off + 8].rstrip(b"\0").decode("latin-1")
        vsize, rva, raw_size, raw_off = struct.unpack_from("<IIII", buf, off + 8)
        sections.append(Section(name, image_base + rva, vsize, raw_off, raw_size))
    return tuple(sections)


def section_for(sections: Iterable[Section], va: int, length: int) -> Section:
    for section in sections:
        span = max(section.vsize, section.raw_size)
        if section.va <= va and va + length <= section.va + span:
            if va + length > section.va + section.raw_size:
                raise ContainerError(
                    f"VA 0x{va:x}+{length} falls in uninitialised part of "
                    f"{section.name}"
                )
            return section
    raise ContainerError(f"VA 0x{va:x}+{length} is not inside any PE section")


def va_to_off(sections: Iterable[Section], va: int, length: int = 1) -> int:
    section = section_for(sections, va, length)
    return section.raw_off + (va - section.va)


def u32(buf: bytes, va: int, sections: Iterable[Section] | None = None) -> int:
    sections = sections if sections is not None else parse_sections(buf)
    return struct.unpack_from("<I", buf, va_to_off(sections, va, 4))[0]


def cstr(buf: bytes, va: int, sections: Iterable[Section] | None = None) -> str:
    sections = sections if sections is not None else parse_sections(buf)
    off = va_to_off(sections, va)
    end = buf.find(b"\0", off)
    if end < 0 or end - off > 256:
        raise ContainerError(f"unterminated string at VA 0x{va:x}")
    return buf[off:end].decode("latin-1")


# --- container model -------------------------------------------------------


@dataclass(frozen=True)
class ImageSpec:
    name: str          # "M_app"
    cpu: str           # "M"
    kind: str          # "app" | "loader"
    model: str         # "ICOM3484M"
    start: int         # flash address of plaintext byte 0
    end: int           # flash address of the last byte
    data_off: int      # file offset of stored (encrypted) byte 0
    size: int

    @property
    def flash_range(self) -> str:
        return f"0x{self.start:08x}-0x{self.end:08x}"


@dataclass(frozen=True)
class Build:
    label: str
    sha256: str
    size: int
    keystream_sha256: str
    images: Mapping[str, str]


BUILDS = {
    EXE_SHA256: Build(
        label="E8",
        sha256=EXE_SHA256,
        size=EXE_SIZE,
        keystream_sha256=KEYSTREAM_SHA256,
        images=dict(IMAGE_SHA256),
    )
}


def load_official(path: Path) -> tuple[bytes, Build]:
    """Read an updater EXE and refuse anything outside the supported table."""
    try:
        buf = path.read_bytes()
    except OSError as exc:
        raise PatcherError(f"{path}: {exc}") from None
    digest = sha256(buf)
    build = BUILDS.get(digest)
    if build is None:
        supported = ", ".join(f"{b.label} ({b.sha256[:12]}…)" for b in BUILDS.values())
        raise UnsupportedBuild(
            f"{path}: SHA-256 {digest} is not a supported build; supported: {supported}"
        )
    if len(buf) != build.size:
        raise ContainerError(f"{path}: expected {build.size} bytes, got {len(buf)}")
    return buf, build


def load_artifact(path: Path) -> tuple[bytes, Build, bool]:
    """Read an updater EXE for auditing: the official build, or a rebuild of it.

    A rebuild keeps the container layout bit for bit, so layout is the anchor:
    the file size, the keystream table and the seven image descriptors must
    match the pinned E8 build. Only image *contents* may differ, which is
    exactly what an audit is about. Returns ``(buf, build, official)``.
    """
    try:
        buf = path.read_bytes()
    except OSError as exc:
        raise PatcherError(f"{path}: {exc}") from None
    build = BUILDS[EXE_SHA256]
    digest = sha256(buf)
    if digest in BUILDS:
        if len(buf) != build.size:
            raise ContainerError(f"{path}: expected {build.size} bytes, got {len(buf)}")
        return buf, BUILDS[digest], True
    if len(buf) != build.size:
        raise UnsupportedBuild(
            f"{path}: {len(buf)} bytes with SHA-256 {digest} is neither the pinned "
            f"{build.label} build nor a same-size rebuild of it"
        )
    sections = parse_sections(buf)
    table_off = va_to_off(sections, KEYSTREAM_TABLE_VA, len(KEYSTREAM_TABLE))
    if buf[table_off:table_off + len(KEYSTREAM_TABLE)] != KEYSTREAM_TABLE:
        raise UnsupportedBuild(
            f"{path}: keystream table does not match the {build.label} container; "
            "this is not a rebuild of the supported build"
        )
    images = parse_images(buf, sections)
    if {spec.name for spec in images} != set(build.images):
        raise UnsupportedBuild(
            f"{path}: image set {sorted(spec.name for spec in images)} does not "
            f"match the pinned {build.label} layout {sorted(build.images)}"
        )
    return buf, build, False


def parse_images(buf: bytes, sections: tuple[Section, ...]) -> tuple[ImageSpec, ...]:
    """Walk the four per-CPU records and describe all seven stored images."""
    images: list[ImageSpec] = []
    for index, expected_cpu in enumerate(RECORD_CPU_ORDER):
        rec = RECORD_TABLE_VA + index * RECORD_STRIDE
        model = cstr(buf, u32(buf, rec + FIELD_MODEL, sections), sections)
        if not model.startswith("ICOM3484") or model[-1] != expected_cpu:
            raise ContainerError(
                f"record {index}: expected ICOM3484{expected_cpu}, got {model!r}"
            )
        for kind, field in (("app", FIELD_APP), ("loader", FIELD_LOADER)):
            start_ptr = u32(buf, rec + field, sections)
            end_ptr = u32(buf, rec + field + 4, sections)
            if start_ptr == 0 and end_ptr == 0:
                continue
            if start_ptr == 0 or end_ptr == 0:
                raise ContainerError(
                    f"record {index} {kind}: half-populated descriptor "
                    f"({start_ptr:#x}, {end_ptr:#x})"
                )
            start = u32(buf, start_ptr, sections)
            end = u32(buf, end_ptr, sections)
            size = end - start + 1
            if size <= 0:
                raise ContainerError(f"record {index} {kind}: empty window")
            data_off = va_to_off(sections, end_ptr + 4, size)
            images.append(
                ImageSpec(
                    name=f"{expected_cpu}_{kind}",
                    cpu=expected_cpu,
                    kind=kind,
                    model=model,
                    start=start,
                    end=end,
                    data_off=data_off,
                    size=size,
                )
            )
    if not images:
        raise ContainerError("no images found")
    seen: list[tuple[int, int, str]] = []
    for spec in images:
        for lo, hi, other in seen:
            if spec.data_off < hi and spec.data_off + spec.size > lo:
                raise ContainerError(f"{spec.name} overlaps {other} in the file")
        seen.append((spec.data_off, spec.data_off + spec.size, spec.name))
    return tuple(images)


@dataclass(frozen=True)
class Extraction:
    build: Build
    sections: tuple[Section, ...]
    images: tuple[ImageSpec, ...]
    keystream: bytes
    ciphertext: Mapping[str, bytes]
    plaintext: Mapping[str, bytes]
    keystream_sources: tuple[str, ...]
    keystream_outliers: Mapping[str, str]


def extract(
    buf: bytes,
    build: Build,
    *,
    verify_hashes: bool = True,
    cross_check: bool = True,
) -> Extraction:
    """Map, decrypt and sanity-check every image in an E8 container."""
    sections = parse_sections(buf)
    images = parse_images(buf, sections)

    table_off = va_to_off(sections, KEYSTREAM_TABLE_VA, len(KEYSTREAM_TABLE))
    table = buf[table_off:table_off + len(KEYSTREAM_TABLE)]
    if table != KEYSTREAM_TABLE:
        raise ContainerError(
            f"keystream table at 0x{KEYSTREAM_TABLE_VA:x} is {table!r}, "
            f"expected {KEYSTREAM_TABLE!r}"
        )
    keystream = generate_keystream(table)
    key_digest = sha256(keystream)
    if key_digest != build.keystream_sha256:
        raise ContainerError(
            f"generated keystream {key_digest} != pinned {build.keystream_sha256}"
        )

    ciphertext = {
        spec.name: buf[spec.data_off:spec.data_off + spec.size] for spec in images
    }
    plaintext = {name: xor(body, keystream) for name, body in ciphertext.items()}

    sources: list[str] = []
    outliers: dict[str, str] = {}
    for spec in images:
        if not cross_check or spec.size < 8 * PERIOD:
            continue
        candidate = recover_keystream(ciphertext[spec.name])
        if candidate == keystream:
            sources.append(spec.name)
        else:
            outliers[spec.name] = sha256(candidate)
    if cross_check and len(sources) < 2:
        raise ContainerError(
            "fewer than two independent images confirm the keystream "
            f"(agree: {sources or 'none'})"
        )

    if verify_hashes:
        for spec in images:
            expect = build.images.get(spec.name)
            if expect is None:
                raise ContainerError(f"no pinned hash for {spec.name}")
            actual = sha256(plaintext[spec.name])
            if actual != expect:
                raise ContainerError(
                    f"{spec.name}: decrypted SHA-256 {actual} != pinned {expect}; "
                    "the container is not the expected build"
                )
    return Extraction(
        build=build,
        sections=sections,
        images=images,
        keystream=keystream,
        ciphertext=ciphertext,
        plaintext=plaintext,
        keystream_sources=tuple(sources),
        keystream_outliers=outliers,
    )


# --- manifest --------------------------------------------------------------

ALLOWED_MANIFEST_KEYS = {"schema", "name", "description", "base_sha256", "patch"}
ALLOWED_PATCH_KEYS = {
    "image", "at", "offset", "expect", "replace", "role", "reason",
    "file", "sha256", "pad_to", "displaced_in_payload",
}
PATCH_ROLES = (
    "payload",
    "install-trigger",
    "cave-payload",
    "handler-vector",
    "code-hook",
)
#: Roles whose bytes come from a build product instead of the manifest itself.
FILE_ROLES = ("cave-payload", "code-hook")
#: Roles where `file` is the only source (no hex `replace`).
FILE_ONLY_ROLES = ("cave-payload",)
#: Roles that only make sense against an erased, verified code cave.
CAVE_ROLES = ("cave-payload", "handler-vector", "code-hook")


# --- verified flash caves (MAIN image) -------------------------------------
#
# notes/TARGET-CODE.md: the only runs of erased flash that are also free of
# instructions, function bodies and real address loads, expressed as 256-byte
# programming units (RX610 manual §26).
#
# Address form matters. The updater's record table stores the MAIN window as
# 0x00F00000-0x00FFFFFF; Ghidra, the listing and the RX datasheet sign-extend
# the same 24-bit slot to 0xFFF00000-0xFFFFFFFF. Both spellings address the
# same byte, so the patcher accepts either and rejects a third, e.g. 0x1FFCDD00
# from dropping the wrong nibble.

MAIN_WINDOW = (0x00F00000, 0x00FFFFFF)
MAIN_WINDOW_ALIAS = (0xFFF00000, 0xFFFFFFFF)


def normalize_address(address: int, where: str = "address") -> int:
    """Map a MAIN address (either spelling) to the canonical 24-bit slot."""
    upper = address >> 24
    if upper not in (0x00, 0xFF):
        raise ManifestError(
            f"{where}: 0x{address:08x} is not a MAIN address; use "
            f"0x{MAIN_WINDOW[0]:08x}-0x{MAIN_WINDOW[1]:08x} or its RX alias "
            f"0x{MAIN_WINDOW_ALIAS[0]:08x}-0x{MAIN_WINDOW_ALIAS[1]:08x}"
        )
    return address & 0xFFFFFF


def hardware_address(flash: int) -> int:
    """The RX (sign-extended) spelling of a canonical MAIN flash address."""
    return MAIN_WINDOW_ALIAS[0] | (flash & 0xFFFFFF)


@dataclass(frozen=True)
class CaveRegion:
    name: str
    start: int      # address of the first programmable byte
    end: int        # address one past the last programmable byte
    unit: int = 0x100

    @property
    def length(self) -> int:
        return self.end - self.start

    @property
    def canonical(self) -> str:
        return f"0x{normalize_address(self.start):06x}-0x{normalize_address(self.end):06x}"

    def contains(self, start: int, length: int, where: str = "address") -> bool:
        low = normalize_address(start, where)
        high = normalize_address(self.end, where)
        return normalize_address(self.start, where) <= low and low + length <= high


#: Cave B (0xFFFFE400-0xFFFFFB00) used to be listed here. It sits inside the
#: resident boot block, which the stock loader compares but never writes, so a
#: payload there would hang the update (notes/BOOT-BLOCK.md). It is gone for good.
CAVE_REGIONS = (
    CaveRegion("cave A", 0xFFFCDD00, 0xFFFFBF00),
)


@dataclass(frozen=True)
class ProtectedRange:
    name: str
    start: int      # RX spelling
    end: int        # one past the last protected byte
    why: str

    def overlaps(self, flash: int, length: int) -> bool:
        low = normalize_address(self.start)
        return flash < normalize_address(self.end - 1) + 1 and low < flash + length


#: MAIN bytes no manifest may touch, whatever its role (notes/BOOT-BLOCK.md).
#: A patch there either hangs the stock loader mid-update or changes what the
#: resident boot code decides at reset, and that is where recovery lives.
PROTECTED_RANGES = (
    ProtectedRange(
        "boot-version guard strings", 0xFFF00489, 0xFFF0049B,
        "0xFFFFC423 reads 1.20-000 / 1.22-000 here during the update handshake",
    ),
    ProtectedRange(
        "boot descriptor + app signature", 0xFFFFBFE8, 0xFFFFBFF9,
        "Reset reads the descriptor pointer and compares 'Icom Inc' to pick app "
        "vs. boot server",
    ),
    ProtectedRange(
        "resident boot block", 0xFFFFC000, 0x100000000,
        "the stock loader compares 0xFFFFC000+ and hangs on a mismatch; Reset, "
        "the update server and the FCU driver live here",
    ),
)


def protected_hit(image: str, flash: int, length: int) -> ProtectedRange | None:
    if image != "M_app":
        return None
    return next((r for r in PROTECTED_RANGES if r.overlaps(flash, length)), None)


def cave_for(
    start: int, length: int, where: str = "address"
) -> CaveRegion | None:
    """The verified cave that holds `[start, start+length)`, if any."""
    return next(
        (cave for cave in CAVE_REGIONS if cave.contains(start, length, where)),
        None,
    )


@dataclass(frozen=True)
class PatchSpec:
    image: str
    at: int | None
    offset: int | None
    expect: bytes
    replace: bytes
    role: str
    reason: str
    file: Path | None = None
    file_sha256: str | None = None      # observed digest of `file`
    file_pin: str | None = None         # digest the manifest declares, if any
    source_size: int | None = None
    pad_to: int | None = None
    displaced_in_payload: bool = True

    def image_offset(self, spec: ImageSpec) -> int:
        if self.offset is not None:
            return self.offset
        assert self.at is not None
        address = self.at
        if not spec.start <= address <= spec.end:
            # The same slot has two accepted spellings; a third one is an error.
            address = normalize_address(address, f"{self.image} address")
        return address - spec.start


@dataclass(frozen=True)
class Manifest:
    path: Path
    sha256: str
    name: str
    description: str
    base_sha256: str | None
    patches: tuple[PatchSpec, ...]


@dataclass(frozen=True)
class ResolvedPatch:
    image: str
    offset: int
    flash: int | None
    length: int
    expect: bytes
    replace: bytes
    role: str
    reason: str
    source: str | None = None
    source_sha256: str | None = None
    source_pin: str | None = None
    source_size: int | None = None
    pad_to: int | None = None
    displaced_in_payload: bool = True


def load_manifest(path: Path) -> Manifest:
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise ManifestError(f"{path}: {exc}") from None
    try:
        doc = tomllib.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, tomllib.TOMLDecodeError) as exc:
        raise ManifestError(f"{path}: {exc}") from None

    unknown = set(doc) - ALLOWED_MANIFEST_KEYS
    if unknown:
        raise ManifestError(f"{path}: unknown top-level keys {sorted(unknown)}")
    schema = doc.get("schema")
    if schema != SCHEMA_VERSION:
        raise ManifestError(
            f"{path}: schema {schema!r} is not supported (want {SCHEMA_VERSION})"
        )
    name = doc.get("name")
    if not isinstance(name, str) or not name.strip():
        raise ManifestError(f"{path}: 'name' must be a non-empty string")
    description = doc.get("description", "")
    if not isinstance(description, str):
        raise ManifestError(f"{path}: 'description' must be a string")
    base_sha256 = doc.get("base_sha256")
    if base_sha256 is not None:
        parsed = (
            parse_hex("base_sha256", base_sha256, path.name)
            if isinstance(base_sha256, str)
            else b""
        )
        if len(parsed) != 32:
            raise ManifestError(f"{path}: 'base_sha256' must be a 32-byte hex digest")
        base_sha256 = base_sha256.lower()

    entries = doc.get("patch", [])
    if not isinstance(entries, list):
        raise ManifestError(f"{path}: 'patch' must be an array of tables")
    patches: list[PatchSpec] = []
    for i, entry in enumerate(entries):
        where = f"{path.name} patch[{i}]"
        if not isinstance(entry, dict):
            raise ManifestError(f"{where}: expected a table")
        extra = set(entry) - ALLOWED_PATCH_KEYS
        if extra:
            raise ManifestError(f"{where}: unknown keys {sorted(extra)}")
        image = entry.get("image")
        if not isinstance(image, str) or image not in IMAGE_SHA256:
            raise ManifestError(f"{where}: 'image' must be one of {list(IMAGE_NAMES)}")
        has_at = "at" in entry
        has_offset = "offset" in entry
        if has_at == has_offset:
            raise ManifestError(f"{where}: set exactly one of 'at' (flash address) or 'offset'")
        at = offset = None
        if has_at:
            at = _parse_int(entry["at"], f"{where}.at")
        else:
            offset = _parse_int(entry["offset"], f"{where}.offset")
        role = entry.get("role", "payload")
        if not isinstance(role, str) or role not in PATCH_ROLES:
            raise ManifestError(
                f"{where}: 'role' must be one of {list(PATCH_ROLES)}"
            )
        reason = entry.get("reason", "")
        if not isinstance(reason, str):
            raise ManifestError(f"{where}: 'reason' must be a string")

        file_value = entry.get("file")
        pin = entry.get("sha256")
        pad_to_value = entry.get("pad_to")
        displaced = entry.get("displaced_in_payload", True)
        if not isinstance(displaced, bool):
            raise ManifestError(f"{where}: 'displaced_in_payload' must be a boolean")
        source = source_sha256 = source_pin = source_size = None
        pad_to = None

        if file_value is not None and role not in FILE_ROLES:
            raise ManifestError(
                f"{where}: 'file' is only valid for roles {list(FILE_ROLES)}"
            )
        if role in FILE_ONLY_ROLES and file_value is None:
            raise ManifestError(
                f"{where}: role '{role}' reads its bytes from 'file'"
            )
        if isinstance(file_value, str) and file_value.strip():
            source = (path.parent / file_value).resolve()
            try:
                data = source.read_bytes()
            except OSError as exc:
                raise ManifestError(f"{where}: {exc}") from None
            source_size = len(data)
            source_sha256 = sha256(data)
            source_pin = None
            if pin is not None:
                pinned = pin.strip().lower() if isinstance(pin, str) else ""
                if len(pinned) != 64 or any(c not in "0123456789abcdef" for c in pinned):
                    raise ManifestError(f"{where}: 'sha256' must be a 32-byte hex digest")
                if pinned != source_sha256:
                    raise ManifestError(
                        f"{where}: {file_value} is {source_sha256}, manifest pins "
                        f"{pinned}; update 'sha256' when adopting a new build"
                    )
                source_pin = pinned
            replace = data
            if not replace:
                raise ManifestError(f"{where}: {file_value} is empty")
        else:
            for key in ("sha256", "pad_to"):
                if key in entry:
                    raise ManifestError(
                        f"{where}: '{key}' is only valid with 'file'"
                    )
            if "replace" not in entry:
                raise ManifestError(f"{where}: 'replace' or 'file' is required")
            replace = parse_hex(f"{where}.replace", entry.get("replace"), where)

        if role in CAVE_ROLES and image != "M_app":
            raise ManifestError(
                f"{where}: role '{role}' is only valid for 'M_app'; the verified "
                "caves are MAIN flash"
            )
        if role == "cave-payload":
            if at is None:
                raise ManifestError(
                    f"{where}: role 'cave-payload' needs 'at' (a flash address), "
                    "not 'offset'"
                )
            if "replace" in entry:
                raise ManifestError(
                    f"{where}: role 'cave-payload' takes its bytes from 'file'"
                )
            if not source_size:
                raise ManifestError(f"{where}: {file_value} is empty")
            pad_to = (
                _parse_int(pad_to_value, f"{where}.pad_to")
                if pad_to_value is not None else 0x100
            )
            if pad_to <= 0:
                raise ManifestError(f"{where}: 'pad_to' must be positive")
            if at % pad_to:
                raise ManifestError(
                    f"{where}: 0x{at:08x} is not a multiple of {pad_to}; "
                    f"flash programs in {pad_to}-byte units"
                )
            total = ((len(replace) + pad_to - 1) // pad_to) * pad_to
            cave = cave_for(at, total, f"{where}.at")
            if cave is None:
                raise ManifestError(
                    f"{where}: 0x{at:08x}+{total} is not inside a verified cave "
                    f"({'; '.join(f'{c.name} {c.canonical}' for c in CAVE_REGIONS)})"
                )
            declared = entry.get("expect")
            if declared is not None:
                given = parse_hex(f"{where}.expect", declared, where)
                if given != b"\xff" * total:
                    raise ManifestError(
                        f"{where}: a cave payload only lands in erased flash; "
                        f"'expect' must be {total} 0xff bytes (or omitted)"
                    )
            expect = b"\xff" * total
            replace = replace + b"\xff" * (total - len(replace))
        else:
            expect = parse_hex(f"{where}.expect", entry.get("expect"), where)
            if not expect:
                raise ManifestError(f"{where}: 'expect' must not be empty")
            if role == "handler-vector" and len(expect) != 4:
                raise ManifestError(
                    f"{where}: a handler-vector patch is one 4-byte table word, "
                    f"got {len(expect)}"
                )
            if len(expect) != len(replace):
                raise ManifestError(
                    f"{where}: expect ({len(expect)} B) and replace "
                    f"({len(replace)} B) must be the same length"
                )

        if role == "handler-vector":
            if at is None:
                raise ManifestError(
                    f"{where}: role 'handler-vector' needs 'at' (a flash address)"
                )
            if len(expect) != 4:
                raise ManifestError(
                    f"{where}: a handler-vector patch is one 4-byte table word, "
                    f"got {len(expect)}"
                )
            if at % 4:
                raise ManifestError(
                    f"{where}: 0x{at:08x} is not 4-byte aligned"
                )
        if role == "code-hook":
            if at is None:
                raise ManifestError(
                    f"{where}: role 'code-hook' needs 'at' (a flash address)"
                )
            if expect == replace:
                raise ManifestError(f"{where}: 'replace' must differ from 'expect'")

        patches.append(
            PatchSpec(
                image, at, offset, expect, replace, role, reason,
                file=source, file_sha256=source_sha256, file_pin=source_pin,
                source_size=source_size,
                pad_to=pad_to, displaced_in_payload=displaced,
            )
        )
    _payload_links(
        [(p.role, p.at, p.expect, p.replace, p.displaced_in_payload) for p in patches],
        path.name,
    )

    return Manifest(
        path=path,
        sha256=sha256(raw),
        name=name,
        description=description,
        base_sha256=base_sha256,
        patches=tuple(patches),
    )


def _parse_int(value: object, where: str) -> int:
    if isinstance(value, bool):
        raise ManifestError(f"{where}: expected an integer, got bool")
    if isinstance(value, int):
        result = value
    elif isinstance(value, str):
        text = value.strip().lower()
        try:
            result = int(text, 0)
        except ValueError:
            raise ManifestError(f"{where}: '{value}' is not an integer") from None
    else:
        raise ManifestError(f"{where}: expected an integer, got {type(value).__name__}")
    if result < 0:
        raise ManifestError(f"{where}: must not be negative")
    return result


def resolve_patches(
    extraction: Extraction, manifest: Manifest
) -> tuple[ResolvedPatch, ...]:
    """Bind each patch to an image, check its guard bytes, reject overlaps."""
    by_name = {spec.name: spec for spec in extraction.images}
    resolved: list[ResolvedPatch] = []
    for i, patch in enumerate(manifest.patches):
        where = f"patch[{i}] ({patch.image})"
        spec = by_name.get(patch.image)
        if spec is None:
            raise ManifestError(f"{where}: image is not in this build")
        try:
            offset = patch.image_offset(spec)
        except AssertionError:  # pragma: no cover - guarded by load_manifest
            raise ManifestError(f"{where}: no address") from None
        if offset < 0 or offset + len(patch.expect) > spec.size:
            raise ManifestError(
                f"{where}: {len(patch.expect)} bytes at {_label(patch, spec)} "
                f"run past the {spec.size}-byte image"
            )
        hit = protected_hit(spec.name, spec.start + offset, len(patch.expect))
        if hit is not None:
            raise ManifestError(
                f"{where}: {len(patch.expect)} bytes at {_label(patch, spec)} touch "
                f"the {hit.name} (0x{hit.start:08x}-0x{(hit.end - 1) & 0xFFFFFFFF:08x}): "
                f"{hit.why}"
            )
        actual = extraction.plaintext[spec.name][offset:offset + len(patch.expect)]
        if actual != patch.expect:
            raise PatchError(
                f"{where}: guard mismatch at {_label(patch, spec)}: "
                f"expected {patch.expect.hex(' ')}, found {actual.hex(' ')}"
            )
        flash = spec.start + offset
        resolved.append(
            ResolvedPatch(
                image=spec.name,
                offset=offset,
                flash=flash,
                length=len(patch.expect),
                expect=patch.expect,
                replace=patch.replace,
                role=patch.role,
                reason=patch.reason,
                source=None if patch.file is None else str(patch.file),
                source_sha256=patch.file_sha256,
                source_pin=patch.file_pin,
                source_size=patch.source_size,
                pad_to=patch.pad_to,
                displaced_in_payload=patch.displaced_in_payload,
            )
        )

    ordered = sorted(resolved, key=lambda p: (p.image, p.offset))
    for left, right in zip(ordered, ordered[1:]):
        if left.image == right.image and left.offset + left.length > right.offset:
            raise ManifestError(
                f"patches overlap in {left.image}: "
                f"0x{left.offset:x}+{left.length} and 0x{right.offset:x}+{right.length}"
            )
    return tuple(ordered)


def _label(patch: PatchSpec, spec: ImageSpec) -> str:
    if patch.at is not None:
        return f"0x{patch.at:08x} (flash)"
    return f"0x{patch.offset:x} ({patch.image} offset)"


def apply_patches(
    extraction: Extraction, manifest: Manifest
) -> tuple[dict[str, bytes], tuple[ResolvedPatch, ...]]:
    if manifest.base_sha256 and manifest.base_sha256 != extraction.build.sha256:
        raise ManifestError(
            f"{manifest.path.name}: base_sha256 {manifest.base_sha256} does not "
            f"match the input build {extraction.build.sha256}"
        )
    resolved = resolve_patches(extraction, manifest)
    patched = {name: bytearray(body) for name, body in extraction.plaintext.items()}
    for patch in resolved:
        body = patched[patch.image]
        body[patch.offset:patch.offset + patch.length] = patch.replace
    return {name: bytes(body) for name, body in patched.items()}, resolved


# --- rebuild + verification ------------------------------------------------


def rebuild(exe: bytes, extraction: Extraction, plaintext: Mapping[str, bytes]) -> bytes:
    """Re-encrypt every image and splice it back over its original bytes."""
    out = bytearray(exe)
    for spec in extraction.images:
        body = plaintext[spec.name]
        if len(body) != spec.size:
            raise ContainerError(
                f"{spec.name}: patch pipeline changed the length "
                f"({len(body)} != {spec.size})"
            )
        out[spec.data_off:spec.data_off + spec.size] = xor(body, extraction.keystream)
    return bytes(out)


def verify_rebuild(
    out: bytes, extraction: Extraction, plaintext: Mapping[str, bytes]
) -> dict:
    """Re-run the whole read path over the rebuilt file, independently.

    Checks the generator table, the keystream, and that what lands back in each
    image is exactly the patched plaintext. The erased-flash cross-check is not
    repeated here: it characterises the official input, not a patched output.
    """
    # The generator is authoritative for the output; the erased-flash
    # cross-check only applies to the official input, where it is meaningful.
    checked = extract(
        out, extraction.build, verify_hashes=False, cross_check=False
    )
    for spec in checked.images:
        if checked.plaintext[spec.name] != plaintext[spec.name]:
            raise ContainerError(
                f"{spec.name}: rebuilt container does not decrypt to the patched image"
            )
    if checked.keystream != extraction.keystream:
        raise ContainerError("rebuilt container changed the keystream")
    return {
        "keystream_sha256": sha256(checked.keystream),
        "keystream_stable": checked.keystream == extraction.keystream,
        "keystream_confirmed_by": list(extraction.keystream_sources),
        "keystream_mode_recovery_outliers": dict(extraction.keystream_outliers),
        "images_round_trip_exact": True,
    }


def build_recipe(
    extraction: Extraction, resolved: Sequence[ResolvedPatch]
) -> dict:
    """The write list an operator needs, in flash space, with revert bytes."""
    steps = []
    for patch in resolved:
        spec = next(s for s in extraction.images if s.name == patch.image)
        in_main_window = spec.start >= MAIN_WINDOW[0] and spec.end <= MAIN_WINDOW[1]
        assert patch.flash is not None
        steps.append(
            {
                "role": patch.role,
                "image": patch.image,
                "flash": f"0x{patch.flash:08x}",
                "hardware": (
                    f"0x{hardware_address(patch.flash):08x}"
                    if in_main_window else None
                ),
                "length": patch.length,
                "source": patch.source,
                "source_sha256": patch.source_sha256,
                "replace_sha256": sha256(patch.replace),
                "revert_bytes": patch.expect.hex(),
                "reason": patch.reason,
            }
        )
    steps.sort(key=lambda step: step["flash"])
    return {
        "flash_unit": CAVE_REGIONS[0].unit,
        "steps": steps,
        "verify_with": "tools/patcher.py payload-check <artifact> <manifest>",
    }


def merge_touching(ranges: Iterable[tuple[int, int]]) -> list[tuple[int, int]]:
    merged: list[tuple[int, int]] = []
    for low, high in sorted(ranges):
        if merged and low <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(high, merged[-1][1]))
        else:
            merged.append((low, high))
    return merged


def verify_artifact(
    artifact_path: Path, manifest_path: Path, stock_path: Path
) -> dict:
    """Unpack a built artifact again and hold it to the manifest, byte for byte.

    This is the round trip: the official EXE and the artifact are read from
    disk and decrypted independently, the stock-side guards are re-checked, and
    then three things must hold:

    1. every declared patch is present in the artifact's images;
    2. nothing outside a declared patch range differs from the official image
       (so a cave write cannot leak past its block and a payload cannot drift);
    3. the padding tail of every cave payload is still erased flash.
    """
    stock_exe, build = load_official(stock_path)
    stock = extract(stock_exe, build)
    artifact, artifact_build, official = load_artifact(artifact_path)
    art = extract(artifact, artifact_build, verify_hashes=official)
    manifest = load_manifest(manifest_path)
    resolved = resolve_patches(stock, manifest)
    if manifest.base_sha256 and manifest.base_sha256 != build.sha256:
        raise ManifestError(
            f"{manifest_path.name}: base_sha256 {manifest.base_sha256} does not "
            f"match the stock build {build.sha256}"
        )

    declared: dict[str, list[tuple[int, int]]] = {}
    for patch in resolved:
        low = patch.offset
        high = low + patch.length
        landed = art.plaintext[patch.image][low:high]
        if landed != patch.replace:
            raise PatchError(
                f"{artifact_path}: {patch.image} 0x{low:06x}+{patch.length} does "
                f"not hold the declared replacement: found {landed[:16].hex(' ')}, "
                f"expected {patch.replace[:16].hex(' ')}"
            )
        declared.setdefault(patch.image, []).append((low, high))

    # Two declared patches may touch (the reset slot ends where the version
    # starts), and then one changed run crosses both. Gaps are never bridged.
    declared = {name: merge_touching(ranges) for name, ranges in declared.items()}
    changed = []
    for spec in stock.images:
        for offset, length in changed_ranges(
            stock.plaintext[spec.name], art.plaintext[spec.name]
        ):
            covered = any(
                low <= offset and offset + length <= high
                for low, high in declared.get(spec.name, [])
            )
            if not covered:
                raise ContainerError(
                    f"{artifact_path}: {spec.name} 0x{offset:06x}+{length} differs "
                    "from the official image but no declared patch covers it"
                )
            changed.append(
                {
                    "image": spec.name,
                    "offset": f"0x{offset:06x}",
                    "flash": f"0x{spec.start + offset:08x}",
                    "length": length,
                }
            )

    tails = []
    for patch in resolved:
        if patch.role != "cave-payload" or patch.source_size is None:
            continue
        low = patch.offset + patch.source_size
        high = patch.offset + patch.length
        tail = art.plaintext[patch.image][low:high]
        if tail != b"\xff" * len(tail):
            raise ContainerError(
                f"{artifact_path}: {patch.image} 0x{low:06x} cave padding is not "
                f"erased ({tail[:16].hex(' ')}…)"
            )
        tails.append({"offset": f"0x{low:06x}", "length": len(tail)})

    payload = audit_payload(stock, resolved)
    return {
        "stock": {"path": str(stock_path), "sha256": sha256(stock_exe)},
        "artifact": {
            "path": str(artifact_path),
            "sha256": sha256(artifact),
            "size": len(artifact),
            "is_official_build": official,
        },
        "manifest": {"name": manifest.name, "sha256": manifest.sha256},
        "patches_landed": len(resolved),
        "changed_from_stock": changed,
        "cave_padding_erased": tails,
        "payload_verdict": payload["verdict"],
        "handler_vectors": payload["handler_vectors"],
        "code_hooks": payload["code_hooks"],
        "verdict": "ok",
    }


def build_artifact(
    exe_path: Path,
    manifest_path: Path,
    out_path: Path,
    report_path: Path | None = None,
) -> dict:
    exe, build = load_official(exe_path)
    extraction = extract(exe, build)
    manifest = load_manifest(manifest_path)
    patched, resolved = apply_patches(extraction, manifest)
    install_audit = classify_install_patches(extraction, resolved)
    payload_audit = audit_payload(extraction, resolved)
    recipe = build_recipe(extraction, resolved)
    out = rebuild(exe, extraction, patched)
    verification = verify_rebuild(out, extraction, patched)

    exe_changes = changed_ranges(exe, out)
    declared: list[tuple[int, int]] = []
    for patch in resolved:
        spec = next(s for s in extraction.images if s.name == patch.image)
        declared.append((spec.data_off + patch.offset, patch.length))
    declared.sort()
    unexpected = _unexpected_bytes(exe_changes, declared)
    if unexpected:
        raise PatcherError(
            "rebuild touched bytes outside the declared patches: "
            + ", ".join(f"0x{off:x}+{n}" for off, n in unexpected)
        )

    report = {
        "schema": SCHEMA_VERSION,
        "tool": "tools/patcher.py",
        "build": {"label": build.label, "sha256": build.sha256},
        "input": {
            "path": str(exe_path),
            "sha256": sha256(exe),
            "size": len(exe),
        },
        "manifest": {
            "path": str(manifest_path),
            "sha256": manifest.sha256,
            "name": manifest.name,
            "description": manifest.description,
            "patches": len(manifest.patches),
        },
        "patch": [
            {
                "image": p.image,
                "offset": f"0x{p.offset:x}",
                "flash": None if p.flash is None else f"0x{p.flash:08x}",
                "length": p.length,
                "expect": p.expect.hex(),
                "replace": p.replace.hex(),
                "role": p.role,
                "reason": p.reason,
            }
            for p in resolved
        ],
        "images": [
            {
                "name": spec.name,
                "flash": spec.flash_range,
                "size": spec.size,
                "before_sha256": sha256(extraction.plaintext[spec.name]),
                "after_sha256": sha256(patched[spec.name]),
                "changed": [
                    {
                        "offset": f"0x{off:x}",
                        "flash": f"0x{spec.start + off:08x}",
                        "length": length,
                    }
                    for off, length in changed_ranges(
                        extraction.plaintext[spec.name], patched[spec.name]
                    )
                ],
            }
            for spec in extraction.images
        ],
        "install": install_audit,
        "payload": payload_audit,
        "recipe": recipe,
        "container": {
            "changed_ranges": [
                {"offset": f"0x{off:x}", "length": length} for off, length in exe_changes
            ],
            "declared_ranges": [
                {"offset": f"0x{off:x}", "length": length} for off, length in declared
            ],
            "unexpected_ranges": [
                {"offset": f"0x{off:x}", "length": length} for off, length in unexpected
            ],
        },
        "output": {
            "path": str(out_path),
            "sha256": sha256(out),
            "size": len(out),
        },
        "verification": verification,
    }

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(out)
    report["roundtrip"] = verify_artifact(out_path, manifest_path, exe_path)
    if report_path is not None:
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def _unexpected_bytes(
    actual: list[tuple[int, int]], declared: list[tuple[int, int]]
) -> list[tuple[int, int]]:
    """Return changed runs that are not exactly a declared run."""
    allowed = {
        (off + i) for off, length in declared for i in range(length)
    }
    extra: list[tuple[int, int]] = []
    for off, length in actual:
        start = -1
        for i in range(length):
            if off + i in allowed:
                if start >= 0:
                    extra.append((start, off + i - start))
                    start = -1
            elif start < 0:
                start = off + i
        if start >= 0:
            extra.append((start, off + length - start))
    return extra


def roundtrip(exe_path: Path, out_dir: Path) -> dict:
    """No-op rebuild: the output must be byte-identical to the official EXE."""
    exe, build = load_official(exe_path)
    extraction = extract(exe, build)
    empty = Manifest(
        path=Path("<no-op>"),
        sha256=sha256(b""),
        name="no-op",
        description="identity round trip",
        base_sha256=build.sha256,
        patches=(),
    )
    patched, _resolved = apply_patches(extraction, empty)
    out = rebuild(exe, extraction, patched)
    verification = verify_rebuild(out, extraction, patched)

    diffs = changed_ranges(exe, out)
    out_path = out_dir / "noop-roundtrip.exe"
    out_dir.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(out)
    report = {
        "schema": SCHEMA_VERSION,
        "tool": "tools/patcher.py",
        "mode": "noop-roundtrip",
        "input": {"path": str(exe_path), "sha256": sha256(exe), "size": len(exe)},
        "output": {"path": str(out_path), "sha256": sha256(out), "size": len(out)},
        "byte_identical": exe == out,
        "container_diffs": len(diffs),
        "diff_ranges": [
            {"offset": f"0x{off:x}", "length": length} for off, length in diffs
        ],
        "verification": verification,
    }
    report_path = out_dir / "noop-roundtrip.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def inspect_container(exe_path: Path) -> dict:
    exe, build = load_official(exe_path)
    extraction = extract(exe, build)
    return {
        "schema": SCHEMA_VERSION,
        "tool": "tools/patcher.py",
        "build": {"label": build.label, "sha256": build.sha256, "size": build.size},
        "keystream": {
            "sha256": sha256(extraction.keystream),
            "period": PERIOD,
            "table_va": f"0x{KEYSTREAM_TABLE_VA:x}",
            "table": KEYSTREAM_TABLE.decode("ascii"),
            "confirmed_by": list(extraction.keystream_sources),
            "mode_recovery_outliers": dict(extraction.keystream_outliers),
        },
        "pe_checksum": struct.unpack_from("<I", exe, _checksum_offset(exe))[0],
        "images": [
            {
                "name": spec.name,
                "model": spec.model,
                "flash": spec.flash_range,
                "file_offset": f"0x{spec.data_off:x}",
                "size": spec.size,
                "sha256": sha256(extraction.plaintext[spec.name]),
            }
            for spec in extraction.images
        ],
    }


# --- external ROM-file path audit ------------------------------------------
#
# The E8 updater carries the data for an external ``*.mot`` ROM image
# (``App_Dialog_FOpen`` filter, ``Seq_File_Flashw`` -> ``FLASHW.FRM``) and a
# real ``TOpenDialog``, but the shipped build never consumes either. The
# audit below reports the raw evidence: where those strings live and which
# section references them. It is deliberately not a format parser -- there is
# no format in this binary to parse. See notes/PATCHER.md for the full trace.

EXTERNAL_ROM_ANCHORS = (
    b"ROM image files (*.mot)|*.mot|All files (*.*)|*.*",
    b"FLASHW.FRM",
    b"Seq_File_Flashw",
    b"#Seq_File_Flashw",
    b"App_Dialog_FOpen",
    b"#App_Dialog_FOpen",
)

#: The one code site that does look the default filename up. It stores the
#: result in the write-only ``clsMainSeq+0x98`` field (form init at 0x40243c).
DEFAULT_NAME_LOOKUP_VA = 0x40243C


@dataclass(frozen=True)
class Reference:
    va: int
    section: str


@dataclass(frozen=True)
class StringAnchor:
    text: str
    va: int
    section: str
    references: tuple[Reference, ...]


def file_offset_to_va(
    sections: Iterable[Section], offset: int
) -> tuple[int, str] | None:
    for section in sections:
        if section.raw_off <= offset < section.raw_off + section.raw_size:
            return section.va + (offset - section.raw_off), section.name
    return None


def scan_references(
    buf: bytes, sections: tuple[Section, ...], va: int
) -> tuple[Reference, ...]:
    """Every 32-bit little-endian value equal to ``va``, inside a section."""
    needle = struct.pack("<I", va)
    found: list[Reference] = []
    start = 0
    while True:
        offset = buf.find(needle, start)
        if offset < 0:
            return tuple(found)
        start = offset + 1
        where = file_offset_to_va(sections, offset)
        if where is not None:
            found.append(Reference(where[0], where[1]))


def find_strings(
    buf: bytes, sections: tuple[Section, ...], needle: bytes
) -> tuple[StringAnchor, ...]:
    """Locate a literal and report the dword references to each occurrence."""
    if not needle:
        raise ValueError("empty search string")
    hits: list[StringAnchor] = []
    start = 0
    while True:
        offset = buf.find(needle, start)
        if offset < 0:
            return tuple(hits)
        start = offset + 1
        where = file_offset_to_va(sections, offset)
        if where is None:
            continue
        va, section = where
        hits.append(
            StringAnchor(
                text=needle.decode("latin-1").rstrip("\x00"),
                va=va,
                section=section,
                references=scan_references(buf, sections, va),
            )
        )


def external_rom_evidence(exe_path: Path) -> dict:
    """Report whether the supported build wires an external ROM image at all."""
    exe, build = load_official(exe_path)
    sections = parse_sections(exe)
    anchors: list[StringAnchor] = []
    for needle in EXTERNAL_ROM_ANCHORS:
        anchors.extend(find_strings(exe, sections, needle))

    filter_texts = {
        "ROM image files (*.mot)|*.mot|All files (*.*)|*.*",
        "App_Dialog_FOpen",
    }
    filter_code_refs = [
        ref
        for anchor in anchors
        if anchor.text in filter_texts
        for ref in anchor.references
        if ref.section == ".text"
    ]
    flashw_code_refs = [
        ref
        for anchor in anchors
        if anchor.text == "FLASHW.FRM"
        for ref in anchor.references
        if ref.section == ".text"
    ]
    lookup_refs = [
        ref.va
        for anchor in anchors
        if anchor.text == "Seq_File_Flashw"
        for ref in anchor.references
        if ref.section == ".text"
    ]
    if lookup_refs not in ([], [DEFAULT_NAME_LOOKUP_VA]):
        raise ContainerError(
            "default-name lookup moved; re-trace the external path before "
            f"trusting this audit (found {[hex(va) for va in lookup_refs]})"
        )
    return {
        "schema": SCHEMA_VERSION,
        "tool": "tools/patcher.py",
        "build": {"label": build.label, "sha256": build.sha256},
        "image_source": "static .data descriptors (state 0x0e), not a file",
        "anchors": [
            {
                "text": anchor.text,
                "va": f"0x{anchor.va:x}",
                "section": anchor.section,
                "references": [
                    {"va": f"0x{ref.va:x}", "section": ref.section}
                    for ref in anchor.references
                ],
            }
            for anchor in anchors
        ],
        "verdict": {
            "dialog_filter_installed": bool(filter_code_refs),
            "default_name_opened_by_code": bool(flashw_code_refs),
            "default_name_lookup_sites": [f"0x{va:x}" for va in lookup_refs],
        },
        "external_rom_artifact": bool(filter_code_refs or flashw_code_refs),
        "reason": (
            "no code path opens an external ROM image: the *.mot filter and "
            "FLASHW.FRM value are referenced only from the embedded config "
            "table, and the selected/default path is stored in write-only "
            "clsMainSeq fields +0x9c/+0x98 that nothing reads"
        ),
    }


# --- install-path constraints (E8) -----------------------------------------
#
# The updater compares two classes of *image* bytes with the radio at install
# time (notes/UPDATER.md):
#
#   version  -- 8 ASCII bytes (16 for the DSP) at the address held in the
#               per-CPU record field +0x24. The radio's 32-byte identity
#               record is compared to this, byte for byte, to decide whether a
#               CPU needs the update. The CONTROLLER locates it through a
#               flash pointer.
#   variant  -- 10 bytes at the address held in record field +0x20
#               ("CTCSS AGC" here). They select the handshake variant byte
#               0x1e / 0x63 / 0x28; anything else aborts with 0x0a.
#
# A manifest may still patch inside them on purpose, but it should never do so
# by accident: changing these bytes changes what the updater believes the
# installed firmware is, not just what it writes.

@dataclass(frozen=True)
class InstallRegion:
    image: str
    offset: int
    length: int
    role: str
    expect: bytes


INSTALL_REGIONS: tuple[InstallRegion, ...] = (
    InstallRegion("M_app", 0x00480, 8, "version string", b"1.22-E00"),
    InstallRegion("M_app", 0xFC000, 10, "variant signature", b"CTCSS AGC\x00"),
    InstallRegion("F_app", 0xBF7F8, 4, "version pointer", bytes.fromhex("04 4c 08 08")),
    InstallRegion("F_app", 0x84C04, 8, "version string", b"1.21-000"),
    InstallRegion("S_app", 0x041C4, 8, "version string", b"1.01-E00"),
    InstallRegion("S_app", 0x00500, 10, "variant signature", b"CTCSS AGC\x00"),
    InstallRegion(
        "D_app",
        0x1000E,
        16,
        "version string (UTF-16BE)",
        "1.14-000".encode("utf-16-be"),
    ),
)


def install_regions(
    extraction: Extraction, *, allow_version_drift: bool = False
) -> tuple[InstallRegion, ...]:
    """Verify the pinned compared-bytes metadata against the decrypted images.

    ``allow_version_drift`` is for auditing a rebuilt artifact: a manifest may
    legitimately rewrite a version field (that is what an install trigger is),
    but a variant signature or the CONTROLLER version pointer must still be the
    pinned bytes. Audit output reports the version fields it actually found.
    """
    for region in INSTALL_REGIONS:
        body = extraction.plaintext[region.image]
        actual = body[region.offset:region.offset + region.length]
        if actual != region.expect:
            if allow_version_drift and region.role.startswith("version string"):
                continue
            raise ContainerError(
                f"install metadata is stale for {region.image} {region.role}: "
                f"expected {region.expect!r}, found {actual!r}"
            )
    return INSTALL_REGIONS


def _flash_start(extraction: Extraction, image: str) -> int:
    spec = next(spec for spec in extraction.images if spec.name == image)
    return spec.start


# --- identity block and install selection ----------------------------------
#
# The radio's identity reply (state 0x0b) is four 8-byte version records. The
# wire order is M,S,F,D while FUN_00408510 walks the records in M,F,S,D order
# and returns the first CPU whose record differs from its image's version
# string (notes/UPDATER.md). These helpers model exactly that comparison
# over the bytes the built EXE actually contains, so a rebuild's install
# behaviour can be checked without a radio.

#: Wire order of the 32-byte identity block.
IDENTITY_WIRE_ORDER = ("MAIN", "SUB", "CONTROLLER", "DSP")
#: Record order used by FUN_00408510 (M, F, S, D).
IDENTITY_RECORD_ORDER = ("MAIN", "CONTROLLER", "SUB", "DSP")
IDENTITY_RECORD_LENGTH = 8
IDENTITY_BLOCK_LENGTH = IDENTITY_RECORD_LENGTH * len(IDENTITY_WIRE_ORDER)

#: FUN_0040855c accepts alphanumerics plus '-', '.' and space.
IDENTITY_CHARSET = frozenset(
    "0123456789"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "-. "
)

#: FUN_004085ac rejects a record equal to the per-CPU placeholder mask
#: (VA 0x4a6876 for MAIN, 0x4a687f/0x4a6888/0x4a6891 for F/S/D).
PLACEHOLDER_MASKS = {
    "MAIN": b"X.XX-EXX",
    "SUB": b"X.XX-XXX",
    "CONTROLLER": b"X.XX-XXX",
    "DSP": b"X.XX-XXX",
}

#: Region byte 5 of these two records is the radio's region letter; a Japanese
#: (J) radio is rejected before any write, A and E are both accepted.
REGION_RECORD_CPUS = ("MAIN", "SUB")
ACCEPTED_REGION_LETTERS = (b"A", b"E", b"J")

#: The stock E8 radio identity, in wire order. This is what an unpatched
#: 5100 reports and therefore the baseline every trigger is measured against.
STOCK_IDENTITY = {
    "MAIN": b"1.22-E00",
    "SUB": b"1.01-E00",
    "CONTROLLER": b"1.21-000",
    "DSP": b"1.14-000",
}

#: Image name -> CPU name, for the version regions in INSTALL_REGIONS.
IMAGE_CPU = {"M_app": "MAIN", "F_app": "CONTROLLER", "S_app": "SUB", "D_app": "DSP"}


def parse_identity_block(block: bytes) -> dict[str, bytes]:
    """Split a 32-byte identity reply into per-CPU records in wire order."""
    if len(block) != IDENTITY_BLOCK_LENGTH:
        raise IdentityError(
            f"identity block must be {IDENTITY_BLOCK_LENGTH} bytes, got {len(block)}"
        )
    return {
        cpu: block[i * IDENTITY_RECORD_LENGTH:(i + 1) * IDENTITY_RECORD_LENGTH]
        for i, cpu in enumerate(IDENTITY_WIRE_ORDER)
    }


def check_identity_record(cpu: str, record: bytes) -> None:
    """Reject a record FUN_00408400/FUN_0040855c/FUN_004085ac would reject.

    Everything checked here happens before the version comparison, so a record
    that fails these rules never selects a CPU at all: the updater leaves boot
    mode (34 84 05) instead of emitting a selector.
    """
    if cpu not in PLACEHOLDER_MASKS:
        raise IdentityError(f"unknown CPU {cpu!r}")
    if len(record) != IDENTITY_RECORD_LENGTH:
        raise IdentityError(
            f"{cpu} identity record must be {IDENTITY_RECORD_LENGTH} bytes, "
            f"got {len(record)}"
        )
    try:
        text = record.decode("ascii")
    except UnicodeDecodeError as exc:
        raise IdentityError(f"{cpu} identity record {record!r} is not ASCII") from exc
    rejected = sorted({ch for ch in text if ch not in IDENTITY_CHARSET})
    if rejected:
        raise IdentityError(
            f"{cpu} identity record {text!r} uses characters the updater "
            f"rejects: {''.join(rejected)!r}"
        )
    if record == PLACEHOLDER_MASKS[cpu]:
        raise IdentityError(
            f"{cpu} identity record is the placeholder mask {text!r}"
        )
    if cpu in REGION_RECORD_CPUS:
        if record[5:6] not in ACCEPTED_REGION_LETTERS:
            raise IdentityError(
                f"{cpu} region letter {record[5:6]!r} is not one of "
                f"{', '.join(letter.decode() for letter in ACCEPTED_REGION_LETTERS)}"
            )


def boot_version_value(record: bytes) -> int:
    """The number FFFFC3E2 makes of a version: one hex nibble per character.

    `-`, `.`, `A`, `E` and `J` count as 0. Any other letter makes it all 0.
    """
    value = 0
    for char in record.decode("ascii"):
        if char not in "0123456789-.AEJ":
            return 0
        value = value << 4 | (int(char) if char.isdigit() else 0)
    return value


def check_boot_version(record: bytes) -> None:
    """Reject a MAIN version the boot block answers with FF (FFFFC423).

    It accepts the sent version only if it is not below stock 1.22-000.
    """
    if boot_version_value(record) < boot_version_value(b"1.22-000"):
        raise IdentityError(f"MAIN version {record!r} is below the boot block's 1.22 minimum")


def check_identity_block(block: bytes) -> dict[str, bytes]:
    """Validate a full identity block the way the updater's parser does."""
    identity = parse_identity_block(block)
    for cpu in IDENTITY_WIRE_ORDER:
        check_identity_record(cpu, identity[cpu])
    if identity["SUB"][6:7] == b"X" and identity["MAIN"][6:7] != b"X":
        raise IdentityError(
            "SUB X qualifier requires the MAIN X qualifier; the updater forces "
            "SUB's flag to 0 otherwise"
        )
    return identity


def installed_versions(
    extraction: Extraction, *, allow_version_drift: bool = False
) -> dict[str, bytes]:
    """The image-side version string each identity record is compared with.

    MAIN, SUB and CONTROLLER are 8 ASCII bytes.  DSP's image field is UTF-16BE
    (16 bytes) and FUN_004085ac expands the radio's record the same way, so
    both sides are normalised to the plain 8-character ASCII form here.
    """
    versions: dict[str, bytes] = {}
    for region in install_regions(extraction, allow_version_drift=allow_version_drift):
        if not region.role.startswith("version string"):
            continue
        cpu = IMAGE_CPU[region.image]
        body = extraction.plaintext[region.image][
            region.offset:region.offset + region.length
        ]
        if region.role.endswith("(UTF-16BE)"):
            try:
                body = body.decode("utf-16-be").encode("ascii")
            except UnicodeDecodeError as exc:
                raise ContainerError(
                    f"{cpu} version field is not decodable UTF-16BE: {body!r}"
                ) from exc
        versions[cpu] = body
    missing = [cpu for cpu in IDENTITY_RECORD_ORDER if cpu not in versions]
    if missing:
        raise ContainerError(f"no installed version for {', '.join(missing)}")
    return versions


def install_selection(
    extraction: Extraction,
    identity: Mapping[str, bytes],
    *,
    allow_version_drift: bool = False,
) -> dict:
    """Model FUN_00408510 over the versions the rebuilt images carry.

    State 0x0c: every record matches its image -> state 0x29, nothing to do.
    State 0x0d: the first record in M,F,S,D order that differs is selected.
    Direction (radio older / radio newer) only picks the operator page; both
    directions still select the CPU and write it, which is why a stock updater
    can be made to select MAIN by a radio that reports a newer version.
    """
    versions = installed_versions(extraction, allow_version_drift=allow_version_drift)
    missing = [cpu for cpu in IDENTITY_WIRE_ORDER if cpu not in identity]
    if missing:
        raise IdentityError(f"identity is missing {', '.join(missing)}")
    unknown = sorted(set(identity) - set(IDENTITY_WIRE_ORDER))
    if unknown:
        raise IdentityError(f"identity has unknown CPUs: {', '.join(unknown)}")
    comparisons = []
    selected = None
    for cpu in IDENTITY_RECORD_ORDER:
        record = bytes(identity[cpu])
        check_identity_record(cpu, record)
        image = versions[cpu]
        if record == image:
            relation = "equal"
        elif record < image:
            relation = "radio-older"
        else:
            relation = "radio-newer"
        if relation != "equal" and selected is None:
            selected = cpu
        comparisons.append(
            {
                "cpu": cpu,
                "radio": record.decode("ascii"),
                "image": image.decode("ascii"),
                "relation": relation,
            }
        )
    return {
        "verdict": "update-needed" if selected else "up-to-date",
        "selected": selected,
        "selected_frame": (
            None if selected is None
            else f"34 84 {IDENTITY_WIRE_ORDER.index(selected):02x}"
        ),
        "comparisons": comparisons,
    }


def _region_text(region: InstallRegion, body: bytes) -> str:
    """Decode a version region to its plain 8-character form for inspection."""
    if region.role.endswith("(UTF-16BE)"):
        return body.decode("utf-16-be", "replace")
    return body.decode("ascii", "replace")


def _check_trigger_replacement(region: InstallRegion, replacement: bytes) -> None:
    """Every compared byte a trigger writes must still be a usable version.

    The replacement is what the radio will parse as its own firmware version
    and report back in the next identity block, so it has to satisfy the same
    rules FUN_00408400/FUN_0040855c/FUN_004085ac apply to that record: the
    accepted charset, the per-CPU placeholder mask, and the region letter at
    byte 5 (which the host parses to decide A/E/J handling).
    """
    current = _region_text(region, region.expect)
    proposed = _region_text(region, replacement)
    if len(proposed) != IDENTITY_RECORD_LENGTH or len(proposed) != len(current):
        raise ManifestError(
            f"install-trigger in {region.image} must keep the "
            f"{len(current)}-character version shape, got {proposed!r}"
        )
    rejected = sorted({ch for ch in proposed if ch not in IDENTITY_CHARSET})
    if rejected:
        raise ManifestError(
            f"install-trigger in {region.image} writes characters the updater "
            f"rejects: {''.join(rejected)!r} in {proposed!r}"
        )
    if proposed == PLACEHOLDER_MASKS[IMAGE_CPU[region.image]].decode("ascii"):
        raise ManifestError(
            f"install-trigger in {region.image} writes the placeholder mask "
            f"{proposed!r}"
        )
    if proposed[5] != current[5]:
        raise ManifestError(
            f"install-trigger in {region.image} must keep the region letter at "
            f"byte 5 ({current[5]!r}), got {proposed[5]!r}"
        )


def _payload_links(
    entries: Sequence[tuple[str, int | None, bytes, bytes, bool]],
    where: str,
) -> dict[int, dict]:
    """Cross-check a manifest's carrier patches against each other.

    Two things only make sense relative to a cave payload in the *same*
    manifest, and both are refused here rather than discovered after flashing:

    * a handler vector must point into one of the payloads' own byte ranges
      (pointing at stock code or at nothing is a mistake every time);
    * a code hook displaces instructions, so the displaced bytes must appear
      verbatim in one of the payloads — that is the evidence the cave replays
      them. An entry may opt out explicitly with `displaced_in_payload = false`.

    Returns per-index notes for the build report.
    """
    payloads = [
        (i, normalize_address(at, f"{where} patch[{i}].at"), replace)
        for i, (role, at, _expect, replace, _displaced) in enumerate(entries)
        if role == "cave-payload"
    ]
    if not payloads:
        for i, (role, _at, _expect, _replace, _displaced) in enumerate(entries):
            if role in CAVE_ROLES:
                raise ManifestError(
                    f"{where} patch[{i}]: role '{role}' needs a 'cave-payload' "
                    "in the same manifest to live in"
                )
        return {}

    links: dict[int, dict] = {}
    for i, (role, at, expect, replace, displaced) in enumerate(entries):
        if role == "handler-vector":
            target = normalize_address(
                int.from_bytes(replace, "big"), f"{where} patch[{i}].replace"
            )
            home = next(
                (
                    (j, offset)
                    for j, low, body in payloads
                    if low <= target < low + len(body)
                    for offset in [target - low]
                ),
                None,
            )
            if home is None:
                raise ManifestError(
                    f"{where} patch[{i}]: handler vector 0x{target:06x} does not "
                    "point into a cave payload of this manifest"
                )
            links[i] = {"payload_index": home[0], "payload_offset": home[1]}
        elif role == "code-hook":
            home = next(
                ((j, body.find(expect)) for j, _low, body in payloads
                 if expect in body),
                None,
            )
            if displaced and home is None:
                raise ManifestError(
                    f"{where} patch[{i}]: displaced bytes {expect.hex(' ')} do not "
                    "appear in any cave payload; the cave must replay them, or "
                    "set 'displaced_in_payload = false' with a reason"
                )
            links[i] = {
                "payload_index": None if home is None else home[0],
                "payload_offset": None if home is None else home[1],
                "displaced_verbatim": bool(displaced and home is not None),
            }
    return links


def audit_payload(
    extraction: Extraction, resolved: Sequence[ResolvedPatch]
) -> dict:
    """Describe the cave/vector/hook structure of a manifest against the stock."""
    entries = [
        (p.role, p.flash, p.expect, p.replace, p.displaced_in_payload)
        for p in resolved
    ]
    links = _payload_links(entries, "manifest")
    payloads: list[dict] = []
    for index, patch in enumerate(resolved):
        if patch.role != "cave-payload":
            continue
        assert patch.flash is not None
        cave = cave_for(patch.flash, patch.length, "cave payload")
        assert cave is not None  # load_manifest proved it
        low = normalize_address(patch.flash)
        payloads.append(
            {
                "index": index,
                "file": patch.source,
                "file_sha256": patch.source_sha256,
                "file_pin": patch.source_pin,
                "loaded_bytes": patch.source_size,
                "image_bytes": patch.length,
                "padding_ff": patch.length - (patch.source_size or patch.length),
                "flash": f"0x{low:06x}",
                "hardware": f"0x{hardware_address(patch.flash):08x}",
                "cave": cave.name,
                "cave_headroom": (
                    normalize_address(cave.end) - (low + patch.length)
                ),
                "erased_guard": patch.expect == b"\xff" * patch.length,
            }
        )

    vectors = []
    hooks = []
    for index, patch in enumerate(resolved):
        link = links.get(index)
        if link is None:
            continue
        assert patch.flash is not None
        low = normalize_address(patch.flash)
        if patch.role == "handler-vector":
            target = normalize_address(int.from_bytes(patch.replace, "big"))
            vectors.append(
                {
                    "index": index,
                    "flash": f"0x{low:06x}",
                    "hardware": f"0x{hardware_address(patch.flash):08x}",
                    "from": patch.expect.hex(),
                    "to": patch.replace.hex(),
                    "target": f"0x{target:06x}",
                    "target_hardware": f"0x{hardware_address(target):08x}",
                    "payload_index": link["payload_index"],
                    "payload_offset": link["payload_offset"],
                }
            )
        else:
            hooks.append(
                {
                    "index": index,
                    "flash": f"0x{low:06x}",
                    "hardware": f"0x{hardware_address(patch.flash):08x}",
                    "displaced": patch.expect.hex(),
                    "replace": patch.replace.hex(),
                    "displaced_in_payload": link["displaced_verbatim"],
                    "payload_index": link["payload_index"],
                    "payload_offset": link["payload_offset"],
                }
            )

    triggers = [p for p in resolved if p.role == "install-trigger"]
    return {
        "caves": [
            {
                "name": cave.name,
                "start": f"0x{cave.start:08x}",
                "end": f"0x{cave.end:08x}",
                "canonical": cave.canonical,
                "length": cave.length,
                "unit": cave.unit,
            }
            for cave in CAVE_REGIONS
        ],
        "payloads": payloads,
        "handler_vectors": vectors,
        "code_hooks": hooks,
        "install_triggers": len(triggers),
        "verdict": "payload" if payloads else "no-payload",
    }


def classify_install_patches(
    extraction: Extraction, resolved: Sequence[ResolvedPatch]
) -> dict:
    """Separate deliberate version triggers from accidental metadata edits.

    An install trigger must replace one complete version field and nothing
    else.  Partial version edits and variant/pointer edits are never accepted
    as triggers: they remain payload mistakes even when a manifest author tries
    to label them otherwise.
    """
    regions = install_regions(extraction)
    patches = []
    protected_hits = install_triggers = unintended = 0
    for patch in resolved:
        overlaps = [
            region
            for region in regions
            if region.image == patch.image
            and patch.offset < region.offset + region.length
            and region.offset < patch.offset + patch.length
        ]
        protected_hits += len(overlaps)
        intentional = False
        if patch.role == "install-trigger":
            if len(overlaps) != 1:
                raise ManifestError(
                    f"install-trigger patch in {patch.image} must overlap exactly "
                    "one version field"
                )
            region = overlaps[0]
            if (
                not region.role.startswith("version string")
                or patch.offset != region.offset
                or patch.length != region.length
            ):
                raise ManifestError(
                    f"install-trigger patch in {patch.image} must replace the "
                    f"complete {region.role} at 0x{region.offset:x}"
                )
            if patch.expect == patch.replace:
                raise ManifestError("install-trigger replacement must change the version")
            _check_trigger_replacement(region, patch.replace)
            intentional = True
            install_triggers += 1
        elif overlaps:
            unintended += len(overlaps)
        patches.append(
            {
                "image": patch.image,
                "offset": f"0x{patch.offset:x}",
                "flash": f"0x{_flash_start(extraction, patch.image) + patch.offset:08x}",
                "length": patch.length,
                "role": patch.role,
                "overlaps": [region.role for region in overlaps],
                "intentional_install_trigger": intentional,
                "reason": patch.reason,
            }
        )
    verdict = (
        "flagged" if unintended
        else "install-trigger" if install_triggers
        else "safe-no-trigger"
    )
    return {
        "patches": patches,
        "protected_hits": protected_hits,
        "install_triggers": install_triggers,
        "unintended_protected_hits": unintended,
        "verdict": verdict,
    }


def install_check(exe_path: Path, manifest_path: Path) -> dict:
    """Report which patches land inside bytes the updater compares at install."""
    exe, build = load_official(exe_path)
    extraction = extract(exe, build)
    manifest = load_manifest(manifest_path)
    resolved = resolve_patches(extraction, manifest)
    audit = classify_install_patches(extraction, resolved)
    regions = install_regions(extraction)

    return {
        "schema": SCHEMA_VERSION,
        "tool": "tools/patcher.py",
        "build": {"label": build.label, "sha256": build.sha256},
        "manifest": {
            "path": str(manifest_path),
            "sha256": manifest.sha256,
            "name": manifest.name,
            "patches": len(manifest.patches),
        },
        "regions": [
            {
                "image": region.image,
                "offset": f"0x{region.offset:x}",
                "flash": f"0x{_flash_start(extraction, region.image) + region.offset:08x}",
                "length": region.length,
                "role": region.role,
                "bytes": region.expect.hex(),
            }
            for region in regions
        ],
        **audit,
    }


def _checksum_offset(buf: bytes) -> int:
    e_lfanew = struct.unpack_from("<I", buf, 0x3C)[0]
    opt = e_lfanew + 0x18
    return opt + 64


# --- selftest + CLI --------------------------------------------------------


def selftest() -> int:
    key = generate_keystream()
    assert len(key) == PERIOD
    assert sha256(key) == KEYSTREAM_SHA256
    # The period is a consequence of the table sum, not a stored constant.
    assert sum(KEYSTREAM_TABLE) & 0xFF == 183
    assert len(KEYSTREAM_TABLE) == 27
    assert key[:27] != key[27:54]
    assert key[:PERIOD] == key
    assert generate_keystream(KEYSTREAM_TABLE, 2 * PERIOD)[PERIOD:] == key
    assert xor(xor(b"round trip", key), key) == b"round trip"
    assert changed_ranges(b"abcdef", b"abXdeY") == [(2, 1), (5, 1)]
    assert changed_ranges(b"aaaa", b"aaaa") == []
    print(f"keystream sha256 {KEYSTREAM_SHA256}")
    print("selftest ok")
    return 0


def _cmd_inspect(args: argparse.Namespace) -> int:
    report = inspect_container(Path(args.exe))
    text = json.dumps(report, indent=2)
    print(text)
    if args.json:
        Path(args.json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.json).write_text(text + "\n", encoding="utf-8")
    return 0


def _cmd_build(args: argparse.Namespace) -> int:
    report = build_artifact(
        Path(args.exe), Path(args.manifest), Path(args.output),
        Path(args.report) if args.report else None,
    )
    print(f"input  {report['input']['sha256']}  {report['input']['size']} B")
    print(f"output {report['output']['sha256']}  {report['output']['size']} B")
    print(
        f"patches {len(report['patch'])}  "
        f"container ranges {len(report['container']['changed_ranges'])}  "
        f"unexpected {len(report['container']['unexpected_ranges'])}"
    )
    for item in report["patch"]:
        expect, replace = item["expect"], item["replace"]
        if len(expect) > 40:
            expect = f"{expect[:32]}…({item['length']} B)"
            replace = f"{replace[:32]}…"
        print(
            f"  {item['image']:9s} {item['flash'] or item['offset']:>10s} "
            f"{item['role']:14s} {expect} -> {replace}"
        )
    payload = report["payload"]
    for item in payload["payloads"]:
        print(
            f"payload {item['flash']} ({item['hardware']}) {item['cave']} "
            f"{item['loaded_bytes']} B + {item['padding_ff']} B padding, "
            f"headroom {item['cave_headroom']} B"
        )
    for item in payload["handler_vectors"]:
        print(
            f"vector  {item['flash']} ({item['hardware']}) {item['from']} -> "
            f"{item['to']} = {item['target_hardware']}"
        )
    for item in payload["code_hooks"]:
        print(
            f"hook    {item['flash']} ({item['hardware']}) displaces "
            f"{item['displaced']} (replayed in payload: "
            f"{item['displaced_in_payload']})"
        )
    print(
        f"roundtrip ok: {report['roundtrip']['patches_landed']} patch(es) "
        f"re-read from {report['output']['path']}, "
        f"{len(report['roundtrip']['changed_from_stock'])} changed run(s) "
        "all declared"
    )
    return 0


def _cmd_payload_check(args: argparse.Namespace) -> int:
    report = verify_artifact(
        Path(args.artifact), Path(args.manifest), Path(args.stock)
    )
    text = json.dumps(report, indent=2)
    print(text)
    if args.json:
        Path(args.json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.json).write_text(text + "\n", encoding="utf-8")
    return 0


def _cmd_external_rom(args: argparse.Namespace) -> int:
    report = external_rom_evidence(Path(args.exe))
    text = json.dumps(report, indent=2)
    print(text)
    if args.json:
        Path(args.json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.json).write_text(text + "\n", encoding="utf-8")
    return 0


def _cmd_install_check(args: argparse.Namespace) -> int:
    report = install_check(Path(args.exe), Path(args.manifest))
    text = json.dumps(report, indent=2)
    print(text)
    if args.json:
        Path(args.json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.json).write_text(text + "\n", encoding="utf-8")
    return 1 if report["unintended_protected_hits"] else 0


def _cmd_install_select(args: argparse.Namespace) -> int:
    exe, build, official = load_artifact(Path(args.exe))
    extraction = extract(exe, build, verify_hashes=official)
    records = [item.strip() for item in args.identity.split(",")] if args.identity else []
    if records:
        if len(records) != len(IDENTITY_WIRE_ORDER):
            print(
                f"error: --identity needs {len(IDENTITY_WIRE_ORDER)} comma-separated "
                f"records in wire order {'/'.join(IDENTITY_WIRE_ORDER)}",
                file=sys.stderr,
            )
            return 1
        identity = check_identity_block(
            b"".join(record.encode("ascii") for record in records)
        )
    else:
        identity = dict(STOCK_IDENTITY)
    selection = install_selection(
        extraction, identity, allow_version_drift=not official
    )
    report = {
        "schema": SCHEMA_VERSION,
        "tool": "tools/patcher.py",
        "build": {"label": build.label, "sha256": build.sha256},
        "input": {
            "path": str(args.exe),
            "sha256": sha256(exe),
            "official_build": official,
        },
        "identity": {
            cpu: identity[cpu].decode("ascii") for cpu in IDENTITY_WIRE_ORDER
        },
        "identity_block": b"".join(
            identity[cpu] for cpu in IDENTITY_WIRE_ORDER
        ).hex(),
        "stock_identity": {
            cpu: STOCK_IDENTITY[cpu].decode("ascii") for cpu in IDENTITY_WIRE_ORDER
        },
        **selection,
    }
    text = json.dumps(report, indent=2)
    print(text)
    if args.json:
        Path(args.json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.json).write_text(text + "\n", encoding="utf-8")
    if args.expect:
        wanted = None if args.expect == "none" else args.expect
        if selection["selected"] != wanted:
            print(
                f"error: expected {args.expect}, updater selects "
                f"{selection['selected']}",
                file=sys.stderr,
            )
            return 1
    return 0


def _cmd_roundtrip(args: argparse.Namespace) -> int:
    report = roundtrip(Path(args.exe), Path(args.out_dir))
    print(f"input  {report['input']['sha256']}")
    print(f"output {report['output']['sha256']}")
    print(f"byte-identical: {report['byte_identical']}  diffs: {report['container_diffs']}")
    return 0 if report["byte_identical"] and report["container_diffs"] == 0 else 1


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Deterministic offline patcher for the ID-5100 E8 updater."
    )
    sub = parser.add_subparsers(dest="command", required=True)

    p_inspect = sub.add_parser("inspect", help="verify and list the container")
    p_inspect.add_argument("exe")
    p_inspect.add_argument("--json", metavar="PATH")
    p_inspect.set_defaults(func=_cmd_inspect)

    p_build = sub.add_parser("build", help="apply a manifest and rebuild the EXE")
    p_build.add_argument("exe")
    p_build.add_argument("manifest")
    p_build.add_argument("-o", "--output", required=True)
    p_build.add_argument("--report", metavar="PATH")
    p_build.set_defaults(func=_cmd_build)

    p_install = sub.add_parser(
        "install-check",
        help="flag patches inside bytes the updater compares at install time",
    )
    p_install.add_argument("exe")
    p_install.add_argument("manifest")
    p_install.add_argument("--json", metavar="PATH")
    p_install.set_defaults(func=_cmd_install_check)

    p_select = sub.add_parser(
        "install-select",
        help="show which CPU the EXE's own version bytes select for an identity",
    )
    p_select.add_argument("exe")
    p_select.add_argument(
        "--identity",
        metavar="M,S,F,D",
        help=(
            "four comma-separated 8-byte identity records in wire order "
            "MAIN,SUB,CONTROLLER,DSP (default: the stock E8 identity)"
        ),
    )
    p_select.add_argument(
        "--expect",
        choices=list(IDENTITY_WIRE_ORDER) + ["none"],
        help="exit 1 unless the updater selects this CPU (or 'none')",
    )
    p_select.add_argument("--json", metavar="PATH")
    p_select.set_defaults(func=_cmd_install_select)

    p_payload = sub.add_parser(
        "payload-check",
        help="unpack a built artifact and hold it to its manifest",
    )
    p_payload.add_argument("artifact")
    p_payload.add_argument("manifest")
    p_payload.add_argument(
        "--stock", default="extracted/5100_fu_release_e8.exe",
        help="the official updater the artifact was built from",
    )
    p_payload.add_argument("--json", metavar="PATH")
    p_payload.set_defaults(func=_cmd_payload_check)

    p_ext = sub.add_parser(
        "external-rom",
        help="audit whether this build wires an external ROM image at all",
    )
    p_ext.add_argument("exe")
    p_ext.add_argument("--json", metavar="PATH")
    p_ext.set_defaults(func=_cmd_external_rom)

    p_trip = sub.add_parser("roundtrip", help="prove a no-op rebuild is identical")
    p_trip.add_argument("exe")
    p_trip.add_argument("--out-dir", default="work/patcher")
    p_trip.set_defaults(func=_cmd_roundtrip)

    sub.add_parser("selftest", help="check the keystream and diff helpers").set_defaults(
        func=lambda _args: selftest()
    )

    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except PatcherError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
