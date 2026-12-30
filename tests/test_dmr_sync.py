"""Synthetic repeater sync acquisition. No RF or captured payloads."""

import random
import unittest

from tools.aprs.dmr_sync import Candidate, parse, scan


def dibits(hex_word):
    return [(byte >> shift) & 3 for byte in bytes.fromhex(hex_word)
            for shift in (6, 4, 2, 0)]


# Independent fixtures from ETSI TS 102 361-1 V2.7.1 table 9.2.
VOICE = dibits("75 5f d7 df 75 f7")
DATA = dibits("df f5 7d 75 df 5d")


class TestSync(unittest.TestCase):
    def test_polarity_is_ambiguous(self):
        self.assertEqual([d ^ 2 for d in VOICE], DATA)
        self.assertEqual(list(scan(VOICE)), [Candidate(0, 0, "voice", "data")])
        self.assertEqual(list(scan(DATA)), [Candidate(0, 0, "data", "voice")])

    def test_every_bit(self):
        for symbols in (VOICE, DATA):
            for bit in range(48):
                changed = symbols.copy()
                changed[bit // 2] ^= 1 << (bit % 2)
                self.assertEqual(list(scan(changed)), [])
                self.assertEqual(list(scan(changed, 1))[0].bit_errors, 1)
        changed = VOICE.copy()
        changed[0] ^= 3
        self.assertEqual(list(scan(changed, 1)), [])
        self.assertEqual(list(scan(changed, 2))[0].bit_errors, 2)
        changed[1] ^= 1
        self.assertEqual(list(scan(changed, 2)), [])

    def test_missing_symbol_breaks_acquisition(self):
        for i in range(24):
            self.assertEqual(list(scan(VOICE[:i] + [None] + VOICE[i+1:], 2)), [])
        self.assertEqual(list(scan(VOICE[:-1])), [])
        self.assertEqual(list(scan([None] + DATA)), [Candidate(1, 0, "data", "voice")])

    def test_both_slot_positions_and_missed_header(self):
        # 4800 symbols/s, 30 ms per slot. Preserve the 144-symbol spacing
        # without assigning slot numbers from a capture's arbitrary start.
        stream = [0] * 7 + VOICE + [0] * 120 + DATA + [None] * 264 + VOICE
        text = "".join("?" if d is None else str(d) for d in stream)
        hits = list(scan(parse([text[:17], " \n", text[17:]])))
        self.assertEqual([h.offset for h in hits], [7, 151, 439])

    def test_noise_and_other_sources(self):
        rng = random.Random(5100)
        self.assertEqual(list(scan((rng.randrange(4) for _ in range(48000)), 2)), [])
        for word in ("7f7d5dd57dfd", "d5d7f77fd757", "5d577f7757ff", "7dffd5f55d5f"):
            self.assertEqual(list(scan(dibits(word), 2)), [])

    def test_reject_bad_input(self):
        for bad in (-1, 4, 2.5, True):
            with self.assertRaises(ValueError):
                list(scan([bad]))
            with self.assertRaises(ValueError):
                list(scan([], bad))
        with self.assertRaises(ValueError):
            list(parse(["0123x"]))
