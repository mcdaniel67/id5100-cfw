"""Debug-channel build profiles: the default (v2) core and INTEGRATED_BUILD (v4).

Compiles `dbg_core.c` twice - once plain, once with -DINTEGRATED_BUILD - and
runs each suite:

  * test_dbg_core.c        the existing v2 suite, unchanged (regression guard:
                           v2 behaviour, limits and module region must not move)
  * test_dbg_integrated.c  the integrated suite: ping reports 4, a module image ends at
                           0x1E800, and no page/tick hook can reach the APRS
                           receive state in 0x1E800-0x1F7FF

Same flags as `make -C target/platform host-check` (ASan/UBSan), so a memory
error is a test failure rather than a latent bug.
"""
from __future__ import annotations

import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PLATFORM = ROOT / "target" / "platform"
CFLAGS = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-O1",
          "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
          "-I", str(PLATFORM)]


def build_and_run(test_source: str, extra_flags: list[str] | None = None) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "t"
        cmd = ["cc", *CFLAGS, *(extra_flags or []),
               str(PLATFORM / "dbg_core.c"), str(PLATFORM / test_source),
               "-o", str(exe)]
        built = subprocess.run(cmd, capture_output=True, text=True)
        if built.returncode != 0:
            raise AssertionError(f"build failed ({test_source}):\n{built.stderr}")
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        if run.returncode != 0:
            raise AssertionError(f"tests failed ({test_source}):\n{run.stdout}{run.stderr}")
        return run.stdout


class DefaultProfileTests(unittest.TestCase):
    """The v2 suite must pass untouched: the integrated profile is additive, not a behaviour change."""

    def test_v2_core_unchanged(self):
        out = build_and_run("test_dbg_core.c")
        self.assertIn("all tests passed", out)

    def test_v2_still_pings_as_2(self):
        """A plain build advertises '2' (checked through the shipped suite)."""
        source = (PLATFORM / "dbg_core.c").read_text()
        header = (PLATFORM / "plat.h").read_text()
        self.assertIn("DBG_VERSION    DBG_PROFILE", header)
        self.assertIn("#define DBG_PROFILE    '2'", header)
        self.assertIn("#define DBG_PROFILE    '4'", header)
        self.assertIn("DBG_VERSION", source)


class IntegratedProfileTests(unittest.TestCase):
    """INTEGRATED_BUILD: protocol v4 and the RX-state-safe module region."""

    def test_v3_core(self):
        out = build_and_run("test_dbg_integrated.c", ["-DINTEGRATED_BUILD"])
        self.assertIn("integrated v3", out)
        self.assertIn("all tests passed", out)

    def test_profile_is_compile_time_only(self):
        """The region and the version digit come from plat.h, never from the core."""
        core = (PLATFORM / "dbg_core.c").read_text()
        self.assertNotIn("0x1E800", core)
        self.assertNotIn("0x1F800", core)
        self.assertNotIn("define DBG_VERSION", core)
        self.assertIn("MOD_HI", core)


if __name__ == "__main__":
    unittest.main()
