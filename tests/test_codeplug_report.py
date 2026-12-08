from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import codeplug_report as report  # noqa: E402


def fixture(*, names=("ONE", "", "THREE"), tail=b"settings") -> bytes:
    data = bytearray(report.HEADER_SIZE + len(names) * report.CHANNEL_STRIDE)
    data[:len(report.MAGIC)] = report.MAGIC
    data[report.MODEL_OFFSET:report.MODEL_OFFSET + 8] = b"34840001"
    struct.pack_into("<I", data, report.CHANNEL_COUNT_OFFSET, len(names))
    for index, name in enumerate(names):
        offset = (
            report.HEADER_SIZE + index * report.CHANNEL_STRIDE +
            report.CHANNEL_NAME_OFFSET
        )
        encoded = name.encode("utf-16le")
        data[offset:offset + len(encoded)] = encoded
    return bytes(data) + tail


class CodeplugReportTests(unittest.TestCase):
    def write(self, root: Path, name: str, data: bytes) -> Path:
        path = root / name
        path.write_bytes(data)
        return path

    def test_report_is_privacy_safe_and_structural(self):
        with tempfile.TemporaryDirectory() as raw:
            path = self.write(Path(raw), "radio.id5100", fixture())
            summary, hashes = report.inspect(path)
        self.assertEqual(summary["format"]["model"], "34840001")
        self.assertEqual(summary["format"]["channel_count"], 3)
        self.assertEqual(summary["privacy_safe_summary"]["named_channel_records"], 2)
        self.assertEqual(summary["privacy_safe_summary"]["unique_channel_names"], 2)
        self.assertEqual(len(hashes), 3)
        self.assertNotIn("ONE", str(summary))

    def test_compare_identifies_changed_record_and_tail(self):
        with tempfile.TemporaryDirectory() as raw:
            root = Path(raw)
            before = self.write(root, "before.id5100", fixture())
            after = self.write(
                root, "after.id5100", fixture(names=("ONE", "TWO", "THREE"), tail=b"changed")
            )
            diff = report.compare(before, after)
        self.assertFalse(diff["identical"])
        self.assertEqual(diff["changed_channel_records"], [1])
        self.assertTrue(diff["post_channels_changed"])
        self.assertFalse(diff["header_changed"])

    def test_rejects_wrong_magic_and_truncated_table(self):
        with tempfile.TemporaryDirectory() as raw:
            root = Path(raw)
            bad = self.write(root, "bad", b"not a codeplug")
            with self.assertRaises(ValueError):
                report.inspect(bad)
            truncated = bytearray(fixture(names=()))
            struct.pack_into("<I", truncated, report.CHANNEL_COUNT_OFFSET, 1000)
            path = self.write(root, "truncated", truncated)
            with self.assertRaises(ValueError):
                report.inspect(path)


if __name__ == "__main__":
    unittest.main()
