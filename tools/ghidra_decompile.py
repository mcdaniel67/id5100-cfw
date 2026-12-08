#!/usr/bin/env python3
"""Dump every function of a binary to C with Ghidra's decompiler (headless).

Setup on this box:

    mise use -g python@3.12          # once
    mise x python@3.12 -- pip install pyghidra   # once
    export GHIDRA_INSTALL_DIR=/opt/ghidra

Usage:

    GHIDRA_INSTALL_DIR=/opt/ghidra mise x python@3.12 -- \
        tools/ghidra_decompile.py extracted/5100_fu_release_e8.exe work/decomp

The first run imports and analyses the file (a few minutes for a 3 MB PE),
later runs reuse the project at /tmp/gh_proj. Each function lands in its own
file named ``<entry>_<name>.c``; ``INDEX.txt`` lists them in address order, so
``rg`` over the directory is a serviceable replacement for an interactive
session.
"""

import os
import sys

import pyghidra

PROJECT_DIR = os.environ.get("GHIDRA_PROJECT_DIR", "/tmp/gh_proj")
PROJECT_NAME = os.environ.get("GHIDRA_PROJECT_NAME", "cfw")


def main(binary: str, outdir: str) -> None:
    pyghidra.start()
    os.makedirs(PROJECT_DIR, exist_ok=True)
    os.makedirs(outdir, exist_ok=True)

    project = pyghidra.open_project(PROJECT_DIR, PROJECT_NAME, create=True)
    results = pyghidra.program_loader().project(project).source(binary).load()
    program = results.getPrimaryDomainObject()
    pyghidra.analyze(program)

    from ghidra.app.decompiler import DecompInterface

    dec = DecompInterface()
    dec.openProgram(program)
    dec.setSimplificationStyle("decompile")
    monitor = pyghidra.task_monitor()

    funcs = list(program.getFunctionManager().getFunctions(True))
    print(f"{len(funcs)} functions", flush=True)
    index = open(os.path.join(outdir, "INDEX.txt"), "w")
    written = 0
    for i, fn in enumerate(funcs):
        ep = fn.getEntryPoint()
        name = fn.getName()
        dest = os.path.join(outdir, f"{ep.getOffset():08x}_{name}.c")
        result = dec.decompileFunction(fn, 90, monitor)
        if result and result.decompileCompleted():
            with open(dest, "w") as fh:
                fh.write(f"// {name} @ {ep}\n")
                fh.write(result.getDecompiledFunction().getC())
            index.write(dest + "\n")
            written += 1
        if i % 200 == 0:
            print(f"... {i}/{len(funcs)}", flush=True)
    index.close()
    print(f"wrote {written} files to {outdir}")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(2)
    main(sys.argv[1], sys.argv[2])
