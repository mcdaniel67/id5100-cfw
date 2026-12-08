"""Read actual C module output: APRS altitude comments are feet, not metres."""
import ctypes
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class DryFrameTests(unittest.TestCase):
    def test_altitude_feet_and_fcs(self):
        with tempfile.TemporaryDirectory() as tmp:
            lib = Path(tmp) / 'dry.so'
            subprocess.run(['cc', '-shared', '-fPIC', '-fno-builtin', '-DMODULE_HOST_TEST',
                            str(ROOT / 'target/modules/aprsdry/aprsdry.c'),
                            '-o', str(lib)], check=True)
            c = ctypes.CDLL(str(lib))
            def poke(addr, data):
                for i, value in enumerate(data):
                    c.host_poke(addr + i, value)
            poke(0x13b8a, bytes([47, 0x41, 0xdd, ord('N')]))
            poke(0x13b8e, bytes([122, 0x4f, 0xbd, ord('W')]))
            for aux, text in [(3890, b'/A=000389'), (0, b'/A=000000'),
                              (49999, b'/A=005000'), (0x7fffffff, None)]:
                poke(0x13b92, aux.to_bytes(4, 'big'))
                c.tick()
                size = ctypes.c_uint8.in_dll(c, 'aprsdry_len').value
                frame = bytes((ctypes.c_uint8 * 96).in_dll(c, 'aprsdry_frame'))[:size]
                if text is None:
                    self.assertNotIn(b'/A=', frame)
                else:
                    self.assertIn(text, frame)
                self.assertIn(b'NOFIX', frame)
                # Independent bitwise X.25 residue over payload plus wire FCS.
                crc = 0xffff
                for value in frame:
                    crc ^= value
                    for _ in range(8):
                        crc = (crc >> 1) ^ (0x8408 if crc & 1 else 0)
                self.assertEqual(crc, 0xf0b8)
