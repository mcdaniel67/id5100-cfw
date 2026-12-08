"""Tests for tools/patcher.py against the local, git-ignored E8 updater.

Container tests skip when `extracted/5100_fu_release_e8.exe` is absent; the
vendor binary is deliberately not in the repository. Manifest and keystream
tests run everywhere.

Run from the repository root:

    python3 -m unittest discover -s tests -v
"""

from __future__ import annotations

import hashlib
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
TOOLS = REPO / "tools"
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

from tools import patcher  # noqa: E402  (path setup must come first)

EXE = REPO / "extracted" / "5100_fu_release_e8.exe"
MARKER = REPO / "tests" / "fixtures" / "patches" / "marker-ni7o.toml"
VERSION_TRIGGER = REPO / "tests" / "fixtures" / "patches" / "main-version-1.23-e00.toml"
INSTALLABLE_MARKER = REPO / "tests" / "fixtures" / "patches" / "marker-ni7o-main-1.23.toml"
HAVE_EXE = EXE.is_file()
needs_exe = unittest.skipUnless(
    HAVE_EXE, "vendor updater extracted/5100_fu_release_e8.exe is not present"
)

MARKER_SHA256 = "d2db920cb376f365bbc6f4e35cbfd78b3747918da55a7038368dc0b524ad5401"
MARKER_M_APP_SHA256 = "3d59f9d4256701e60cbcf8ac6d54ea0fedb290839343962873692db20987a38d"
VERSION_TRIGGER_SHA256 = "ab8c8d173a585797c60ac128e0ceeb5baf28eeaba4bf495c99aaff56d02d98df"
INSTALLABLE_MARKER_SHA256 = "fa25b4712af9d1c3effbb1089d8e2addd1bd9bd78599d69627c4cf5535088e0b"


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def write_manifest(directory: Path, body: str, name: str = "m.toml") -> Path:
    path = directory / name
    path.write_text(body, encoding="utf-8")
    return path


BASE = """
schema = 1
name = "test"
base_sha256 = "%s"
""" % patcher.EXE_SHA256


class Workspace(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)


class KeystreamTests(unittest.TestCase):
    def test_generator_is_pinned(self) -> None:
        key = patcher.generate_keystream()
        self.assertEqual(len(key), patcher.PERIOD)
        self.assertEqual(digest(key), patcher.KEYSTREAM_SHA256)

    def test_period_follows_from_the_table_sum(self) -> None:
        # K[i + 27] = K[i] + sum(table), so the sequence only closes after
        # 27 * 256 bytes because sum(table) is odd.
        key = patcher.generate_keystream()
        step = sum(patcher.KEYSTREAM_TABLE) & 0xFF
        self.assertEqual(step, 183)
        self.assertEqual(
            bytes((key[i] + step) & 0xFF for i in range(27)), key[27:54]
        )
        self.assertNotEqual(key[:27], key[27:54])
        self.assertEqual(
            patcher.generate_keystream(length=2 * patcher.PERIOD)[patcher.PERIOD:],
            key,
        )

    def test_xor_round_trips(self) -> None:
        key = patcher.generate_keystream()
        body = bytes(range(256)) * 40
        self.assertEqual(patcher.xor(patcher.xor(body, key), key), body)

    def test_changed_ranges_coalesce(self) -> None:
        self.assertEqual(patcher.changed_ranges(b"abcdef", b"abXdeY"), [(2, 1), (5, 1)])
        self.assertEqual(patcher.changed_ranges(b"aaaa", b"aaaa"), [])
        self.assertEqual(patcher.changed_ranges(b"abc", b"xyz"), [(0, 3)])
        with self.assertRaises(ValueError):
            patcher.changed_ranges(b"a", b"ab")

    def test_unexpected_bytes_ignores_declared_span(self) -> None:
        # A 9-byte patch whose trailing bytes happen to keep their value is
        # still "declared": only truly out-of-span changes count.
        declared = [(0xA98D2, 9)]
        self.assertEqual(
            patcher._unexpected_bytes([(0xA98D2, 4)], declared), []
        )
        self.assertEqual(
            patcher._unexpected_bytes([(0xA98D0, 2), (0xA98DB, 1)], declared),
            [(0xA98D0, 2), (0xA98DB, 1)],
        )


class ReferenceScanTests(unittest.TestCase):
    def setUp(self) -> None:
        self.sections = (
            patcher.Section(".text", 0x1000, 0x10, 0x00, 0x10),
            patcher.Section(".data", 0x2000, 0x40, 0x10, 0x40),
        )
        buf = bytearray(0x50)
        buf[0x20:0x2A] = b"FLASHW.FRM"          # -> VA 0x2010
        buf[0x04:0x08] = (0x2010).to_bytes(4, "little")
        buf[0x30:0x34] = (0x2010).to_bytes(4, "little")
        self.buf = bytes(buf)

    def test_offset_to_va(self) -> None:
        self.assertEqual(patcher.file_offset_to_va(self.sections, 0x00), (0x1000, ".text"))
        self.assertEqual(patcher.file_offset_to_va(self.sections, 0x20), (0x2010, ".data"))
        self.assertIsNone(patcher.file_offset_to_va(self.sections, 0x60))

    def test_references_are_classified_by_section(self) -> None:
        anchors = patcher.find_strings(self.buf, self.sections, b"FLASHW.FRM")
        self.assertEqual(len(anchors), 1)
        anchor = anchors[0]
        self.assertEqual((anchor.va, anchor.section), (0x2010, ".data"))
        self.assertEqual(
            [(ref.va, ref.section) for ref in anchor.references],
            [(0x1004, ".text"), (0x2020, ".data")],
        )

    def test_empty_needle_rejected(self) -> None:
        with self.assertRaises(ValueError):
            patcher.find_strings(self.buf, self.sections, b"")


class ParseHexTests(unittest.TestCase):
    def test_accepts_spaced_hex(self) -> None:
        self.assertEqual(patcher.parse_hex("x", "20 4e\n49", "x"), b" NI")

    def test_rejects_bad_hex(self) -> None:
        for bad in ("", "2", "zz", 12, None):
            with self.assertRaises(patcher.ManifestError):
                patcher.parse_hex("x", bad, "x")


class ManifestTests(Workspace):
    def load(self, body: str) -> patcher.Manifest:
        return patcher.load_manifest(write_manifest(self.tmp, body))

    def patch(self, **fields: str) -> str:
        lines = ['schema = 1', 'name = "t"', "[[patch]]", 'image = "M_app"']
        lines += [f'{key} = "{value}"' for key, value in fields.items()]
        return "\n".join(lines) + "\n"

    def test_minimal_manifest_parses(self) -> None:
        manifest = self.load(self.patch(at="0xf004d2", expect="20", replace="4e"))
        self.assertEqual(manifest.name, "t")
        self.assertEqual(len(manifest.patches), 1)
        spec = manifest.patches[0]
        self.assertEqual((spec.image, spec.at, spec.expect, spec.replace),
                         ("M_app", 0xF004D2, b"\x20", b"N"))
        self.assertEqual(spec.role, "payload")

    def test_install_trigger_role_parses(self) -> None:
        manifest = self.load(self.patch(
            at="0xf00480", expect="312e32322d453030",
            replace="312e32332d453030", role="install-trigger",
        ))
        self.assertEqual(manifest.patches[0].role, "install-trigger")

    def test_unknown_patch_role(self) -> None:
        with self.assertRaisesRegex(patcher.ManifestError, "role"):
            self.load(self.patch(
                at="0xf004d2", expect="20", replace="4e", role="magic",
            ))

    def test_unknown_top_level_key(self) -> None:
        with self.assertRaisesRegex(patcher.ManifestError, "unknown top-level"):
            self.load(
                'schema = 1\nname = "t"\nextra = 1\n'
                '[[patch]]\nimage = "M_app"\nat = "0xf004d2"\n'
                'expect = "20"\nreplace = "4e"\n'
            )

    def test_unknown_patch_key(self) -> None:
        with self.assertRaisesRegex(patcher.ManifestError, "unknown keys"):
            self.load(self.patch(at="0xf004d2", expect="20", replace="4e", nope="1"))

    def test_schema_must_match(self) -> None:
        with self.assertRaisesRegex(patcher.ManifestError, "schema"):
            self.load(self.patch(at="0xf004d2", expect="20", replace="4e").replace(
                "schema = 1", "schema = 2"))

    def test_length_mismatch(self) -> None:
        with self.assertRaisesRegex(patcher.ManifestError, "same length"):
            self.load(self.patch(at="0xf004d2", expect="2020", replace="4e"))

    def test_exactly_one_address_form(self) -> None:
        body = self.patch(at="0xf004d2", expect="20", replace="4e")
        with self.assertRaisesRegex(patcher.ManifestError, "exactly one"):
            self.load(body + 'offset = "0"\n')
        with self.assertRaisesRegex(patcher.ManifestError, "exactly one"):
            self.load('schema = 1\nname = "t"\n[[patch]]\nimage = "M_app"\n'
                      'expect = "20"\nreplace = "4e"\n')

    def test_unknown_image(self) -> None:
        with self.assertRaisesRegex(patcher.ManifestError, "image"):
            self.load(self.patch(at="0xf004d2", expect="20", replace="4e").replace(
                '"M_app"', '"X_app"'))

    def test_empty_expect_rejected(self) -> None:
        with self.assertRaises(patcher.ManifestError):
            self.load(self.patch(at="0xf004d2", expect="", replace=""))

    def test_negative_address_rejected(self) -> None:
        with self.assertRaises(patcher.ManifestError):
            self.load(self.patch(at="-1", expect="20", replace="4e"))

    def test_bad_base_sha256_rejected(self) -> None:
        with self.assertRaises(patcher.ManifestError):
            self.load('schema = 1\nname = "t"\nbase_sha256 = "abcd"\n')


@needs_exe
class ContainerTests(Workspace):
    def setUp(self) -> None:
        super().setUp()
        self.exe, self.build = patcher.load_official(EXE)

    def test_extraction_matches_pinned_hashes(self) -> None:
        extraction = patcher.extract(self.exe, self.build)
        self.assertEqual(
            {spec.name: digest(extraction.plaintext[spec.name])
             for spec in extraction.images},
            patcher.IMAGE_SHA256,
        )

    def test_keystream_is_confirmed_by_the_erased_flash_images(self) -> None:
        extraction = patcher.extract(self.exe, self.build)
        self.assertEqual(digest(extraction.keystream), patcher.KEYSTREAM_SHA256)
        self.assertEqual(set(extraction.keystream_sources), {"M_app", "S_app", "D_app"})
        # F_app is dense: its mode-based recovery is wrong, which is exactly
        # why the generator table, not the statistics, is authoritative.
        self.assertEqual(set(extraction.keystream_outliers), {"F_app"})
        self.assertNotEqual(
            extraction.keystream_outliers["F_app"], patcher.KEYSTREAM_SHA256
        )

    def test_unsupported_input_is_refused(self) -> None:
        tampered = self.exe[:0x700] + bytes([self.exe[0x700] ^ 1]) + self.exe[0x701:]
        path = self.tmp / "tampered.exe"
        path.write_bytes(tampered)
        with self.assertRaisesRegex(patcher.UnsupportedBuild, "not a supported build"):
            patcher.load_official(path)

    def test_keystream_table_is_a_guard(self) -> None:
        sections = patcher.parse_sections(self.exe)
        off = patcher.va_to_off(sections, patcher.KEYSTREAM_TABLE_VA, 27)
        broken = bytearray(self.exe)
        broken[off] ^= 0xFF
        with self.assertRaisesRegex(patcher.ContainerError, "keystream table"):
            patcher.extract(bytes(broken), self.build, verify_hashes=False)

    def test_non_pe_input(self) -> None:
        with self.assertRaises(patcher.ContainerError):
            patcher.parse_sections(b"not a PE file" * 10)


@needs_exe
class BuildTests(Workspace):
    def setUp(self) -> None:
        super().setUp()
        self.exe, self.build = patcher.load_official(EXE)
        self.extraction = patcher.extract(self.exe, self.build)

    def rebuild_with(self, manifest: patcher.Manifest) -> tuple[bytes, dict]:
        patched, resolved = patcher.apply_patches(self.extraction, manifest)
        out = patcher.rebuild(self.exe, self.extraction, patched)
        patcher.verify_rebuild(out, self.extraction, patched)
        return out, patched

    def test_noop_manifest_rebuilds_byte_identically(self) -> None:
        report = patcher.roundtrip(EXE, self.tmp)
        self.assertTrue(report["byte_identical"])
        self.assertEqual(report["container_diffs"], 0)
        self.assertEqual(report["diff_ranges"], [])
        self.assertEqual(
            report["output"]["sha256"],
            "081f1148391b8a6c219dbf762d236101b3c164fb9da65a77303b905914f0aa4f",
        )

    def test_marker_artifact_is_exactly_one_declared_range(self) -> None:
        out = self.tmp / "marker.exe"
        report = patcher.build_artifact(EXE, MARKER, out,
                                        report_path=self.tmp / "marker.json")
        self.assertEqual(report["output"]["sha256"], MARKER_SHA256)
        self.assertEqual(digest(out.read_bytes()), MARKER_SHA256)
        # Only "NI7O" actually moves; the five trailing spaces stay spaces.
        self.assertEqual(
            report["container"]["changed_ranges"],
            [{"offset": "0xa98d3", "length": 4}],
        )
        self.assertEqual(report["container"]["declared_ranges"],
                         [{"offset": "0xa98d2", "length": 9}])
        self.assertEqual(report["container"]["unexpected_ranges"], [])
        after = {image["name"]: image["after_sha256"] for image in report["images"]}
        self.assertEqual(after["M_app"], MARKER_M_APP_SHA256)
        for name, value in after.items():
            if name != "M_app":
                self.assertEqual(value, patcher.IMAGE_SHA256[name])
        self.assertEqual(len(report["verification"]["keystream_confirmed_by"]), 3)

    def test_marker_is_visible_in_the_decrypted_image(self) -> None:
        out, patched = self.rebuild_with(patcher.load_manifest(MARKER))
        self.assertIn(
            b"Smalight OS     for RX600(BIG)  Ver3.10 NI7O    *---",
            patched["M_app"],
        )
        self.assertEqual(len(patched["M_app"]), 1048576)
        # And the rebuilt EXE really carries it under the same keystream.
        reparsed = patcher.extract(out, self.build, verify_hashes=False)
        self.assertIn(b"NI7O", reparsed.plaintext["M_app"])
        self.assertEqual(digest(reparsed.plaintext["M_app"]), MARKER_M_APP_SHA256)

    def test_version_trigger_artifact_is_one_explicit_metadata_change(self) -> None:
        out = self.tmp / "version-trigger.exe"
        report = patcher.build_artifact(EXE, VERSION_TRIGGER, out)
        self.assertEqual(report["output"]["sha256"], VERSION_TRIGGER_SHA256)
        self.assertEqual(report["install"]["verdict"], "install-trigger")
        self.assertEqual(report["install"]["install_triggers"], 1)
        self.assertEqual(report["install"]["unintended_protected_hits"], 0)
        self.assertEqual(
            report["images"][0]["changed"],
            [{"offset": "0x483", "flash": "0x00f00483", "length": 1}],
        )

    def test_installable_marker_separates_trigger_from_payload(self) -> None:
        out = self.tmp / "installable-marker.exe"
        report = patcher.build_artifact(EXE, INSTALLABLE_MARKER, out)
        self.assertEqual(report["output"]["sha256"], INSTALLABLE_MARKER_SHA256)
        roles = {item["role"] for item in report["patch"]}
        self.assertEqual(roles, {"install-trigger", "payload"})
        install = report["install"]
        self.assertEqual(install["verdict"], "install-trigger")
        self.assertEqual(install["install_triggers"], 1)
        self.assertEqual(install["unintended_protected_hits"], 0)
        trigger = next(p for p in install["patches"] if p["role"] == "install-trigger")
        payload = next(p for p in install["patches"] if p["role"] == "payload")
        self.assertTrue(trigger["intentional_install_trigger"])
        self.assertEqual(trigger["overlaps"], ["version string"])
        self.assertFalse(payload["intentional_install_trigger"])
        self.assertEqual(payload["overlaps"], [])

    def test_rebuild_is_deterministic(self) -> None:
        first = patcher.build_artifact(EXE, MARKER, self.tmp / "a.exe")
        second = patcher.build_artifact(EXE, MARKER, self.tmp / "b.exe")
        self.assertEqual(first["output"]["sha256"], second["output"]["sha256"])
        self.assertEqual((self.tmp / "a.exe").read_bytes(),
                         (self.tmp / "b.exe").read_bytes())

    def test_guard_mismatch_is_refused(self) -> None:
        manifest = patcher.load_manifest(
            write_manifest(self.tmp, BASE + """
[[patch]]
image = "M_app"
at = "0xf004d2"
expect = "ff ff ff ff"
replace = "4e 49 37 4f"
""")
        )
        with self.assertRaisesRegex(patcher.PatchError, "guard mismatch"):
            self.rebuild_with(manifest)

    def test_out_of_range_patch_is_refused(self) -> None:
        manifest = patcher.load_manifest(
            write_manifest(self.tmp, BASE + """
[[patch]]
image = "M_loader"
at = "0x000005eb"
expect = "20 20"
replace = "4e 49"
""")
        )
        with self.assertRaisesRegex(patcher.ManifestError, "past the"):
            self.rebuild_with(manifest)

    def test_overlapping_patches_are_refused(self) -> None:
        manifest = patcher.load_manifest(
            write_manifest(self.tmp, BASE + """
[[patch]]
image = "M_app"
at = "0xf004d2"
expect = "20 20 20 20"
replace = "4e 49 37 4f"

[[patch]]
image = "M_app"
at = "0xf004d4"
expect = "20 20"
replace = "4e 49"
""")
        )
        with self.assertRaisesRegex(patcher.ManifestError, "overlap"):
            self.rebuild_with(manifest)

    def test_base_hash_mismatch_is_refused(self) -> None:
        manifest = patcher.load_manifest(
            write_manifest(self.tmp, """
schema = 1
name = "t"
base_sha256 = "%s"

[[patch]]
image = "M_app"
at = "0xf004d2"
expect = "20"
replace = "4e"
""" % ("00" * 32))
        )
        with self.assertRaisesRegex(patcher.ManifestError, "base_sha256"):
            self.rebuild_with(manifest)

    def test_verification_catches_a_lying_rebuild(self) -> None:
        patched, _resolved = patcher.apply_patches(
            self.extraction,
            patcher.load_manifest(MARKER),
        )
        out = bytearray(self.exe)
        spec = next(s for s in self.extraction.images if s.name == "M_app")
        out[spec.data_off + 0x40] ^= 0xFF
        with self.assertRaisesRegex(patcher.ContainerError, "does not decrypt"):
            patcher.verify_rebuild(bytes(out), self.extraction, patched)


@needs_exe
class ExternalRomPathTests(Workspace):
    """Regression guard for the static finding in notes/PATCHER.md.

    The E8 build ships the data for an external *.mot ROM image but never
    wires it: the filter key is never looked up, the FLASHW.FRM value is
    stored in a write-only field, and the image buffers come only from the
    static .data descriptors. If a future build changes any of that, these
    assertions are the tripwire that says "go write the format parser".
    """

    def setUp(self) -> None:
        super().setUp()
        self.evidence = patcher.external_rom_evidence(EXE)
        self.anchors = self.evidence["anchors"]

    def test_the_external_path_data_is_present(self) -> None:
        texts = {anchor["text"] for anchor in self.anchors}
        self.assertIn("FLASHW.FRM", texts)
        self.assertIn("#Seq_File_Flashw", texts)
        self.assertIn("ROM image files (*.mot)|*.mot|All files (*.*)|*.*", texts)

    def test_filter_and_default_name_are_never_installed(self) -> None:
        for anchor in self.anchors:
            if anchor["text"] in {
                "ROM image files (*.mot)|*.mot|All files (*.*)|*.*",
                "App_Dialog_FOpen",
                "FLASHW.FRM",
            }:
                for ref in anchor["references"]:
                    self.assertEqual(ref["section"], ".data", anchor["text"])
        # The lookup key copy has no code reference at all.
        plain_key = next(
            anchor for anchor in self.anchors
            if anchor["text"] == "App_Dialog_FOpen"
        )
        self.assertEqual(plain_key["references"], [])

    def test_the_only_default_name_lookup_is_pinned(self) -> None:
        self.assertEqual(
            self.evidence["verdict"]["default_name_lookup_sites"],
            [f"0x{patcher.DEFAULT_NAME_LOOKUP_VA:x}"],
        )
        self.assertEqual(
            [ref["va"] for anchor in self.anchors
             if anchor["text"] == "Seq_File_Flashw"
             for ref in anchor["references"] if ref["section"] == ".text"],
            ["0x40243c"],
        )

    def test_verdict_is_that_no_external_artifact_exists(self) -> None:
        verdict = self.evidence["verdict"]
        self.assertFalse(verdict["dialog_filter_installed"])
        self.assertFalse(verdict["default_name_opened_by_code"])
        self.assertFalse(self.evidence["external_rom_artifact"])
        self.assertIn("write-only", self.evidence["reason"])

    def test_audit_refuses_an_unsupported_build(self) -> None:
        tampered = EXE.read_bytes()[:0x700] + b"\xff" + EXE.read_bytes()[0x701:]
        path = self.tmp / "tampered.exe"
        path.write_bytes(tampered)
        with self.assertRaises(patcher.UnsupportedBuild):
            patcher.external_rom_evidence(path)


@needs_exe
class InstallPathTests(Workspace):
    """The updater compares a few image bytes with the radio at install time.

    These tests pin the metadata from notes/INSTALL-PATH.md and prove the
    audit catches patches inside the compared bytes while leaving the offline
    marker alone.
    """

    def manifest(self, patch: str) -> Path:
        return write_manifest(self.tmp, BASE + "\n[[patch]]\n" + patch)

    def test_pinned_regions_match_the_e8_images(self) -> None:
        exe, build = patcher.load_official(EXE)
        extraction = patcher.extract(exe, build)
        regions = patcher.install_regions(extraction)
        self.assertEqual(len(regions), 7)
        self.assertEqual(
            {(region.image, region.role) for region in regions},
            {
                ("M_app", "version string"),
                ("M_app", "variant signature"),
                ("F_app", "version pointer"),
                ("F_app", "version string"),
                ("S_app", "version string"),
                ("S_app", "variant signature"),
                ("D_app", "version string (UTF-16BE)"),
            },
        )

    def test_marker_patch_is_outside_every_compared_region(self) -> None:
        report = patcher.install_check(EXE, MARKER)
        self.assertEqual(report["protected_hits"], 0)
        self.assertEqual(report["install_triggers"], 0)
        self.assertEqual(report["verdict"], "safe-no-trigger")

    def test_version_patch_is_flagged(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xf00480"\n'
            'expect = "312e32322d453030"\nreplace = "312e32322d453031"\n'
        )
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["protected_hits"], 1)
        self.assertEqual(report["patches"][0]["overlaps"], ["version string"])
        self.assertEqual(report["verdict"], "flagged")

    def test_explicit_full_version_trigger_is_accepted(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xf00480"\n'
            'expect = "312e32322d453030"\nreplace = "312e32332d453030"\n'
            'role = "install-trigger"\n'
        )
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["protected_hits"], 1)
        self.assertEqual(report["install_triggers"], 1)
        self.assertEqual(report["unintended_protected_hits"], 0)
        self.assertEqual(report["verdict"], "install-trigger")
        self.assertTrue(report["patches"][0]["intentional_install_trigger"])

    def test_partial_version_cannot_be_labeled_trigger(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xf00486"\n'
            'expect = "3030"\nreplace = "3031"\nrole = "install-trigger"\n'
        )
        with self.assertRaisesRegex(patcher.ManifestError, "complete version"):
            patcher.install_check(EXE, path)

    def test_variant_cannot_be_labeled_trigger(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xffc000"\n'
            'expect = "43544353532041474300"\n'
            'replace = "502d5343414e204f4e00"\nrole = "install-trigger"\n'
        )
        # MAIN's variant signature is inside the resident boot block, so the
        # boot-block refusal fires before role classification ever runs.
        with self.assertRaisesRegex(patcher.ManifestError, "resident boot block"):
            patcher.install_check(EXE, path)

    def test_trigger_must_keep_the_region_letter(self) -> None:
        # Byte 5 of MAIN/SUB is the region letter FUN_00408400 parses. A
        # trigger exists to move the version, not the region.
        path = self.manifest(
            'image = "M_app"\nat = "0xf00480"\n'
            'expect = "312e32322d453030"\nreplace = "312e32332d413030"\n'
            'role = "install-trigger"\n'
        )
        with self.assertRaisesRegex(patcher.ManifestError, "region letter"):
            patcher.install_check(EXE, path)

    def test_trigger_must_keep_the_accepted_charset(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xf00480"\n'
            'expect = "312e32322d453030"\nreplace = "312e32332d453023"\n'
            'role = "install-trigger"\n'
        )
        with self.assertRaisesRegex(patcher.ManifestError, "rejects"):
            patcher.install_check(EXE, path)

    def test_trigger_cannot_write_the_placeholder_mask(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xf00480"\n'
            'expect = "312e32322d453030"\nreplace = "582e58582d455858"\n'
            'role = "install-trigger"\n'
        )
        with self.assertRaisesRegex(patcher.ManifestError, "placeholder"):
            patcher.install_check(EXE, path)

    def test_full_version_trigger_on_another_cpu_is_accepted(self) -> None:
        path = self.manifest(
            'image = "S_app"\nat = "0x41c4"\n'
            'expect = "312e30312d453030"\nreplace = "312e30322d453030"\n'
            'role = "install-trigger"\n'
        )
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["verdict"], "install-trigger")
        self.assertEqual(report["patches"][0]["overlaps"], ["version string"])
        self.assertTrue(report["patches"][0]["intentional_install_trigger"])

    def test_partial_version_patch_is_flagged(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xf00486"\n'
            'expect = "3030"\nreplace = "3031"\n'
        )
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["patches"][0]["overlaps"], ["version string"])

    def test_variant_signature_patch_is_flagged(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xffc000"\n'
            'expect = "43544353532041474300"\nreplace = "502d5343414e204f4e00"\n'
        )
        # Not merely flagged any more: 0xFFFFC000+ is the boot block, which the
        # stock loader compares and never writes (notes/BOOT-BLOCK.md).
        with self.assertRaisesRegex(patcher.ManifestError, "resident boot block"):
            patcher.install_check(EXE, path)

    def test_controller_version_pointer_patch_is_flagged(self) -> None:
        path = self.manifest(
            'image = "F_app"\nat = "0x080bf7f8"\n'
            'expect = "044c0808"\nreplace = "044c080c"\n'
        )
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["patches"][0]["overlaps"], ["version pointer"])

    def test_dsp_utf16_version_patch_is_flagged(self) -> None:
        path = self.manifest(
            'image = "D_app"\nat = "0x1000e"\n'
            'expect = "0031002e00310034002d003000300030"\n'
            'replace = "0031002e00310034002d003000300031"\n'
        )
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["patches"][0]["overlaps"], ["version string (UTF-16BE)"])

    def test_unrelated_patch_is_safe(self) -> None:
        path = self.manifest(
            'image = "M_app"\nat = "0xf004d2"\n'
            'expect = "2020"\nreplace = "4e49"\n'
        )
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["protected_hits"], 0)


@needs_exe
class InstallSelectionTests(Workspace):
    """Which CPU does a given EXE's own version bytes select?

    FUN_00408510 walks records M,F,S,D and returns the first one whose radio
    identity differs from the version string inside that CPU's image. The tests
    below hold the offline artifacts to that rule in both directions: a patched
    updater against the stock radio, and the stock updater against a radio that
    reports the patched version (the downgrade-selection case).
    """

    def selection(self, exe_path: Path, identity=None) -> dict:
        buf, build, official = patcher.load_artifact(exe_path)
        extraction = patcher.extract(buf, build, verify_hashes=official)
        return patcher.install_selection(
            extraction,
            identity or patcher.STOCK_IDENTITY,
            allow_version_drift=not official,
        )

    def build(self, manifest: Path, name: str) -> Path:
        out = self.tmp / name
        patcher.build_artifact(EXE, manifest, out)
        return out

    def test_stock_radio_matches_the_stock_updater(self) -> None:
        selection = self.selection(EXE)
        self.assertEqual(selection["verdict"], "up-to-date")
        self.assertIsNone(selection["selected"])
        self.assertEqual(
            [item["relation"] for item in selection["comparisons"]],
            ["equal"] * 4,
        )

    def test_stock_identity_selects_exactly_main_for_the_version_trigger(self) -> None:
        artifact = self.build(VERSION_TRIGGER, "version-trigger.exe")
        selection = self.selection(artifact)
        self.assertEqual(selection["verdict"], "update-needed")
        self.assertEqual(selection["selected"], "MAIN")
        self.assertEqual(selection["selected_frame"], "34 84 00")
        differing = [item["cpu"] for item in selection["comparisons"]
                     if item["relation"] != "equal"]
        self.assertEqual(differing, ["MAIN"])
        self.assertEqual(selection["comparisons"][0]["relation"], "radio-older")
        self.assertEqual(selection["comparisons"][0]["image"], "1.23-E00")

    def test_stock_updater_selects_main_for_a_newer_radio(self) -> None:
        # The downgrade direction: the radio claims the patched version, so the
        # stock updater compares 1.23-E00 against its own 1.22-E00 and selects
        # MAIN. Direction only changes the status page (0x16 vs 0x15).
        newer = dict(patcher.STOCK_IDENTITY)
        newer["MAIN"] = b"1.23-E00"
        selection = self.selection(EXE, newer)
        self.assertEqual(selection["selected"], "MAIN")
        self.assertEqual(selection["selected_frame"], "34 84 00")
        self.assertEqual(selection["comparisons"][0]["relation"], "radio-newer")
        self.assertEqual(
            [item["cpu"] for item in selection["comparisons"][1:]],
            ["CONTROLLER", "SUB", "DSP"],
        )

    def test_patched_radio_matches_the_version_trigger_artifact(self) -> None:
        artifact = self.build(VERSION_TRIGGER, "version-trigger.exe")
        same = dict(patcher.STOCK_IDENTITY)
        same["MAIN"] = b"1.23-E00"
        self.assertEqual(self.selection(artifact, same)["verdict"], "up-to-date")

    def test_payload_only_marker_does_not_change_selection(self) -> None:
        artifact = self.build(MARKER, "marker.exe")
        self.assertEqual(self.selection(artifact)["verdict"], "up-to-date")

    def test_installable_marker_selects_only_main(self) -> None:
        artifact = self.build(INSTALLABLE_MARKER, "installable.exe")
        selection = self.selection(artifact)
        self.assertEqual(selection["selected"], "MAIN")
        self.assertEqual(
            [item["cpu"] for item in selection["comparisons"]
             if item["relation"] != "equal"],
            ["MAIN"],
        )

    def test_sub_only_trigger_selects_sub(self) -> None:
        path = write_manifest(
            self.tmp,
            BASE + '\n[[patch]]\n'
            'image = "S_app"\nat = "0x41c4"\n'
            'expect = "312e30312d453030"\nreplace = "312e30322d453030"\n'
            'role = "install-trigger"\n',
        )
        artifact = self.build(path, "sub-trigger.exe")
        selection = self.selection(artifact)
        self.assertEqual(selection["selected"], "SUB")
        self.assertEqual(selection["selected_frame"], "34 84 01")

    def test_identity_block_round_trips(self) -> None:
        block = b"".join(
            patcher.STOCK_IDENTITY[cpu] for cpu in patcher.IDENTITY_WIRE_ORDER
        )
        self.assertEqual(len(block), patcher.IDENTITY_BLOCK_LENGTH)
        parsed = patcher.check_identity_block(block)
        self.assertEqual(parsed, patcher.STOCK_IDENTITY)

    def test_identity_records_are_validated_before_comparison(self) -> None:
        cases = {
            "length": (b"1.2", "must be 8 bytes"),
            "charset": (b"1.2#-E00", "rejects"),
            "placeholder": (b"X.XX-EXX", "placeholder"),
            "region": (b"1.22-Z00", "region letter"),
            "non-ascii": (b"1.22-E0\xe9", "not ASCII"),
        }
        for label, (record, message) in cases.items():
            with self.subTest(label):
                with self.assertRaisesRegex(patcher.IdentityError, message):
                    patcher.check_identity_record("MAIN", record)

    def test_japan_region_is_accepted_and_qualified_sub_is_rejected(self) -> None:
        japan = b"1.22-J00" + b"1.01-E00" + b"1.21-000" + b"1.14-000"
        self.assertEqual(patcher.check_identity_block(japan)["MAIN"], b"1.22-J00")
        qualified = b"1.22-E00" + b"1.01-EX0" + b"1.21-000" + b"1.14-000"
        with self.assertRaisesRegex(patcher.IdentityError, "X qualifier"):
            patcher.check_identity_block(qualified)

    def test_install_select_cli_exit_codes(self) -> None:
        import contextlib
        import io

        def run(*argv: str) -> int:
            with contextlib.redirect_stdout(io.StringIO()), \
                    contextlib.redirect_stderr(io.StringIO()):
                return patcher.main(["install-select", str(EXE), *argv])

        self.assertEqual(run("--expect", "none"), 0)
        self.assertEqual(run("--expect", "MAIN"), 1)
        self.assertEqual(run("--identity", "1.23-E00,1.01-E00,1.21-000,1.14-000"), 0)
        self.assertEqual(run("--identity", "1.23-E00"), 1)

    def test_artifact_audit_refuses_a_foreign_container(self) -> None:
        tampered = bytearray(EXE.read_bytes())
        sections = patcher.parse_sections(bytes(tampered))
        offset = patcher.va_to_off(
            sections, patcher.KEYSTREAM_TABLE_VA, len(patcher.KEYSTREAM_TABLE)
        )
        tampered[offset] ^= 0xFF
        path = self.tmp / "tampered.exe"
        path.write_bytes(bytes(tampered))
        with self.assertRaises(patcher.UnsupportedBuild):
            patcher.load_artifact(path)


PAYLOAD_MANIFEST = REPO / "tests" / "fixtures" / "patches" / "payload-aprs-fixed.toml"
TARGET_BIN = REPO / "target" / "build" / "aprs_fixed.bin"
needs_target_bin = unittest.skipUnless(
    TARGET_BIN.is_file(), "target/build/aprs_fixed.bin is not present (make -C target)"
)
#: The two instructions the manual-trigger hook displaces (notes/APRS-TX.md).
MANUAL_SITE = 0xFFF8FCB1
MANUAL_SITE_BYTES = bytes.fromhex("54 ef 39 3b 22")


@needs_exe
class PayloadBuilderTests(Workspace):
    """Cave payloads, handler vectors and code hooks, byte by byte.

    Every refusal here is a fail-closed path: the manifests below are the ones
    a mistake would look like, and each must stop the build before an artifact
    exists.
    """

    def setUp(self) -> None:
        super().setUp()
        self.stub = bytes(range(256)) + b"APRS" * 11            # 300 bytes
        (self.tmp / "stub.bin").write_bytes(self.stub)
        (self.tmp / "hooked.bin").write_bytes(
            self.stub + MANUAL_SITE_BYTES + b"\x00" * 8
        )
        (self.tmp / "wrong.bin").write_bytes(
            self.stub + bytes.fromhex("54 ef 39 3b 23") + b"\x00" * 8
        )
        self.header = (
            'schema = 1\nname = "payload-test"\n'
            f'base_sha256 = "{patcher.EXE_SHA256}"\n'
        )

    @staticmethod
    def entry(**fields: object) -> str:
        lines = []
        for key, value in fields.items():
            if value is None:
                continue
            if isinstance(value, bool):
                lines.append(f"{key} = {'true' if value else 'false'}")
            elif isinstance(value, int):
                lines.append(f"{key} = {value}")
            else:
                lines.append(f'{key} = "{value}"')
        return "\n".join(lines)

    def manifest(self, *entries: str, name: str = "payload.toml") -> Path:
        body = self.header + "".join("\n[[patch]]\n" + e for e in entries)
        return write_manifest(self.tmp, body, name)

    def cave(self, **over: object) -> str:
        fields = {
            "image": "M_app", "at": "0xfffcdd00", "file": "stub.bin",
            "role": "cave-payload",
        }
        fields.update(over)
        return self.entry(**fields)

    def trigger(self) -> str:
        return self.entry(
            image="M_app", at="0xfff00480",
            expect="31 2e 32 32 2d 45 30 30",
            replace="31 2e 32 33 2d 45 30 30",
            role="install-trigger", reason="test trigger",
        )

    def vector(self, **over: object) -> str:
        fields = {
            "image": "M_app", "at": "0xfff001e8", "role": "handler-vector",
            "expect": "ff f2 45 1b", "replace": "ff fc dd 00",
        }
        fields.update(over)
        return self.entry(**fields)

    def hook(self, **over: object) -> str:
        fields = {
            "image": "M_app", "at": "0xfff8fcb1", "role": "code-hook",
            "expect": MANUAL_SITE_BYTES.hex(" "), "replace": "06 00 03 e0 00",
        }
        fields.update(over)
        return self.entry(**fields)

    def extraction(self):
        exe, build = patcher.load_official(EXE)
        return patcher.extract(exe, build)

    # --- the shipped combined manifest ------------------------------------

    @needs_target_bin
    def test_combined_manifest_builds_and_round_trips(self) -> None:
        out = self.tmp / "payload.exe"
        report = patcher.build_artifact(EXE, PAYLOAD_MANIFEST, out)
        self.assertEqual(report["payload"]["verdict"], "payload")
        self.assertEqual(report["install"]["install_triggers"], 1)
        self.assertEqual(report["install"]["unintended_protected_hits"], 0)
        self.assertEqual(report["container"]["unexpected_ranges"], [])
        payload = report["payload"]["payloads"][0]
        self.assertEqual(payload["flash"], "0xfcdd00")
        self.assertEqual(payload["hardware"], "0xfffcdd00")
        self.assertEqual(payload["cave"], "cave A")
        self.assertEqual(payload["padding_ff"] % 0x100, payload["padding_ff"])
        self.assertEqual(payload["image_bytes"] % 0x100, 0)
        self.assertTrue(payload["erased_guard"])
        self.assertEqual(payload["file_sha256"], digest(TARGET_BIN.read_bytes()))
        vector = report["payload"]["handler_vectors"][0]
        self.assertEqual(vector["from"], "fff2451b")
        self.assertEqual(vector["to"], "fffcdd00")
        self.assertEqual(
            report["roundtrip"]["artifact"]["sha256"], report["output"]["sha256"]
        )
        self.assertEqual(report["roundtrip"]["patches_landed"], 3)
        self.assertEqual(report["roundtrip"]["verdict"], "ok")
        # Re-check the written file through the independent path.
        audit = patcher.verify_artifact(out, PAYLOAD_MANIFEST, EXE)
        self.assertEqual(audit["verdict"], "ok")
        self.assertEqual(audit["handler_vectors"][0]["payload_offset"], 0)

    @needs_target_bin
    def test_combined_manifest_matches_the_standalone_trigger(self) -> None:
        combined = patcher.load_manifest(PAYLOAD_MANIFEST)
        standalone = patcher.load_manifest(VERSION_TRIGGER)
        triggers = [p for p in combined.patches if p.role == "install-trigger"]
        self.assertEqual(len(triggers), 1)
        other = standalone.patches[0]
        self.assertEqual(triggers[0].image, other.image)
        self.assertEqual(
            patcher.normalize_address(triggers[0].at),
            patcher.normalize_address(other.at),
        )
        self.assertEqual(
            (triggers[0].expect, triggers[0].replace),
            (other.expect, other.replace),
        )

    def test_manifest_payload_is_not_pinned_but_the_report_records_it(self) -> None:
        manifest = patcher.load_manifest(PAYLOAD_MANIFEST)
        cave = next(p for p in manifest.patches if p.role == "cave-payload")
        self.assertIsNone(cave.file_pin)
        self.assertEqual(cave.file_sha256, digest(TARGET_BIN.read_bytes()))
        self.assertEqual(cave.file.name, "aprs_fixed.bin")

    # --- cave placement ---------------------------------------------------

    def test_cave_payload_pads_to_the_flash_unit(self) -> None:
        path = self.manifest(self.cave())
        manifest = patcher.load_manifest(path)
        spec = manifest.patches[0]
        self.assertEqual(len(spec.expect), 512)
        self.assertEqual(spec.expect, b"\xff" * 512)
        self.assertEqual(spec.replace[:300], self.stub)
        self.assertEqual(spec.replace[300:], b"\xff" * 212)
        self.assertEqual(spec.pad_to, 0x100)

    def test_cave_payload_outside_a_verified_cave_is_refused(self) -> None:
        for at in ("0xffd00000", "0x00100000", "0xffbf0000"):
            with self.subTest(at=at):
                path = self.manifest(self.cave(at=at))
                with self.assertRaisesRegex(patcher.ManifestError, "verified cave"):
                    patcher.load_manifest(path)

    def test_cave_payload_must_be_flash_unit_aligned(self) -> None:
        path = self.manifest(self.cave(at="0xfffcdd80"))
        with self.assertRaisesRegex(patcher.ManifestError, "256-byte units"):
            patcher.load_manifest(path)

    def test_cave_payload_must_fit_the_cave_end(self) -> None:
        path = self.manifest(self.cave(at="0xffffbe00"), self.hook())
        with self.assertRaisesRegex(patcher.ManifestError, "verified cave"):
            patcher.load_manifest(path)

    def test_cave_payload_cannot_declare_a_dirty_expect(self) -> None:
        path = self.manifest(self.cave(expect="00 00"))
        with self.assertRaisesRegex(patcher.ManifestError, "erased flash"):
            patcher.load_manifest(path)

    def test_cave_payload_guard_catches_programmed_flash(self) -> None:
        # A cave area only stays usable while it is erased; simulate a build
        # whose cave byte was already written and make sure resolve refuses.
        import dataclasses

        path = self.manifest(self.cave())
        manifest = patcher.load_manifest(path)
        extraction = self.extraction()
        body = bytearray(extraction.plaintext["M_app"])
        body[0x0CDD00] = 0x00
        tampered = dataclasses.replace(
            extraction, plaintext=dict(extraction.plaintext, M_app=bytes(body))
        )
        with self.assertRaisesRegex(patcher.PatchError, "guard mismatch"):
            patcher.resolve_patches(tampered, manifest)

    def test_cave_roles_are_main_only(self) -> None:
        path = self.manifest(self.cave(image="S_app", at="0x400"))
        with self.assertRaisesRegex(patcher.ManifestError, "only valid for 'M_app'"):
            patcher.load_manifest(path)

    def test_cave_payload_rejects_a_hex_replace(self) -> None:
        path = self.manifest(self.cave(replace="00 01"))
        with self.assertRaisesRegex(patcher.ManifestError, "takes its bytes from 'file'"):
            patcher.load_manifest(path)

    def test_hex_roles_reject_a_file(self) -> None:
        path = self.manifest(
            self.entry(image="M_app", at="0xfff00480", file="stub.bin",
                       expect="31 2e 32 32 2d 45 30 30",
                       replace="31 2e 32 33 2d 45 30 30")
        )
        with self.assertRaisesRegex(patcher.ManifestError, "only valid for roles"):
            patcher.load_manifest(path)

    def test_payload_sha256_pin_is_enforced(self) -> None:
        pinned = self.manifest(self.cave(sha256="00" * 32), name="pinned.toml")
        with self.assertRaisesRegex(patcher.ManifestError, "manifest pins"):
            patcher.load_manifest(pinned)
        good = self.manifest(self.cave(sha256=digest(self.stub)), name="good.toml")
        manifest = patcher.load_manifest(good)
        self.assertEqual(manifest.patches[0].file_sha256, digest(self.stub))

    def test_missing_payload_file_is_refused(self) -> None:
        path = self.manifest(self.cave(file="absent.bin"))
        with self.assertRaisesRegex(patcher.ManifestError, "absent.bin"):
            patcher.load_manifest(path)

    # --- handler vector ---------------------------------------------------

    def test_handler_vector_must_point_into_the_payload(self) -> None:
        for target in ("ff f2 45 1b", "00 00 12 34", "ff fd 00 00"):
            with self.subTest(target=target):
                path = self.manifest(self.cave(), self.vector(replace=target))
                with self.assertRaisesRegex(
                    patcher.ManifestError, "does not point into a cave payload"
                ):
                    patcher.load_manifest(path)

    def test_handler_vector_needs_a_cave_payload(self) -> None:
        path = self.manifest(self.vector())
        with self.assertRaisesRegex(patcher.ManifestError, "needs a 'cave-payload'"):
            patcher.load_manifest(path)

    def test_handler_vector_must_be_one_aligned_word(self) -> None:
        path = self.manifest(self.cave(), self.vector(at="0xfff001ea"))
        with self.assertRaisesRegex(patcher.ManifestError, "4-byte aligned"):
            patcher.load_manifest(path)
        path = self.manifest(self.cave(), self.vector(expect="ff f2 45"))
        with self.assertRaisesRegex(patcher.ManifestError, "4-byte table word"):
            patcher.load_manifest(path)

    def test_handler_vector_accepts_both_address_spellings(self) -> None:
        for at in ("0xfff001e8", "0xf001e8"):
            with self.subTest(at=at):
                manifest = patcher.load_manifest(
                    self.manifest(self.cave(), self.vector(at=at))
                )
                resolved = patcher.resolve_patches(self.extraction(), manifest)
                vector = next(p for p in resolved if p.role == "handler-vector")
                self.assertEqual(vector.flash, 0xF001E8)

    def test_foreign_address_spelling_is_refused(self) -> None:
        # Dropping the wrong nibble yields 0x1ffcdd00, which is not the same slot.
        path = self.manifest(self.cave(at="0x1ffcdd00"))
        with self.assertRaisesRegex(patcher.ManifestError, "not a MAIN address"):
            patcher.load_manifest(path)

    # --- code hook (the F2 manual trigger shape) --------------------------

    def test_manual_site_bytes_are_what_the_note_claims(self) -> None:
        extraction = self.extraction()
        spec = next(s for s in extraction.images if s.name == "M_app")
        offset = patcher.normalize_address(MANUAL_SITE) - spec.start
        self.assertEqual(
            extraction.plaintext["M_app"][offset:offset + 5], MANUAL_SITE_BYTES
        )

    def test_code_hook_requires_the_displaced_bytes_in_the_payload(self) -> None:
        path = self.manifest(self.cave(), self.hook())
        with self.assertRaisesRegex(patcher.ManifestError, "do not appear"):
            patcher.load_manifest(path)

    def test_code_hook_with_replayed_bytes_builds(self) -> None:
        path = self.manifest(self.cave(file="hooked.bin"), self.hook())
        out = self.tmp / "hook.exe"
        report = patcher.build_artifact(EXE, path, out)
        hook = report["payload"]["code_hooks"][0]
        self.assertTrue(hook["displaced_in_payload"])
        self.assertEqual(hook["displaced"], MANUAL_SITE_BYTES.hex())
        self.assertEqual(hook["flash"], "0xf8fcb1")
        self.assertEqual(hook["hardware"], "0xfff8fcb1")
        self.assertEqual(report["roundtrip"]["verdict"], "ok")

    def test_code_hook_can_opt_out_explicitly(self) -> None:
        path = self.manifest(
            self.cave(), self.hook(displaced_in_payload=False)
        )
        report = patcher.build_artifact(EXE, path, self.tmp / "optout.exe")
        self.assertFalse(report["payload"]["code_hooks"][0]["displaced_in_payload"])

    def test_code_hook_guard_must_match_the_stock_site(self) -> None:
        # The cave carries the wrong displaced copy, so the manifest is
        # self-consistent but the stock site disagrees: the build must stop.
        path = self.manifest(
            self.cave(file="wrong.bin"),
            self.hook(expect="54 ef 39 3b 23"),
        )
        with self.assertRaisesRegex(patcher.PatchError, "guard mismatch"):
            patcher.build_artifact(EXE, path, self.tmp / "bad.exe")

    # --- round trip / payload-check ---------------------------------------

    def test_roundtrip_detects_a_tampered_cave_byte(self) -> None:
        path = self.manifest(self.cave())
        out = self.tmp / "payload.exe"
        patcher.build_artifact(EXE, path, out)
        spec = next(s for s in self.extraction().images if s.name == "M_app")
        tampered = bytearray(out.read_bytes())
        tampered[spec.data_off + 0x0CDD10] ^= 0xFF
        out.write_bytes(bytes(tampered))
        with self.assertRaisesRegex(patcher.PatchError, "declared replacement"):
            patcher.verify_artifact(out, path, EXE)

    def test_roundtrip_detects_an_undeclared_change(self) -> None:
        path = self.manifest(self.cave())
        out = self.tmp / "payload.exe"
        patcher.build_artifact(EXE, path, out)
        spec = next(s for s in self.extraction().images if s.name == "M_app")
        tampered = bytearray(out.read_bytes())
        tampered[spec.data_off + 0x0CE000] ^= 0xFF     # past the padded block
        out.write_bytes(bytes(tampered))
        with self.assertRaisesRegex(patcher.ContainerError, "no declared patch"):
            patcher.verify_artifact(out, path, EXE)

    def test_payload_check_cli_exit_codes(self) -> None:
        import contextlib
        import io

        path = self.manifest(self.cave())
        out = self.tmp / "payload.exe"
        patcher.build_artifact(EXE, path, out)

        def run(artifact: Path) -> int:
            with contextlib.redirect_stdout(io.StringIO()), \
                    contextlib.redirect_stderr(io.StringIO()):
                return patcher.main([
                    "payload-check", str(artifact), str(path), "--stock", str(EXE),
                ])

        self.assertEqual(run(out), 0)
        spec = next(s for s in self.extraction().images if s.name == "M_app")
        tampered = bytearray(out.read_bytes())
        tampered[spec.data_off + 0x0CDD10] ^= 0xFF
        out.write_bytes(bytes(tampered))
        self.assertEqual(run(out), 1)

    def test_install_check_reports_the_combined_verdict(self) -> None:
        path = self.manifest(self.cave(), self.vector(), self.trigger())
        report = patcher.install_check(EXE, path)
        self.assertEqual(report["verdict"], "install-trigger")
        self.assertEqual(report["install_triggers"], 1)
        self.assertEqual(report["unintended_protected_hits"], 0)
        roles = {item["role"]: item for item in report["patches"]}
        self.assertEqual(roles["cave-payload"]["overlaps"], [])
        self.assertEqual(roles["handler-vector"]["overlaps"], [])


PAYLOAD_TEST_HEADER = (
    'schema = 1\nname = "payload-test"\n'
    f'base_sha256 = "{patcher.EXE_SHA256}"\n'
)
GUARD_MANIFEST = REPO / "tests" / "fixtures" / "patches" / "recovery-guard-p86-FAILED.toml"
GUARD_BIN = REPO / "target" / "guard" / "build" / "recovery_guard.bin"


@needs_exe
class BootBlockProtectionTests(Workspace):
    """notes/BOOT-BLOCK.md: bytes no manifest may touch, whatever its role."""

    def setUp(self) -> None:
        super().setUp()
        self.header = PAYLOAD_TEST_HEADER
        (self.tmp / "stub.bin").write_bytes(bytes(range(256)))

    entry = staticmethod(PayloadBuilderTests.entry)
    manifest = PayloadBuilderTests.manifest
    cave = PayloadBuilderTests.cave
    trigger = PayloadBuilderTests.trigger
    extraction = PayloadBuilderTests.extraction

    def apply(self, *entries: str):
        return patcher.apply_patches(
            self.extraction(), patcher.load_manifest(self.manifest(*entries))
        )

    def test_cave_b_is_gone(self) -> None:
        self.assertEqual([c.name for c in patcher.CAVE_REGIONS], ["cave A"])
        path = self.manifest(self.cave(at="0xffffe400"))
        with self.assertRaisesRegex(patcher.ManifestError, "verified cave"):
            patcher.load_manifest(path)

    def test_signature_is_refused(self) -> None:
        sig = self.entry(
            image="M_app", at="0xffffbff0",
            expect="49 63 6f 6d 20 49 6e 63", replace="49 63 6f 6d 20 49 6e 64",
        )
        with self.assertRaisesRegex(patcher.ManifestError, "app signature"):
            self.apply(sig)

    def test_descriptor_pointer_is_refused(self) -> None:
        ptr = self.entry(
            image="M_app", at="0xffffbfe8",
            expect="ff f0 04 00", replace="ff fc dd 00",
        )
        with self.assertRaisesRegex(patcher.ManifestError, "boot descriptor"):
            self.apply(ptr)

    def test_boot_version_strings_are_refused(self) -> None:
        for at, old in (("0xfff00489", "31 2e 32 30"), ("0xfff00492", "31 2e 32 32")):
            with self.subTest(at=at):
                hit = self.entry(image="M_app", at=at, expect=old, replace="39 2e 39 39")
                with self.assertRaisesRegex(patcher.ManifestError, "boot-version guard"):
                    self.apply(hit)

    def test_whole_boot_block_is_refused(self) -> None:
        # the last word of flash, i.e. the reset vector
        exe, build = patcher.load_official(EXE)
        body = patcher.extract(exe, build).plaintext["M_app"]
        last = body[-4:].hex(" ")
        hit = self.entry(image="M_app", at="0xfffffffc", expect=last, replace="00 00 00 00")
        with self.assertRaisesRegex(patcher.ManifestError, "resident boot block"):
            self.apply(hit)

    def test_install_trigger_and_neighbours_still_allowed(self) -> None:
        # 0x480-0x487 is the version field; 0x488 (NUL) sits between it and the
        # boot-version strings and is not protected.
        patched, resolved = self.apply(self.trigger())
        self.assertEqual(patched["M_app"][0x480:0x488], b"1.23-E00")

    @unittest.skipUnless(GUARD_BIN.exists(), "run `make -C target/guard` first")
    def test_guard_manifest_builds(self) -> None:
        out = self.tmp / "guard.exe"
        report = patcher.build_artifact(EXE, GUARD_MANIFEST, out)
        self.assertEqual(report["install"]["install_triggers"], 1)
        self.assertEqual(report["install"]["unintended_protected_hits"], 0)
        self.assertEqual(report["container"]["unexpected_ranges"], [])
        payload = report["payload"]["payloads"][0]
        self.assertEqual(payload["hardware"], "0xffffbe00")
        self.assertEqual(payload["cave"], "cave A")
        _, resolved = patcher.apply_patches(
            self.extraction(), patcher.load_manifest(GUARD_MANIFEST)
        )
        vec = next(p for p in resolved if p.role == "handler-vector")
        self.assertEqual(vec.flash, 0xF0047C)
        self.assertEqual(vec.expect, bytes.fromhex("fff024d3"))
        self.assertEqual(vec.replace, bytes.fromhex("ffffbe00"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
