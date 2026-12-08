from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import coverage_log  # noqa: E402


class CoverageLogTests(unittest.TestCase):
    def test_coordinates(self):
        self.assertAlmostEqual(coverage_log.coordinate(b"47361234N", 2), 47 + 36.1234 / 60)
        self.assertAlmostEqual(coverage_log.coordinate(b"122123456W", 3), -(122 + 12.3456 / 60))
        self.assertIsNone(coverage_log.coordinate(b"47361234", 2))
        self.assertIsNone(coverage_log.coordinate(b"4736 234N", 2))
        self.assertIsNone(coverage_log.coordinate(b"47361234X", 2))

    def test_kml_colors_and_points(self):
        rows = [dict(time="t1", lat=47.5, lon=-122.2, freq_mhz="146.9600", rssi=100),
                dict(time="t2", lat=47.6, lon=-122.3, freq_mhz="146.9600", rssi=600)]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "drive.kml"
            coverage_log.kml(rows, path)
            text = path.read_text()
        self.assertEqual(text.count("<Placemark>"), 2)
        self.assertIn("-122.200000,47.500000", text)
        self.assertIn("ff0000ff", text)      # weakest is red
        self.assertIn("ff00ff00", text)      # strongest is green


if __name__ == "__main__":
    unittest.main()
