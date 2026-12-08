import struct
import unittest
from unittest.mock import patch

from tools import dbg
from tools.acars import inradio


class InRadioLayoutTests(unittest.TestCase):
    def test_status_layout_matches_acarsrx_h(self):
        # target/modules/acarsrx/test_acarsrx.c asserts the same 60/48/56 offsets.
        self.assertEqual(inradio.SIZE, 60)
        self.assertEqual(struct.calcsize(">IBBBBi9I"), 48)
        self.assertEqual(inradio.MSG, 44)

    def test_describe_reports_reason_level_and_newest_first(self):
        values = [inradio.MAGIC, 1, 2, 0, 0, 23630, 10, 1, 9600, 2, 5, 0, 0, 0, 77,
                  315, 12, 290, 340, 2]
        s = inradio.decode(struct.pack(inradio.FMT, *values))
        msgs = [b"AA0123\0N123AB\0\0H1\0POS N47.6".ljust(44, b"\0"),
                b"\0" * 7 + b"N987ZX\0\0_d\0".ljust(37, b"\0"),
                bytes(44), bytes(44)]
        out = inradio.describe(s, msgs).splitlines()
        self.assertTrue(out[0].startswith("running;"))
        self.assertIn("mean 315 dev 12", out[1])
        self.assertIn("frames 2", out[2])
        self.assertTrue(out[3].split()[1] == "N987ZX")      # newest first
        self.assertIn("AA0123", out[4])


class DtcGuardTests(unittest.TestCase):
    def test_load_and_unload_refuse_while_dtc_runs(self):
        with patch.object(dbg, "peek", return_value=b"\x01") as peek:
            with self.assertRaises(SystemExit):
                dbg.require_dtc_idle(object())
            peek.assert_called_once()
            self.assertEqual(peek.call_args.args[1:], (0x8740C, 1))
        with patch.object(dbg, "peek", return_value=b"\x00"):
            dbg.require_dtc_idle(object())


if __name__ == "__main__":
    unittest.main()
