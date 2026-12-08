"""Recovery guard: run the *built bytes* against scripted MIC_PTT inputs.

Unicorn has no Renesas RX, so this is a deliberately tiny interpreter that
knows only the opcodes the guard's contract allows. Anything else, or any
memory access other than a PORT8 read, is a failure. That is the point: the
guard must stay this small.

Skips when the guard has not been built (`make -C target/guard`).
"""
from __future__ import annotations

import importlib.util
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
BIN = REPO / "target" / "guard" / "build" / "recovery_guard.bin"
VERIFY = REPO / "tools" / "target" / "verify_guard.py"
M_APP = REPO / "work" / "images" / "M_app.bin"

spec = importlib.util.spec_from_file_location("verify_guard", VERIFY)
verify_guard = importlib.util.module_from_spec(spec)
sys.modules["verify_guard"] = verify_guard
spec.loader.exec_module(verify_guard)

BASE = verify_guard.BASE
PORT8 = 0x0008C048
BOOT_SERVER = verify_guard.BOOT_SERVER
APP_ENTRY = verify_guard.APP_ENTRY
HAVE_BIN = BIN.exists()
needs_bin = unittest.skipUnless(HAVE_BIN, "run `make -C target/guard` first")


class Unsupported(Exception):
    pass


def sext(value: int, bits: int) -> int:
    value &= (1 << bits) - 1
    return value - (1 << bits) if value >> (bits - 1) else value


def run_guard(code: bytes, ptt_low, max_steps: int = 10_000_000):
    """Execute CPU-order guard bytes. `ptt_low(n)` -> True if the n-th PORT8
    read sees MIC_PTT pressed. Returns (exit_address, port_reads, regs)."""
    r = [0] * 16
    pc = BASE
    z = False
    reads = 0
    for _ in range(max_steps):
        off = pc - BASE
        if not 0 <= off < len(code):
            raise Unsupported(f"pc 0x{pc:08x} left the guard")
        b = code[off:off + 6]
        op = b[0]
        if op == 0xFB and (b[1] & 0x03) == 0x02:            # MOV.L #imm, Rd
            rd, li = b[1] >> 4, (b[1] >> 2) & 3
            width = {1: 1, 2: 2, 3: 3, 0: 4}[li]
            raw = int.from_bytes(b[2:2 + width], "little")
            r[rd] = sext(raw, 8 * width) & 0xFFFFFFFF if width < 4 else raw
            pc += 2 + width
        elif op == 0x75 and (b[1] & 0xF0) == 0x40:          # MOV.L #uimm8, Rd
            r[b[1] & 0xF] = b[2]
            pc += 3
        elif op == 0xF4 and not (b[1] & 0x08):              # BTST #imm3, [Rs].b
            rs, bit = b[1] >> 4, b[1] & 7
            if r[rs] != PORT8:
                raise Unsupported(f"read of 0x{r[rs]:08x}, only PORT8 allowed")
            value = 0xFF & ~(1 << 6) if ptt_low(reads) else 0xFF
            reads += 1
            z = not (value >> bit) & 1
            pc += 2
        elif op == 0x21:                                    # BNE.B pcdsp8
            pc = pc + sext(b[1], 8) if not z else pc + 2
        elif op == 0x60:                                    # SUB #uimm4, Rd
            rd = b[1] & 0xF
            r[rd] = (r[rd] - (b[1] >> 4)) & 0xFFFFFFFF
            z = r[rd] == 0
            pc += 2
        elif op == 0x7F and (b[1] & 0xF0) == 0x00:          # JMP Rs
            return r[b[1] & 0xF], reads, r
        else:
            raise Unsupported(f"opcode {b[:2].hex(' ')} at 0x{pc:08x}")
    raise Unsupported("did not exit")


@needs_bin
class GuardBehaviour(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.code = verify_guard.word_swap(BIN.read_bytes())

    def test_released_boots_app_after_one_read(self):
        target, reads, _ = run_guard(self.code, lambda n: False)
        self.assertEqual(target, APP_ENTRY)
        self.assertEqual(reads, 1)

    def test_held_enters_boot_server_after_full_window(self):
        target, reads, _ = run_guard(self.code, lambda n: True)
        self.assertEqual(target, BOOT_SERVER)
        self.assertEqual(reads, 50)

    def test_release_anywhere_in_window_boots_app(self):
        for k in (1, 2, 25, 49):
            with self.subTest(released_at=k):
                target, reads, _ = run_guard(self.code, lambda n, k=k: n < k)
                self.assertEqual(target, APP_ENTRY)
                self.assertEqual(reads, k + 1)

    def test_glitch_low_at_power_on_boots_app(self):
        # slow-rising pull-up: low for the first sample, then high
        target, _, _ = run_guard(self.code, lambda n: n == 0)
        self.assertEqual(target, APP_ENTRY)

    def test_spin_between_samples(self):
        # >= 25000 inner passes between samples -> >= 1 ms at 100 MHz ICLK
        _, _, regs = run_guard(self.code, lambda n: n < 2)
        self.assertEqual(regs[2], 0)  # inner counter ran to zero

    def test_clobbers_only_r2_to_r5(self):
        for low in (False, True):
            _, _, regs = run_guard(self.code, lambda n, low=low: low)
            touched = {i for i, v in enumerate(regs) if v}
            self.assertLessEqual(touched, {2, 3, 4, 5})


@needs_bin
class GuardContract(unittest.TestCase):
    OBJDUMP = str(Path.home() / "rx/bin/rx-elf-objdump")

    def setUp(self):
        self.raw = BIN.read_bytes()
        if not Path(self.OBJDUMP).exists():
            self.skipTest("rx-elf-objdump not installed")

    def test_built_binary_verifies(self):
        report = verify_guard.verify_binary(self.raw, self.OBJDUMP)
        self.assertEqual(report["instructions"], 13)

    def test_refuses_retargeted_exit(self):
        code = bytearray(verify_guard.word_swap(self.raw))
        i = code.find(bytes.fromhex("fb5a6ec6"))       # mov.l #0xffffc66e, r5
        self.assertGreater(i, 0)
        code[i + 2] = 0x70                               # -> 0xffffc670
        with self.assertRaises(verify_guard.GuardError):
            verify_guard.verify_binary(verify_guard.word_swap(bytes(code)), self.OBJDUMP)

    def test_refuses_trailing_code(self):
        code = bytearray(verify_guard.word_swap(self.raw))
        code[-1] = 0x02                                   # rts in the padding
        with self.assertRaises(verify_guard.GuardError):
            verify_guard.verify_binary(verify_guard.word_swap(bytes(code)), self.OBJDUMP)

    def test_refuses_oversize(self):
        with self.assertRaises(verify_guard.GuardError):
            verify_guard.verify_binary(self.raw + b"\0" * 256, self.OBJDUMP)

    @unittest.skipUnless(M_APP.exists(), "work/images/M_app.bin not present")
    def test_stock_exits_and_slot(self):
        report = verify_guard.verify_image(M_APP.read_bytes())
        self.assertEqual(report["slot"], "stock")


if __name__ == "__main__":
    unittest.main()
