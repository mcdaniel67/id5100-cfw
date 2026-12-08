#!/usr/bin/env python3
"""Dump MAIN's menu tree from flash (notes/HEAD-UI.md).

Menu index 0xFFFA8B70: 12-byte records {list ptr BE, flags BE, b8 u8}, one
per menu id. Lists are packed 3-byte {type, id BE} records in index order, so a
list's length is the gap to the next pointer / 3 (b8 is not the count).
Type 1 = submenu (id = menu id), 2 = setting (id -> 40-byte descriptor at
0xFFFA5968), 3 = action. Labels are not in MAIN (the head draws them from
ids), so this prints structure plus each setting's variable and range.

    tools/menu_tree.py                 # the tree from the top menu (0)
    tools/menu_tree.py --flat          # every menu id, one line each
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

IMG = Path(__file__).resolve().parent.parent / "work/images/M_app.bin"
BASE = 0xFFF00000
INDEX, INDEX_SZ = 0xFFFA8B70, 12
DESC, DESC_SZ, DESC_N = 0xFFFA5968, 40, 256
TYPES = {1: "menu", 2: "set", 3: "act"}


def load(img: bytes):
    def at(a, n):
        return img[a - BASE:a - BASE + n]

    recs = []
    while True:
        rec = at(INDEX + len(recs) * INDEX_SZ, INDEX_SZ)
        ptr = struct.unpack(">I", rec[0:4])[0]
        if not 0xFFF00000 <= ptr < 0xFFFFC000:
            break
        recs.append(rec)
    menus = {}
    for i, rec in enumerate(recs):
        ptr = struct.unpack(">I", rec[0:4])[0]
        # lists are packed in index order: count = gap to the next list / 3
        # (live 0xBF26 agrees: menus 1, 12, 13 exactly; the top menu shows
        # one fewer, a run-time hidden item). The last list's length is unknown.
        nxt = struct.unpack(">I", recs[i + 1][0:4])[0] if i + 1 < len(recs) else ptr
        count = (nxt - ptr) // 3 if 0 < nxt - ptr < 3 * 256 and (nxt - ptr) % 3 == 0 else 0
        items, a = [], ptr
        for _ in range(count):
            t, ident = at(a, 1)[0], struct.unpack(">H", at(a + 1, 2))[0]
            items.append((t, ident))
            a += 3
        menus[i] = dict(ptr=ptr, flags=struct.unpack(">I", rec[4:8])[0], b8=rec[8], items=items)
    desc = []
    for k in range(DESC_N):
        r = at(DESC + k * DESC_SZ, DESC_SZ)
        desc.append(dict(var=struct.unpack(">I", r[0:4])[0], rng=r[16],
                         fmt=struct.unpack(">I", r[20:24])[0]))
    return menus, desc


def item(t, ident, desc):
    if t == 2 and ident < len(desc):
        d = desc[ident]
        return f"set {ident:3}  var 0x{d['var']:05x} range {d['rng']:3} fmt 0x{d['fmt']:08x}"
    return f"{TYPES.get(t, f't{t}')} {ident}"


def tree(menus, desc, m, depth, seen):
    for t, ident in menus[m]["items"]:
        print("  " * depth + item(t, ident, desc))
        if t == 1 and ident in menus and ident not in seen:
            seen.add(ident)
            tree(menus, desc, ident, depth + 1, seen)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--flat", action="store_true")
    ap.add_argument("--root", type=int, default=0)
    a = ap.parse_args(argv)
    menus, desc = load(IMG.read_bytes())
    print(f"# {len(menus)} menus, {sum(len(m['items']) for m in menus.values())} items")
    if a.flat:
        for m, v in menus.items():
            print(f"menu {m:3} @0x{v['ptr']:08x} flags 0x{v['flags']:08x} b8 {v['b8']:2}: "
                  + ", ".join(f"{TYPES.get(t, t)}:{i}" for t, i in v["items"]))
    else:
        print(f"menu {a.root}")
        tree(menus, desc, a.root, 1, {a.root})
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
