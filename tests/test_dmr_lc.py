"""Synthetic Full LC blocks, encoded with the published generator matrix."""

import random
import unittest
from dataclasses import FrozenInstanceError

from tools.aprs.dmr_lc import GroupCall, decode

# ETSI TS 102 361-1 V2.7.1 table B.18 parity columns and table B.21 masks.
# The decoder divides by the generator polynomial instead of using these rows.
ROWS = [bytes.fromhex(r) for r in (
    "1cbcfd", "893108", "ad4136", "7d7116", "f3a63a",
    "08837b", "3f6f02", "6c0da7", "0e3840")]
HEADER, TERMINATOR = 1, 2
MASKS = {HEADER: 0x969696, TERMINATOR: 0x999999}

EXP = [1]
while len(EXP) < 255:
    EXP.append((EXP[-1] << 1) ^ (0x11D if EXP[-1] & 0x80 else 0))
LOG = {value: power for power, value in enumerate(EXP)}


def product(a, b):
    return EXP[(LOG[a] + LOG[b]) % 255] if a and b else 0


def encode(message, mask):
    parity = [0, 0, 0]
    for byte, row in zip(message, ROWS, strict=True):
        for i in range(3):
            parity[i] ^= product(byte, row[i])
    return bytes(message) + bytes(p ^ m for p, m in zip(parity, mask.to_bytes(3, "big")))


def lc(source=1234567, talkgroup=91, first=0, fid=0, options=0):
    return bytes((first, fid, options)) + talkgroup.to_bytes(3, "big") + source.to_bytes(3, "big")


class TestFullLC(unittest.TestCase):
    def check(self, message, expected):
        for kind, mask in MASKS.items():
            self.assertEqual(decode(encode(message, mask), kind), expected)

    def test_fixed_block(self):
        # Worked by hand: message bytes 6 and 9 are one, so parity is matrix
        # row 6 (08 83 7b) xor row 9 (0e 38 40), then the mask.
        message = bytes.fromhex("000000 000001 000001")
        self.assertEqual(decode(message + bytes.fromhex("902dad"), HEADER), GroupCall(1, 1))
        self.assertEqual(decode(message + bytes.fromhex("9f22a2"), TERMINATOR), GroupCall(1, 1))

    def test_fields_and_frozen_result(self):
        self.check(lc(0x123456, 0xABCDEF), GroupCall(source=0x123456, talkgroup=0xABCDEF))
        call = decode(encode(lc(), MASKS[HEADER]), HEADER)
        with self.assertRaises(FrozenInstanceError):
            call.source = 1

    def test_mask_must_match_data_type(self):
        masks = {**MASKS, "none": 0, "other": 0x696969}
        for name, mask in masks.items():
            block = encode(lc(), mask)
            for kind in range(-1, 17):
                with self.subTest(mask=name, kind=kind):
                    self.assertEqual(decode(block, kind) is not None, kind == name)
        for kind in (None, True, 1.0, "1"):
            self.assertIsNone(decode(encode(lc(), MASKS[HEADER]), kind))

    def test_every_single_byte_error(self):
        for kind, mask in MASKS.items():
            good = encode(lc(), mask)
            for i in range(12):
                for flip in range(1, 256):
                    bad = bytearray(good)
                    bad[i] ^= flip
                    self.assertIsNone(decode(bytes(bad), kind))

    def test_two_and_three_byte_errors(self):
        # Distance 4 detects any three changed bytes.
        rng = random.Random(5100)
        good = encode(lc(), MASKS[HEADER])
        for _ in range(20000):
            bad = bytearray(good)
            for i in rng.sample(range(12), rng.choice((2, 3))):
                bad[i] ^= rng.randrange(1, 256)
            self.assertIsNone(decode(bytes(bad), HEADER))

    def test_length_and_blank(self):
        good = encode(lc(), MASKS[HEADER])
        for block in (b"", good[:9], good[:11], good + b"\0", bytes(12), b"\xff" * 12):
            self.assertIsNone(decode(block, HEADER))
        self.check(bytes(9), None)  # valid parity over null addresses

    def test_only_standard_group_voice(self):
        # PF, reserved, FLCO (3 is unit to unit) and FID, all with good parity.
        for value in range(1, 256):
            self.check(lc(first=value), None)
            self.check(lc(fid=value), None)

    def test_service_options(self):
        for options in range(256):
            clear = not options & 0b01110000  # privacy, reserved
            self.check(lc(options=options), GroupCall(1234567, 91) if clear else None)

    def test_address_ranges(self):
        for address, source, talkgroup in (
                (0x000000, False, False), (0x000001, True, True),
                (0xFFFCDF, True, True), (0xFFFCE0, False, False),
                (0xFFFEDF, False, False), (0xFFFEE0, True, False),
                (0xFFFFDF, True, False), (0xFFFFE0, True, True),
                (0xFFFFEF, True, True), (0xFFFFF0, False, True),
                (0xFFFFFF, False, True)):
            with self.subTest(address=hex(address)):
                self.check(lc(source=address), GroupCall(address, 91) if source else None)
                self.check(lc(talkgroup=address), GroupCall(1234567, address) if talkgroup else None)


if __name__ == "__main__":
    unittest.main()
