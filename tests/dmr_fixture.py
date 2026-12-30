"""Synthetic DMR full link control bursts for host receive tests.

Written from the public ETSI standards only, and independent of the decoder
it tests: nothing here imports or copies production code.

[1] ETSI TS 102 361-1 V2.7.1, air interface
[2] ETSI TS 102 361-2 V2.5.1, voice services

burst() returns one 264-bit BS sourced data burst as 132 dibits in on-air
order, L66 first ([1] annex E). Each dibit is bit 1 * 2 + bit 0. These are
bit pairs, not 4FSK levels: [1] table 10.3 maps 1, 0, 2, 3 to +3, +1, -1, -3.

Golden vectors, the dibits packed four to an octet, MSB first:

burst(0x1, 0x1, 0, 1)  LC + masked parity 000000000001000001902DAD
  008500CE029012200AF05000006DFF57D7
  5DF5D3AC940168005007E0140115801D
burst(0x1, 0x1, 0, 2)  LC + masked parity 0000000000010000019F22A2
  00EA001A022012580A8050A000ADFF57D7
  5DF5D4F980025007300BA01C010C802E
burst(0x123456, 0xABCDE, 1, 1)  LC + masked parity 0000000ABCDE12345679EA51
  0E131BAE34680F58E4C04E43446DFF57D7
  5DF5DE3318348892E1B8E015006C8E50
burst(0x123456, 0xABCDE, 1, 2)  LC + masked parity 0000000ABCDE12345676E55E
  0E7C1B7A34D80F20E4B04EE344ADFF57D7
  5DF5D9660C37B09581B4A01D00758E63
"""

VOICE_LC_HEADER = 1     # Data Type values, [1] clause 9.3.6, table 9.22
TERMINATOR_WITH_LC = 2

BS_DATA_SYNC = 0xDFF57D75DF5D  # [1] clause 9.1.1, table 9.2

# Data Type CRC masks, [1] clause B.3.12, table B.21
_LC_MASK = {VOICE_LC_HEADER: 0x969696, TERMINATOR_WITH_LC: 0x999999}


def _bits(value: int, width: int) -> list[int]:
    return [value >> i & 1 for i in range(width - 1, -1, -1)]


def _remainder(value: int, generator: int, degree: int) -> int:
    """Remainder of value * x^degree over GF(2): systematic parity."""
    value <<= degree
    while value.bit_length() > degree:
        value ^= generator << (value.bit_length() - degree - 1)
    return value


def _golay_20_8(data: int) -> int:
    """[1] clause B.3.1: Golay (23,12) plus even parity, shortened by four."""
    word = data << 11 | _remainder(data, 0xC75, 11)
    return word << 1 | word.bit_count() & 1


def _hamming(data: list[int]) -> list[int]:
    """[1] clause B.3.4: append x^4 + x + 1 parity, (15,11) or (13,9)."""
    value = int("".join(map(str, data)), 2)
    return data + _bits(_remainder(value, 0x13, 4), 4)


def _gf_multiply(a: int, b: int) -> int:
    """GF(2^8) product modulo x^8+x^4+x^3+x^2+1, [1] clause B.3.6 (B.14)."""
    product = 0
    while b:
        if b & 1:
            product ^= a
        a <<= 1
        if a & 0x100:
            a ^= 0x11D
        b >>= 1
    return product


def _rs_12_9(message: bytes) -> bytes:
    """Parity octets p2, p1, p0 for g(x) = x^3+0Ex^2+38x+40, [1] (B.10)."""
    parity = [0, 0, 0]
    for octet in message:
        feedback = octet ^ parity[0]
        shifted = parity[1:] + [0]
        parity = [old ^ _gf_multiply(feedback, factor)
                  for old, factor in zip(shifted, (0x0E, 0x38, 0x40))]
    return bytes(parity)


def _bptc_matrix(info: list[int]) -> list[list[int]]:
    """[1] clause B.1.1, figure B.1: R(2..0) then I(95..0), 9 x 11 -> 13 x 15."""
    padded = [0, 0, 0] + info
    rows = [_hamming(padded[i:i + 11]) for i in range(0, 99, 11)]
    columns = [_hamming(list(column)) for column in zip(*rows)]
    return [list(row) for row in zip(*columns)]


def _bptc_196_96(info: list[int]) -> list[int]:
    """Encode and interleave, [1] clause B.1.1 (B.1); result is TX(195..0)."""
    numbered = [0] + [bit for row in _bptc_matrix(info) for bit in row]
    sent = [0] * 196
    for index, bit in enumerate(numbered):  # index 0 is R(3)
        sent[index * 181 % 196] = bit
    return sent


def _full_lc(source: int, talkgroup: int, kind: int) -> bytes:
    """Grp_V_Ch_Usr LC, [2] clause 7.1.1.1, table 7.1, with masked parity.

    PF, reserved, FLCO, FID and Service Options are all zero: a plain,
    non-emergency group call with no priority ([2] clause 7.2.1).
    """
    message = bytes(3) + talkgroup.to_bytes(3, "big") + source.to_bytes(3, "big")
    mask = _LC_MASK[kind].to_bytes(3, "big")
    return message + bytes(p ^ m for p, m in zip(_rs_12_9(message), mask))


def burst(source: int, talkgroup: int, color: int, kind: int) -> list[int]:
    """Return a voice LC header (kind 1) or terminator with LC (kind 2).

    source and talkgroup are 24-bit addresses. Only the null address is
    refused, so tests can also send the reserved ranges of [1] table A.1.
    color is the colour code, 0..15 ([1] clause 9.3.1).
    """
    for name, value, low, high in (("source", source, 1, 0xFFFFFF),
                                   ("talkgroup", talkgroup, 1, 0xFFFFFF),
                                   ("color", color, 0, 15)):
        if not low <= value <= high:
            raise ValueError(f"{name} must be {low}..{high}, got {value}")
    if kind not in _LC_MASK:
        raise ValueError(f"kind must be 1 or 2, got {kind}")

    lc = _full_lc(source, talkgroup, kind)
    info = _bptc_196_96(_bits(int.from_bytes(lc, "big"), 96))
    # Slot Type: CC, Data Type, parity ([1] clause 9.1.3, table 9.4)
    slot = _bits(_golay_20_8(color << 4 | kind), 20)
    # [1] clause 6.2, figure 6.5: info 98, slot 10, SYNC 48, slot 10, info 98
    sent = info[:98] + slot[:10] + _bits(BS_DATA_SYNC, 48) + slot[10:] + info[98:]
    return [high << 1 | low for high, low in zip(sent[::2], sent[1::2])]
