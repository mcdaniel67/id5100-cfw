import unittest

from tools import cfw_build, link0, patcher


class BuildRecordTests(unittest.TestCase):
    def test_record_and_older_builds(self):
        record = b"CFW1" + b"2026.12 test".ljust(16, b"\0") + b"255343f+" + bytes(4)
        self.assertEqual(cfw_build.describe(b"CFW1-E00", record), "2026.12 test (255343f+)")
        self.assertEqual(cfw_build.describe(b"1.99-E00", b"\xff" * 32), "1.99-E00")
        self.assertIsNone(cfw_build.decode(b"CFW1" + b"\xff" * 28))

    def test_family_name_passes_every_reader(self):
        # Letters are legal in the updater's character set, and the sixth is
        # the region letter. Stock MAIN's boot check reads any other letter as
        # version 0, the same "older than 1.22" answer 1.xx-E00 gets.
        name = cfw_build.FAMILY.encode("ascii")
        patcher.check_identity_record("MAIN", name)
        self.assertEqual(name[5:], b"E00")
        self.assertTrue(link0.integrated_layout(name))
        self.assertTrue(link0.integrated_layout(b"1.82-E00"))
        self.assertFalse(link0.integrated_layout(b"1.22-E00"))


if __name__ == "__main__":
    unittest.main()
