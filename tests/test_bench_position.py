"""Legacy bench position backup, using simulated RAM only."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import beacon_bench as bench


class BenchPositionTests(unittest.TestCase):
    def test_private_round_trip(self):
        ram = bytearray(0x20000)
        start = bench.FIX_RECORD
        original = bytes(range(12))
        ram[start:start+12] = original

        def write(port, addr, data):
            ram[addr:addr+len(data)] = data

        with tempfile.TemporaryDirectory() as tmp, \
                patch.object(bench, "BACKUP", Path(tmp) / "record"), \
                patch.object(bench.dbg, "peek", lambda p, a, n: bytes(ram[a:a+n])), \
                patch.object(bench.dbg, "write_pool", write):
            bench.poke_fix(None)
            self.assertEqual(bench.BACKUP.read_bytes(), original)
            with self.assertRaises(FileExistsError):
                bench.poke_fix(None)
            ram[start] ^= 1
            with self.assertRaises(SystemExit):
                bench.restore_fix(None)
            ram[start] ^= 1
            bench.restore_fix(None)
            self.assertEqual(ram[start:start+12], original)
            self.assertFalse(bench.BACKUP.exists())
