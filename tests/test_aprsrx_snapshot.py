"""Standalone sampler handshake with a simulated serial connection."""
from types import SimpleNamespace
import struct
import unittest
from unittest.mock import patch

from tools import aprsrx

RUN = dict(ctl=1, state=1, fault=0, elapsed=2048, widx=100)
HELD = dict(RUN, ctl=2, state=3)


class SnapshotTest(unittest.TestCase):
    def setUp(self):
        self.port = SimpleNamespace(layout={})
        for name, obj, attr in (("read", aprsrx, "read_blk"), ("write", aprsrx, "poke_blk"),
                                ("peek", aprsrx.dbg, "peek"), ("delay", aprsrx.time, "sleep")):
            mock = patch.object(obj, attr)
            setattr(self, name, mock.start())
            self.addCleanup(mock.stop)
        self.peek.return_value = struct.pack(">1024H", *range(1024))

    def test_integrated_no_writes(self):
        for version in ("3", "4"):
            self.port.layout = aprsrx.dbg.LAYOUTS[version]
            with self.assertRaisesRegex(SystemExit, "integrated"):
                aprsrx.snapshot(self.port)
        self.write.assert_not_called()
        self.peek.assert_not_called()

    def test_rotate_and_resume(self):
        self.read.side_effect = [RUN, RUN, HELD, HELD, HELD, RUN]
        samples = aprsrx.snapshot(self.port)
        self.assertEqual(samples, tuple(range(100, 1024)) + tuple(range(100)))
        self.assertEqual([c.args[2] for c in self.write.call_args_list], [b"\x02", b"\x01"])

    def test_no_hold_no_read(self):
        self.read.return_value = RUN
        with self.assertRaisesRegex(SystemExit, "acknowledge"):
            aprsrx.snapshot(self.port)
        self.peek.assert_not_called()
        self.write.assert_called_with(self.port, 4, b"\x01")

    def test_failed_read_resumes(self):
        self.read.side_effect = [RUN, HELD]
        self.peek.side_effect = OSError
        with self.assertRaises(OSError):
            aprsrx.snapshot(self.port)
        self.write.assert_called_with(self.port, 4, b"\x01")

    def test_unstable_capture_or_stuck_receiver(self):
        for states in ([RUN, HELD, dict(HELD, widx=101)], [RUN] + [HELD]*22):
            self.read.side_effect = states
            with self.assertRaises(SystemExit):
                aprsrx.snapshot(self.port)
            self.write.assert_called_with(self.port, 4, b"\x01")
