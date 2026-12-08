#!/usr/bin/env python3
"""Focused tests for the application-stream transport (tools/wirecodec.py).

    python3 tools/test_wirecodec.py

The capture-backed test needs the git-ignored plaintext images under
``work/images``; it skips cleanly when they are absent.
"""

from __future__ import annotations

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import wirecodec as w  # noqa: E402


PAYLOAD = bytes(range(0xF8, 0x100)) * 32   # 256 bytes, exercises escaping
assert len(PAYLOAD) == w.BLOCK


class EscapeTests(unittest.TestCase):
    def test_roundtrip_all_bytes(self):
        data = bytes(range(256)) * 3
        self.assertEqual(w.unescape(w.escape(data)), data)

    def test_escape_map(self):
        self.assertEqual(w.escape(b"\xfa\xfb\xff"), b"\xff\x0a\xff\x0b\xff\x0f")
        self.assertEqual(w.escape(b"\xf9\x00"), b"\xf9\x00")

    def test_literal_ff_is_not_an_escape(self):
        self.assertEqual(w.unescape(b"\xff\x01"), b"\xff\x01")
        self.assertEqual(w.unescape(b"\xff"), b"\xff")


class FrameTests(unittest.TestCase):
    def test_addressed_frame(self):
        # Type 0x08 followed by the escaped absolute address 0xFFC000:
        # FF -> FF 0F, so the wire begins FE FE 08 FF 0F C0 00.
        frame = w.build_frame("addressed", 0xFFC000, PAYLOAD)
        self.assertTrue(frame.startswith(b"\xfe\xfe\x08\xff\x0f\xc0\x00"))
        frames, stop = w.deframe_stream(frame)
        self.assertEqual(stop, len(frame))
        self.assertEqual(len(frames), 1)
        f = frames[0]
        self.assertEqual((f.kind, f.address, f.offset), ("addressed", 0xFFC000, 0x0FC000))
        self.assertEqual(f.payload, PAYLOAD)

    def test_bulk_address_is_absolute_flash_address(self):
        for offset in (0x000000, 0x010000, 0x0A0000, 0x0FBF00):
            address = w.MAIN_APP_BASE + offset
            frame = w.build_frame("bulk", address, PAYLOAD)
            self.assertTrue(frame.startswith(b"\xfe\xfe\x00"))
            frames, stop = w.deframe_stream(frame)
            self.assertEqual(stop, len(frame))
            self.assertEqual(frames[0].address, address)
            self.assertEqual(frames[0].offset, offset)

    def test_escaped_bulk_address_does_not_desync(self):
        # 0xFA0000 is the first address whose high byte is escaped (FF 0A).
        frame = w.build_frame("bulk", 0xFA0000, PAYLOAD)
        self.assertIn(b"\xff\x0a\x00", frame)
        frames, stop = w.deframe_stream(frame)
        self.assertEqual(stop, len(frame))
        self.assertEqual((frames[0].address, frames[0].offset), (0xFA0000, 0x0A0000))

    def test_no_misparse_without_escape_awareness(self):
        # A fixed-width reader would consume FF 0A as two address bytes.
        frame = w.build_frame("bulk", 0xFA0100, PAYLOAD)
        frames, stop = w.deframe_stream(frame)
        self.assertEqual(stop, len(frame))
        self.assertEqual(frames[0].address, 0xFA0100)

    def test_stops_before_closing_sum_frame(self):
        frames_in = w.build_frame("bulk", 0xF00000, PAYLOAD)
        closing = (w.SUM_SYNC + w.escape(b"\x1e\xc4") + b"\xfd" + w.END_FRAME)
        frames, stop = w.deframe_stream(frames_in + closing)
        self.assertEqual(len(frames), 1)
        self.assertEqual(stop, len(frames_in))


class ClosingTests(unittest.TestCase):
    def test_sum_and_end_frame(self):
        for checksum in (0x0000, 0x1EC4, 0xFFFA):
            closing = (w.SUM_SYNC + w.escape(checksum.to_bytes(2, "big"))
                       + b"\xfd" + w.END_FRAME)
            got, end = w.parse_closing(closing)
            self.assertEqual(got, checksum)
            self.assertEqual(end, len(closing))

    def test_rejects_missing_end_frame(self):
        closing = w.SUM_SYNC + w.escape(b"\x1e\xc4") + b"\xfd"
        with self.assertRaises(ValueError):
            w.parse_closing(closing)


class ReconstructTests(unittest.TestCase):
    def test_omitted_erased_blocks_stay_erased(self):
        image = bytearray(b"\xff" * (4 * w.BLOCK))
        image[0:w.BLOCK] = bytes(range(w.BLOCK))                # bulk
        image[3 * w.BLOCK:4 * w.BLOCK] = bytes(range(w.BLOCK))  # addressed
        frames = [
            w.Frame("bulk", w.MAIN_APP_BASE, 0,
                    bytes(image[0:w.BLOCK]), 0, 0),
            w.Frame("addressed", w.MAIN_APP_BASE + 3 * w.BLOCK, 3 * w.BLOCK,
                    bytes(image[3 * w.BLOCK:4 * w.BLOCK]), 0, 0),
        ]
        self.assertEqual(w.reconstruct_image(frames, size=len(image)), bytes(image))

    def test_out_of_range_frame_is_rejected(self):
        frame = w.Frame("bulk", 0xFFFFFF, w.MAIN_APP_SIZE - 1, PAYLOAD, 0, 0)
        with self.assertRaises(ValueError):
            w.reconstruct_image([frame], size=w.MAIN_APP_SIZE)


class CaptureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stream = ROOT / w.CAPTURE_STREAM
        cls.log = ROOT / w.CAPTURE_LOG
        cls.loader = ROOT / w.CAPTURE_LOADER
        cls.image = ROOT / w.CAPTURE_IMAGE
        if not all(p.exists() for p in (cls.stream, cls.log, cls.loader, cls.image)):
            raise unittest.SkipTest("capture or plaintext images not present")

    def test_capture_reconstructs_main_image(self):
        ev = w.verify_capture(
            str(self.stream), str(self.loader), str(self.image), str(self.log)
        )
        self.assertEqual(ev["frames"], 3358)
        self.assertEqual(ev["addressed"], 64)
        self.assertEqual(ev["bulk"], 3294)
        self.assertEqual(ev["addressed_floor"], 0x0FC000)
        self.assertEqual(ev["first_addressed"], 0xFFC000)
        self.assertEqual(ev["last_addressed"], 0xFFFF00)
        self.assertEqual(ev["first_bulk"], 0xF00000)
        self.assertEqual(ev["last_bulk"], 0xFFBF00)
        self.assertEqual(ev["skipped_blocks"], 738)
        self.assertEqual(ev["skipped_first"], 0x0CDD00)
        self.assertEqual(ev["skipped_last"], 0x0FBE00)
        self.assertEqual(ev["checksum"], 0x1EC4)
        self.assertEqual(ev["sha256"], ev["image_sha256"])

    def test_capture_parses_past_the_old_desync_offset(self):
        stream = self.stream.read_bytes()
        loader = self.loader.read_bytes()
        outcome, seed = w.handshake_from_log(str(self.log))
        decoded = w.decode_capture(stream, loader, outcome, seed)
        frames, stop = w.deframe_stream(decoded)
        # The old fixed-width parser gave up at 749,496.  The escaped
        # address 0xFA0000 begins earlier, at 749,213, and parsing continues.
        self.assertTrue(any(
            f.kind == "bulk" and f.address == 0xFA0000 and f.start == 749213
            for f in frames
        ))
        self.assertGreater(stop, 749496)
        self.assertEqual(stop, 953971)
        self.assertEqual(frames[-1].address, 0xFFBF00)

    def test_every_frame_roundtrips_to_the_capture(self):
        stream = self.stream.read_bytes()
        loader = self.loader.read_bytes()
        outcome, seed = w.handshake_from_log(str(self.log))
        decoded = w.decode_capture(stream, loader, outcome, seed)
        frames, stop = w.deframe_stream(decoded)
        for f in frames:
            self.assertEqual(
                w.build_frame(f.kind, f.address, f.payload),
                decoded[f.start:f.end],
                f"frame {f.kind} {f.address:#08x} does not re-encode",
            )
        self.assertEqual(stop, frames[-1].end)

    def test_end_of_stream_closing_packets(self):
        ev = w.verify_capture(
            str(self.stream), str(self.loader), str(self.image), str(self.log)
        )
        self.assertEqual(ev["checksum"], w.image_checksum(self.image.read_bytes()))
        self.assertEqual(ev["raw_tail"], "348404")
        self.assertEqual(self.stream.read_bytes()[-3:], w.BOOT_MODE_ON)
        self.assertEqual(ev["decoded_tail"], "1fcafe")


if __name__ == "__main__":
    unittest.main(verbosity=2)
