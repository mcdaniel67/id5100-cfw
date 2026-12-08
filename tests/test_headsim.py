"""Simulated CONTROLLER recovery drill (tools/headsim, notes/HEAD-UI.md).

Needs unicorn (work/venv) and the extracted images; skips otherwise. Run:
    work/venv/bin/python -m unittest tests.test_headsim
"""
import importlib.util
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
HAVE = (importlib.util.find_spec("unicorn") is not None
        and (REPO / "work/images/F_app.bin").exists()
        and (REPO / "work/images/F_loader.bin").exists())


@unittest.skipUnless(HAVE, "needs unicorn (work/venv) and work/images")
class HeadRecoveryDrill(unittest.TestCase):
    def test_blank_head_app_is_recoverable_by_the_stock_sequence(self):
        r = subprocess.run([sys.executable, str(REPO / "tools/headsim/recovery_drill.py")],
                           capture_output=True, text=True, timeout=600)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("executing the loader in RAM", r.stdout)


    def test_running_app_entry_and_restore(self):
        r = subprocess.run([sys.executable, str(REPO / "tools/headsim/recovery_drill.py"),
                            "--app-entry", "--program-sim"],
                           capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("stock app gate with a valid trailer", r.stdout)
        self.assertIn("verified interruption reaches USART3", r.stdout)
        self.assertIn("stock bytes restored, reset requested", r.stdout)
        self.assertIn("partial trailer branches to 0xffff1182", r.stdout)

    def test_version_transport_selects_titles_and_draws_seven_rows(self):
        drill = str(REPO / "tools/headsim/display_drill.py")
        for setting in ("version", "information", "aprs"):
            r = subprocess.run([sys.executable, drill, "--title", setting],
                               capture_output=True, text=True, timeout=30)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            lines = r.stdout.splitlines()
            self.assertEqual(lines[0], setting.upper())
            self.assertEqual(len(lines), 8)
            for index, line in enumerate(lines[1:]):
                self.assertIn(f"({64:3},{18+14*index:3}) width 156", line)
                self.assertTrue(line.endswith(f"Platform row {index+1}"))


    def test_simulated_aprs_route_preserves_stock_version(self):
        code = """
import sys
from pathlib import Path
sys.path.insert(0, 'tools/headsim')
from display_drill import DisplayDrill, version_block
stock = Path('work/images/F_app.bin').read_bytes()
rows = ['shared frame'] * 7
drill = DisplayDrill(stock)
drill.add_simulated_aprs_route()
assert drill.trace(version_block(rows, 'version')).title == 'VERSION'
"""
        r = subprocess.run([sys.executable, "-c", code], cwd=REPO,
                           capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    @unittest.skipUnless(all(shutil.which(tool) for tool in
                             ("cc", "arm-none-eabi-gcc", "arm-none-eabi-objcopy",
                              "arm-none-eabi-nm")), "needs host C and Arm GNU tools")
    def test_dedicated_screen_through_stock_receiver(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            preview = build / "screen-preview"
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "target/ui/screen_preview.c", "target/ui/aprs_screen.c",
                            "-o", preview], cwd=REPO, check=True, timeout=30)
            for actions, expected in (([], "Last Heard"), (["down", "station"], "Demo position packet")):
                with self.subTest(actions=actions):
                    frame = build / "page.bin"
                    raster = build / "page.pbm"
                    frame.write_bytes(subprocess.check_output([preview, "--wire", *actions], timeout=10))
                    r = subprocess.run([sys.executable, "tools/headsim/aprs_screen_drill.py",
                                        frame, "--build", build, "--raster", raster], cwd=REPO,
                                       capture_output=True, text=True, timeout=30)
                    self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                    self.assertIn(expected, r.stdout)
                    self.assertIn("malformed-frame stock fallback passed", r.stdout)
                    self.assertTrue(raster.read_bytes().startswith(b"P4\n320 128\n"))


if __name__ == "__main__":
    unittest.main()
