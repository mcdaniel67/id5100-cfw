import unittest

from tools import cfw_build, link0, patcher


class BuildRecordTests(unittest.TestCase):
    def test_record_and_older_builds(self):
        record = b"CFW1" + b"2026.12 test".ljust(16, b"\0") + b"255343f+" + bytes(4)
        self.assertEqual(cfw_build.describe(b"5100-E00", record), "2026.12 test (255343f+)")
        self.assertEqual(cfw_build.describe(b"1.99-E00", b"\xff" * 32), "1.99-E00")
        self.assertIsNone(cfw_build.decode(b"CFW1" + b"\xff" * 28))

    def test_family_name_passes_every_reader(self):
        # The sixth character is the region letter.
        name = cfw_build.FAMILY.encode("ascii")
        patcher.check_identity_record("MAIN", name)
        patcher.check_boot_version(name)
        self.assertEqual(name[5:], b"E00")
        self.assertTrue(link0.integrated_layout(name))
        self.assertTrue(link0.integrated_layout(b"1.82-E00"))
        self.assertFalse(link0.integrated_layout(b"1.22-E00"))

    def test_boot_block_minimum(self):
        # 1.99-E00 was accepted and CFW1-E00 refused with FF on a radio.
        for good in (b"1.22-E00", b"1.99-E00", b"5100-E00"):
            patcher.check_boot_version(good)
        for bad in (b"CFW1-E00", b"1.21-E00", b"0.99-E00"):
            with self.assertRaises(patcher.IdentityError):
                patcher.check_boot_version(bad)
        self.assertEqual(patcher.boot_version_value(b"5100-E00"), 0x51000000)


if __name__ == "__main__":
    unittest.main()
