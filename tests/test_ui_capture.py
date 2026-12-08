"""Tests for tools/ui_capture.py — read-only UI capture, all offline.

The transport is faked at the `Port.request` level, so the real `dbg.peek`
chunking/format logic runs and the exact wire frames are asserted. Nothing here
opens a serial port.
"""

import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools import dbg, ui_capture

# Wire order: selectors, windows, inputs.
EXPECTED_FRAMES = [
    "R00000CE901",
    "R00000E4601",
    "R0000ACFC01",
    "R00000AFC01",
    "R0001398302",
    "R0001397B01",
    "R00000B0801",
    "R00000D1C5A",
    "R00000AD41E",
    "R00000E281E",
    "R0001204603",
    "R0001200203",
    "R00011D3A01",
]


class FakePort:
    """Minimal Port stand-in: answers reads, records frames, never writes."""

    def __init__(self, fail=None):
        self.layout = {"ovl": 0x1C200, "read": 120, "write": 56}
        self.baud = 9600
        self.requests = []
        self.closed = False
        self.fail = fail

    def request(self, payload, timeout=0.6, tries=3):
        self.requests.append(payload)
        if not payload.startswith("R"):
            raise AssertionError(f"non-read frame on the wire: {payload!r}")
        if self.fail:
            raise self.fail
        addr = int(payload[1:9], 16)
        count = int(payload[9:11], 16)
        data = bytes((addr + i) & 0xFF for i in range(count))
        return f"r{addr:08X}{data.hex().upper()}"

    def close(self):
        self.closed = True


class ArgumentTests(unittest.TestCase):
    def test_output_short_alias(self):
        self.assertEqual(ui_capture.parse_args(["-o", "a.jsonl"]).output, "a.jsonl")
        self.assertEqual(ui_capture.parse_args(["--output", "b.jsonl"]).output,
                         "b.jsonl")
        self.assertEqual(ui_capture.parse_args([]).output, ui_capture.DEFAULT_OUTPUT)

    def test_samples_default_is_one(self):
        self.assertEqual(ui_capture.parse_args(["--output", "x"]).samples, 1)

    def test_samples_bounds(self):
        self.assertEqual(
            ui_capture.parse_args(["--samples", "1"]).samples, 1)
        self.assertEqual(
            ui_capture.parse_args(["--samples", "1000"]).samples, 1000)
        for bad in ("0", "-1", "1001", "nope"):
            with self.subTest(samples=bad), self.assertRaises(SystemExit), \
                 contextlib.redirect_stderr(io.StringIO()):
                ui_capture.parse_args(["--samples", bad])

    def test_interval_must_be_finite_and_non_negative(self):
        self.assertEqual(
            ui_capture.parse_args(["--interval", "0"]).interval, 0.0)
        for bad in ("-0.1", "nan", "inf", "x"):
            with self.subTest(interval=bad), self.assertRaises(SystemExit), \
                 contextlib.redirect_stderr(io.StringIO()):
                ui_capture.parse_args(["--interval", bad])


class CaptureTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.output = Path(self.tmp.name) / "capture.jsonl"

    def run_main(self, port, extra=()):
        argv = ["--output", str(self.output), "--baud", "9600", *extra]
        with patch.object(ui_capture.dbg, "open_port", return_value=port), \
             patch.object(ui_capture.time, "sleep") as sleep, \
             patch("sys.stderr"):
            rc = ui_capture.main(argv)
        return rc, sleep

    def records(self):
        return [json.loads(line) for line in
                self.output.read_text(encoding="utf-8").splitlines()]

    def test_exact_read_ranges(self):
        port = FakePort()
        rc, sleep = self.run_main(port, ["--samples", "1", "--label", "home"])
        self.assertEqual(rc, 0)
        self.assertEqual(port.requests, EXPECTED_FRAMES)
        sleep.assert_not_called()
        self.assertTrue(port.closed)

    def test_single_port_owner_and_interval_sleeps(self):
        port = FakePort()
        rc, sleep = self.run_main(
            port, ["--samples", "3", "--interval", "0.25"])
        self.assertEqual(rc, 0)
        # One port opened for the whole run; each sample uses the fixed map.
        self.assertEqual(len(port.requests), len(EXPECTED_FRAMES) * 3)
        self.assertEqual(sleep.call_count, 2)
        sleep.assert_called_with(0.25)

    def test_output_is_parseable_and_raw_hex_is_preserved(self):
        port = FakePort()
        self.run_main(port, ["--samples", "2", "--interval", "0",
                             "--label", "f2"])
        records = self.records()
        self.assertEqual(len(records), 3)
        self.assertEqual([r["type"] for r in records], ["session", "sample", "sample"])

        session = records[0]
        self.assertEqual(session["schema"], ui_capture.SCHEMA)
        self.assertTrue(session["read_only"])
        self.assertEqual(session["label"], "f2")
        self.assertEqual(session["samples"], 2)
        self.assertEqual(session["reads"], [
            {"kind": "selectors", "addr": "0x00000CE9", "length": 1},
            {"kind": "selectors", "addr": "0x00000E46", "length": 1},
            {"kind": "selectors", "addr": "0x0000ACFC", "length": 1},
            {"kind": "selectors", "addr": "0x00000AFC", "length": 1},
            {"kind": "selectors", "addr": "0x00013983", "length": 2},
            {"kind": "selectors", "addr": "0x0001397B", "length": 1},
            {"kind": "selectors", "addr": "0x00000B08", "length": 1},
            {"kind": "windows", "addr": "0x00000D1C", "length": 90},
            {"kind": "windows", "addr": "0x00000AD4", "length": 30},
            {"kind": "windows", "addr": "0x00000E28", "length": 30},
            {"kind": "inputs", "addr": "0x00012046", "length": 3},
            {"kind": "inputs", "addr": "0x00012002", "length": 3},
            {"kind": "inputs", "addr": "0x00011D3A", "length": 1},
        ])

        for record in records[1:]:
            self.assertEqual(record["label"], "f2")
            self.assertIsNone(record.get("error"))
            for group, name, start in (
                    ("selectors", "0xCE9", 0xCE9),
                    ("selectors", "0xE46", 0xE46),
                    ("selectors", "0xACFC", 0xACFC),
                    ("selectors", "0x0AFC", 0xAFC),
                    ("selectors", "0x13983", 0x13983),
                    ("selectors", "0x1397B", 0x1397B),
                    ("selectors", "0xB08", 0xB08),
                    ("windows", "0xD1C", 0xD1C),
                    ("windows", "0xAD4", 0xAD4),
                    ("windows", "0xE28", 0xE28),
                    ("inputs", "0x12046", 0x12046),
                    ("inputs", "0x12002", 0x12002),
                    ("inputs", "0x11D3A", 0x11D3A)):
                entry = record[group][name]
                self.assertEqual(entry["addr"], f"0x{start:08X}")
                self.assertEqual(len(entry["hex"]), entry["length"] * 2)
                self.assertEqual(len(entry["ascii_preview"]), entry["length"])
                # Byte-preserving render, no interpretation.
                raw = bytes.fromhex(entry["hex"])
                self.assertEqual(
                    entry["ascii_preview"],
                    "".join(chr(b) if 32 <= b < 127 else "." for b in raw))
            self.assertIn("ascii_preview is a byte-for-byte printable render",
                          record["ascii_note"])

    def test_port_closed_on_read_error(self):
        port = FakePort(fail=SystemExit("radio refused: eL"))
        with self.assertRaises(SystemExit):
            self.run_main(port)
        self.assertTrue(port.closed)
        # Session line may exist, but no sample was claimed.
        records = self.records() if self.output.exists() else []
        self.assertEqual([r["type"] for r in records], ["session"])

    def test_bad_output_path_fails_before_touching_the_radio(self):
        blocker = Path(self.tmp.name) / "blocked"
        blocker.write_text("not a directory")
        with patch.object(ui_capture.dbg, "open_port") as open_port, \
             self.assertRaises(OSError):
            ui_capture.main(["--output", str(blocker / "x.jsonl"),
                             "--samples", "1"])
        open_port.assert_not_called()


class ReadOnlyTests(unittest.TestCase):
    def test_only_read_frames_are_ever_sent(self):
        port = FakePort()
        with tempfile.TemporaryDirectory() as tmp, \
             patch.object(ui_capture.dbg, "open_port", return_value=port), \
             patch.object(ui_capture.time, "sleep"):
            ui_capture.main(["--output", str(Path(tmp) / "c.jsonl"),
                             "--samples", "2", "--interval", "0"])
        self.assertEqual(port.requests, EXPECTED_FRAMES * 2)
        self.assertTrue(all(frame.startswith("R") for frame in port.requests))


if __name__ == "__main__":
    unittest.main()
