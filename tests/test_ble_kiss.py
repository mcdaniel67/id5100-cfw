import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import ble_kiss  # noqa: E402


class BleKiss(unittest.TestCase):
    def test_frame_text_round_trip(self):
        for text in ("N0CALL-7>APDR17,WIDE1-1:>hi", "N0CALL>APRS:!4700.00N/12200.00W>x:y"):
            self.assertEqual(ble_kiss.decode_frame(ble_kiss.encode_frame(text)), text)
        with self.assertRaises(ValueError):
            ble_kiss.encode_frame("n0call>APRS:x")

    def test_kiss_survives_escapes_and_fragments(self):
        frame = ble_kiss.encode_frame("N0CALL>APRS:x") + b"\xc0\xdb\xdc\xdd"
        wire, buf, got = ble_kiss.kiss(frame) + ble_kiss.kiss(b"\x20", 1) + ble_kiss.kiss(frame), bytearray(), []
        for i in range(0, len(wire), 7):
            buf += wire[i:i + 7]
            got += ble_kiss.unkiss(buf)
        self.assertEqual(got, [frame, frame])
        self.assertEqual(ble_kiss.unkiss(bytearray(ble_kiss.kiss(b"status", 6) + ble_kiss.kiss(frame)), 6), [b"status"])


if __name__ == "__main__":
    unittest.main()
