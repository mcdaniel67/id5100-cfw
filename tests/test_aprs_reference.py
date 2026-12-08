import math
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from aprs.reference import (  # noqa: E402
    Address,
    afsk_pcm16,
    ax25_ui_frame,
    bit_stuff,
    crc16_x25,
    frame_bits,
    nrzi_encode,
    position_info,
)


class AddressTests(unittest.TestCase):
    def test_address_octets(self):
        self.assertEqual(
            Address.parse("APRS").encode(last=False),
            bytes.fromhex("82 a0 a4 a6 40 40 60"),
        )
        self.assertEqual(
            Address.parse("NI7O-9").encode(last=True),
            bytes.fromhex("9c 92 6e 9e 40 40 73"),
        )

    def test_rejects_bad_address(self):
        with self.assertRaises(ValueError):
            Address.parse("TOOLONG").encode(last=True)
        with self.assertRaises(ValueError):
            Address.parse("NI7O-16").encode(last=True)


class FrameTests(unittest.TestCase):
    def test_crc_standard_check_value(self):
        self.assertEqual(crc16_x25(b"123456789"), 0x906E)

    def test_ui_frame_layout_and_fcs(self):
        frame = ax25_ui_frame(
            "NI7O-9", "AP5100", b">test", path=("WIDE1-1",)
        )
        self.assertEqual(
            frame[:7],
            Address.parse("AP5100").encode(last=False, command=True),
        )
        self.assertEqual(frame[7:14], Address.parse("NI7O-9").encode(last=False))
        self.assertEqual(frame[14:21], Address.parse("WIDE1-1").encode(last=True))
        self.assertEqual(frame[21:23], b"\x03\xf0")
        self.assertEqual(frame[23:-2], b">test")
        self.assertEqual(int.from_bytes(frame[-2:], "little"), crc16_x25(frame[:-2]))

    def test_complete_aprs_beacon_golden_vector(self):
        frame = ax25_ui_frame(
            "NI7O-9",
            "AP5100",
            position_info(47.6205, -122.3493, comment="NI7O"),
            path=("WIDE1-1",),
        )
        self.assertEqual(
            frame,
            bytes.fromhex(
                "82 a0 6a 62 60 60 e0 "
                "9c 92 6e 9e 40 40 72 "
                "ae 92 88 8a 62 40 63 "
                "03 f0 "
                "21 34 37 33 37 2e 32 33 4e 2f 31 32 32 32 30 2e 39 36 57 "
                "3e 4e 49 37 4f "
                "4f c7"
            ),
        )

    def test_bit_stuff_and_flag_boundary(self):
        self.assertEqual(bit_stuff([1, 1, 1, 1, 1, 1]), [1, 1, 1, 1, 1, 0, 1])
        bits = frame_bits(b"\xff", preamble_flags=1, tail_flags=1)
        flag = [0, 1, 1, 1, 1, 1, 1, 0]
        self.assertEqual(bits[:8], flag)
        self.assertEqual(bits[-8:], flag)
        self.assertEqual(bits[8:-8], [1, 1, 1, 1, 1, 0, 1, 1, 1])

    def test_nrzi_zero_transitions(self):
        self.assertEqual(nrzi_encode([0, 1, 0, 0, 1], initial=1), [0, 0, 1, 0, 0])


class PositionTests(unittest.TestCase):
    def test_uncompressed_position(self):
        self.assertEqual(
            position_info(47.6205, -122.3493, comment="NI7O"),
            "!4737.23N/12220.96W>NI7O",
        )

    def test_coordinate_carry_and_range(self):
        self.assertEqual(
            position_info(12.999999, 0),
            "!1300.00N/00000.00E>",
        )
        with self.assertRaises(ValueError):
            position_info(91, 0)


class ModemTests(unittest.TestCase):
    def test_pcm_length_and_phase_continuity(self):
        pcm = afsk_pcm16([1, 0, 1], sample_rate=48_000)
        self.assertEqual(len(pcm), 3 * 40 * 2)
        samples = struct.unpack("<120h", pcm)
        self.assertEqual(samples[0], 0)
        self.assertLessEqual(max(abs(value) for value in samples), round(32767 * 0.75))
        # The third symbol begins at the phase reached after both previous
        # symbols, rather than being reset to a zero crossing.
        expected_phase = math.tau * (1200 + 2200) / 1200
        expected = round(math.sin(expected_phase % math.tau) * round(32767 * 0.75))
        self.assertAlmostEqual(samples[80], expected, delta=1)

    def test_rejects_fractional_samples_per_symbol(self):
        with self.assertRaises(ValueError):
            afsk_pcm16([1], sample_rate=44_100)


if __name__ == "__main__":
    unittest.main()
