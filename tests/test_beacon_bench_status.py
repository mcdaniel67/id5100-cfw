import unittest
from unittest.mock import patch

from tools import beacon_bench


class BeaconBenchStatusTests(unittest.TestCase):
    def test_phase_is_not_fault_key_or_key_acted(self):
        memory = {
            beacon_bench.PHASE: 3,
            beacon_bench.PHASE + 1: 7,
            beacon_bench.PHASE + 2: 4,
            beacon_bench.PHASE + 3: 1,
        }

        def read(_port, address, length):
            return bytes(memory.get(address + i, 0) for i in range(length))

        with patch.object(beacon_bench.dbg, "peek", side_effect=read):
            status = beacon_bench.status(None)
        self.assertEqual(status["phase"], 3)
        self.assertEqual(status["fault"], 7)
