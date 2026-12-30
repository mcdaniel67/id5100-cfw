"""Published and synthetic BPTC(196,96) payloads, independent of the decoder."""

from itertools import combinations
import random
import unittest

from tools.aprs.dmr_bptc import decode

# ETSI TS 102 361-1 V2.7.1 clause D.2: Idle message information bits from
# table D.2, and table D.3 values placed in table E.1 order, L66 to R66.
IDLE = bytes.fromhex("FF83DF1732094ED1E7CD8A91")
IDLE_AIR = [int(c) for c in (
    "0101001111000010010111101010101110101000011001110"
    "0011101110001110011100000111011110110010011011000"
    "1111110110111001000110010100010111000110110100100"
    "0110010100110110101001111110001100001000010110100")]

# Parity columns of the generator matrices, clause B.3.4 tables B.15 and B.14.
ROW_CODE = "1001 1101 1111 1110 0111 1010 0101 1011 1100 0110 0011".split()
COLUMN_CODE = "1111 1110 0111 1010 0101 1011 1100 0110 0011".split()


def extend(data, code):
    return data + [sum(d * int(p[k]) for d, p in zip(data, code)) % 2 for k in range(4)]


def air(rows):
    # Table B.3 read downwards: air bit i is matrix index 13 * i modulo 196.
    flat = [0] + [bit for row in rows for bit in row]
    return [flat[13 * i % 196] for i in range(196)]


def encode(payload):
    bits = [0] * 3 + [byte >> k & 1 for byte in payload for k in range(7, -1, -1)]
    rows = [extend(bits[r:r + 11], ROW_CODE) for r in range(0, 99, 11)]
    return air(zip(*(extend(list(c), COLUMN_CODE) for c in zip(*rows))))


def add(bits, pattern):
    return [a ^ b for a, b in zip(bits, pattern)]


class BptcTests(unittest.TestCase):
    def test_published_idle_message(self):
        self.assertEqual(decode(IDLE_AIR), IDLE)
        self.assertEqual(encode(IDLE), IDLE_AIR)

    def test_every_information_bit_and_random_payloads(self):
        rng = random.Random(5100)
        payloads = [(1 << bit).to_bytes(12, "big") for bit in range(96)]
        payloads += [bytes(12), b"\xff" * 12, *(rng.randbytes(12) for _ in range(200))]
        for payload in payloads:
            self.assertEqual(decode(encode(payload)), payload)

    def test_all_single_and_double_errors_rejected(self):
        for count in (1, 2):
            for flips in combinations(range(196), count):
                bits = IDLE_AIR.copy()
                for i in flips:
                    bits[i] ^= 1
                self.assertIsNone(decode(bits), flips)

    def test_optional_single_repair(self):
        from tools.aprs.dmr_bptc import repair_one
        self.assertIsNone(repair_one(IDLE_AIR))
        for i in range(196):
            bits = IDLE_AIR.copy()
            bits[i] ^= 1
            self.assertEqual(repair_one(bits), IDLE, i)
            self.assertNotEqual(bits, IDLE_AIR)
        for i, j in combinations(range(196), 2):
            bits = IDLE_AIR.copy()
            bits[i] ^= 1
            bits[j] ^= 1
            self.assertIsNone(repair_one(bits), (i, j))

    def test_each_column_is_checked(self):
        # A row codeword in one row leaves every row valid.
        for r in range(9):
            for k in range(11):
                rows = [[0] * 15 for _ in range(13)]
                rows[r] = extend([int(i == k) for i in range(11)], ROW_CODE)
                self.assertIsNone(decode(add(IDLE_AIR, air(rows))), (r, k))

    def test_each_row_is_checked(self):
        # A column codeword in one column leaves every column valid.
        for c in range(15):
            for k in range(9):
                word = extend([int(i == k) for i in range(9)], COLUMN_CODE)
                rows = [[bit if i == c else 0 for i in range(15)] for bit in word]
                self.assertIsNone(decode(add(IDLE_AIR, air(rows))), (c, k))

    def test_nonzero_reserved_bits_rejected(self):
        # Fully valid product codewords, so only the reserved check can fail.
        for k in range(3):
            row = extend([int(i == k) for i in range(11)], ROW_CODE)
            columns = [extend([bit] + [0] * 8, COLUMN_CODE) for bit in row]
            self.assertIsNone(decode(add(IDLE_AIR, air(zip(*columns)))), k)
        self.assertIsNone(decode([1] + IDLE_AIR[1:]))  # R(3)

    def test_misaligned_reversed_and_inverted_rejected(self):
        for shift in range(1, 196):
            self.assertIsNone(decode(IDLE_AIR[shift:] + IDLE_AIR[:shift]), shift)
        self.assertIsNone(decode(IDLE_AIR[::-1]))
        # Opposite FM polarity flips the first bit of each dibit.
        self.assertIsNone(decode([b ^ (i % 2 == 0) for i, b in enumerate(IDLE_AIR)]))

    def test_bad_input_rejected_and_input_unchanged(self):
        self.assertIsNone(decode([]))
        self.assertIsNone(decode(IDLE_AIR[:-1]))
        self.assertIsNone(decode(IDLE_AIR + [0]))
        for bad in (None, 2, -1, True, 1.0, "1"):
            self.assertIsNone(decode([0, bad] + IDLE_AIR[2:]), bad)
        bits = IDLE_AIR.copy()
        decode(bits)
        self.assertEqual(bits, IDLE_AIR)


if __name__ == "__main__":
    unittest.main()
