"""End-to-end UI tests for the ID-5100 CFW.

Tier 1: decode rendered CONTROLLER framebuffers with tools/headsim/screen.py,
building glyph tables from the head image at test time.

Tier 2: run MAIN's host-built APRS UI (tools/headsim/main_ui.py, compiled from
target/ui/aprs_target.c with aprs_ui_test_ram), feed its display block through
the real head image under Unicorn (tools/headsim/live.py) and assert on the
decoded screen.

Skips cleanly when the private head image, Unicorn or a host C compiler is
absent, so public CI still passes.  Run:

    work/venv/bin/python -m unittest tests.test_ui_e2e
"""
from __future__ import annotations

import atexit
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "headsim"))

STOCK_IMAGE = ROOT / "extracted" / "5100_fu_release_e8.exe"
HEAD_OVERRIDE = "ID5100_HEAD_IMAGE"
HEAD_TOOLS = ("arm-none-eabi-gcc", "arm-none-eabi-objdump",
              "arm-none-eabi-objcopy", "arm-none-eabi-nm")


def _head_source_available() -> bool:
    override = os.environ.get(HEAD_OVERRIDE)
    if override:
        return Path(override).is_file()
    return STOCK_IMAGE.is_file() and all(shutil.which(tool) for tool in HEAD_TOOLS)


HAVE = (importlib.util.find_spec("unicorn") is not None
        and shutil.which("cc") is not None
        and _head_source_available())

if HAVE:
    from live import Renderer
    from screen import Screen, load_fonts
    from main_ui import MainUI, MODCHIP_SCREEN, build_engine
    from display_drill import version_block


def canon(text: str) -> str:
    """Collapse the one ambiguous stock glyph pair: 'I' and 'l' share a bitmap
    in fonts 5, 12 and 15 (it is not in the framebuffer to tell them apart)."""
    return text.replace("I", "l")


def eq_text(case: unittest.TestCase, actual: str, expected: str) -> None:
    case.assertEqual(canon(actual), canon(expected))


_renderer = None
_fonts = None
_head_image = None


def get_head_image() -> Path:
    """Return a head 1.30 image with --adl --menu-slots --fb.

    Built fresh at test setup from the extracted stock head (or from the
    ID5100_HEAD_IMAGE override) so the suite never depends on a private
    release folder or a stale image.
    """
    global _head_image
    if _head_image is not None:
        return _head_image
    override = os.environ.get(HEAD_OVERRIDE)
    if override:
        path = Path(override)
        if not path.is_file():
            raise RuntimeError(f"{HEAD_OVERRIDE}={override} does not exist")
        _head_image = path
        return path
    work = ROOT / "work" / "ui-e2e"
    work.mkdir(parents=True, exist_ok=True)
    manifest = work / "head-base.toml"
    manifest.write_text(
        'schema = 1\nname = "head-build-base"\n'
        'description = "Stock base for host head-image build"\n'
    )
    output = work / "head-build.exe"
    subprocess.run(
        [sys.executable, str(ROOT / "tools/controller/build_aprs_head.py"),
         str(STOCK_IMAGE), str(manifest), str(output),
         "--head-trigger", "1.30-000", "--adl", "--menu-slots", "--fb"],
        check=True, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
    )
    image = work / "candidate-head.bin"
    if not image.is_file():
        raise RuntimeError("head image build did not produce candidate-head.bin")
    _head_image = image
    return image


def render_screen(block: bytes):
    global _renderer, _fonts
    if _renderer is None:
        image = get_head_image().read_bytes()
        _fonts = load_fonts(image)
        _renderer = Renderer(image)
    return Screen(_renderer.render(block), _fonts)


def build_adl_preview() -> Path:
    """Compile the host preview fresh into a temp dir and emit its blocks."""
    outdir = Path(tempfile.mkdtemp(prefix="id5100-ui-e2e-adl-"))
    atexit.register(shutil.rmtree, str(outdir), ignore_errors=True)
    binary = outdir / "adl_preview"
    sources = [ROOT / p for p in (
        "target/ui/adl_preview.c", "target/ui/aprs_adl_build.c", "target/ui/aprs_view.c",
        "target/ui/aprs_editor.c", "target/ui/aprs_geo.c",
        "target/settings/preferences.c", "target/aprs_packet.c",
    )]
    subprocess.run(["cc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
                    *map(str, sources), "-o", str(binary)], check=True, cwd=ROOT)
    blocks = outdir / "blocks"
    blocks.mkdir()
    subprocess.run([str(binary), str(blocks)], check=True, cwd=ROOT)
    return blocks


@unittest.skipUnless(shutil.which("cc") is not None, "needs a host C compiler")
class HarnessBuildTests(unittest.TestCase):
    def test_engine_rebuilds_when_included_source_changes(self):
        from main_ui import build_engine
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "tools/headsim").mkdir(parents=True)
            shutil.copy2(ROOT / "tools/headsim/main_ui_engine.c",
                         root / "tools/headsim/main_ui_engine.c")
            shutil.copytree(ROOT / "target", root / "target",
                            ignore=shutil.ignore_patterns("build", "build-*", "__pycache__"))
            first = build_engine(root)
            digest = hashlib.sha256(first.read_bytes()).hexdigest()
            repeat = build_engine(root)
            self.assertEqual(hashlib.sha256(repeat.read_bytes()).hexdigest(), digest)
            aprs_target = root / "target/ui/aprs_target.c"
            source = aprs_target.read_text()
            old = "static unsigned stock_km(void) { return rd8(0x138fbu) == 0u; }"
            self.assertIn(old, source)
            aprs_target.write_text(source.replace(
                old, "static unsigned stock_km(void) { return rd8(0x138fbu) != 0u; }"))
            changed = build_engine(root)
            self.assertNotEqual(hashlib.sha256(changed.read_bytes()).hexdigest(), digest)


@unittest.skipUnless(HAVE, "needs cc, Unicorn (work/venv), the extracted stock head and Arm tools")
class ScreenReaderTests(unittest.TestCase):
    """Tier 1: decode frames produced by the existing host previews/drills."""

    @classmethod
    def setUpClass(cls):
        cls.blocks = build_adl_preview()

    def block_screen(self, name: str):
        return render_screen((self.blocks / f"{name}.blk").read_bytes())

    def test_stock_version_rows_decode(self):
        rows = ["Hello 0123!", "A", "AA", "i l g X", "WWWWWWWWWW", "0/3", "row 7"]
        frame = render_screen(version_block(rows, "version"))
        for i, expected in enumerate(rows):
            eq_text(self, frame.text(64, 18 + 14 * i, font=15, width=200), expected)

    def test_panel_main_list_focus_and_buttons(self):
        screen = self.block_screen("panel-main")
        panel = screen.panel()
        eq_text(self, panel.title, "LAST HEARD")
        self.assertEqual(panel.kind, "list")
        self.assertIsNone(panel.focus)
        self.assertTrue(panel.rows[0].text.startswith("NOCALL-0"))
        self.assertIn("7.6mi NE", panel.rows[0].text)
        self.assertIn("NOCALL-1", panel.rows[1].text)
        buttons = screen.buttons(panel)
        self.assertEqual([b.label for b in buttons], ["AUTO 2:15", "BEACON"])
        self.assertTrue(buttons[0].filled and buttons[0].focused)
        self.assertTrue(buttons[1].filled and not buttons[1].focused)

    def test_panel_selected_row_and_outline_buttons(self):
        screen = self.block_screen("panel-main-sent")
        panel = screen.panel()
        self.assertEqual(panel.focus, 0)
        self.assertTrue(panel.rows[0].inverted)
        buttons = screen.buttons(panel)
        self.assertEqual([b.label for b in buttons], ["AUTO off", "SENT"])
        self.assertTrue(all(not b.filled and not b.focused for b in buttons))

    def test_panel_list_editor_detail(self):
        screen = self.block_screen("panel-setup")
        panel = screen.panel()
        self.assertEqual(panel.kind, "list")
        eq_text(self, panel.title, "SETTINGS")
        eq_text(self, panel.button, "OK")
        self.assertEqual(panel.focus, 0)
        self.assertIn("Path hops", panel.rows[0].text)
        self.assertIn("1", panel.rows[0].text)

        screen = self.block_screen("panel-editor")
        panel = screen.panel()
        self.assertEqual(panel.kind, "editor")
        eq_text(self, panel.title, "Callsign")
        eq_text(self, panel.button, "Apply")
        eq_text(self, panel.rows[0].text, "NOCALL")
        eq_text(self, panel.rows[2].text, "LEFT cursor / RIGHT value")
        eq_text(self, panel.help, "QUICK: NEXT / DONE")
        self.assertEqual(panel.focus, 1)

        screen = self.block_screen("panel-detail")
        panel = screen.panel()
        self.assertEqual(panel.kind, "detail")
        eq_text(self, panel.title, "NOCALL-0  0 B")
        self.assertEqual(panel.rows[1].text, "No packet position")
        self.assertIn("!1234.56N", panel.rows[2].text)
        self.assertIsNone(panel.button)

    def test_panel_about_generic_regions(self):
        screen = self.block_screen("panel-about")
        eq_text(self, screen.text(72, 8, font=8, width=205), "NOCALL-9")
        self.assertEqual(screen.text(72, 27, font=5, width=205), "APRS on the air")
        line = screen.text(72, 50, font=12, width=205)
        self.assertEqual(canon(line), "2026.12 test   255343f")
        self.assertIn("head 1.26", canon(screen.text(72, 78, font=12, width=205)))

    def test_home_side_regions_and_events(self):
        hv = self.block_screen("home-drive-b").home()
        self.assertFalse(hv.side(0).present)
        side = hv.side(1)
        self.assertTrue(side.present)
        self.assertFalse(side.warn)
        self.assertEqual(side.status, "ARMED B  NEXT 2:15")
        self.assertEqual(side.call, "NOCALL-0")
        self.assertEqual(side.info, "NE 12.3 mi")
        self.assertEqual(side.age, "59s ago  4 pkts")
        self.assertIn("GPS JK02qn", canon(side.detail))
        self.assertEqual(side.heard, "7 heard")
        self.assertTrue(all(label == "" for label in hv.softkeys))

        hv = self.block_screen("home-drive-a").home()
        self.assertTrue(hv.side(0).present)
        self.assertFalse(hv.side(1).present)
        self.assertEqual(hv.side(0).status, "ARMED A  NEXT 2:15")

        hv = self.block_screen("home-warn-b").home()
        side = hv.side(1)
        self.assertTrue(side.warn)
        self.assertEqual(side.status, "Select B to send  4m")
        self.assertEqual(side.call, "NOCALL-0")

        hv = self.block_screen("home-heard-b").home()
        side = hv.side(1)
        self.assertEqual(side.event, "Beacon heard")
        self.assertIn("digipeated by", side.event_lines)
        self.assertIn("NOCALL-1", side.event_lines)
        self.assertIn("3s ago", side.event_lines)

        hv = self.block_screen("home-station-b").home()
        side = hv.side(1)
        self.assertEqual(side.event, "station")
        self.assertEqual(side.call, "NOCALL-0")

        hv = self.block_screen("home-empty-b").home()
        side = hv.side(1)
        self.assertEqual(side.status, "APRS OFF B")
        self.assertEqual(side.channel, "No stations")
        self.assertEqual(side.message, "Waiting for RX")
        eq_text(self, side.detail, "GPS WAIT")


@unittest.skipUnless(HAVE, "needs cc, Unicorn (work/venv), the extracted stock head and Arm tools")
class SimulatedE2ETests(unittest.TestCase):
    """Tier 2: host-built MAIN UI -> head image in Unicorn -> screen reader."""

    IDENTITIES = [
        # identity,   side/radar >=1.26, menu APRS >=1.27, menu Modchip >=1.28
        (b"121000", False, False, False),
        (b"125000", False, False, False),
        (b"126000", True, False, False),
        (b"127000", True, True, False),
        (b"128000", True, True, True),
        (b"130000", True, True, True),
        (b"131000", True, True, True),
        (b"13a000", False, False, False),
    ]

    @classmethod
    def setUpClass(cls):
        cls.ui = MainUI()

    def screen(self, block=None):
        return render_screen(self.ui.block() if block is None else block)

    def _goto_radar(self, head: bytes):
        ui = self.ui
        ui.open_view(head)
        ui.set_gps(True)
        ui.set_clock(60000, 0, 0, 0)
        ui.heard_set(0, "K7ABC-9", 1000, True,
                     12 * 60000 + 34560 + 18000, 1 * 60000 + 23450,
                     4, 0, False, "!1252.56N/00123.45E>hello")
        ui.tick()
        ui.page()
        ui.key(0x1D, 1)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        for _ in range(16):
            ui.key(0x1D, 7)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
        self.assertEqual(ui.editor_selected, 16)
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()

    def test_head_identity_matrix(self):
        ui = self.ui
        for identity, side_ok, menu_aprs, menu_modchip in self.IDENTITIES:
            with self.subTest(identity=identity.decode()):
                # Top MENU labels: MAIN rewrites the cells only past each gate.
                ui.reset()
                ui.set_head(identity)
                ui.set_clock(60000, 0, 0, 0)
                ui.menu_page()
                menu = self.screen().menu()
                eq_text(self, menu.title, "MENU")
                self.assertEqual(menu.page, "3/3")
                labels = menu.labels
                self.assertIn("DV Memory", labels)
                self.assertEqual("APRS" in labels, menu_aprs)
                self.assertEqual("Modchip" in labels, menu_modchip)

                # Dual-watch home: the APRS side is a draw list, 1.26+.
                ui.reset()
                ui.set_head(identity)
                ui.set_clock(10000, 0, 0, 0)
                ui.enter_side(0)
                home = self.screen().home()
                self.assertEqual(home.side(0).present, side_ok)
                if side_ok:
                    self.assertTrue(home.side(0).status.startswith("APRS 1 144.390"))
                    self.assertEqual(home.side(0).channel, "N AMERICA")
                self.assertFalse(home.side(1).present)

                # Radar page: its scope and NEXT/OPEN panel keys need 1.26+.
                self._goto_radar(identity)
                screen = self.screen()
                radar = screen.radar()
                panel = screen.panel()
                if side_ok:
                    self.assertTrue(radar.rows[0].startswith("RADAR"))
                    self.assertEqual([b.label for b in radar.buttons], ["NEXT", "OPEN"])
                    eq_text(self, radar.call, "K7ABC-9")
                else:
                    eq_text(self, panel.title, "Radar needs head 1.26+")
                    self.assertEqual(radar.buttons, [])

    def test_dual_watch_home_side_and_channel_cycling(self):
        ui = self.ui
        for band in (0, 1):
            other = 1 - band
            with self.subTest(band="AB"[band]):
                ui.reset()
                ui.set_head(b"130000")
                ui.set_clock(10000, 0, 0, 0)
                other_before = (ui.work(other), ui.read(0x670 + 0x20 * other, 4),
                                ui.read(0xB20 + 4 * other, 4), ui.read(0xB2C + 4 * other, 4))
                ui.enter_side(band)
                self.assertEqual(ui.owner, band)
                home = self.screen().home()
                side = home.side(band)
                self.assertTrue(side.present)
                self.assertFalse(home.side(other).present)
                self.assertEqual(side.status, "APRS 1 144.390 1200")
                self.assertEqual(side.channel, "N AMERICA")
                self.assertIn("Tap for controls", side.detail)
                self.assertEqual(side.message, "Waiting for RX")
                self.assertEqual(home.softkeys[0], "F-3")
                self.assertEqual((ui.work(other), ui.read(0x670 + 0x20 * other, 4),
                                  ui.read(0xB20 + 4 * other, 4), ui.read(0xB2C + 4 * other, 4)),
                                 other_before)

                # APRS dial cycles channels; the non-APRS dial does not.
                tune_calls = ui.lib.eui_tune_calls()
                ui.dial_native(band, 1)
                ui.tick()
                ui.tick()
                side = self.screen().home().side(band)
                self.assertEqual(ui.channel, 1)
                self.assertEqual(side.status, "APRS 2 144.350 9600")
                self.assertEqual(side.channel, "PUGET VHF")
                self.assertEqual(ui.work(other), other_before[0])
                self.assertEqual(ui.read(0xB20 + 4 * other, 4), other_before[2])
                self.assertEqual(ui.lib.eui_tune_calls(), tune_calls + 1)

                # A dial step on the other band is not the APRS dial.
                ui.dial_native(other, 1)
                ui.tick()
                side = self.screen().home().side(band)
                self.assertEqual(ui.channel, 1)
                self.assertEqual(side.channel, "PUGET VHF")

                ui.dial_native(band, 1)
                ui.tick()
                ui.tick()
                side = self.screen().home().side(band)
                self.assertEqual(ui.channel, 2)
                self.assertEqual(side.status, "APRS 3 440.800 9600")
                self.assertEqual(side.channel, "PUGET UHF")
                self.assertIn("RX ONLY", side.detail)
                self.assertEqual(ui.work(other), other_before[0])

                # Exit restores the original frequency and removes the side.
                ui.lib.eui_native_press(band)
                for _ in range(4):
                    ui.tick()
                self.assertEqual(ui.owner, 2)       # APRS_NONE
                self.assertEqual(ui.work(band), 144390000)
                self.assertEqual(ui.work(other), other_before[0])
                home = self.screen().home()
                self.assertFalse(home.side(0).present)
                self.assertFalse(home.side(1).present)

    def test_home_side_survives_menu_without_vfo_frame(self):
        ui = self.ui
        ui.reset()
        ui.set_head(b"130000")
        ui.set_clock(10000, 0, 0, 0)
        ui.enter_side(0)
        self.assertTrue(self.screen().home().side(0).present)

        # Pressing MENU: stock sets screen 1 before the block class leaves
        # home, so the head still paints home. The side must stay drawn.
        ui.lib.eui_screen(1, 0, 0x03)
        ui.tick()
        self.assertTrue(self.screen().home().side(0).present)

        # MENU is class 06 / screen 1; the head cannot paint the home record.
        ui.lib.eui_screen(1, 0, 0x06)
        ui.menu_page()
        ui.tick()
        eq_text(self, self.screen().menu().title, "MENU")

        # First home block after the stock pop: the retained home record is
        # already valid, before side_tick composes a fresh one.
        ui.lib.eui_screen(0, 0, 0x03)
        self.assertEqual(ui.block()[0x340:0x344], b"AD\x01\xf0")
        side = self.screen().home().side(0)
        self.assertTrue(side.present)
        self.assertTrue(side.status.startswith("APRS 1 144.390"))
        ui.tick()
        self.assertTrue(self.screen().home().side(0).present)

    @staticmethod
    def _frame(source, ssid, information):
        def address(call, number, last=False):
            return bytes(ord(c) << 1 for c in call.ljust(6)) + bytes([0x60 | number << 1 | last])
        return address("APRS", 0) + address(source, ssid, True) + b"\x03\xf0" + information

    def _press(self, *codes):
        for code in codes:
            self.ui.key(0x1D, code)
            self.assertEqual(self.ui.action(0x21), 0)
            self.ui.release()

    def test_objects_kept_position_and_nearest_order(self):
        ui = self.ui
        ui.open_view(b"130000")
        ui.set_gps(True, b"45300000N120300000W")
        ui.set_clock(60000, 0, 0, 0)
        ui.set_stock_units_miles(True)
        ui.heard_frame(self._frame("K7FAR", 0, b"!4600.00N/12030.00W>"), 50000)
        ui.heard_frame(self._frame("K7FAR", 0, b">just a status"), 51000)
        ui.heard_frame(self._frame("W7DGT", 0, b";SUMMT RPT*092345z4531.00N/12030.00Wr146.520MHz"), 55000)
        ui.tick()
        ui.page()
        rows = self.screen().panel().rows
        self.assertTrue(rows[0].text.startswith("W7DGT"))
        self.assertIn("SUMMT RPT", rows[1].text)
        self.assertIn("K7FAR", rows[2].text)
        self.assertRegex(rows[2].text, r"3\d\.\d ?mi")     # survives the status packet

        self._press(1, *([7] * 24), 4)                    # MENU, List order, QUICK
        ui.page()
        self.assertIn("Nearest", self.screen().panel().rows[4].text)
        self._press(8)
        ui.page()
        rows = self.screen().panel().rows
        self.assertIn("SUMMT RPT", rows[0].text)
        self.assertIn("K7FAR", rows[1].text)
        self.assertIn("W7DGT", rows[2].text)
        self._press(7, 7, 4)
        ui.page()
        detail = self.screen().panel()
        self.assertEqual(detail.kind, "detail")
        self.assertIn("W7DGT 146.520MHz", detail.rows[2].text)
        self.assertIn("Object", detail.help)

    def test_smart_beacon_setting(self):
        ui = self.ui
        ui.open_view(b"130000")
        ui.page()
        self._press(1, *([7] * 25))
        ui.page()
        row = self.screen().panel().rows[0]
        self.assertIn("SmartBeacon", row.text)
        self.assertIn("Off", row.text)
        self._press(4, 7, 4)
        ui.page()
        panel = self.screen().panel()
        self.assertIn("On", panel.rows[0].text)
        self.assertIn("unsaved", panel.title)

    def test_mic_e_station_detail_and_radar(self):
        """A Mic-E frame from the receiver, read back off the rendered head."""
        def address(call, ssid, last=False):
            return bytes(ord(c) << 1 for c in call.ljust(6)) + bytes([0x60 | ssid << 1 | last])

        # 45 30.12 N, 120 25.00 W, 55 knots, course 90, message bits 110 (En route).
        # The bench fix is 45 30.00 N, 120 30.00 W, so it lies just east of us.
        information = b"`" + bytes(28 + v for v in (20, 25, 0, 5, 50, 90)) + b">/>146.520 MHz="
        frame = (address("TU3PQR", 0) + address("K7MPH", 9, True) +
                 b"\x03\xf0" + information)
        ui = self.ui
        ui.open_view(b"130000")
        ui.set_gps(True, b"45300000N120300000W")
        ui.set_clock(60000, 0, 0, 0)
        ui.set_stock_units_miles(True)
        self.assertEqual(ui.heard_frame(frame, 55000), 1)
        ui.tick()
        ui.page()
        self.assertIn("K7MPH-9", self.screen().panel().rows[0].text)
        for _ in range(2):
            ui.key(0x1D, 7)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        detail = self.screen().panel()
        self.assertEqual(detail.kind, "detail")
        text = [row.text.strip() for row in detail.rows]
        self.assertIn("4.0 mi", text[1])
        self.assertIn("146.520 MHz", text[2])
        self.assertIn("63 mph  90 T E", text[3])
        self.assertIn("En route", detail.help)

        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.key(0x1D, 1)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        for _ in range(16):
            ui.key(0x1D, 7)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        radar = self.screen().radar()
        self.assertEqual(radar.call, "K7MPH-9")
        self.assertIn("Direct  63 mph", radar.rows[3])

    def test_last_heard_detail_radar_and_back_paths(self):
        ui = self.ui
        ui.open_view(b"130000")
        ui.set_gps(True)
        ui.set_clock(60000, 0, 0, 0)
        ui.heard_set(0, "K7ABC-9", 1000, True,
                     12 * 60000 + 34560 + 18000, 1 * 60000 + 23450,
                     4, 0, False, "!1252.56N/00123.45E>hello")
        ui.heard_set(1, "W7XYZ-2", 0, True,
                     12 * 60000 + 34560, 1 * 60000 + 23450 - 8000,
                     2, 0, False, "!1234.56N/00115.45E>hi")
        ui.heard_set(2, "TEST", 0, False, 0, 0, 1, 0, False, "")
        ui.tick()
        ui.page()
        screen = self.screen()
        panel = screen.panel()
        self.assertEqual(panel.kind, "list")
        self.assertIn("K7ABC-9", panel.rows[0].text)
        self.assertIn("W7XYZ-2", panel.rows[1].text)
        eq_text(self, panel.rows[2].text.split()[0], "TEST")
        self.assertIsNone(panel.focus)
        buttons = screen.buttons(panel)
        self.assertEqual([b.label for b in buttons], ["AUTO off", "BEACON"])
        self.assertTrue(buttons[0].focused and not buttons[1].focused)

        # Focus moves with arrows and with the non-APRS dial.
        for _ in range(2):
            ui.key(0x1D, 7)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.focus, 0)
        self.assertTrue(panel.rows[0].inverted)
        self.assertFalse(self.screen().buttons(panel)[0].focused)
        ui.dial_editor(1, 1)
        ui.tick()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.focus, 1)
        self.assertIn("W7XYZ-2", panel.rows[1].text)
        ui.key(0x1D, 6)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        self.assertEqual(self.screen().panel().focus, 0)

        # Station detail and Back to the list (focus preserved).
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        detail = self.screen().panel()
        self.assertEqual(detail.kind, "detail")
        eq_text(self, detail.title, "K7ABC-9  60 B")
        self.assertIn("59s ago", detail.rows[0].text)
        self.assertIn("4 pkts", detail.rows[0].text)
        self.assertIn("33.4 km", detail.rows[1].text)
        self.assertIn("!1252.56N", detail.rows[2].text)
        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "list")
        self.assertEqual(panel.focus, 0)

        # MENU -> APRS settings, then Radar.
        ui.key(0x1D, 1)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "list")
        eq_text(self, panel.title, "SETTINGS")
        for _ in range(16):
            ui.key(0x1D, 7)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(ui.editor_selected, 16)
        self.assertIn("Radar", panel.rows[1].text)
        self.assertTrue(panel.rows[1].inverted)
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        screen = self.screen()
        radar = screen.radar()
        self.assertTrue(radar.rows[0].startswith("RADAR"))
        eq_text(self, radar.call, "K7ABC-9")
        self.assertIn("33.4km", radar.rows[2])
        self.assertEqual([b.label for b in radar.buttons], ["NEXT", "OPEN"])

        # Radar -> detail -> Radar -> Settings -> main list.
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "detail")
        eq_text(self, panel.title, "K7ABC-9  60 B")
        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        self.assertTrue(self.screen().radar().rows[0].startswith("RADAR"))
        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        eq_text(self, panel.title, "SETTINGS")
        self.assertEqual(ui.editor_selected, 16)
        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "list")
        self.assertTrue(panel.title.startswith("APRS 1 144.390"))
        self.assertTrue(ui.owned)

        # Back on the main APRS page is stock's pop to Home.
        ui.set_key_map(0x90)
        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0x90)
        ui.stock_pop()
        ui.release()
        ui.tick()
        self.assertFalse(ui.owned)
        self.assertEqual(ui.r16(0x13983), 0)
        home = self.screen().home()
        self.assertFalse(home.side(0).present or home.side(1).present)

    def test_menu_aprs_settings_edit_cancel_apply_and_units(self):
        ui = self.ui
        ui.open_from_menu(b"130000")
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "list")
        eq_text(self, panel.title, "SETTINGS")
        eq_text(self, panel.button, "OK")
        self.assertEqual(panel.focus, 0)
        self.assertIn("Callsign", panel.rows[0].text)

        # 10 rows down to Interval (field 10).
        for _ in range(10):
            ui.key(0x1D, 7)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(ui.editor_selected, 10)
        self.assertTrue(panel.rows[0].inverted)
        self.assertIn(canon("Interval"), canon(panel.rows[0].text))
        self.assertIn("180s", panel.rows[0].text)
        self.assertIn("Apply RAM only", panel.rows[2].text)

        # Value edit: +30s, then Back cancels the draft.
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "editor")
        self.assertIn(canon("Interval"), canon(panel.title))
        self.assertEqual(panel.rows[0].text, "180s")
        eq_text(self, panel.button, "Apply")
        self.assertIn("Turn dial to change value", panel.rows[2].text)
        ui.dial_editor(0, 1)
        ui.tick()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.rows[0].text, "210s")
        self.assertEqual(ui.settings_interval(draft=True), 210)
        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "list")
        self.assertIn("180s", panel.rows[0].text)
        self.assertEqual(ui.settings_interval(draft=True), 180)
        self.assertEqual(ui.settings_interval(draft=False), 180)

        # Edit again to 240s, keep with MENU, then Apply RAM only.
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.dial_editor(0, 2)
        ui.tick()
        ui.page()
        self.assertEqual(self.screen().panel().rows[0].text, "240s")
        ui.key(0x1D, 1)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertIn("unsaved edits", canon(panel.title))
        self.assertIn("240s", panel.rows[0].text)
        self.assertEqual(ui.settings_interval(draft=True), 240)
        self.assertEqual(ui.settings_interval(draft=False), 180)
        for _ in range(2):
            ui.key(0x1D, 7)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(ui.editor_selected, 12)
        self.assertTrue(panel.rows[2].inverted)
        self.assertIn("Apply RAM only", panel.rows[2].text)
        ui.key(0x1D, 4)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        eq_text(self, panel.title, "Applied: RAM only")
        self.assertEqual(ui.settings_interval(draft=False), 240)
        self.assertIn("240s", panel.rows[0].text)

        # Distance units follow stock Menu > Units (byte 138FB: 0 km, 1 mi).
        for miles, range_text, detail_text in ((False, "33.4km", "33.4 km"),
                                                (True, "20.8mi", "20.8 mi")):
            ui.open_view(b"130000")
            ui.set_gps(True)
            ui.set_clock(60000, 0, 0, 0)
            ui.set_stock_units_miles(miles)
            ui.heard_set(0, "K7ABC-9", 1000, True,
                         12 * 60000 + 34560 + 18000, 1 * 60000 + 23450,
                         4, 0, False, "!1252.56N/00123.45E>hello")
            ui.tick()
            ui.page()
            panel = self.screen().panel()
            self.assertIn(range_text, panel.rows[0].text)
            for _ in range(2):
                ui.key(0x1D, 7)
                self.assertEqual(ui.action(0x21), 0)
                ui.release()
            ui.key(0x1D, 4)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
            ui.page()
            detail = self.screen().panel()
            self.assertEqual(detail.kind, "detail")
            self.assertIn(detail_text, detail.rows[1].text)

    def test_trial_home_key_and_channel_preview(self):
        ui = MainUI(build_engine(home_key_trial=True))

        def press(code):
            ui.key(0x1D, code)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
            ui.page()

        ui.open_from_menu(b"132000")
        press(6)
        press(4)
        panel = render_screen(ui.block()).panel()
        eq_text(self, panel.title, "APRS Home key")
        self.assertIn("5=+", panel.rows[0].text)
        self.assertIn("F-3/5", panel.rows[2].text)
        press(6)
        self.assertIn("1=?", render_screen(ui.block()).panel().rows[0].text)
        press(8)
        self.assertEqual(ui.read(0x1C3F8, 1), bytes(1))

        press(0x0C)
        for _ in range(6):
            press(6)
        press(0x0C)
        self.assertEqual(ui.editor_selected, 13)
        panel = render_screen(ui.block()).panel()
        self.assertIn("Pin APRS F-2/1", panel.title)

        ui.open_view(b"132000")
        press(1)
        for _ in range(17):
            press(7)
        press(4)
        press(7)
        panel = render_screen(ui.block()).panel("detail")
        eq_text(self, panel.button, "OK")
        self.assertIn("PUGET VHF", panel.rows[0].text)
        self.assertIn("Preview for A", panel.rows[2].text)
        self.assertEqual(ui.read(0x1C3F8, 1), bytes(1))

    def test_modchip_link_details_read_only(self):
        ui = self.ui
        ui.open_modchip(b"132000")
        ui.modchip_peer(now_ms=10000)
        base = 0x1E7C0
        ui.w8(base + 16, 1)
        for offset, value in ((52, 411), (56, 7), (60, 2)):
            ui.w32(base + offset, value)
        for stamp in (1234, 1235):
            ui.w32(base + 4, stamp)
            ui.w16(base + 50, stamp)
            ui.page()
        for code in (6, 4):
            ui.key(0x1D, code)
            self.assertEqual(ui.action(0x21), 0)
            ui.release()
            ui.page()
        panel = self.screen().panel("list")
        eq_text(self, panel.title, "Link details")
        for row, value in zip(panel.rows[2:], ("411", "7", "2")):
            self.assertTrue(row.text.rstrip().endswith(value), row.text)
        self.assertEqual(ui.modchip_request(), 0)
        self.assertEqual(ui.read(0x1C3F8, 1), bytes(1))

    def test_modchip_page_no_peer_linked_grant_revoke_and_return(self):
        ui = self.ui
        ui.open_modchip(b"130000")
        panel = self.screen().panel()
        self.assertEqual(panel.kind, "list")
        eq_text(self, panel.title, "Modchip")
        eq_text(self, panel.button, "OK")
        self.assertEqual(panel.focus, 0)
        self.assertIn("Remote control", panel.rows[0].text)
        self.assertTrue(panel.rows[0].text.rstrip().endswith("--"))
        self.assertIn("No module", panel.rows[2].text)
        self.assertIn("--", panel.rows[3].text)
        self.assertTrue(panel.rows[4].text.rstrip().endswith("--"))
        # No module loaded: OK must not raise a grant request.
        ui.key(0x1D, 0x0C)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        self.assertEqual(ui.modchip_request(), 0)

        # Linked XIAO with identity: distinguish from no peer.
        ui.modchip_peer(now_ms=10000)
        ui.set_clock(10000, 0, 0, 0)
        ui.tick()
        ui.page()
        panel = self.screen().panel()
        self.assertIn("Remote control", panel.rows[0].text)
        self.assertIn("Off", panel.rows[0].text)
        self.assertIn("Active", panel.rows[2].text)
        self.assertIn("192.168.1.40", panel.rows[3].text)
        self.assertIn("bce8a78", panel.rows[4].text)
        eq_text(self, panel.button, "OK")

        # OK on Remote control grants 30 minutes via the companion request.
        ui.key(0x1D, 0x0C)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        self.assertEqual(ui.modchip_request(), 30 * 60 * 1130)
        self.assertEqual(ui.read(0x1C3F8, 1), b"\x00")   # no TX command byte

        # Once more keeps it on for good, and once more revokes.
        ui.modchip_peer(grant_s=1800, now_ms=10000)
        ui.set_clock(10000, 0, 0, 0)
        ui.tick()
        ui.page()
        panel = self.screen().panel()
        self.assertIn("30 min", panel.rows[0].text)
        ui.key(0x1D, 0x0C)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        self.assertIn("Always", self.screen().panel().rows[0].text)
        ui.key(0x1D, 0x0C)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        self.assertEqual(ui.modchip_request(), 0xFFFFFFFF)

        # Down moves focus to Phone TNC (second selectable row).
        ui.key(0x1D, 7)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        panel = self.screen().panel()
        self.assertEqual(panel.focus, 1)
        self.assertTrue(panel.rows[1].inverted)
        self.assertIn("Phone TNC", panel.rows[1].text)

        # BACK and MENU both return to the top MENU from the tick.
        ui.key(0x1D, 8)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        self.assertEqual(ui.r16(0x13983), 1)
        ui.menu_page()
        menu = self.screen().menu()
        eq_text(self, menu.title, "MENU")
        self.assertIn("Modchip", menu.labels)

        ui.open_modchip(b"130000")
        ui.key(0x1D, 1)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        self.assertEqual(ui.r16(0x13983), 1)
        self.assertEqual(ui.read(0x139D7, 1), b"\x01")

    def test_auto_beacon_controls_render_and_focus_only(self):
        ui = self.ui
        ui.open_view(b"130000")
        ui.set_gps(True)
        ui.set_clock(50000, 80000, 0, 0)
        ui.set_status(armed=0, phase=0, fault=0, flags=0, wait_reason=0,
                      frames=0, skipped=0)
        ui.tick()
        ui.page()
        screen = self.screen()
        panel = screen.panel()
        buttons = screen.buttons(panel)
        self.assertEqual([b.lines for b in buttons], [["AUTO", "off"], ["BEACON"]])
        self.assertFalse(buttons[0].filled)
        self.assertTrue(buttons[0].focused)
        self.assertTrue(buttons[1].filled)
        self.assertFalse(buttons[1].focused)
        self.assertEqual(screen.text(224, 56, font=12, width=56, align="center"), "TX A")
        self.assertEqual(screen.text(224, 70, font=12, width=56, align="center"), "0 sent")

        # Focus moves to Beacon and back with the arrow keys, no command byte.
        ui.key(0x1D, 7)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        self.assertEqual(ui.editor_selected, 1)
        buttons = self.screen().buttons(self.screen().panel())
        self.assertFalse(buttons[0].focused)
        self.assertTrue(buttons[1].focused)
        ui.key(0x1D, 6)
        self.assertEqual(ui.action(0x21), 0)
        ui.release()
        ui.page()
        buttons = self.screen().buttons(self.screen().panel())
        self.assertTrue(buttons[0].focused)
        self.assertEqual(ui.read(0x1C3F8, 1), b"\x00")

        # Armed: AUTO fills with the countdown and TX info lines.
        ui.set_status(armed=1, phase=0, fault=0, flags=0, wait_reason=0,
                      frames=4, skipped=0)
        ui.set_clock(50000, 80000, 0, 0)
        ui.tick()
        ui.page()
        screen = self.screen()
        buttons = screen.buttons(screen.panel())
        self.assertEqual([b.lines for b in buttons], [["AUTO", "0:30"], ["BEACON"]])
        self.assertTrue(buttons[0].filled and buttons[0].focused)
        self.assertTrue(buttons[1].filled and not buttons[1].focused)
        self.assertEqual(screen.text(224, 70, font=12, width=56, align="center"), "4 sent")
        self.assertEqual(ui.read(0x1C3F8, 1), b"\x00")

        # Fault: AUTO shows FAULT/re-arm outlined; title names the fault.
        ui.set_status(armed=0, phase=5, fault=1, flags=0, wait_reason=0,
                      frames=4, skipped=0)
        ui.tick()
        ui.page()
        screen = self.screen()
        panel = screen.panel()
        buttons = screen.buttons(panel)
        self.assertIn("FAULT", canon(panel.title))
        self.assertEqual([b.lines for b in buttons], [["FAULT", "re-arm"], ["BEACON"]])
        self.assertFalse(buttons[0].filled)
        self.assertEqual(ui.read(0x1C3F8, 1), b"\x00")

        # A queued manual beacon renders an outlined QUEUED button and wait text.
        ui.set_status(armed=0, phase=0, fault=0, flags=0x80 | 0x10, wait_reason=7,
                      frames=4, skipped=0)
        ui.set_clock(50000, 80000, 49000, 0)
        ui.tick()
        ui.page()
        screen = self.screen()
        panel = screen.panel()
        buttons = screen.buttons(panel)
        self.assertIn("BEACON NOW", canon(panel.title))
        self.assertIn(canon("WAIT TX BAND"), canon(panel.title))
        self.assertEqual([b.lines for b in buttons], [["AUTO", "off"], ["QUEUED"]])
        self.assertFalse(buttons[1].filled)
        self.assertEqual(ui.read(0x1C3F8, 1), b"\x00")


if __name__ == "__main__":
    unittest.main()
