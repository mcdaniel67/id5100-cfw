"""Host side of the RAM-module load policy: tools/dbg.py must discover v3 and
bound an upload to the image the radio can actually run.

No serial port is opened: the version/layout logic and the module validation
are exercised directly, so this runs anywhere.

v3 (INTEGRATED_BUILD) keeps the APRS receive state in 0x1E800-0x1F7FF, so a
module image must end at 0x1E800, and BOTH the page and tick hooks must point
inside the uploaded image - not merely somewhere in RAM.
"""
from __future__ import annotations

import importlib.util
import io
import unittest
from contextlib import redirect_stderr
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location("dbg_host", ROOT / "tools" / "dbg.py")
dbg = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(dbg)

V3 = dbg.LAYOUTS["3"]
V2 = dbg.LAYOUTS["2"]
V1 = dbg.LAYOUTS["1"]


def image(page: int = 0, tick: int = 0, size: int = 0x100) -> bytes:
    """A module image: RMOD header + zero filler."""
    head = b"RMOD" + (1).to_bytes(4, "big") + page.to_bytes(4, "big") + tick.to_bytes(4, "big")
    return (head + bytes(size - 16))[:size]


class LayoutTests(unittest.TestCase):
    def test_v3_is_discovered_from_ping(self):
        port = dbg.Port.__new__(dbg.Port)          # no descriptor, no serial
        port.layout = dbg.LAYOUTS["1"]
        port.learn_version("pNI7O3")
        self.assertIs(port.layout, V3)

    def test_v1_and_v2_still_discovered(self):
        for ver in ("1", "2"):
            port = dbg.Port.__new__(dbg.Port)
            port.layout = V3
            port.learn_version(f"pNI7O{ver}")
            self.assertIs(port.layout, dbg.LAYOUTS[ver])

    def test_unknown_version_uses_layout_without_ui_abi(self):
        port = dbg.Port.__new__(dbg.Port)
        port.layout = dbg.LAYOUTS["1"]
        err = io.StringIO()
        with redirect_stderr(err):
            port.learn_version("pNI7O9")
        self.assertIs(port.layout, V3)
        self.assertIn("unknown protocol", err.getvalue())

    def test_baud_and_tick_support_preserved(self):
        for rate in (4800, 9600, 19200, 38400):
            self.assertIn(rate, dbg.BAUDS)
        self.assertEqual(dbg.BAUD_PARAMS, (0x1C1F0, 0x1C2F0))
        self.assertEqual(V3["tick"], V2["tick"])
        self.assertEqual(V3["ovl"], V2["ovl"])
        self.assertEqual((V3["read"], V3["write"]), (V2["read"], V2["write"]))

    def test_region_bounds(self):
        self.assertEqual(dbg.module_bounds(V3), (0x1D000, 0x1E800))
        self.assertEqual(dbg.module_bounds(V2), (0x1D000, 0x20000))
        self.assertEqual(dbg.module_bounds(V1), (dbg.MOD_LO, dbg.MOD_HI))
        self.assertEqual(V3["rx"], (0x1E800, 0x1F800))


class V3LoadPolicyTests(unittest.TestCase):
    def test_normal_module_accepted(self):
        page, tick = dbg.check_module(image(0x1D040, 0x1D080), 0x1D000, V3)
        self.assertEqual((page, tick), (0x1D040, 0x1D080))

    def test_header_only_hooks_accepted(self):
        self.assertEqual(dbg.check_module(image(), 0x1D000, V3), (0, 0))

    def test_last_legal_slot(self):
        self.assertEqual(dbg.check_module(image(), 0x1E700, V3), (0, 0))
        with self.assertRaises(SystemExit):
            dbg.check_module(image(size=0x104), 0x1E700, V3)   # reaches 0x1E804

    def test_refuses_to_overwrite_receive_state(self):
        for at in (0x1E800, 0x1E900, 0x1F000, 0x1F400):
            with self.assertRaises(SystemExit) as cm:
                dbg.check_module(image(), at, V3)
            self.assertIn("0x1D000-0x1E800", str(cm.exception))

    def test_refuses_utility_region(self):
        with self.assertRaises(SystemExit):
            dbg.check_module(image(), 0x1F800, V3)

    def test_refuses_oversized_image(self):
        with self.assertRaises(SystemExit):
            dbg.check_module(image(size=0x1801), 0x1D000, V3)
        dbg.check_module(image(size=0x1800), 0x1D000, V3)      # exactly the region

    def test_refuses_misaligned_base(self):
        with self.assertRaises(SystemExit) as cm:
            dbg.check_module(image(), 0x1D002, V3)
        self.assertIn("aligned", str(cm.exception))

    def test_refuses_bad_header(self):
        with self.assertRaises(SystemExit):
            dbg.check_module(b"XXXX" + bytes(60), 0x1D000, V3)
        with self.assertRaises(SystemExit):
            dbg.check_module(b"RMOD" + bytes(8), 0x1D000, V3)   # shorter than a header

    def test_page_hook_must_be_inside_the_image(self):
        for page in (0x1D000, 0x1D004, 0x1D100, 0x1E000, 0x1F000):
            with self.assertRaises(SystemExit) as cm:
                dbg.check_module(image(page=page), 0x1D000, V3)
            self.assertIn("page hook", str(cm.exception))

    def test_tick_hook_must_be_inside_the_image(self):
        for tick in (0x1D008, 0x1D100, 0x1E100, 0x1F000):
            with self.assertRaises(SystemExit) as cm:
                dbg.check_module(image(tick=tick), 0x1D000, V3)
            self.assertIn("tick hook", str(cm.exception))

    def test_hook_inside_image_but_for_another_base(self):
        """An image linked for 0x1D000 loaded at 0x1E000 must not be enabled."""
        with self.assertRaises(SystemExit):
            dbg.check_module(image(page=0x1D040), 0x1E000, V3)

    def test_last_byte_hook_accepted(self):
        page, _ = dbg.check_module(image(page=0x1D0FF), 0x1D000, V3)
        self.assertEqual(page, 0x1D0FF)


class UiLoadPolicyTests(unittest.TestCase):
    def test_rmu1_requires_v4_and_bounded_input(self):
        head = b"RMU1" + b"\0\0\0\1" + (0x1D014).to_bytes(4, "big") + bytes(4)
        def module(input_address):
            return head + input_address.to_bytes(4, "big") + bytes(32)

        v4 = dbg.LAYOUTS["4"]
        self.assertEqual(dbg.check_module(module(0x1D018), 0x1D000, v4), (0x1D014, 0))
        for bad in (0, 0x1D010, 0x1E800):
            with self.assertRaises(SystemExit):
                dbg.check_module(module(bad), 0x1D000, v4)
        with self.assertRaises(SystemExit):
            dbg.check_module(module(0x1D018), 0x1D000, V3)
        with self.assertRaises(SystemExit):
            dbg.check_module(module(0x1D018)[:16], 0x1D000, v4)
        self.assertEqual(dbg.check_module(image(0x1D040, 0x1D080), 0x1D000, v4),
                         (0x1D040, 0x1D080))


class LegacyLoadPolicyTests(unittest.TestCase):
    """v1/v2 keep their wider region; the hook check is the only addition."""

    def test_v2_module_above_the_v3_ceiling_still_allowed(self):
        page, tick = dbg.check_module(image(0x1F040, 0x1F080), 0x1F000, V2)
        self.assertEqual((page, tick), (0x1F040, 0x1F080))

    def test_v2_region_end(self):
        with self.assertRaises(SystemExit):
            dbg.check_module(image(), 0x1FF80, V2)             # runs past 0x20000
        dbg.check_module(image(size=0x80), 0x1FF80, V2)

    def test_v1_module_region(self):
        page, _ = dbg.check_module(image(0x1D040), 0x1D000, V1)
        self.assertEqual(page, 0x1D040)

    def test_hook_outside_image_rejected_in_all_versions(self):
        for layout in (V1, V2, V3):
            with self.assertRaises(SystemExit):
                dbg.check_module(image(tick=0x1C300), 0x1D000, layout)


if __name__ == "__main__":
    unittest.main()
