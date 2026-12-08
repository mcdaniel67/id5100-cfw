"""Tests for tools/harness/drive.py — the synthetic-radio side of the updater.

Three layers, all offline:

* identity/frame logic — the 32-byte identity block and the CPU selector
  classification that decide what `selected_cpus` means;
* PTY loopback — a scripted "app" on the other end of a pty pair drives
  `drive.serve()`, so the wire handling is exercised without Wine;
* the Wine run itself (`ID5100_RUN_WINE=1`), which executes a real updater EXE
  against a synthetic identity and asserts the selector it emits.

Run from the repository root:

    python3 -m unittest discover -s tests -v
    ID5100_RUN_WINE=1 python3 -m unittest tests.test_harness -v
"""

from __future__ import annotations

import io
import importlib.util
import json
import os
import pty
import select
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import tty
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
HARNESS = REPO / "tools" / "harness"
EXE = REPO / "extracted" / "5100_fu_release_e8.exe"
VERSION_TRIGGER = REPO / "tests" / "fixtures" / "patches" / "main-version-1.23-e00.toml"

if str(HARNESS) not in sys.path:
    sys.path.insert(0, str(HARNESS))

import drive  # noqa: E402

STOCK = {
    "MAIN": b"1.22-E00",
    "SUB": b"1.01-E00",
    "CONTROLLER": b"1.21-000",
    "DSP": b"1.14-000",
}
STOCK_BLOCK = b"".join(STOCK[cpu] for cpu in drive.IDENTITY_WIRE_ORDER)

HAVE_WINE = shutil.which("wine") is not None and EXE.is_file()
HAVE_XLIB = importlib.util.find_spec("Xlib") is not None
RUN_WINE = os.environ.get("ID5100_RUN_WINE") == "1"
needs_wine = unittest.skipUnless(
    RUN_WINE and HAVE_WINE and HAVE_XLIB,
    "set ID5100_RUN_WINE=1 with wine, python-xlib and "
    "extracted/5100_fu_release_e8.exe present (the updater needs one operator "
    "press, which autodrive sends through XTest)",
)


class HarnessCase(unittest.TestCase):
    def setUp(self):
        self.old_identity = drive.Radio.IDENTITY
        drive.Radio.IDENTITY = dict(STOCK)
        self.addCleanup(setattr, drive.Radio, "IDENTITY", self.old_identity)
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)

    def radio(self):
        return drive.Radio(io.StringIO(), str(self.tmp / "capture"))


class IdentityTests(HarnessCase):
    def test_stock_identity_is_accepted_in_wire_order(self):
        identity = drive.check_identity(STOCK)
        self.assertEqual(list(identity), list(drive.IDENTITY_WIRE_ORDER))
        self.assertEqual(
            b"".join(identity.values()),
            b"1.22-E00" + b"1.01-E00" + b"1.21-000" + b"1.14-000",
        )

    def test_identity_rejects_what_the_updater_rejects(self):
        cases = {
            "short": ({**STOCK, "MAIN": b"1.2"}, "must be 8 bytes"),
            "charset": ({**STOCK, "MAIN": b"1.2#-E00"}, "rejects"),
            "placeholder": ({**STOCK, "MAIN": b"X.XX-EXX"}, "placeholder"),
            "region": ({**STOCK, "MAIN": b"1.22-Z00"}, "region letter"),
            "non-ascii": ({**STOCK, "MAIN": b"1.22-E0\xe9"}, "not ASCII"),
            "missing": ({"MAIN": b"1.22-E00"}, "missing"),
            "extra": ({**STOCK, "PEER": b"1.00-000"}, "unknown"),
            "qualifier": ({**STOCK, "SUB": b"1.01-EX0"}, "X qualifier"),
        }
        for label, (identity, message) in cases.items():
            with self.subTest(label):
                with self.assertRaisesRegex(drive.HarnessError, message):
                    drive.check_identity(identity)

    def test_japan_region_passes_the_harness_parser(self):
        identity = dict(STOCK)
        identity["MAIN"] = b"1.22-J00"
        self.assertEqual(drive.check_identity(identity)["MAIN"], b"1.22-J00")

    def test_harness_and_patcher_validators_agree(self):
        # The harness keeps its own copy of the parser rules; this pins the two
        # implementations together so neither can drift silently.
        from tools import patcher  # noqa: PLC0415  (path setup lives here)

        records = [
            b"1.22-E00", b"X.XX-EXX", b"1.2#-E00", b"1.22-Z00", b"1.22-J00",
            b"1.2", b"0.00-A00", b"1.99-E42",
        ]
        for record in records:
            with self.subTest(record=record):
                harness_ok = patcher_ok = True
                try:
                    drive.check_identity_record("MAIN", record)
                except drive.HarnessError:
                    harness_ok = False
                try:
                    patcher.check_identity_record("MAIN", record)
                except patcher.IdentityError:
                    patcher_ok = False
                self.assertEqual(harness_ok, patcher_ok)


class FrameTests(HarnessCase):
    def test_boot_frame_returns_the_whole_identity_block(self):
        radio = self.radio()
        self.assertEqual(radio.feed(b"\x34\x84\x04"), STOCK_BLOCK)
        self.assertEqual(radio.state, "cpu")
        self.assertEqual(radio.frames, ["34 84 04"])

    def test_cpu_selector_is_acked_and_recorded(self):
        radio = self.radio()
        radio.feed(b"\x34\x84\x04")
        self.assertEqual(radio.feed(b"\x34\x84\x00"), b"\xaa")
        self.assertEqual(radio.selected_cpus, ["MAIN"])
        self.assertEqual(radio.state, "modelstring")

    def test_every_selector_byte_maps_to_its_cpu(self):
        for byte, cpu in ((0x00, "MAIN"), (0x01, "SUB"), (0x02, "CONTROLLER"),
                          (0x03, "DSP")):
            with self.subTest(cpu):
                radio = self.radio()
                radio.feed(b"\x34\x84\x04")
                radio.feed(bytes([0x34, 0x84, byte]))
                self.assertEqual(radio.selected_cpus, [cpu])

    def test_leave_boot_is_not_a_selector(self):
        radio = self.radio()
        radio.feed(b"\x34\x84\x04")
        self.assertEqual(radio.feed(b"\x34\x84\x05"), b"")
        self.assertEqual(radio.selected_cpus, [])
        self.assertEqual(radio.leave_boot, 1)
        self.assertEqual(radio.state, "finished")
        self.assertEqual(radio.frames, ["34 84 04", "34 84 05"])

    def test_boot_retry_resends_the_identity(self):
        radio = self.radio()
        radio.feed(b"\x34\x84\x04")
        self.assertEqual(radio.feed(b"\x34\x84\x04"), STOCK_BLOCK)
        self.assertEqual(radio.selected_cpus, [])

    def test_unknown_selector_byte_stops_the_run(self):
        radio = self.radio()
        radio.feed(b"\x34\x84\x04")
        self.assertEqual(radio.feed(b"\x34\x84\x07"), b"")
        self.assertEqual(radio.selected_cpus, [])
        self.assertEqual(radio.state, "finished")

    def test_identity_comes_from_the_class_attribute(self):
        drive.Radio.IDENTITY = {**STOCK, "MAIN": b"1.23-E00"}
        radio = self.radio()
        block = radio.feed(b"\x34\x84\x04")
        self.assertEqual(block[:8], b"1.23-E00")
        self.assertEqual(len(block), 32)


def read_exact(fd, count, timeout=5.0):
    """Read exactly `count` bytes from a pty fd, or return what arrived."""
    buf = bytearray()
    end = time.time() + timeout
    while len(buf) < count and time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.1)
        if not r:
            continue
        chunk = os.read(fd, count - len(buf))
        if not chunk:
            break
        buf += chunk
    return bytes(buf)


class PtyLoopbackTests(HarnessCase):
    """Drive `drive.serve()` through a real pty pair with a scripted app."""

    def serve_with(self, script, seconds=10.0, stop_after_cpu=True):
        master, slave = pty.openpty()
        self.addCleanup(os.close, master)
        self.addCleanup(os.close, slave)
        tty.setraw(master)
        tty.setraw(slave)
        radio = self.radio()
        result = {}

        def app():
            try:
                result.update(script(slave))
            except OSError as exc:  # pty closed under us when serve() stops
                result["error"] = str(exc)

        thread = threading.Thread(target=app, daemon=True)
        thread.start()
        stopped = drive.serve(master, radio, seconds, stop_after_cpu=stop_after_cpu)
        thread.join(5)
        return radio, result, stopped

    def test_selection_stops_as_soon_as_the_selector_arrives(self):
        def script(fd):
            os.write(fd, b"\x34\x84\x04")
            block = read_exact(fd, 32)
            os.write(fd, b"\x34\x84\x00")
            return {"identity": block, "ack": read_exact(fd, 1)}

        radio, result, stopped = self.serve_with(script)
        self.assertTrue(stopped)
        self.assertEqual(result["identity"], STOCK_BLOCK)
        self.assertEqual(result["ack"], b"\xaa")
        self.assertEqual(radio.selected_cpus, ["MAIN"])

    def test_leave_boot_ends_the_run_without_a_selection(self):
        def script(fd):
            os.write(fd, b"\x34\x84\x04")
            read_exact(fd, 32)
            os.write(fd, b"\x34\x84\x05")
            return {}

        radio, _, stopped = self.serve_with(script, seconds=5.0)
        self.assertFalse(stopped)
        self.assertEqual(radio.selected_cpus, [])
        self.assertEqual(radio.leave_boot, 1)
        self.assertEqual(radio.state, "finished")


class PortGuardTests(HarnessCase):
    """Nothing but the run's own pty may be reachable as a COM port."""

    def prefix(self, links):
        root = self.tmp / "prefix"
        dosdevices = root / "dosdevices"
        dosdevices.mkdir(parents=True)
        for name, target in links.items():
            os.symlink(target, dosdevices / name)
        return str(root)

    def test_serial_port_map_resolves_real_nodes(self):
        device = self.tmp / "ttySfake"
        device.write_bytes(b"")
        prefix = self.prefix({"com1": "/dev/pts/0", "com5": str(device)})
        ports = {port["port"]: port for port in drive.serial_port_map(prefix)}
        self.assertEqual(sorted(ports), ["com1", "com5"])
        self.assertTrue(ports["com5"]["real_serial"])
        self.assertFalse(ports["com1"]["real_serial"])

    def test_dead_mappings_are_reported_as_missing(self):
        prefix = self.prefix({"com3": str(self.tmp / "ttySgone")})
        ports = drive.serial_port_map(prefix)
        self.assertEqual([port["exists"] for port in ports], [False])

    def test_port_query_parsing(self):
        text = (
            "\r\nHKEY_CURRENT_USER\\Software\\Wine\\Ports\r\n"
            "    COM1    REG_SZ    /dev/pts/6\r\n"
            "    COM5    REG_SZ    /dev/ttyS4\r\n\r\n"
        )
        self.assertEqual(
            drive.parse_port_query(text),
            {"COM1": "/dev/pts/6", "COM5": "/dev/ttyS4"},
        )

    def test_isolation_repoints_and_restores_every_com_mapping(self):
        device = self.tmp / "ttySfake"
        device.write_bytes(b"")
        own = self.tmp / "own-pty"
        own.write_bytes(b"")
        prefix = self.prefix({"com1": str(own), "com5": str(device)})

        saved = {"COM1": str(own), "COM5": "/dev/ttyS4"}
        calls = []

        class Result:
            def __init__(self, stdout=""):
                self.stdout = stdout

        def fake_reg(prefix, *args, check=True):
            calls.append(args)
            if args[0] == "query":
                body = "\n".join(
                    f"    {port}    REG_SZ    {value}"
                    for port, value in saved.items()
                )
                return Result("\r\n" + body + "\r\n")
            return Result()

        old = drive._wine_reg
        drive._wine_reg = fake_reg
        self.addCleanup(setattr, drive, "_wine_reg", old)

        undo = drive.isolate_serial_ports(prefix, str(own))
        self.assertEqual(undo["registry"], {"COM5": "/dev/ttyS4"})
        self.assertEqual(undo["already_pty"], ["COM1"])
        self.assertIn(
            ("delete", r"HKCU\Software\Wine\Ports", "/v", "COM5", "/f"), calls
        )
        link = os.path.join(prefix, "dosdevices", "com5")
        self.assertEqual(os.path.realpath(link), os.path.realpath(own))
        self.assertEqual(undo["symlinks"], {"com5": str(device)})

        drive.restore_serial_ports(prefix, undo)
        self.assertEqual(os.path.realpath(link), os.path.realpath(device))
        self.assertIn(
            ("add", r"HKCU\Software\Wine\Ports", "/v", "COM5",
             "/t", "REG_SZ", "/d", "/dev/ttyS4", "/f"),
            calls,
        )


@needs_wine
class WineSelectionTests(HarnessCase):
    """The real EXE under Wine, both install-selection directions.

    These runs are opt-in because each one costs about a minute of Wine
    start-up; they touch nothing but a pty.
    """

    def drive(self, app, identity_main="1.22-E00", expect="MAIN"):
        summary = self.tmp / f"summary-{Path(app).stem}.json"
        capture = self.tmp / f"capture-{Path(app).stem}.log"
        proc = subprocess.run(
            [
                sys.executable, str(HARNESS / "drive.py"),
                "--seconds", "180",
                "--app", str(app),
                "--identity-main", identity_main,
                "--stop-after-cpu",
                "--summary", str(summary),
                "--capture", str(capture),
                "--expect-cpu", expect,
            ],
            capture_output=True, text=True, timeout=300,
        )
        data = json.loads(summary.read_text()) if summary.is_file() else {}
        return proc, data, capture

    def artifact(self, name="version-trigger.exe"):
        sys.path.insert(0, str(REPO))
        from tools import patcher  # noqa: PLC0415

        out = self.tmp / name
        patcher.build_artifact(EXE, VERSION_TRIGGER, out)
        return out

    def test_patched_updater_selects_main_for_the_stock_radio(self):
        proc, data, capture = self.drive(self.artifact())
        self.assertEqual(proc.returncode, 0, (proc.stdout, proc.stderr,
                                              capture.read_text()))
        self.assertEqual(data["selected_cpus"], ["MAIN"])
        self.assertTrue(data["stopped_after_cpu"])
        self.assertEqual(data["leave_boot"], 0)
        self.assertEqual(data["identity"]["MAIN"], "1.22-E00")

    def test_stock_updater_selects_main_for_a_1_23_radio(self):
        proc, data, capture = self.drive(EXE, identity_main="1.23-E00")
        self.assertEqual(proc.returncode, 0, (proc.stdout, proc.stderr,
                                              capture.read_text()))
        self.assertEqual(data["selected_cpus"], ["MAIN"])
        self.assertEqual(data["identity"]["MAIN"], "1.23-E00")


if __name__ == "__main__":
    unittest.main(verbosity=2)
