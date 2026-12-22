"""Start-up logo patch, drawn by the head's own code (tools/controller --splash)."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
for part in ("tools", "tools/controller", "tools/headsim"):
    sys.path.insert(0, str(ROOT / part))
import build_aprs_head as head  # noqa: E402

try:
    from fb_drill import HomeDrill, Lcd
except ImportError:
    HomeDrill = None
ART = ROOT / "target/ui/splash.pbm"
FRAMEBUFFER, STATE_LITERAL = 0x20000008, 0x08031AF4


class SplashFile(unittest.TestCase):
    def write(self, text):
        file = tempfile.NamedTemporaryFile("w", suffix=".pbm")
        self.addCleanup(file.close)
        file.write(text)
        file.flush()
        return Path(file.name)

    def test_pages_and_limits(self):
        path = self.write("P1\n# c\n2 8\n" + "10" * 7 + "01")
        self.assertEqual(head.read_pbm(path), (2, 8, bytes((0x7F, 0x80))))
        for bad in ("P4\n2 8\n" + "0" * 16, "P1\n2 7\n" + "0" * 14, "P1\n2 8\n" + "0" * 15):
            with self.assertRaises(ValueError):
                head.read_pbm(self.write(bad))
        with self.assertRaises(ValueError):          # one page too many for the run
            head.splash_entries(self.write("P1\n120 64\n" + "0" * 7680), bytes(0xC0000))


@unittest.skipUnless(HomeDrill and head.STOCK.exists(), "needs Unicorn and the stock updater")
class SplashDrawn(unittest.TestCase):
    def frame(self, image, screen):
        drill = HomeDrill(bytes(image))
        uc = drill.head.uc
        Lcd(uc)
        block = bytearray(0x444)
        block[5] = 2 if screen == "start" else 1
        at = 8 if screen == "start" else 0x89
        if screen != "start":
            block[0x55], block[0x88], block[0x8A] = 0x22, 1, 3
        block[at] = 1
        text = 9 if screen == "start" else 0x8B
        block[text:text + 4] = b"NI7O"
        uc.mem_write(struct.unpack_from("<I", image, STATE_LITERAL - head.BASE)[0], bytes(block))
        drill._call(head.FB_DISPLAY)
        raw = bytes(uc.mem_read(FRAMEBUFFER, 5120))
        return [[raw[y // 8 * 320 + x] >> (y % 8) & 1 for x in range(320)] for y in range(128)]

    def test_both_screens(self):
        stock = head.extract(head.STOCK).plaintext["F_app"]
        image = bytearray(stock)
        for address, old, new, _role, _why in head.splash_entries(ART, stock):
            at = address - head.BASE
            self.assertEqual(image[at:at + len(old)], old)
            image[at:at + len(new)] = new
        width, height, pixels = head.read_pbm(ART)
        x, y = (320 - width) // 2, (103 - height) // 2
        for screen in ("start", "class 22"):
            with self.subTest(screen=screen):
                before, after = self.frame(stock, screen), self.frame(image, screen)
                self.assertGreater(sum(map(sum, before[:103])), 500)     # stock logo was there
                want = [[0] * 320 for _ in range(103)]
                for row in range(height):
                    for col in range(width):
                        want[y + row][x + col] = pixels[row // 8 * width + col] >> (row % 8) & 1
                self.assertEqual(after[:103], want)
                self.assertEqual(after[103:], before[103:])              # text untouched
                self.assertGreater(sum(map(sum, after[103:])), 10)


if __name__ == "__main__":
    unittest.main()
