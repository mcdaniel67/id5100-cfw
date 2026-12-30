"""Synthetic sliced dibits with known SYNC starts and missing symbols."""

import random
import unittest

from tools.aprs.dmr_bursts import aligned

VOICE = list(map(int, "131111333113313313113313"))
DATA = [d ^ 2 for d in VOICE]


def fixture(*offsets, filler=0):
    stream = [filler] * (offsets[-1] + 24)
    for i, start in enumerate(offsets):
        stream[start:start+24] = DATA if i % 2 else VOICE
    return stream


class TestAlignment(unittest.TestCase):
    def test_adjacent_and_empty_intervals(self):
        pairs = list(aligned(fixture(19, 163, 451, 2179)))
        self.assertEqual([(p.previous.offset, p.current.offset, p.intervals, p.hits)
                          for p in pairs], [(19, 163, 1, 2), (163, 451, 2, 3), (451, 2179, 12, 4)])
        self.assertEqual(pairs[0].current.normal, "data")
        self.assertEqual(pairs[0].current.inverted, "voice")

    def test_missing_sync_and_expiry(self):
        # One missed 360 ms opportunity, then 750 ms until the next hit.
        pairs = list(aligned(fixture(0, 3456, 7056, 7200, filler=None)))
        self.assertEqual([(p.intervals, p.hits) for p in pairs], [(24, 2), (1, 2)])

    def test_no_sliding_phase_or_bridging_partial_sync(self):
        for step in (143, 145):
            self.assertEqual(list(aligned(fixture(0, step, step * 2), 2)), [])
        stream = fixture(0, 144)
        stream[150] = None
        self.assertEqual(list(aligned(stream, 2)), [])

    def test_reacquire_after_one_dibit_slip(self):
        pairs = list(aligned(fixture(0, 145, 289)))
        self.assertEqual(len(pairs), 1)
        self.assertEqual(pairs[0].previous.offset, 145)
        self.assertEqual(pairs[0].hits, 2)

    def test_corrupted_word(self):
        stream = fixture(0, 144)
        stream[147] ^= 1
        self.assertEqual(list(aligned(stream)), [])
        self.assertEqual(list(aligned(stream, 1))[0].current.bit_errors, 1)

    def test_isolated_hit_in_noise(self):
        rng = random.Random(4800)
        stream = [rng.randrange(4) for _ in range(48000)]
        stream[2026:2050] = VOICE
        self.assertEqual(list(aligned(stream, 2)), [])
