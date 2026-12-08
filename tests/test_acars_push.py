import struct
import unittest

from tools.acars import push

BOX = 0x1D69C


class FakeRadio:
    """RAM image of the box, plus the order of writes."""

    def __init__(self, total=0, magic=push.MAGIC):
        self.mem = bytearray(push.BOX_SIZE)
        self.mem[:4] = magic
        self.mem[4:8] = struct.pack(">I", total)
        self.writes = []

    def read(self, addr, n):
        o = addr - BOX
        return bytes(self.mem[o:o + n])

    def write(self, addr, data):
        o = addr - BOX
        assert 0 <= o and o + len(data) <= len(self.mem), hex(addr)
        self.mem[o:o + len(data)] = data
        self.writes.append((addr, bytes(data)))

    def entry(self, number):
        o = push.entry_addr(BOX, number) - BOX
        raw = self.mem[o:o + push.ENTRY]
        return raw, struct.unpack(">I", raw[-4:])[0]


class AcarsPushTests(unittest.TestCase):
    def test_entry_layout_matches_view_h(self):
        msg = {"flight": "AA0123", "reg": ".N123AB", "label": "H1", "text": "POS"}
        fields = push.pack_fields(msg)
        self.assertEqual(len(fields) + 4, push.ENTRY)
        self.assertEqual(fields[:8], b"AA0123\0\0")
        self.assertEqual(fields[8:16], b".N123AB\0")
        self.assertEqual(fields[16:20], b"H1\0\0")
        self.assertEqual(fields[20:23], b"POS")

    def test_fields_are_truncated_and_sanitized(self):
        fields = push.pack_fields({"flight": "X" * 20, "text": "a\x01b" + "z" * 100})
        self.assertEqual(fields[:8], b"X" * 8)
        self.assertEqual(fields[20:23], b"a.b")
        self.assertEqual(len(fields), push.ENTRY - 4)

    def test_write_order_hides_then_fills_then_tags_then_publishes(self):
        radio = FakeRadio()
        push.run(radio, BOX, [{"flight": "AA1", "reg": ".N1", "label": "H1", "text": "x"}], show=lambda s: None)
        at = push.entry_addr(BOX, 1)
        self.assertEqual([a for a, _ in radio.writes], [at + 92, at, at + 92, BOX + 4])
        self.assertEqual(radio.writes[0][1], b"\0\0\0\0")
        self.assertEqual(radio.writes[2][1], struct.pack(">I", 1))
        raw, tag = radio.entry(1)
        self.assertEqual((tag, raw[:3]), (1, b"AA1"))

    def test_numbering_continues_from_box_and_wraps_slots(self):
        radio = FakeRadio(total=7)
        msgs = [{"flight": f"F{i}", "crc_ok": True} for i in range(3)]
        msgs.insert(1, {"flight": "BAD", "crc_ok": False})
        self.assertEqual(push.run(radio, BOX, msgs, show=lambda s: None), 3)
        self.assertEqual(struct.unpack(">I", radio.mem[4:8])[0], 10)
        self.assertEqual(push.entry_addr(BOX, 9), push.entry_addr(BOX, 1))
        raw, tag = radio.entry(9)
        self.assertEqual((tag, raw[:2]), (9, b"F1"))

    def test_refuses_without_magic(self):
        with self.assertRaises(SystemExit):
            push.run(FakeRadio(magic=b"RMU1"), BOX, [], show=lambda s: None)

    def test_box_must_sit_inside_module_region(self):
        push.check_box(BOX)
        for bad in (0x1C000, 0x1E800 - 100, BOX + 2):
            with self.assertRaises(SystemExit):
                push.check_box(bad)


if __name__ == "__main__":
    unittest.main()
