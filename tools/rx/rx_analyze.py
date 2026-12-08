#!/usr/bin/env python3
"""Reproducible Ghidra analysis of the ID-5100 MAIN (Renesas RX) images.

Why this script exists
----------------------
Stock Ghidra has **no** Renesas RX processor.  The images here are RX610
(`R5F56106WNBG`, service-manual part `DX-3484A-2`) code in **big-endian data**
mode (MDE = 1), which means instructions are still little-endian but each
32-bit instruction word appears byte-reversed in the image.  Both facts come
from evidence recorded in ``notes/FIRMWARE-ARCH.md``; the language support
comes from the third-party ``rx-proc-ghidra`` extension:

    language id  RX:BE:32:RXv2   (RXv1/RXv2 ISA, big-endian data)

Ghidra's raw ``BinaryLoader`` in the pyghidra API silently ignores the
``baseAddr`` loader argument (verified: the block stays at 0), so the image
base is applied with ``Program.setImageBase()`` *before* analysis.  That
matters: the extension's "RX Vector Tables" analyzer only resolves the fixed
vector table when the program really sits at its flash address.

Setup (see notes/FIRMWARE-ARCH.md for the pinned versions):

    export GHIDRA_INSTALL_DIR=/opt/ghidra
    # rx-proc-ghidra v0.2.1 unzipped into
    #   ~/.config/ghidra/<ghidra-settings-dir>/Extensions/rx-proc-ghidra
    mise x python@3.12 -- pip install pyghidra

Usage:

    GHIDRA_INSTALL_DIR=/opt/ghidra mise x python@3.12 -- \
        tools/rx/rx_analyze.py --project work/rx/project --out work/rx

Re-running reuses the saved project (no re-analysis) and only refreshes the
exports.  ``--reimport`` throws the programs away and starts over.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import sys
import time

import pyghidra

# Explicit entry points for images with no in-image vector table.  Raw binaries
# give Ghidra nothing to seed analysis from, so the loader is seeded by hand.
# M_loader: 0x290 is where the updater's window starts and the first
# instruction (ADD #-0x10c,SP,SP) is a valid function prologue.
ENTRY = {"M_loader": 0x00000290}

# image -> (sha256 of decrypted bytes, load base, language id, notes)
IMAGES = {
    "M_app": (
        "c69ea05a03ff9fad80c96e3259d877d8f4127afbaf9e8d85071124e53f1b4c9e",
        0xFFF00000,
        "RX:BE:32:RXv2",
        "1 MB flash window 0x00f00000-0x00ffffff (updater) = 0xfff00000-0xffffffff",
    ),
    "M_loader": (
        "483b17f2ff0c84068d4466c79e91f736405d88559a57515c2bc1c3a0151fa90e",
        0x00000290,
        "RX:BE:32:RXv2",
        "860-byte RAM loader, updater window 0x00000290-0x000005eb, entry at 0x290",
    ),
}

IMAGE_DIR = "work/images"
MIN_STRING = 4
PERIPHERAL = [(0x00080000, 0x00100000, "RX610 peripheral I/O"),
              (0xFFF00000, 0x100000000, "flash image"),
              (0x00000000, 0x00080000, "RAM / vector area")]


def sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def log(msg: str) -> None:
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def import_program(project, name, path, base, lang):
    from pyghidra import program_loader

    res = (program_loader()
           .project(project)
           .source(path)
           .name(name)
           .loaders("BinaryLoader")
           .language(lang)
           .load())
    prog = res.getPrimaryDomainObject()
    space = prog.getAddressFactory().getDefaultAddressSpace()
    tx = prog.startTransaction("set image base")
    try:
        prog.setImageBase(space.getAddress(base), True)
    finally:
        prog.endTransaction(tx, True)
    if prog.getImageBase().getOffset() != base:
        raise SystemExit(f"{name}: image base is {prog.getImageBase()}, wanted {base:#x}")
    entry = ENTRY.get(name)
    if entry is not None:
        from ghidra.app.cmd.disassemble import DisassembleCommand
        from ghidra.app.cmd.function import CreateFunctionCmd

        addr = space.getAddress(entry)
        tx = prog.startTransaction("seed entry")
        try:
            DisassembleCommand(addr, None, True).applyTo(prog, pyghidra.task_monitor())
            CreateFunctionCmd(addr).applyTo(prog, pyghidra.task_monitor())
        finally:
            prog.endTransaction(tx, True)
        n = prog.getListing().getNumInstructions()
        if n == 0:
            raise SystemExit(f"{name}: seeded disassembly at {entry:#x} produced no code")
        log(f"{name}: seeded {n} instructions from entry {entry:#x}")
    return prog


def read_block(prog, block):
    """Return the block's bytes as a python bytes object."""
    import jpype

    size = int(block.getSize())
    buf = jpype.JByte[size]
    prog.getMemory().getBytes(block.getStart(), buf, 0, size)
    return bytes((b & 0xFF) for b in buf)


def scan_strings(prog):
    """Yield (address, bytes) for printable ASCII runs of MIN_STRING or more."""
    for block in prog.getMemory().getBlocks():
        if not block.isInitialized():
            continue
        data = read_block(prog, block)
        start = block.getStart().getOffset()
        i = 0
        while i < len(data):
            b = data[i]
            if 0x20 <= b < 0x7F:
                j = i
                while j < len(data) and 0x20 <= data[j] < 0x7F:
                    j += 1
                if j - i >= MIN_STRING:
                    yield start + i, data[i:j]
                i = j
            else:
                i += 1


def export(prog, name, outdir, decompile=True):
    from ghidra.program.model.symbol import RefType

    fm = prog.getFunctionManager()
    listing = prog.getListing()
    mem = prog.getMemory()
    space = prog.getAddressFactory().getDefaultAddressSpace()
    os.makedirs(outdir, exist_ok=True)

    # ---- function list -----------------------------------------------------
    funcs = sorted(fm.getFunctions(True), key=lambda f: f.getEntryPoint().getOffset())
    fpath = os.path.join(outdir, f"{name}.functions.tsv")
    with open(fpath, "w") as fh:
        fh.write("entry\tsize\tname\n")
        for f in funcs:
            fh.write(f"{f.getEntryPoint()}\t{f.getBody().getNumAddresses()}\t{f.getName()}\n")
    log(f"{name}: {len(funcs)} functions -> {fpath}")

    # ---- listing -----------------------------------------------------------
    lpath = os.path.join(outdir, f"{name}.lst")
    with open(lpath, "w") as fh:
        for ins in listing.getInstructions(True):
            raw = " ".join(f"{b & 0xFF:02x}" for b in ins.getBytes())
            fh.write(f"{ins.getAddress()} {raw}\t{ins}\n")
    log(f"{name}: {listing.getNumInstructions()} instructions -> {lpath}")

    # ---- strings + xrefs ---------------------------------------------------
    refs = prog.getReferenceManager()
    spath = os.path.join(outdir, f"{name}.strings.tsv")
    nstr = 0
    with open(spath, "w") as fh:
        fh.write("address\trefs\tfunction\ttext\n")
        for addr, data in scan_strings(prog):
            a = space.getAddress(addr)
            sites = []
            for r in refs.getReferencesTo(a):
                fa = r.getFromAddress()
                fn = fm.getFunctionContaining(fa)
                sites.append(f"{fa}:{fn.getName() if fn else '-'}")
            text = data.decode("latin-1").replace("\t", "\\t").replace("\n", "\\n")
            fh.write(f"{a}\t{len(sites)}\t{';'.join(sites[:12])}\t{text}\n")
            nstr += 1
    log(f"{name}: {nstr} strings -> {spath}")

    # ---- code references to absolute addresses ----------------------------
    # Anything a branch or memory operand resolves to, bucketed by region.
    # Used to see which peripheral windows the firmware actually touches.
    rpath = os.path.join(outdir, f"{name}.refs.tsv")
    counts = {}
    with open(rpath, "w") as fh:
        fh.write("target\tcount\tregion\n")
        for ins in listing.getInstructions(True):
            for r in ins.getReferencesFrom():
                if r.getReferenceType() == RefType.THUNK:
                    continue
                t = r.getToAddress().getOffset()
                counts[t] = counts.get(t, 0) + 1
        for t, c in sorted(counts.items()):
            region = "other"
            for lo, hi, label in PERIPHERAL:
                if lo <= t < hi:
                    region = label
                    break
            fh.write(f"{t:#010x}\t{c}\t{region}\n")
    log(f"{name}: {len(counts)} distinct reference targets -> {rpath}")

    # ---- decompilation -----------------------------------------------------
    if not decompile:
        return
    from ghidra.app.decompiler import DecompInterface

    dpath = os.path.join(outdir, f"{name}.decomp")
    os.makedirs(dpath, exist_ok=True)
    dec = DecompInterface()
    dec.openProgram(prog)
    dec.setSimplificationStyle("decompile")
    monitor = pyghidra.task_monitor()
    index = open(os.path.join(dpath, "INDEX.txt"), "w")
    written = 0
    t0 = time.time()
    for i, f in enumerate(funcs):
        ep = f.getEntryPoint()
        dest = os.path.join(dpath, f"{ep.getOffset():08x}_{f.getName()}.c")
        res = dec.decompileFunction(f, 45, monitor)
        if res and res.decompileCompleted():
            with open(dest, "w") as fh:
                fh.write(f"// {f.getName()} @ {ep}\n")
                fh.write(res.getDecompiledFunction().getC())
            index.write(dest + "\n")
            written += 1
        if i % 250 == 0:
            log(f"{name}: decompile {i}/{len(funcs)} ({time.time() - t0:.0f}s)")
    index.close()
    log(f"{name}: {written} decompiled functions -> {dpath}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--project", default="work/rx/project")
    ap.add_argument("--out", default="work/rx")
    ap.add_argument("--images", default=IMAGE_DIR)
    ap.add_argument("--reimport", action="store_true")
    ap.add_argument("--only", default=None, help="analyse just this image name")
    ap.add_argument("--no-decomp", action="store_true")
    args = ap.parse_args()

    pyghidra.start()
    from pyghidra import open_project

    args.project = os.path.abspath(args.project)
    args.out = os.path.abspath(args.out)
    os.makedirs(args.project, exist_ok=True)
    project = open_project(args.project, os.path.basename(args.project.rstrip("/")), create=True)

    for name, (want, base, lang, note) in IMAGES.items():
        if args.only and name != args.only:
            continue
        path = os.path.join(args.images, name + ".bin")
        if not os.path.exists(path):
            raise SystemExit(f"missing {path}: run tools/unpack.py first")
        got = sha256(path)
        if got != want:
            raise SystemExit(f"{path}: sha256 {got} != pinned {want}")
        log(f"{name}: sha256 ok, base {base:#x}, {lang} ({note})")

        prog = None
        if not args.reimport:
            root = project.getProjectData().getRootFolder()
            existing = [f for f in root.getFiles() if f.getName() == name]
            if existing:
                prog = existing[0].getDomainObject(project, False, False,
                                                   pyghidra.task_monitor())
        imported = prog is None
        if prog is None:
            prog = import_program(project, name, path, base, lang)
            log(f"{name}: imported, analysing")
            pyghidra.analyze(prog)
            log(f"{name}: analysed ({prog.getFunctionManager().getFunctionCount()} functions)")
        else:
            log(f"{name}: reusing analysed program from project")

        export(prog, name, args.out, decompile=not args.no_decomp)
        if imported:
            # ProgramLoader only stages the program; make it a project file.
            root = project.getProjectData().getRootFolder()
            if not [f for f in root.getFiles() if f.getName() == name]:
                df = root.createFile(name, prog, pyghidra.task_monitor())
                df.save(pyghidra.task_monitor())
        elif prog.getDomainFile().isInWritableProject():
            prog.getDomainFile().save(pyghidra.task_monitor())
    return 0


if __name__ == "__main__":
    sys.exit(main())
