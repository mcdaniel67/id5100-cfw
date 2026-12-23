"""Platform stubs (target/platform/plat_asm.S): run them, don't just read them.

binutils decodes the built ELF; this file executes the decoded instructions
with a register file, a flag, and a byte-addressed memory that records every
write. Only the forms the stubs may use are implemented. Anything else fails.

* plat_entry: zeroes the pool header (even if it held "armed"), touches
  nothing else, exits to the stock app entry, clobbers r5 only.
* plat_arm: calls the QUICK check first. If that returns, it arms and leaves
  Z set exactly when r6 == 1 (the displaced `cmp #1,r6`). If it never returns
  (update mode), nothing is armed.
* dbg_entry: unarmed means exactly the stock call with r1 = r7; armed means
  the C handler with r1 = r7. No memory writes either way.

Skips unless `make -C target/platform` has been run.
"""
from __future__ import annotations

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
ELF = REPO / "target" / "platform" / "build" / "platform.elf"
OBJDUMP = str(Path.home() / "opt/rx/bin/rx-elf-objdump")
NM = str(Path.home() / "opt/rx/bin/rx-elf-nm")

POOL, MAGIC = 0x1C000, 0x4E49374F
APP_ENTRY, QUICK_CHECK, STOCK_BYTE = 0xFFF024D3, 0xFFF62EC3, 0xFFF42A6C
PAGE_BUILDER = 0xFFF335D5
SCI5_SERVICE = 0xFFF42EF2

needs_build = unittest.skipUnless(
    ELF.exists() and Path(OBJDUMP).exists(), "run `make -C target/platform` first")


class Unsupported(Exception):
    pass


def load(elf=ELF):
    syms = {}
    for line in subprocess.run([NM, str(elf)], capture_output=True, text=True,
                               check=True).stdout.splitlines():
        p = line.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    insns = {}
    out = subprocess.run([OBJDUMP, "-d", "--no-show-raw-insn", str(elf)],
                         capture_output=True, text=True, check=True).stdout
    addrs = []
    for line in out.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\s+(\S+)\s*(.*)$", line)
        if m:
            a = int(m.group(1), 16)
            insns[a] = (m.group(2), re.sub(r"\s*<.*>$", "", m.group(3)).strip())
            addrs.append(a)
    nxt = {a: b for a, b in zip(addrs, addrs[1:])}
    return syms, insns, nxt


class Cpu:
    def __init__(self, insns, nxt, regs=None, mem=None):
        self.insns, self.nxt = insns, nxt
        self.r = [0] * 16
        for k, v in (regs or {}).items():
            self.r[k] = v
        self.mem = dict(mem or {})
        self.writes = []
        self.z = False
        self.gtu = False
        self.calls = []

    def rd32(self, a):
        return int.from_bytes(bytes(self.mem.get(a + i, 0) for i in range(4)), "big")

    def wr32(self, a, v):
        self.writes.append((a, v))
        for i, b in enumerate(v.to_bytes(4, "big")):
            self.mem[a + i] = b

    @staticmethod
    def imm(s):
        v = int(s[1:], 16) if s[1:].startswith(("0x", "-0x")) else int(s[1:])
        return v & 0xFFFFFFFF

    def mem_operand(self, s):
        m = re.fullmatch(r"(?:(\d+))?\[r(\d+)(?:,\s*r(\d+))?\]", s)
        if not m:
            raise Unsupported(s)
        index = self.r[int(m.group(3))] if m.group(3) else 0
        return (int(m.group(1) or 0) + self.r[int(m.group(2))] + index) & 0xFFFFFFFF

    def run(self, pc, on_jsr=None, limit=200):
        """Run until control leaves the stub. Returns ('jmp'|'bra'|'rts', target)."""
        for _ in range(limit):
            if pc not in self.insns:
                raise Unsupported(f"no instruction at 0x{pc:08x}")
            mn, ops = self.insns[pc]
            a = [x.strip() for x in re.split(r",(?![^\[]*\])", ops)] if ops else []
            if mn == "mov.l" and a[0].startswith("#") and a[1].startswith("r"):
                self.r[int(a[1][1:])] = self.imm(a[0])
            elif mn == "mov.l" and a[0].startswith("#"):
                self.wr32(self.mem_operand(a[1]), self.imm(a[0]))
            elif mn == "mov.l" and a[0].startswith("r") and a[1].startswith("["):
                self.wr32(self.mem_operand(a[1]), self.r[int(a[0][1:])])
            elif mn == "mov.l" and a[0].startswith("[") and a[1].startswith("r"):
                self.r[int(a[1][1:])] = self.rd32(self.mem_operand(a[0]))
            elif mn == "mov.l" and a[0].startswith("r") and a[1].startswith("r"):
                self.r[int(a[1][1:])] = self.r[int(a[0][1:])]
            elif mn == "cmp":
                lhs = self.r[int(a[1][1:])]
                rhs = self.imm(a[0]) if a[0].startswith("#") else self.r[int(a[0][1:])]
                self.z = lhs == rhs
                self.gtu = lhs > rhs
            elif mn in ("beq.s", "beq.b"):
                if self.z:
                    pc = int(a[0], 16)
                    continue
            elif mn in ("bne.b", "bgtu.b"):
                if (not self.z if mn == "bne.b" else self.gtu):
                    pc = int(a[0], 16)
                    continue
            elif mn in ("movu.b", "movu.w", "mov.b") and a[1].startswith("r"):
                width = 2 if mn == "movu.w" else 1
                if a[0].startswith("r"):
                    value = self.r[int(a[0][1:])] & ((1 << (width * 8)) - 1)
                else:
                    start = self.mem_operand(a[0])
                    value = int.from_bytes(bytes(self.mem.get(start + i, 0) for i in range(width)), "big")
                if mn == "mov.b" and value & 0x80:
                    value |= 0xFFFFFF00
                self.r[int(a[1][1:])] = value
            elif mn == "mov.b" and a[1].startswith("["):
                address = self.mem_operand(a[1])
                value = self.r[int(a[0][1:])] & 0xff
                self.mem[address] = value
                self.writes.append((address, value))
            elif mn == "btst":
                self.z = not (self.mem.get(self.mem_operand(a[1].removesuffix(".b")), 0) &
                              (1 << self.imm(a[0])))
            elif mn in ("add", "sub", "min", "max"):
                target = int(a[1][1:])
                lhs = self.r[target]
                rhs = self.imm(a[0]) if a[0].startswith("#") else self.r[int(a[0][1:])]
                if mn in ("add", "sub"):
                    value = lhs + rhs if mn == "add" else lhs - rhs
                else:
                    signed = lambda val: val if val < 0x80000000 else val - 0x100000000
                    value = (min if mn == "min" else max)(signed(lhs), signed(rhs))
                self.r[target] = value & 0xFFFFFFFF
            elif mn == "jmp":
                return ("jmp", self.r[int(a[0][1:])])
            elif mn == "bra.a":
                return ("bra", int(a[0], 16))
            elif mn == "rts":
                return ("rts", None)
            elif mn == "jsr":
                target = self.r[int(a[0][1:])]
                self.calls.append(target)
                if on_jsr is None or on_jsr(self, target) == "never":
                    return ("stuck", target)
                for k in (1, 2, 3, 4, 5, 14, 15):           # caller-saved: clobber
                    self.r[k] = 0xDEAD0000 | k
            else:
                raise Unsupported(f"0x{pc:08x}: {mn} {ops}")
            pc = self.nxt[pc]
        raise Unsupported("did not leave the stub")


@needs_build
class PlatformStubs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.syms, cls.insns, cls.nxt = load()

    def cpu(self, **kw):
        return Cpu(self.insns, self.nxt, **kw)

    def armed_mem(self):
        return {POOL + i: b for i, b in enumerate(MAGIC.to_bytes(4, "big"))}

    def test_entry_clears_header_and_boots_stock(self):
        mem = {POOL + i: 0xAA for i in range(32)}
        mem.update(self.armed_mem())
        regs = {k: 0x1000 + k for k in range(16)}
        c = self.cpu(regs=regs, mem=mem)
        how, target = c.run(self.syms["_plat_entry"])
        self.assertEqual((how, target), ("jmp", APP_ENTRY))
        self.assertEqual(c.rd32(POOL), 0)
        self.assertTrue(all(c.mem[POOL + i] == 0 for i in range(16)))
        self.assertTrue(all(c.mem[POOL + i] == 0xAA for i in range(16, 32)))
        self.assertEqual({a for a, _ in c.writes}, {POOL, POOL + 4, POOL + 8, POOL + 12})
        self.assertEqual([k for k in range(16) if c.r[k] != regs[k]], [5])

    def test_arm_after_check_returns(self):
        for r6 in (0, 1, 3, 0xFFFFFFFF):
            with self.subTest(r6=r6):
                c = self.cpu(regs={6: r6})
                how, _ = c.run(self.syms["_plat_arm"], on_jsr=lambda cpu, t: "return")
                self.assertEqual(how, "rts")
                self.assertEqual(c.calls, [QUICK_CHECK])
                self.assertEqual(c.rd32(POOL), MAGIC)
                self.assertEqual(c.z, r6 == 1)      # feeds beq.s at 0xFFF63255
                self.assertEqual(c.r[6], r6)

    def test_no_arm_when_check_enters_update_mode(self):
        c = self.cpu(regs={6: 1})
        how, target = c.run(self.syms["_plat_arm"], on_jsr=lambda cpu, t: "never")
        self.assertEqual((how, target), ("stuck", QUICK_CHECK))
        self.assertEqual(c.writes, [])
        self.assertNotEqual(c.rd32(POOL), MAGIC)

    def test_check_runs_before_anything_else(self):
        c = self.cpu()
        seen = []
        c.run(self.syms["_plat_arm"],
              on_jsr=lambda cpu, t: (seen.append(list(cpu.writes)), "return")[1])
        self.assertEqual(seen, [[]])                # no write before the check

    def test_dbg_unarmed_is_exactly_stock(self):
        for junk in (0, MAGIC ^ 1, 0x4E49374E, 0xFFFFFFFF):
            with self.subTest(pool=hex(junk)):
                mem = {POOL + i: b for i, b in enumerate(junk.to_bytes(4, "big"))}
                c = self.cpu(regs={7: 0x5A, 1: 0x99}, mem=mem)
                how, target = c.run(self.syms["_dbg_entry"])
                self.assertEqual((how, target), ("jmp", STOCK_BYTE))
                self.assertEqual(c.r[1], 0x5A)
                self.assertEqual(c.writes, [])

    def test_dbg_armed_goes_to_handler(self):
        c = self.cpu(regs={7: 0xFE}, mem=self.armed_mem())
        how, target = c.run(self.syms["_dbg_entry"])
        self.assertEqual((how, target), ("bra", self.syms["_dbg_on_byte"]))
        self.assertEqual(c.r[1], 0xFE)
        self.assertEqual(c.writes, [])

    def test_page_unarmed_is_exactly_stock(self):
        regs = {k: 0x2000 + k for k in range(16)}
        c = self.cpu(regs=regs)
        how, target = c.run(self.syms["_page_entry"])
        self.assertEqual((how, target), ("jmp", PAGE_BUILDER))
        self.assertEqual(c.writes, [])
        # only r14 (scratch) may change: args r1-r4 reach the builder intact
        self.assertEqual([k for k in range(16) if c.r[k] != regs[k]], [14])

    def test_page_armed_goes_to_wrapper(self):
        regs = {1: 11, 2: 22, 3: 33, 4: 44}
        c = self.cpu(regs=regs, mem=self.armed_mem())
        how, target = c.run(self.syms["_page_entry"])
        self.assertEqual((how, target), ("bra", self.syms["_page_wrap"]))
        self.assertEqual([c.r[k] for k in (1, 2, 3, 4)], [11, 22, 33, 44])
        self.assertEqual(c.writes, [])

    def test_tick_unarmed_is_exactly_stock(self):
        regs = {k: 0x3000 + k for k in range(16)}
        c = self.cpu(regs=regs)
        how, target = c.run(self.syms["_tick_entry"])
        self.assertEqual((how, target), ("jmp", SCI5_SERVICE))
        self.assertEqual(c.writes, [])
        self.assertEqual([k for k in range(16) if c.r[k] != regs[k]], [14])

    def test_tick_armed_goes_to_wrapper(self):
        c = self.cpu(mem=self.armed_mem())
        how, target = c.run(self.syms["_tick_entry"])
        self.assertEqual((how, target), ("bra", self.syms["_tick_wrap"]))
        self.assertEqual(c.writes, [])


@unittest.skipUnless(Path(OBJDUMP).with_name("rx-elf-gcc").exists(),
                     "RX toolchain required to test assembled dial hook")
class NativeAprsDial(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        gcc = Path(OBJDUMP).with_name("rx-elf-gcc")
        with tempfile.TemporaryDirectory() as tmp:
            elf = Path(tmp) / "entry.elf"
            # Link the real hook with fixed placeholders for unused service symbols.
            functions = ("aprs_tgi3a_entry", "integrated_tick", "integrated_reset",
                         "integrated_page", "aprs_ui_action", "aprs_menu_page")
            definitions = [f"-Wl,--defsym,_{name}=0xfffcde00" for name in functions]
            subprocess.run([str(gcc), "-mbig-endian-data", "-mcpu=rx610", "-nostdlib",
                            "-Wl,-Ttext=0xfffcdd00,-e,_aprs_dial_entry",
                            "-Wl,--defsym,_aprs_dial_owner=0x1ed00", *definitions,
                            str(REPO / "target/service/entry.S"), "-o", str(elf)],
                           check=True, capture_output=True)
            cls.syms, cls.insns, cls.nxt = load(elf)

    def case(self, band, owner, previous, consumed, queued=0, *, change=None):
        mem = {POOL + i: byte for i, byte in enumerate(MAGIC.to_bytes(4, "big"))}
        slot = self.syms["_aprs_dial_steps"] + band
        mem.update({slot: queued & 0xff, 0x1ed00: owner, 0xce9: 3, 0xcfc: 0x40,
                    0x12005 + band: consumed, 0x12049 + band: (consumed + 1) & 0xff})
        mem.update(change or {})
        cpu = Cpu(self.insns, self.nxt, regs={2: 1, 3: 0, 4: band, 7: 99, 9: previous}, mem=mem)
        outcome = cpu.run(self.syms["_aprs_dial_entry"])
        return outcome, cpu, slot

    def test_owned_side_accumulates_raw_steps_with_wrap(self):
        for band, old, new, queued, expected in (
                (0, 255, 1, 3, 5), (1, 1, 255, 0, -2),
                (1, 2, 8, 126, 127), (0, 10, 5, -126, -127)):
            with self.subTest(band=band, old=old, new=new, queued=queued):
                outcome, cpu, slot = self.case(band, band, old, new, queued)
                self.assertEqual(outcome, ("rts", None))
                self.assertEqual(cpu.writes, [(slot, expected & 0xff)])

    def test_stock_fallback_preserves_tune_arguments(self):
        for owner, change in ((1, None), (2, None), (0, {POOL: 0}), (0, {0x13984: 1}),
                              (0, {0x139d7: 1}), (0, {0xacfc: 1}), (0, {0xce9: 7}),
                              (0, {0xcfc: 0})):
            with self.subTest(owner=owner, change=change):
                outcome, cpu, _ = self.case(0, owner, 1, 2, change=change)
                self.assertEqual(outcome, ("jmp", 0xfff3d2f0))
                self.assertEqual(cpu.r[1:5], [99, 1, 0, 0])
                self.assertEqual(cpu.writes, [])
        outcome, cpu, _ = self.case(2, 2, 1, 2)
        self.assertEqual(outcome, ("jmp", 0xfff3d2f0))
        self.assertEqual(cpu.writes, [])


if __name__ == "__main__":
    unittest.main()
