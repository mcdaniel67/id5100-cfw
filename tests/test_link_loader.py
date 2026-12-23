"""The duplex loader may release P05 only when it identifies its own tick."""
import struct
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

from tools import link0 as link


class DuplexLoader(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.image = Path(folder.name) / "link1.bin"
        self.port = SimpleNamespace(layout=link.dbg.LAYOUTS["4"])
        self.tick = link.BASE + 16
        header = b"RMOD" + (1).to_bytes(4, "big") + bytes(4) + self.tick.to_bytes(4, "big")
        self.image.write_bytes(header + bytes(range(32)))
        self.ram = dict(link.IDLE)
        self.ram.update({
            0xFFF00480: b"1.83-E00", 0x8C060: b"\x20", 0x12422: bytes(1),
            link.dbg.MOD_PTR: link.BASE.to_bytes(4, "big"), link.BASE: header,
            self.tick: bytes(range(32)), link.MSTPB_SCI4_BYTE: bytes(1),
            link.SCI4_SCR: b"\x30", link.dbg.DTCST: bytes(1),
            link.MSG_BOX: bytes(4), link.SERVICE_COOKIE: b"SVC1", link.MSG_STATE: bytes(4),
        })
        self.writes = []
        ranges = patch.object(link, "constant_ranges",
                              return_value=[(link.BASE, link.BASE + 16), (self.tick, self.tick + 32)])
        ranges.start()
        self.addCleanup(ranges.stop)

    def write(self, port, addr, data):
        self.writes.append(addr)
        self.ram[addr] = data

    def run_unload(self):
        syms = getattr(self, "syms", {})
        with patch.object(link, "symbol",
                          side_effect=lambda e, n: syms.get(n, self.tick if n == "_tick" else
                                                         (None if n in ("_rin", "_tick_ram") else 0x1d100))), \
                patch.object(link.dbg, "peek", side_effect=lambda p, a, n: self.ram[a]), \
                patch.object(link.dbg, "write_pool", side_effect=self.write), \
                patch.object(link.time, "sleep"):
            link.idle_checks(self.port, image=self.image)
            link.unload(self.port, self.image)

    def test_unload_order(self):
        self.run_unload()
        self.assertEqual(self.writes, [link.dbg.MOD_PTR, link.SCI4_SCR, link.MSTPB_SCI4_BYTE, 0x8C060])
        self.assertEqual(self.ram[0x8C060], bytes(1))
        self.assertEqual(self.ram[link.MSTPB_SCI4_BYTE], b"\x08")

    def test_live_message_mailbox_invalidated_before_the_module_pointer(self):
        self.ram[link.MSG_BOX] = link.MSG_BOX_MAGIC
        self.run_unload()
        self.assertEqual(self.writes[:2], [link.MSG_BOX, link.dbg.MOD_PTR])
        self.assertEqual(self.ram[link.MSG_BOX], bytes(4))

    def test_link3_press_released_on_unload_only_if_still_ours(self):
        rin = 0x1d800
        self.syms = {"_rin": rin}
        for head, released in ((b"\x03\x12", True), (b"\x1d\x04", False)):
            with self.subTest(head=head):
                self.writes = []
                self.ram[rin + link.RIN_ON] = b"\x01\x01\x03\x12"   # on, active, cls 03, code 12
                self.ram[link.HEAD_EVT] = head
                self.ram[link.dbg.MOD_PTR] = link.BASE.to_bytes(4, "big")
                self.ram[0x8C060] = b"\x20"
                self.ram[link.SCI4_SCR] = b"\x30"
                self.ram[link.MSTPB_SCI4_BYTE] = bytes(1)
                self.run_unload()
                self.assertEqual(link.HEAD_EVT in self.writes, released)
                self.assertEqual(self.ram[link.HEAD_EVT], bytes(2) if released else head)

    def test_boot_loaded_link_can_be_unloaded(self):
        self.ram[0xFFF00480] = b"1.85-E00"
        self.run_unload()
        self.assertIn(link.dbg.MOD_PTR, self.writes)
        self.assertEqual(self.ram[link.dbg.MOD_PTR], bytes(4))

    def test_later_mains_pass_and_unstarted_service_refuses(self):
        def check():
            with patch.object(link, "symbol", side_effect=lambda e, n: self.tick if n == "_tick" else None), \
                    patch.object(link.dbg, "peek", side_effect=lambda p, a, n: self.ram[a]):
                link.idle_checks(self.port, want_ptr=True)
        self.ram[0x8C060] = bytes(1)
        for version in (b"1.86-E00", b"1.90-E00"):
            with self.subTest(version=version):
                self.ram[0xFFF00480] = version
                check()
        self.ram[0xFFF00480] = b"1.81-E00"
        with self.assertRaisesRegex(SystemExit, "1.82-E00 or later"):
            check()
        self.ram[0xFFF00480] = b"1.86-E00"
        self.ram[link.SERVICE_COOKIE] = bytes(4)
        with self.assertRaisesRegex(SystemExit, "SVC1"):
            check()

    def test_foreign_code_or_other_input_pins_refused(self):
        for addr, data in ((self.tick, bytes(32)), (0x8C060, b"\x21"), (link.BASE, bytes(16)),
                           (0x1C32C, b"\x05\x08"), (0x12422, b"\x80")):
            with self.subTest(addr=addr), patch.dict(self.ram, {addr: data}):
                with self.assertRaises(SystemExit):
                    self.run_unload()
                self.assertFalse(self.writes)

    def test_mode_only_changes_owned_selector(self):
        addr = self.tick + 31
        syms = {"_tick": self.tick, "_peer": self.tick + 4, "_link_mode": addr}
        with patch.object(link, "symbol", side_effect=lambda e, name: syms.get(name)), \
                patch.object(link.dbg, "peek", side_effect=lambda p, a, n: self.ram[a]), \
                patch.object(link.dbg, "write_pool", side_effect=self.write), \
                patch.object(link.time, "sleep"):
            link.set_mode(self.port, self.image, "mirror")
            self.assertEqual(self.ram[addr], b"\x01")
            link.set_mode(self.port, self.image, "quiet")
            self.assertEqual(self.ram[addr], b"\x00")
            syms["_link_mode"] = link.SHADOW
            with self.assertRaises(SystemExit):
                link.set_mode(self.port, self.image, "probe")
            self.assertEqual(self.writes, [addr, addr])


def elf32(sections, big=True):
    """Minimal ELF32 with (name, type, flags, addr, size) section headers."""
    e = ">" if big else "<"
    ident = b"\x7fELF" + bytes([1, 2 if big else 1, 1]) + bytes(9)
    shoff = 52
    head = ident + struct.pack(e + "HHIIIIIHHHHHH", 2, 0xAD, 1, 0, 0, shoff, 0, 52, 0, 0, 40,
                               len(sections) + 1, 0)
    shdrs = bytes(40) + b"".join(struct.pack(e + "IIIIIIIIII", 0, kind, flags, addr, 0, size, 0, 0, 4, 0)
                                for kind, flags, addr, size in sections)
    return head + shdrs


class InstalledImage(unittest.TestCase):
    """remote-auth/revoke and held-press cleanup write at addresses taken from
    --image: they need the installed module to be that exact build, also in
    quiet mode (P05 not released, SCI4 stopped) where idle_checks proves nothing."""
    CODE = (link.BASE + 16, link.BASE + 0x200)

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.tick = link.BASE + 16
        header = b"RMOD" + (1).to_bytes(4, "big") + bytes(4) + self.tick.to_bytes(4, "big")
        body = bytes((i * 7) & 0xFF for i in range(0x300 - 16))
        self.images = {}
        for name, flip in (("rx4", None), ("rx5", 0x120)):
            data = bytearray(header + body)
            if flip is not None:
                data[flip] ^= 0xFF          # differs deep in code, not in header or tick signature
            path = Path(folder.name) / name / "link4.bin"
            path.parent.mkdir()
            path.write_bytes(data)
            self.images[name] = path
        self.installed = bytearray(self.images["rx4"].read_bytes())
        self.ram = dict(link.IDLE)
        self.ram.update({
            0xFFF00480: b"1.85-E00", 0x12422: bytes(1), link.dbg.MOD_PTR: link.BASE.to_bytes(4, "big"),
            link.MSTPB_SCI4_BYTE: b"\x08", link.SCI4_SCR: bytes(1), link.dbg.DTCST: bytes(1),
            link.MSG_BOX: bytes(4), link.HEAD_EVT: b"\x03\x12",
            link.SERVICE_COOKIE: b"SVC1", link.MSG_STATE: bytes(4),
        })
        self.rin, self.grant = link.BASE + 0x220, link.BASE + 0x240   # writable .data, outside CODE
        self.writes = []
        self.port = SimpleNamespace(layout=link.dbg.LAYOUTS["4"])

    def peek(self, port, addr, n):
        if link.BASE <= addr < link.BASE + len(self.installed):
            return bytes(self.installed[addr - link.BASE:addr - link.BASE + n])
        return self.ram[addr]

    def write(self, port, addr, data):
        self.writes.append(addr)
        if link.BASE <= addr < link.BASE + len(self.installed):
            self.installed[addr - link.BASE:addr - link.BASE + len(data)] = data
        else:
            self.ram[addr] = data

    def run(self, result=None):
        syms = {"_tick": None, "_remote_grant": None, "_rin": None}
        with patch.object(link, "constant_ranges",
                          side_effect=lambda elf: [(link.BASE, link.BASE + 16), self.CODE]), \
                patch.object(link, "symbol", side_effect=lambda e, n: {
                    "_tick": self.tick, "_remote_grant": self.grant, "_rin": self.rin}.get(n)), \
                patch.object(link.dbg, "peek", side_effect=self.peek), \
                patch.object(link.dbg, "write_pool", side_effect=self.write), \
                patch.object(link.time, "sleep"), patch("builtins.print"):
            return super().run(result)

    def test_tick_signature_alone_does_not_tell_the_builds_apart(self):
        a, b = (self.images[n].read_bytes() for n in ("rx4", "rx5"))
        t = self.tick - link.BASE
        self.assertEqual((a[:16], a[t:t + 32]), (b[:16], b[t:t + 32]))
        self.assertTrue(link.installed_is(self.port, self.images["rx4"]))
        self.assertFalse(link.installed_is(self.port, self.images["rx5"]))
        self.assertFalse(link.installed_is(self.port, None))

    def test_remote_auth_and_revoke_refuse_another_build_with_zero_writes(self):
        for on in (True, False):
            with self.subTest(on=on):
                with self.assertRaises(SystemExit):
                    link.remote_command(self.port, self.images["rx5"], on)
                self.assertEqual(self.writes, [])
        self.assertEqual(self.ram[link.HEAD_EVT], b"\x03\x12")

    def test_remote_auth_writes_the_grant_for_the_installed_build(self):
        link.remote_command(self.port, self.images["rx4"], True)
        self.assertEqual(self.writes, [self.grant])

    def test_held_press_cleanup_skipped_for_another_build(self):
        self.installed[self.rin - link.BASE + link.RIN_ON:self.rin - link.BASE + link.RIN_ON + 4] = \
            b"\x01\x01\x03\x12"
        link.release_remote_press(self.port, self.images["rx5"])
        self.assertEqual(self.writes, [])
        link.release_remote_press(self.port, self.images["rx4"])
        self.assertEqual(self.writes, [link.HEAD_EVT])

    def test_flash_code_is_matched_by_the_ram_part_alone(self):
        """link4flash: the ELF also has code in MAIN flash, outside the .bin."""
        flash = (0xFFFCDD40, 0xFFFCEF24)
        with patch.object(link, "constant_ranges", return_value=[(link.BASE, link.BASE + 16), self.CODE, flash]):
            self.assertTrue(link.installed_is(self.port, self.images["rx4"]))
            self.assertFalse(link.installed_is(self.port, self.images["rx5"]))

    def test_load_refuses_a_ram_part_whose_flash_code_is_not_installed(self):
        image, tag = self.images["rx5"], 0xFFFCDD40
        image.with_suffix(".code").write_bytes(b"\x11\x22\x33\x44" + bytes(8))
        self.ram[tag] = b"\x11\x22\x33\x45"
        with patch.object(link, "symbol", side_effect=lambda e, n: {"_tick": self.tick, "_link_tag": tag}.get(n)), \
                patch.object(link, "image_limit", return_value=link.LINK4_LIMIT), \
                self.assertRaisesRegex(SystemExit, "another build"):
            link.load(self.port, image)
        self.assertEqual(self.writes, [])

    def test_a_missing_elf_or_foreign_header_never_matches(self):
        with patch.object(link, "constant_ranges", return_value=[]):
            self.assertFalse(link.installed_is(self.port, self.images["rx4"]))
        self.installed[0] ^= 1
        self.assertFalse(link.installed_is(self.port, self.images["rx4"]))
        self.installed[0] ^= 1
        self.ram[link.dbg.MOD_PTR] = bytes(4)
        self.assertFalse(link.installed_is(self.port, self.images["rx4"]))


class ConstantRanges(unittest.TestCase):
    def test_only_allocated_read_only_progbits(self):
        sections = [(1, 2, 0x1D000, 0x10), (1, 3, 0x1D010, 0x21C), (8, 3, 0x1D22C, 0x40),
                    (1, 2, 0x1D3A0, 4), (1, 6, 0x1D3A4, 0xF9C), (2, 0, 0, 0x210), (1, 2, 0x1E340, 0)]
        for big in (True, False):
            with self.subTest(big=big), tempfile.TemporaryDirectory() as d:
                elf = Path(d) / "m.elf"
                elf.write_bytes(elf32(sections, big))
                self.assertEqual(link.constant_ranges(elf),
                                 [(0x1D000, 0x1D010), (0x1D3A0, 0x1D3A4), (0x1D3A4, 0x1E340)])
        self.assertEqual(link.constant_ranges(Path("/nonexistent.elf")), [])

    @unittest.skipUnless((link.ROOT / "work/link4/rx5/link4.elf").is_file() and
                         (link.ROOT / "work/link4/rx4/link4.elf").is_file(), "link4 rx4/rx5 builds absent")
    def test_live_rx4_and_rx5_share_the_tick_signature_but_not_the_code(self):
        imgs = [(link.ROOT / f"work/link4/{r}/link4.bin").read_bytes() for r in ("rx4", "rx5")]
        tick = int.from_bytes(imgs[0][12:16], "big") - link.BASE
        self.assertEqual(imgs[0][:16], imgs[1][:16])
        self.assertEqual(imgs[0][tick:tick + 32], imgs[1][tick:tick + 32])
        r4, r5 = (link.constant_ranges(link.ROOT / f"work/link4/{r}/link4.elf") for r in ("rx4", "rx5"))
        self.assertEqual(r4[0], (link.BASE, link.BASE + 16))
        differs = lambda lo, hi: imgs[0][lo - link.BASE:hi - link.BASE] != imgs[1][lo - link.BASE:hi - link.BASE]
        self.assertTrue(any(differs(lo, hi) for lo, hi in r5))
