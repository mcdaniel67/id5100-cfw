from pathlib import Path
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from target.aprs_fixed_model import (  # noqa: E402
    DAC_CENTER,
    SAMPLES_PER_REFILL,
    PHASE_MARK,
    PHASE_SPACE,
    SAMPLES_PER_SYMBOL,
    render,
)
from target.gen_fixed_beacon import (  # noqa: E402
    fixed_beacon,
    pack_levels,
    render_header,
)

GOLDEN_FRAME = bytes.fromhex(
    "82 a0 6a 62 60 60 e0 "
    "9c 92 6e 9e 40 40 72 "
    "ae 92 88 8a 62 40 63 "
    "03 f0 "
    "21 34 37 33 37 2e 32 33 4e 2f 31 32 32 32 30 2e 39 36 57 "
    "3e 4e 49 37 4f "
    "4f c7"
)


class GeneratedBeaconTests(unittest.TestCase):
    def test_generated_header_is_current_and_lsb_packed(self):
        frame, levels = fixed_beacon()
        header = ROOT / "target/generated/fixed_beacon.h"
        self.assertEqual(header.read_text(), render_header(frame, levels))
        packed = pack_levels(levels)
        self.assertEqual(packed[0] & 1, levels[0])
        self.assertEqual(len(packed), (len(levels) + 7) // 8)


class BeaconTimingTests(unittest.TestCase):
    def test_bell202_timing_and_dac_range(self):
        # The handler slot is TPU3 TGI3A: TPU3 /64, TGRA=39 -> 19.2 kHz
        # refill; 8 samples/refill -> 153.6 kHz.  TPU8 is the DMA source
        # (/4, TGRA=79 -> 153.6 kHz); the stock 380/190 periods scale by 4.75.
        # Stock: TPU8 /4, TGRA=379 -> 32 336.8 Hz (one DMA sample per
        # TGI8A); TPU3 /64, TGRA=189 -> 4 042.1 Hz (8 samples per TGI3A).
        stock_tpu8 = 49_152_000 / 4 / (379 + 1)
        stock_tpu3 = 49_152_000 / 64 / (189 + 1)
        self.assertAlmostEqual(stock_tpu8, 32_336.84, delta=0.1)
        self.assertAlmostEqual(stock_tpu3, 4_042.11, delta=0.1)
        self.assertAlmostEqual(stock_tpu8 / stock_tpu3, 8.0, delta=1e-9)
        self.assertAlmostEqual(380 / 80, 4.75, delta=1e-9)
        self.assertAlmostEqual(190 / 40, 4.75, delta=1e-9)

        tpu3_refill = 49_152_000 // 64 // (39 + 1)
        self.assertEqual(tpu3_refill, 19_200)
        sample_rate = tpu3_refill * SAMPLES_PER_REFILL
        self.assertEqual(sample_rate, 153_600)
        # TPU8 TCR=0x29 (/4), TGRA=79 -> period 80; one DMA sample per TGI8A.
        tpu8_dac = 49_152_000 // 4 // (79 + 1)
        self.assertEqual(tpu8_dac, 153_600)
        self.assertEqual(tpu8_dac, sample_rate)
        self.assertEqual(SAMPLES_PER_SYMBOL * 1200, sample_rate)
        mark_hz = PHASE_MARK * sample_rate / 65536
        space_hz = PHASE_SPACE * sample_rate / 65536
        self.assertAlmostEqual(mark_hz, 1200.0, delta=0.01)
        self.assertAlmostEqual(space_hz, 2200.0, delta=1.0)

    def test_model_is_centered_and_within_10_bits(self):
        samples = render([1])
        self.assertEqual(len(samples), SAMPLES_PER_SYMBOL)
        self.assertEqual(samples[0], DAC_CENTER)
        self.assertGreaterEqual(min(samples), 0)
        self.assertLessEqual(max(samples), 0x3FF)
        self.assertLessEqual(abs(min(samples) - DAC_CENTER), 64)
        self.assertLessEqual(abs(max(samples) - DAC_CENTER), 64)

    def test_frame_matches_golden_and_header_hash(self):
        frame, levels = fixed_beacon()
        self.assertEqual(frame, GOLDEN_FRAME)
        self.assertEqual(len(levels), 738)
        self.assertEqual(
            hashlib.sha256(frame).hexdigest(),
            "d2223dc9f6aa8acc297069e197365eaab37e2a03ee0b9faa95b5e7506f70a644",
        )
        header = (ROOT / "target/generated/fixed_beacon.h").read_text()
        self.assertIn(f'APRS_FIXED_FRAME_SHA256 "{hashlib.sha256(frame).hexdigest()}"',
                      header)


class HostTargetCoreTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "host C compiler unavailable")
    def test_c_core_matches_independent_host_model(self):
        _, levels = fixed_beacon()
        expected = render(levels)
        with tempfile.TemporaryDirectory() as temp:
            executable = Path(temp) / "test_aprs_fixed"
            subprocess.run(
                [
                    "cc",
                    "-std=c99",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I",
                    str(ROOT / "target"),
                    str(ROOT / "target/aprs_fixed.c"),
                    str(ROOT / "target/test_aprs_fixed_host.c"),
                    "-o",
                    str(executable),
                ],
                check=True,
            )
            raw = subprocess.run(
                [str(executable)], check=True, stdout=subprocess.PIPE
            ).stdout
        actual = list(struct.unpack(f"<{len(raw) // 2}H", raw))
        self.assertEqual(actual, expected)
        self.assertGreaterEqual(min(actual), 0)
        self.assertLessEqual(max(actual), 0x3FF)


class LifecycleHostTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "host C compiler unavailable")
    def test_fail_closed_lifecycle_core(self):
        result = subprocess.run(
            ["make", "-C", str(ROOT / "target"), "host-check"],
            cwd=ROOT,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("aprs_lifecycle host tests: ok", result.stdout)


class RxBuildTests(unittest.TestCase):
    def test_rx_toolchain_build_and_elf_contract(self):
        rx_gcc = Path.home() / "rx/bin/rx-elf-gcc"
        if not rx_gcc.is_file():
            found = shutil.which("rx-elf-gcc")
            if found is None:
                self.skipTest("rx-elf toolchain unavailable")
            rx_prefix = Path(found).resolve().parent.parent
        else:
            rx_prefix = rx_gcc.parent.parent
        env = dict(os.environ, RX_PREFIX=str(rx_prefix))
        result = subprocess.run(
            ["make", "-C", str(ROOT / "target"), "check"],
            cwd=ROOT,
            env=env,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("verified RX cave module:", result.stdout)


if __name__ == "__main__":
    unittest.main()
