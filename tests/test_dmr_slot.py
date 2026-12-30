"""Synthetic bursts from the ETSI polynomial, independent of the matrix decoder."""

from dataclasses import replace
import unittest

from tools.aprs.dmr_bursts import aligned
from tools.aprs.dmr_slot import SlotType, recognize

DATA = [int(d) ^ 2 for d in "131111333113313313113313"]


def burst(color, kind, inverted=False):
    # ETSI TS 102 361-1 V2.7.1 equation B.4 and extension parity.
    info = (color << 4) | kind
    remainder = info << 11
    for bit in range(18, 10, -1):
        if remainder & (1 << bit):
            remainder ^= 0o6165 << (bit - 11)
    code = (info << 11) | remainder
    word = (code << 1) | (code.bit_count() & 1)
    slot = [(word >> bit) & 3 for bit in range(18, -1, -2)]
    symbols = [1] * 49 + slot[:5] + DATA + slot[5:] + [0] * 49
    return [s ^ 2 if inverted else s for s in symbols]


def pair(first, second):
    return first + [None] * 12 + second


class SlotTests(unittest.TestCase):
    def test_all_types_and_colors_both_polarities(self):
        for inverted in (False, True):
            for color in range(16):
                for kind in range(16):
                    stream = pair(burst(color, 9, inverted), burst(color, kind, inverted))
                    expected = [SlotType(198, color, kind, inverted)] if kind < 12 else []
                    self.assertEqual(list(recognize(stream, aligned(stream))), expected)

    def test_no_singletons_mismatches_or_polarity_flips(self):
        first = burst(7, 3)
        self.assertEqual(list(recognize(first)), [])
        for other in (burst(8, 3), burst(7, 3, True), burst(7, 15)):
            self.assertEqual(list(recognize(pair(other, first))), [])

    def test_no_correction_for_any_slot_bit(self):
        valid = pair(burst(1, 3), burst(1, 9))
        for center in (54, 198):
            for pos in (*range(-5, 0), *range(24, 29)):
                for mask in (1, 2):
                    stream = valid.copy()
                    stream[center + pos] ^= mask
                    self.assertEqual(list(recognize(stream)), [])

    def test_missing_or_truncated_bursts(self):
        stream = pair(burst(2, 6), burst(2, 7))
        for truncated in (stream[1:], stream[:-1]):
            self.assertEqual(list(recognize(truncated)), [])
        for index in (0, 49, 78, 131, 144, 193, 222, 275):
            broken = stream.copy()
            broken[index] = None
            self.assertEqual(list(recognize(broken)), [])

    def test_explicit_alignment_rechecks_symbols_and_spacing(self):
        stream = pair(burst(3, 3), burst(3, 3))
        hit, = aligned(stream)
        self.assertEqual(list(recognize(stream, [replace(hit, intervals=2)])), [])
        stream[54] ^= 1
        self.assertEqual(list(recognize(stream, [hit])), [])
        self.assertEqual(list(recognize(stream, aligned(stream, 1))), [])

    def test_offset_and_reacquisition_after_bad_color(self):
        stream = [0] * 7 + pair(burst(1, 3), burst(2, 6)) + [0] * 12 + burst(2, 8)
        self.assertEqual(list(recognize(stream)), [SlotType(349, 2, 8, False)])


class SnapshotTests(unittest.TestCase):
    @staticmethod
    def wav(symbols, rate=9600, channels=1):
        import io
        import struct
        import wave

        # Same 10-bit ADC centering and scale as tools/aprsrx.py snap.
        samples = [512 + (1, 3, -1, -3)[d] * 42
                   for d in symbols for _ in range(rate // 4800)]
        mean = sum(samples) / len(samples)
        stream = io.BytesIO()
        with wave.open(stream, "wb") as w:
            w.setparams((channels, 2, rate, 0, "NONE", ""))
            w.writeframes(b"".join(struct.pack("<h", int((x - mean) * 32)) for x in samples))
        return stream.getvalue()

    def test_snapshot_through_slot_decoder(self):
        from tools.aprs.dmr_slice import acquire, read_clip

        for inverted in (True, False):
            symbols = ([0] * 12 + burst(7, 3, inverted)) * 3 + [0] * 80
            for rate in (9600, 19200, 24000, 38400):
                pcm, actual = read_clip(self.wav(symbols, rate))
                self.assertEqual(rate, actual)
                self.assertEqual(len(pcm), 1024 * rate // 4800)
                result = acquire(pcm, actual)
                self.assertIsNotNone(result)
                slots = list(recognize(result.dibits))
                self.assertEqual(len(slots), 2)
                self.assertTrue(all((s.color_code, s.data_type, s.inverted) ==
                                    (7, 3, inverted) for s in slots))

    def test_invalid_snapshot(self):
        from tools.aprs.dmr_slice import read_clip

        data = self.wav([0] * 512)
        for invalid in (data[:-2], b"RIFF", self.wav([0]*512, channels=2)):
            with self.assertRaises(ValueError):
                read_clip(invalid)
        with self.assertRaises(ValueError):
            read_clip(data, 19200)
        self.assertEqual(read_clip(bytes(16)), (bytes(16), 9600))
