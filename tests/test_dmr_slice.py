"""Synthetic rectangular and pulse-shaped 4FSK discriminator levels, no recorded traffic."""

import math
import random
import struct
import unittest

from tools.aprs.dmr_slice import acquire


def fixture(starts=(31, 175, 463)):
    rng = random.Random(42)
    data = bytearray(rng.randrange(4) for _ in range(520))
    for i, start in enumerate(starts):
        sync = bytes(map(int, "131111333113313313113313"))
        data[start:start+24] = bytes(d ^ (2 if i % 2 else 0) for d in sync)
    return bytes(data)


def pcm(data, phase=0, offset=0, gain=1200, noise=0, stride=2):
    rng = random.Random(7)
    values = [offset] * phase
    for d in data:
        value = offset + gain * (1, 3, -1, -3)[d]
        values.extend(value + rng.randint(-noise, noise) for _ in range(stride))
    return struct.pack(f"<{len(values)}h", *values)


def pulse_clip(data, stride, fractional_delay):
    # Independent numerical inverse transform of the ETSI §10.2.2.2
    # transmit magnitude response in cycles/symbol. 0.4..0.6 transition.
    frequencies = [(k + 0.5) / 400 for k in range(240)]
    weights = [1.0 if f < 0.4 else math.cos(math.pi*(f - 0.4)/0.4)
               for f in frequencies]
    rng = random.Random(9600)
    samples = [0.0] * (stride * len(data))
    for lag in range(-10*stride, 10*stride + 1):
        t = (lag - fractional_delay) / stride
        pulse = sum(w * math.cos(2*math.pi*f*t)
                    for f, w in zip(frequencies, weights)) / 200
        for i, symbol in enumerate(data):
            index = stride*i + lag
            if 0 <= index < len(samples):
                samples[index] += (1, 3, -1, -3)[symbol] * pulse
    noisy = [round(5700 + 2100*s + rng.gauss(0, 40)) for s in samples]
    return struct.pack(f"<{len(noisy)}h", *noisy)


class TestSlice(unittest.TestCase):
    def test_pulse_shaping(self):
        data = fixture()
        for rate in (9600, 19200, 24000, 38400):
            stride = rate // 4800
            for delay in (0.25, 0.75, (stride-1)/2+0.13, stride-1):
                with self.subTest(rate=rate, delay=delay):
                    result = acquire(pulse_clip(data, stride, delay), rate)
                    self.assertIsNotNone(result)
                    self.assertEqual(result.hits, 3)
                    self.assertEqual(result.dibits[10:-10], data[10:-10])

    def test_every_phase_with_noise(self):
        data = fixture()
        for rate in (9600, 19200, 24000, 38400):
            for phase in range(rate // 4800):
                with self.subTest(rate=rate, phase=phase):
                    result = acquire(pcm(data, phase, -13500, 1600, 420, rate//4800), rate)
                    self.assertIsNotNone(result)
                    self.assertEqual((result.phase, result.hits), (phase, 3))
                    self.assertAlmostEqual(result.offset, -13500, delta=100)
                    self.assertAlmostEqual(result.unit, 1600, delta=40)
                    self.assertEqual(result.dibits, data)

    def test_gain_offset_inversion(self):
        data = fixture()
        for gain in (87, 5000, -700):
            with self.subTest(gain=gain):
                result = acquire(pcm(data, 1, 15000, gain))
                self.assertEqual(result.offset, 15000)
                self.assertEqual(result.unit, abs(gain))
                self.assertEqual(result.dibits, bytes(d ^ (2 if gain < 0 else 0) for d in data))

    def test_no_output_without_repetition(self):
        for starts in ((), (31,), (31, 176)):
            self.assertIsNone(acquire(pcm(fixture(starts))))
        self.assertIsNone(acquire(b""))
        self.assertIsNone(acquire(bytes(4800)))
        self.assertIsNone(acquire(random.Random(52).randbytes(48000)))

    def test_sign_only_matches_do_not_suffice(self):
        # Two levels of opposite sign with no fixed gain across repetitions.
        data = fixture((31, 175))
        self.assertIsNone(acquire(pcm(data[:120], gain=90) + pcm(data[120:], gain=900)))

    def test_invalid_rate(self):
        for rate in (0, 8000, 44100, 9600.0):
            with self.assertRaises(ValueError):
                acquire(bytes(2000), rate)

    def test_truncated_input(self):
        with self.assertRaises(ValueError):
            acquire(b"\x00")
