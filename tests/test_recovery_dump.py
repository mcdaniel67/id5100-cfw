"""Tests for tools/recovery/verify_dump.py.

Everything here is synthetic: fixtures are built in a temporary directory from
bytes this test file defines, so no vendor image and no device is involved.
The real recovery dumps are the operator's own files and never enter the repo.

Run from the repository root:

    python3 -m unittest tests.test_recovery_dump -v
    python3 -m unittest discover -s tests -v
"""

from __future__ import annotations

import hashlib
import importlib.util
import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
TOOL = REPO / "tools" / "recovery" / "verify_dump.py"

MAIN_BASE = 0xFFF00000
MAIN_SIZE = 0x100000
CTL_BASE = 0x08000000
CTL_USED = 0xBF820
CTL_FULL = 0xC0000
ROM_ADDR = 0xFFFFFF9C
CTRL_ADDR = 0xFFFFFFA0
ID_ADDR = 0xFFFFFFA1


def load_tool():
    """Import tools/recovery/verify_dump.py by path (dataclasses need the name)."""
    name = "id5100_verify_dump"
    spec = importlib.util.spec_from_file_location(name, TOOL)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


VD = load_tool()


def main_image(rom_code: int = 1, control: int = 0x45,
               id_bytes: bytes = b"\xb5\x79\x93\xdd\xb4\x33\x57" + b"\xff" * 8) -> bytearray:
    """A synthetic 1 MB main image with chosen security words."""
    buf = bytearray(MAIN_SIZE)
    for i in range(0, MAIN_SIZE, 0x1000):          # some non-trivial content
        buf[i:i + 4] = i.to_bytes(4, "big")
    off = ROM_ADDR - MAIN_BASE
    buf[off:off + 4] = rom_code.to_bytes(4, "big")
    off = CTRL_ADDR - MAIN_BASE
    buf[off] = control
    off = ID_ADDR - MAIN_BASE
    buf[off:off + len(id_bytes)] = id_bytes
    return buf


class Fixture:
    """Temp dir + write/run helpers."""

    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.n = 0

    def write(self, data: bytes, name: str | None = None) -> Path:
        self.n += 1
        path = self.root / (name or f"f{self.n}.bin")
        path.write_bytes(data)
        return path

    def run(self, *argv: str) -> tuple[int, str, str]:
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            rc = VD.main(list(argv))
        return rc, out.getvalue(), err.getvalue()

    def close(self):
        self.tmp.cleanup()


class RecoveryDumpTest(unittest.TestCase):
    def setUp(self):
        self.fx = Fixture()
        # Hermetic: never let the repo's git-ignored work/images leak into a test.
        self._old_images = os.environ.get("ID5100_IMAGE_DIR")
        os.environ["ID5100_IMAGE_DIR"] = str(self.fx.root / "images")

    def tearDown(self):
        if self._old_images is None:
            os.environ.pop("ID5100_IMAGE_DIR", None)
        else:
            os.environ["ID5100_IMAGE_DIR"] = self._old_images
        self.fx.close()

    # ---- duplicate reads ---------------------------------------------------
    def test_identical_duplicates_verify(self):
        img = main_image()
        a = self.fx.write(img, "read1.bin")
        b = self.fx.write(img, "read2.bin")
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b))
        self.assertEqual(rc, 0)
        self.assertIn("duplicates: identical", out)
        self.assertIn("verdict  : verified", out)
        self.assertIn(hashlib.sha256(img).hexdigest(), out)

    def test_single_bit_difference_fails_with_exact_range(self):
        img = main_image()
        a = self.fx.write(img, "read1.bin")
        broken = bytearray(img)
        broken[0x1234] ^= 0x01
        b = self.fx.write(broken, "read2.bin")
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--quiet")
        self.assertEqual(rc, 1)
        self.assertEqual(out, "")
        # same run, visible output
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b))
        self.assertEqual(rc, 1)
        self.assertIn("differ in 1 bytes", out)
        self.assertIn(f"0x{MAIN_BASE + 0x1234:08X}", out)
        self.assertIn("verdict  : failed", out)

    def test_contiguous_differences_coalesce_into_one_range(self):
        img = main_image()
        broken = bytearray(img)
        broken[0x2000:0x2100] = b"\xAA" * 0x100
        a = self.fx.write(img)
        b = self.fx.write(broken)
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b))
        self.assertEqual(rc, 1)
        self.assertIn("differ in 256 bytes", out)
        self.assertIn(f"0x{MAIN_BASE + 0x2000:08X}", out)
        self.assertIn("len 256", out)

    def test_three_reads_majority_does_not_hide_a_disagreement(self):
        img = main_image()
        broken = bytearray(img)
        broken[0x40] = 0x7F
        a = self.fx.write(img)
        b = self.fx.write(img)
        c = self.fx.write(broken)
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--read", str(c))
        self.assertEqual(rc, 1)
        self.assertIn("read1 vs read3", out)

    # ---- refusals ----------------------------------------------------------
    def test_single_read_is_refused(self):
        a = self.fx.write(main_image())
        rc, _, err = self.fx.run("--device", "main", "--read", str(a))
        self.assertEqual(rc, 2)
        self.assertIn("at least two independent reads", err)

    def test_same_file_twice_is_refused(self):
        a = self.fx.write(main_image())
        rc, _, err = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(a))
        self.assertEqual(rc, 2)
        self.assertIn("same file was given twice", err)

    def test_hardlink_alias_is_refused(self):
        a = self.fx.write(main_image(), "read1.bin")
        alias = a.parent / "alias.bin"
        alias.hardlink_to(a)
        rc, _, err = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(alias))
        self.assertEqual(rc, 2)
        self.assertIn("same file was given twice", err)

    def test_wrong_size_is_refused_with_expected_sizes(self):
        a = self.fx.write(main_image()[:-1], "short.bin")
        b = self.fx.write(main_image()[:-1], "short2.bin")
        rc, _, err = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b))
        self.assertEqual(rc, 2)
        self.assertIn("1048576 (0x100000)", err)

    def test_duplicates_of_different_lengths_are_refused(self):
        main = self.fx.write(main_image(), "main.bin")
        full = self.fx.write(bytes(CTL_FULL), "ctl-full.bin")
        rc, _, err = self.fx.run("--device", "controller", "--read", str(full),
                                 "--read", str(main))
        self.assertEqual(rc, 2)
        self.assertIn("not a valid", err)

    def test_blank_reads_are_refused_unless_allowed(self):
        blank = self.fx.write(b"\xff" * MAIN_SIZE, "blank1.bin")
        blank2 = self.fx.write(b"\xff" * MAIN_SIZE, "blank2.bin")
        rc, _, err = self.fx.run("--device", "main", "--read", str(blank),
                                 "--read", str(blank2))
        self.assertEqual(rc, 2)
        self.assertIn("erased/blank dump", err)
        rc, out, _ = self.fx.run("--device", "main", "--read", str(blank),
                                 "--read", str(blank2), "--allow-blank")
        self.assertEqual(rc, 0)
        self.assertIn("verified", out)

    def test_missing_read_is_refused(self):
        a = self.fx.write(main_image())
        rc, _, err = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(a.parent / "nope.bin"))
        self.assertEqual(rc, 2)
        self.assertIn("does not exist", err)

    # ---- official comparison ----------------------------------------------
    def test_official_identical_reports_no_ranges(self):
        img = main_image()
        a = self.fx.write(img)
        b = self.fx.write(img)
        official = self.fx.write(img, "official.bin")
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--official", str(official))
        self.assertEqual(rc, 0)
        self.assertIn("identical to read 1", out)

    def test_official_diff_reports_ranges_without_copying_bytes(self):
        official_img = main_image(rom_code=0x01)
        patched = bytearray(official_img)
        patched[0xBF00:0xBF04] = bytes.fromhex("deadbeef")
        a = self.fx.write(patched)
        b = self.fx.write(patched)
        official = self.fx.write(official_img, "official.bin")
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--official", str(official))
        self.assertEqual(rc, 0)  # a deliberate patch is not a failure
        self.assertIn("4 bytes differ", out)
        self.assertIn(f"0x{MAIN_BASE + 0xBF00:08X}", out)
        for secret in ("deadbeef", "DEADBEEF", "de ad be ef"):
            self.assertNotIn(secret, out)

    def test_require_official_match_fails_on_patch(self):
        official_img = main_image()
        patched = bytearray(official_img)
        patched[0x100] ^= 0xFF
        a = self.fx.write(patched)
        b = self.fx.write(patched)
        official = self.fx.write(official_img, "official.bin")
        rc, _, err = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--official", str(official),
                                 "--require-official-match")
        self.assertEqual(rc, 1)

    def test_official_with_wrong_size_is_refused(self):
        img = main_image()
        a = self.fx.write(img)
        b = self.fx.write(img)
        official = self.fx.write(b"\x00" * 1024, "official.bin")
        rc, _, err = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--official", str(official))
        self.assertEqual(rc, 2)
        self.assertIn("refusing to diff different regions", err)

    def test_default_official_is_skipped_when_size_mismatches(self):
        img = main_image()
        a = self.fx.write(img)
        b = self.fx.write(img)
        images = self.fx.root / "images"
        images.mkdir()
        (images / "M_app.bin").write_bytes(b"\x00" * 512)   # wrong region size
        manifest = self.fx.root / "m.json"
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--manifest", str(manifest))
        self.assertEqual(rc, 0)
        data = json.loads(manifest.read_text())
        self.assertFalse(data["official"]["provided"])
        self.assertIn("skipped_default", data["official"])
        self.assertIn("not used", data["official"]["skipped_default"]["reason"])

    def test_default_official_is_used_when_size_matches(self):
        img = main_image()
        a = self.fx.write(img)
        b = self.fx.write(img)
        images = self.fx.root / "images"
        images.mkdir()
        (images / "M_app.bin").write_bytes(bytes(img))
        manifest = self.fx.root / "m.json"
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--manifest", str(manifest))
        self.assertEqual(rc, 0)
        data = json.loads(manifest.read_text())
        self.assertTrue(data["official"]["provided"])
        self.assertEqual(data["official"]["source"], "default path")
        self.assertTrue(data["official"]["identical_to_read1"])

    def test_erased_range_class_is_reported(self):
        img = main_image()
        erased = bytearray(img)
        erased[0x4000:0x4100] = b"\xff" * 0x100
        a = self.fx.write(erased)
        b = self.fx.write(erased)
        official = self.fx.write(img, "official.bin")
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--official", str(official))
        self.assertEqual(rc, 0)
        self.assertIn("erased-in-dump", out)

    # ---- MAIN security metadata -------------------------------------------
    def test_rom_code_and_id_protection_are_reported(self):
        img = main_image(rom_code=1, control=0x45)
        a = self.fx.write(img)
        b = self.fx.write(img)
        manifest = self.fx.root / "m.json"
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--manifest", str(manifest))
        self.assertEqual(rc, 0)
        self.assertIn("rom code : 0x00000001 -> enabled-2", out)
        self.assertIn("control 0x45 -> enabled (method 1)", out)
        data = json.loads(manifest.read_text())
        self.assertEqual(data["metadata"]["rom_code"]["value"], "0x00000001")
        self.assertTrue(data["metadata"]["rom_code"]["reading_from_user_mat_prohibited"])
        self.assertEqual(data["metadata"]["id_protection"]["state"], "enabled")
        self.assertEqual(data["metadata"]["id_protection"]["id_code_length"], 15)
        # the ID-code bytes themselves must never be written out
        blob = manifest.read_text()
        for needle in ("b57993", "B57993", "\\xb5", "b5 79 93"):
            self.assertNotIn(needle, blob)
        self.assertFalse(data["metadata"]["id_protection"]["id_code_value_included"])

    def test_rom_code_zero_and_disabled_control(self):
        img = main_image(rom_code=0, control=0x00)
        a = self.fx.write(img)
        b = self.fx.write(img)
        manifest = self.fx.root / "m.json"
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--manifest", str(manifest))
        self.assertEqual(rc, 0)
        self.assertIn("enabled-1", out)
        self.assertIn("disabled", out.replace("\n", " "))

    def test_nonstandard_rom_code_is_reported_not_guessed(self):
        img = main_image(rom_code=0x0BADF00D)
        a = self.fx.write(img)
        b = self.fx.write(img)
        manifest = self.fx.root / "m.json"
        rc, _, _ = self.fx.run("--device", "main", "--read", str(a),
                               "--read", str(b), "--manifest", str(manifest))
        self.assertEqual(rc, 0)
        data = json.loads(manifest.read_text())
        self.assertEqual(data["metadata"]["rom_code"]["state"], "disabled")
        self.assertFalse(data["metadata"]["rom_code"]["reading_from_user_mat_prohibited"])

    # ---- CONTROLLER --------------------------------------------------------
    def test_controller_accepts_both_region_lengths(self):
        full = self.fx.write(bytes(CTL_FULL), "ctl-full1.bin")
        full2 = self.fx.write(bytes(CTL_FULL), "ctl-full2.bin")
        rc, out, _ = self.fx.run("--device", "controller", "--read", str(full),
                                 "--read", str(full2), "--allow-blank")
        self.assertEqual(rc, 0)
        self.assertIn(f"0x{CTL_BASE:08X}", out)

    def test_controller_option_bytes_rdp_levels(self):
        img = self.fx.write(bytes(CTL_USED), "ctl1.bin")
        img2 = self.fx.write(bytes(CTL_USED), "ctl2.bin")
        cases = {
            0xA5: "0 (no read protection)",
            0x00: "1 (read protection set)",
            0xCC: "1 (read protection set)",
        }
        for rdp, expect in cases.items():
            opts = bytes([rdp, 0xFF ^ rdp, 0x3F, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF,
                          0xFE, 0x01, 0xFF, 0x00, 0xFF, 0x00, 0x7F, 0x80])
            opath = self.fx.write(opts, f"opts-{rdp:02x}.bin")
            manifest = self.fx.root / "m.json"
            rc, out, _ = self.fx.run("--device", "controller", "--read", str(img),
                                     "--read", str(img2), "--options", str(opath),
                                     "--allow-blank", "--manifest", str(manifest))
            self.assertEqual(rc, 0)
            self.assertIn(expect, out)
            data = json.loads(manifest.read_text())
            self.assertEqual(data["metadata"]["options"]["rdp"]["level"], expect)
            options = data["metadata"]["options"]
            self.assertTrue(options["complements_match"]["nrdp"])
            self.assertEqual(options["user"], "0x3F")
            self.assertEqual(options["wrp"], ["0xFE", "0xFF", "0xFF", "0x7F"])
            self.assertEqual(options["write_protected_pages"], [[0, 1], [62, 383]])

    def test_controller_bad_complement_fails_evidence_check(self):
        first = self.fx.write(bytes(CTL_USED), "head-a.bin")
        second = self.fx.write(bytes(CTL_USED), "head-b.bin")
        opts = self.fx.write(b"\xa5\xff", "bad-options.bin")
        rc, out, _ = self.fx.run("--device", "controller", "--read", str(first),
                                 "--read", str(second), "--options", str(opts), "--allow-blank")
        self.assertEqual(rc, 1)
        self.assertIn("invalid complements: rdp", out)

    def test_controller_option_read_of_wrong_size_is_refused(self):
        img = self.fx.write(bytes(CTL_USED), "ctl1.bin")
        img2 = self.fx.write(bytes(CTL_USED), "ctl2.bin")
        opts = self.fx.write(b"\xa5", "opts.bin")
        rc, _, err = self.fx.run("--device", "controller", "--read", str(img),
                                 "--read", str(img2), "--options", str(opts),
                                 "--allow-blank")
        self.assertEqual(rc, 2)
        self.assertIn("option", err)

    # ---- manifest policy ---------------------------------------------------
    def test_manifest_contains_hashes_and_no_byte_content(self):
        img = main_image(control=0x45)
        a = self.fx.write(img)
        b = self.fx.write(img)
        official = self.fx.write(main_image(), "official.bin")
        manifest = self.fx.root / "m.json"
        rc, _, _ = self.fx.run("--device", "main", "--read", str(a),
                               "--read", str(b), "--official", str(official),
                               "--manifest", str(manifest))
        self.assertEqual(rc, 0)
        data = json.loads(manifest.read_text())
        self.assertEqual(data["schema"], "id5100-recovery-dump/1")
        self.assertFalse(data["policy"]["vendor_bytes_included"])
        self.assertEqual(data["reads"][0]["sha256"], hashlib.sha256(img).hexdigest())
        self.assertEqual(data["verdict"]["status"], "verified")
        # no key anywhere may hold a byte string (hex dump / base64 payload)
        def walk(node, path="$"):
            if isinstance(node, dict):
                for k, v in node.items():
                    self.assertNotIn(k, {"bytes", "content", "data", "hex",
                                         "base64", "payload"}, path)
                    walk(v, f"{path}.{k}")
            elif isinstance(node, list):
                for i, v in enumerate(node):
                    walk(v, f"{path}[{i}]")
            elif isinstance(node, str):
                self.assertLess(len(node), 4096, f"implausible payload at {path}")
        walk(data)

    def test_ranges_are_truncated_but_counted_exactly(self):
        img = main_image()
        other = bytearray(img)
        for i in range(0, 200):
            other[0x1000 + i * 4] ^= 0xFF      # 200 scattered single-byte diffs
        a = self.fx.write(img)
        b = self.fx.write(other)
        manifest = self.fx.root / "m.json"
        rc, out, _ = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--manifest", str(manifest))
        self.assertEqual(rc, 1)
        self.assertIn("differ in 200 bytes", out)
        data = json.loads(manifest.read_text())
        pair = data["duplicates"]["pairs"][0]
        self.assertEqual(pair["diff_bytes"], 200)
        self.assertTrue(pair["ranges_truncated"])
        self.assertLessEqual(len(pair["ranges"]), VD.MAX_RANGES)

    def test_expect_hash_gate(self):
        img = main_image()
        a = self.fx.write(img)
        b = self.fx.write(img)
        rc, _, _ = self.fx.run("--device", "main", "--read", str(a),
                               "--read", str(b),
                               "--expect-hash", hashlib.sha256(img).hexdigest())
        self.assertEqual(rc, 0)
        rc, _, err = self.fx.run("--device", "main", "--read", str(a),
                                 "--read", str(b), "--expect-hash", "00" * 32)
        self.assertEqual(rc, 1)
        self.assertIn("!= expected", err)


if __name__ == "__main__":
    unittest.main()
