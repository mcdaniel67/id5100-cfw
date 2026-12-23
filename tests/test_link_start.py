"""Exercise the opt-in startup loader without the cross compiler or hardware."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from tools.target.embed_link import generate

ROOT = Path(__file__).resolve().parents[1]
TICK = 0x1D011
IMAGE = b"RMOD\0\0\0\1" + bytes(4) + TICK.to_bytes(4, "big") + bytes(range(16)) + bytes(4)
SYMS = {"_tick": TICK, "_link_mode": 0x1D020}


class LinkStart(unittest.TestCase):
    def test_reject_mismatched_or_interactive_image(self):
        for changes in ({"_tick": TICK + 1}, {"_link_mode": 0x1D024},
                        {"_link_mode": TICK}, {"_remote_grant": 0x1D01C},
                        {"_remote_grant": 0x1D030}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                generate(IMAGE, SYMS | changes)
        with self.assertRaises(SystemExit):
            generate(IMAGE + bytes(0x1448), SYMS)

    def test_flash_code_goes_with_its_ram_image(self):
        code, syms = bytes(range(8)), SYMS | {"_tick": 0xFFFCDD44, "_tick_ram": TICK, "_link_tag": 0xFFFCDD40}
        self.assertIn('section(".linkcode")', generate(IMAGE, syms, code))
        for changes in ({"_link_tag": 0xFFFCDD44}, {"_tick": TICK}, {"_tick_ram": TICK + 1}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                generate(IMAGE, syms | changes, code)

    def test_accepts_remote_input_that_starts_off(self):
        """link4 carries remote input; the image must hold it off (zero)."""
        image = IMAGE + bytes(64)
        out = generate(image, SYMS | {"_remote_grant": 0x1D030, "_rin": 0x1D034})
        self.assertIn("LINK_PROBE_OFFSET 32u", out)
        armed = bytearray(image); armed[0x30] = 1
        with self.assertRaises(ValueError):
            generate(bytes(armed), SYMS | {"_remote_grant": 0x1D030})

    def test_reset_discards_stale_state_and_stays_inside_window(self):
        with tempfile.TemporaryDirectory() as d:
            Path(d, "link_image.inc").write_text(generate(IMAGE, SYMS))
            exe = Path(d, "start")
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-DINTEGRATED_BUILD", "-I", d, "-I", ROOT, "-x", "c",
                            "-", "-o", exe], check=True, text=True, input=r"""
#include <assert.h>
#include <string.h>
#include "target/service/link_start.h"
int main(void) {
    uint8_t mem[MOD_MAX + 2];
    uint32_t ptr = MOD_LO + 64;
    memset(mem, 0xab, sizeof mem);
    link_start(mem + 1, &ptr);
    assert(ptr == MOD_LO && mem[0] == 0xab && mem[MOD_MAX + 1] == 0xab);
    for (unsigned i = 0; i < MOD_MAX; ++i) {
        unsigned expected = i < sizeof link_image ? link_image[i] : 0;
        if (i == LINK_PROBE_OFFSET) expected = 2;
        assert(mem[i + 1] == expected);
    }
}
""")
            subprocess.run([exe], check=True)
