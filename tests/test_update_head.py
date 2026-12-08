"""Native CONTROLLER protocol checks without hardware or vendor firmware."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import update_head as head
import wirecodec as wire


class HeadProtocolTests(unittest.TestCase):
    def test_retries_model_on_silence_or_stray_byte_then_advances_once(self):
        sent = []
        replies = iter((b"\xaa", b"", b"\xfe", b"\x55", b"\0", b"\x46", b"\xaa", b"\xaa"))

        def exchange(label, data, count, wait, flush=False):
            sent.append(data)
            return next(replies)

        head.handshake(b"1.22-000", 0xb9, exchange)
        self.assertEqual(sent, [wire.model_frame(2), b"ICOM3484F", b"ICOM3484F", b"ICOM3484F", b"\0",
                                b"\xb9", b"\x1e", b"1.22-000"])

    def test_late_handshake_timeout_stops_before_version_and_loader(self):
        sent = []
        replies = iter((b"\xaa", b"\x55", b""))

        def exchange(label, data, count, wait, flush=False):
            sent.append(label)
            return next(replies)

        with self.assertRaisesRegex(ValueError, "sync.*timeout"):
            head.handshake(b"1.22-000", 0xb9, exchange)
        self.assertEqual(sent, ["CONTROLLER select", "head model", "sync"])

    def test_checksum_rejection_stops_before_finish(self):
        image = bytearray(b"\xff" * head.PROGRAM_END)
        image[head.COMPARE_END] = 1
        image[-1] = 7
        labels = []

        def exchange(label, data, count, wait, flush=False):
            labels.append(label)
            if label == "loader preprocessing":
                return b"\xaa"
            if label == "head image checksum":
                return b"\xff"
            return b"\xfb"

        with self.assertRaisesRegex(ValueError, "head image checksum"):
            head.program(image, b"loader", 0xb9, exchange)
        self.assertEqual(labels.count("head write 0x04000"), 1)
        self.assertEqual(labels[-2:], ["head write 0xbf780", "head image checksum"])
        self.assertNotIn("head finish", labels)


if __name__ == "__main__":
    unittest.main()
