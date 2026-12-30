"""Synthetic repeater downlink, following ETSI TS 102 361-1 tables B.17 and E.1."""
import json
import subprocess
import sys
import unittest

import test_dmr_slot
from dmr_fixture import burst
from test_dmr_slice import pulse_clip
from tools.aprs.dmr_calls import Event, events
from tools.aprs.dmr_slice import acquire


def frame(slot, data):
    # TACT systematics AT=1, TC=slot-1, LCSS=01. Polynomial x^3+x+1.
    word = (9 | ((slot - 1) << 2)) << 3
    remainder = word
    for shift in range(3, -1, -1):
        if remainder & (8 << shift):
            remainder ^= 11 << shift
    cach = [1] * 12
    for bit, index in enumerate((0, 2, 4, 6, 7, 9, 11)):
        cach[index] |= (((word | remainder) >> (6 - bit)) & 1) << 1
    return cach + data


A = frame(1, burst(123456, 91, 7, 1))
B = frame(2, burst(654321, 3100, 7, 1))
END = frame(1, burst(123456, 91, 7, 2))
IDLE = frame(2, test_dmr_slot.burst(7, 9))
EXPECTED = [Event(66, "header", 1, 7, 123456, 91),
            Event(210, "header", 2, 7, 654321, 3100),
            Event(354, "terminator", 1, 7, 123456, 91)]


class CallTests(unittest.TestCase):
    def test_fixed_air_vectors(self):
        # Independent matrix-based reference from dmr_fixture's module notes.
        for kind, packed in enumerate((
            "0E131BAE34680F58E4C04E43446DFF57D75DF5DE3318348892E1B8E015006C8E50",
            "0E7C1B7A34D80F20E4B04EE344ADFF57D75DF5D9660C37B09581B4A01D00758E63",
        ), 1):
            data = [octet >> shift & 3 for octet in bytes.fromhex(packed)
                    for shift in (6, 4, 2, 0)]
            self.assertEqual(burst(0x123456, 0xABCDE, 1, kind), data)
            symbols = frame(2, data) + frame(1, test_dmr_slot.burst(1, 9))
            self.assertEqual(list(events(symbols)), [
                Event(66, ("header", "terminator")[kind-1], 2, 1, 0x123456, 0xABCDE)])

    def test_alternation_and_deduplication(self):
        for mask in (0, 2):
            symbols = [d ^ mask for d in A + B + END]
            self.assertEqual(list(events(symbols)), EXPECTED)
        self.assertEqual(list(events(A + IDLE)), EXPECTED[:1])
        self.assertEqual(list(events(B + END)), [
            Event(66, "header", 2, 7, 654321, 3100),
            Event(210, "terminator", 1, 7, 123456, 91)])

    def test_require_agreement(self):
        for symbols in (A, A + END, A[1:] + B, A + B[:-1], A + [None]*144 + B,
                        A + frame(2, burst(1, 2, 8, 1)), A + [d ^ 2 for d in B]):
            self.assertEqual(list(events(symbols)), [])
        for index in range(288):
            symbols = A + B
            symbols[index] = None
            self.assertEqual(list(events(symbols)), [], index)

    def test_corrupt_tact_or_payload(self):
        for index in (0, 2, 4, 6, 7, 9, 11):
            symbols = A + B
            symbols[index] ^= 2
            self.assertEqual(list(events(symbols)), [])
        for index in range(12, 144):
            for bit in (1, 2):
                symbols = A + IDLE
                symbols[index] ^= bit
                self.assertEqual(list(events(symbols)), [], (index, bit))

    def test_repair_marks_only_corrected_calls(self):
        from dataclasses import replace
        symbols = A + B
        symbols[34] ^= 1
        self.assertEqual(list(events(symbols)), EXPECTED[1:2])
        self.assertEqual(list(events(symbols, repair=True)),
                         [replace(EXPECTED[0], corrected=True), EXPECTED[1]])
        symbols[35] ^= 1
        self.assertEqual(list(events(symbols, repair=True)), EXPECTED[1:2])
        symbols = A + B
        symbols[2] ^= 2
        self.assertEqual(list(events(symbols, repair=True)), [])
        wrong = A[:61] + END[61:95] + A[95:] + IDLE
        wrong[34] ^= 1
        self.assertEqual(list(events(wrong, repair=True)), [])

    def test_wrong_mask_with_valid_slot_and_product_code(self):
        self.assertEqual(list(events(A[:61] + END[61:95] + A[95:] + IDLE)), [])

    def test_shaped_samples(self):
        for stride in (2, 4, 5, 8):
            result = acquire(pulse_clip(A + B + END + [0]*80, stride, 0.25), stride*4800)
            self.assertIsNotNone(result)
            self.assertEqual(list(events(result.dibits)), EXPECTED)

    def test_cli(self):
        cmd = [sys.executable, "-m", "tools.aprs.dmr_calls"]
        for mask in (0, 2):
            wav = test_dmr_slot.SnapshotTests.wav([d ^ mask for d in A + B + END + [0]*80])
            output = subprocess.check_output(cmd, input=wav)
            self.assertEqual([Event(**json.loads(line)) for line in output.splitlines()], EXPECTED)
        result = subprocess.run(cmd + ["--dibits"], input="".join(map(str, A)),
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, "")
