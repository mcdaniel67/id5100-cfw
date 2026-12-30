#!/usr/bin/env python3
"""ctypes harness around the host-built MAIN APRS UI shared library.

`main_ui_engine.c` includes target/ui/aprs_target.c with APRS_UI_HOST_TEST and
exposes a small C ABI.  This module compiles it into a fresh temporary
directory per run and offers fixtures plus the display block assembled from
the fake RAM (MAIN's block at 0xC94..0x10D7 is the same layout the head
receiver expects).

Run by tests/test_ui_e2e.py; no real radio or serial port is touched.
"""
from __future__ import annotations

import atexit
import ctypes
from pathlib import Path
import shutil
import subprocess
import tempfile
from typing import Iterable, Optional

ROOT = Path(__file__).resolve().parents[2]
REL_SOURCES = (
    "tools/headsim/main_ui_engine.c",
    "target/ui/aprs_controls.c",
    "target/ui/aprs_editor.c",
    "target/ui/aprs_geo.c",
    "target/ui/aprs_view.c",
    "target/ui/aprs_adl_build.c",
    "target/ui/modchip.c",
    "target/aprs_gps.c",
    "target/settings/runtime.c",
    "target/settings/preferences.c",
    "target/aprs_packet.c",
)
CFLAGS = (
    "-std=c99", "-Wall", "-Wextra", "-Werror", "-O1", "-g", "-fPIC", "-shared",
    "-DAPRS_UI_HOST_TEST", "-DCOMPANION",
)

# RAM addresses (documented in OVERVIEW.md and target/ui headers).
BLOCK = 0xC94
PAGE = 0xD1C
BEACON_STATUS = 0x1C310
SETTINGS = 0x1C800
HEARD = 0x1CD00
EDITOR = 0x1CC00
MENU_WORKING_LIST = 0x11068
MODCHIP_SCREEN = 0x24

BEACON_PHASE_IDLE = 0
BEACON_PHASE_FAULT = 5
BEACON_PENDING = 0x10
BEACON_MANUAL = 0x80
WAIT_CHANNEL, WAIT_GPS, WAIT_FREQUENCY, WAIT_VOICE, WAIT_CLEAR, WAIT_RESOURCE, WAIT_BAND = range(1, 8)
LINK_COMP_ACTIVE = 1
PANEL_CONFIRM_KEY = 0x0C
EDITOR_STATUS, EDITOR_SETTINGS, EDITOR_VALUE, EDITOR_RADAR, EDITOR_HEARD_DETAIL = 0, 2, 3, 7, 5
A_WORK, B_WORK = 0x122A1, 0x122A1 + 0x39


def build_engine(root: Path = ROOT, *, home_key_trial: bool = False) -> Path:
    """Build the host UI shared library from `root` into a fresh temp dir.

    Always compiles: every .c and header in the tree is an implicit input via
    the preprocessor, so mtime or a partial source list can hide edits (for
    example aprs_target.c is included by main_ui_engine.c).
    """
    root = Path(root).resolve()
    outdir = Path(tempfile.mkdtemp(prefix="id5100-ui-e2e-"))
    atexit.register(shutil.rmtree, str(outdir), ignore_errors=True)
    target = root / "target"
    cflags = [
        *CFLAGS,
        f"-I{target / 'ui'}", f"-I{target}", f"-I{target / 'settings'}",
        f"-I{target / 'service'}",
    ]
    if home_key_trial:
        cflags.append("-DAPRS_HOME_KEY_TRIAL")
    lib = outdir / "libmainui.so"
    cmd = ["cc", *cflags, *(str(root / rel) for rel in REL_SOURCES), "-o", str(lib)]
    subprocess.run(cmd, check=True, cwd=root)
    return lib


class MainUI:
    def __init__(self, libpath: Optional[Path] = None):
        self.lib = ctypes.CDLL(str(libpath or build_engine()))
        lib = self.lib
        lib.eui_ram.restype = ctypes.POINTER(ctypes.c_uint8)
        lib.eui_action.argtypes = [ctypes.c_uint32]
        lib.eui_action.restype = ctypes.c_uint32
        lib.eui_set_head.argtypes = [ctypes.c_char_p]
        lib.eui_badge.restype = ctypes.c_char
        lib.eui_modchip_request_value.restype = ctypes.c_uint32
        lib.eui_modchip_watch.restype = ctypes.c_uint
        for name in ("eui_native_press", "eui_set_focus", "eui_set_tx_band"):
            getattr(lib, name).argtypes = [ctypes.c_uint]
        lib.eui_dial_native.argtypes = [ctypes.c_uint, ctypes.c_int]
        lib.eui_dial_editor.argtypes = [ctypes.c_uint, ctypes.c_int]
        lib.eui_set_status.argtypes = [ctypes.c_uint] * 7
        lib.eui_set_clock.argtypes = [ctypes.c_uint32] * 4
        lib.eui_set_gps.argtypes = [ctypes.c_uint, ctypes.c_char_p]
        lib.eui_set_channel.argtypes = [ctypes.c_uint, ctypes.c_uint32]
        lib.eui_heard_set.argtypes = [
            ctypes.c_uint, ctypes.c_char_p, ctypes.c_uint32, ctypes.c_int,
            ctypes.c_int32, ctypes.c_int32, ctypes.c_uint, ctypes.c_uint,
            ctypes.c_int, ctypes.c_char_p,
        ]
        lib.eui_heard_frame.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint32]
        lib.eui_modchip_peer.argtypes = [
            ctypes.c_uint, ctypes.c_uint, ctypes.c_uint,
            ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint,
            ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint,
            ctypes.c_uint,
        ]
        lib.eui_block.argtypes = [ctypes.c_char_p]
        self.ram = ctypes.cast(lib.eui_ram(), ctypes.POINTER(ctypes.c_uint8))
        self.base = int(ctypes.cast(self.ram, ctypes.c_void_p).value)

    # --- raw RAM helpers --------------------------------------------------
    def read(self, address: int, length: int) -> bytes:
        return ctypes.string_at(self.base + address, length)

    def write(self, address: int, data: bytes) -> None:
        ctypes.memmove(self.base + address, data, len(data))

    def w8(self, address: int, value: int) -> None:
        self.ram[address] = value & 0xFF

    def w16(self, address: int, value: int) -> None:
        self.write(address, (value & 0xFFFF).to_bytes(2, "big"))

    def w32(self, address: int, value: int) -> None:
        self.write(address, (value & 0xFFFFFFFF).to_bytes(4, "big"))

    def r16(self, address: int) -> int:
        return int.from_bytes(self.read(address, 2), "big")

    def r32(self, address: int) -> int:
        return int.from_bytes(self.read(address, 4), "big")

    # --- lifecycle and fixtures ------------------------------------------
    def reset(self) -> None:
        self.lib.eui_reset()

    def set_head(self, identity: bytes) -> None:
        assert len(identity) == 6
        self.lib.eui_set_head(identity)

    def set_clock(self, now_ms: int, next_ms: int = 0,
                  pending_since_ms: int = 0, last_tx_ms: int = 0) -> None:
        self.lib.eui_set_clock(now_ms, next_ms, pending_since_ms, last_tx_ms)

    def set_status(self, armed: int = 0, phase: int = 0, fault: int = 0,
                   flags: int = 0, wait_reason: int = 0, frames: Optional[int] = None,
                   skipped: Optional[int] = None) -> None:
        self.lib.eui_set_status(
            armed, phase, fault, flags, wait_reason,
            0xFFFF if frames is None else frames,
            0xFFFF if skipped is None else skipped,
        )

    def set_gps(self, valid: bool, position: bytes = b"12345600N001234500E") -> None:
        self.lib.eui_set_gps(1 if valid else 0, position)

    def set_channel(self, band: int, hz: int) -> None:
        self.lib.eui_set_channel(band, hz)

    def set_focus(self, band: int) -> None:
        self.lib.eui_set_focus(band)

    def set_dualwatch(self, on: bool = True) -> None:
        self.lib.eui_set_dualwatch(1 if on else 0)

    def set_stock_units_miles(self, miles: bool) -> None:
        self.lib.eui_set_stock_units(1 if miles else 0)

    def set_tx_band(self, band: int) -> None:
        self.lib.eui_set_tx_band(band)

    def heard_clear(self) -> None:
        self.lib.eui_heard_clear()

    def heard_set(self, index: int, call: str, time_ms: int, has_position: bool = False,
                  latitude: int = 0, longitude: int = 0, packets: int = 1,
                  motion: int = 0, repeated: bool = False, packet: str = "") -> None:
        self.lib.eui_heard_set(index, call.encode(), time_ms, int(has_position),
                               latitude, longitude, packets, motion,
                               int(repeated), packet.encode())

    def heard_frame(self, frame: bytes, time_ms: int) -> int:
        return self.lib.eui_heard_frame(frame, len(frame), time_ms)

    def heard_detail(self, index: int) -> None:
        self.lib.eui_heard_detail(index)

    def modchip_clear(self) -> None:
        self.lib.eui_modchip_clear()

    def modchip_peer(self, *, link: int = LINK_COMP_ACTIVE, heard: bool = True,
                     info: bool = True, ip: Iterable[int] = (192, 168, 1, 40),
                     build: str = "bce8a78", heard_s: int = 1, grant_s: int = 0,
                     tnc: bool = False, now_ms: int = 10000) -> None:
        ip = tuple(ip)
        self.lib.eui_modchip_peer(link, int(heard), int(info), *ip, build.encode(),
                                  heard_s, grant_s, int(tnc), now_ms)

    def modchip_pass(self, passes: int) -> None:
        self.lib.eui_modchip_pass(passes)

    # --- input ------------------------------------------------------------
    def key(self, cls: int, code: int) -> None:
        self.lib.eui_key(cls, code)

    def release(self) -> None:
        self.lib.eui_release()

    def tick(self) -> None:
        self.lib.eui_tick()

    def action(self, event: int) -> int:
        return int(self.lib.eui_action(event))

    def set_key_map(self, value: int) -> None:
        self.lib.eui_set_key(value)

    def tap(self, code: int, cls: int = 0x1D) -> int:
        self.key(cls, code)
        ret = self.action(0x21)
        self.release()
        return ret

    def dial_native(self, band: int, delta: int) -> None:
        self.lib.eui_dial_native(band, delta)

    def dial_editor(self, band: int, delta: int) -> None:
        self.lib.eui_dial_editor(band, delta)

    # --- page/block assembly ---------------------------------------------
    def page(self) -> None:
        self.lib.eui_page()

    def menu_page(self) -> None:
        self.lib.eui_menu_page()

    def block(self) -> bytes:
        buf = ctypes.create_string_buffer(0x444)
        self.lib.eui_block(buf)
        return buf.raw

    def render_page(self) -> bytes:
        self.page()
        return self.block()

    # --- common flows -----------------------------------------------------
    def open_view(self, head: bytes = b"130000") -> None:
        """Open the APRS panel from Home (F-3 on the blank home slot)."""
        self.reset()
        self.set_head(head)
        self.set_clock(5000, 80000, 0, 0)
        self.key(3, 0x17)
        assert self.action(0x21) == 0
        self.tick()
        self.release()
        self.page()

    def open_from_menu(self, head: bytes = b"130000") -> None:
        """Model choosing MENU > APRS: stock pushed screen 0x56 at depth 2."""
        self.reset()
        self.set_head(head)
        self.set_clock(5000, 80000, 0, 0)
        self.write(0x1398B, bytes((0, 1)))  # screen below at depth 2 is MENU (1)
        self.w16(0x13983, 0x56)
        self.w8(0xCE9, 0x1D)
        self.w8(0x139D7, 2)
        self.tick()
        self.release()     # UI_OPEN holds the control latch until release
        self.page()

    def enter_side(self, band: int) -> None:
        """Enter the native dual-watch APRS side on `band` (0=A, 1=B)."""
        assert band in (0, 1)
        self.set_dualwatch(True)
        self.set_channel(band, 144390000)
        self.set_tx_band(band)
        self.set_focus(band)
        self.tick()
        self.lib.eui_native_press(band)
        self.tick()
        self.tick()

    def stock_pop(self) -> None:
        """Model the stock key handler popping the current screen."""
        self.lib.eui_stock_pop()

    def open_modchip(self, head: bytes = b"130000", now_ms: int = 10000) -> None:
        """Model MENU > Modchip: stock pushed screen 0x24 at depth 2."""
        self.reset()
        self.set_head(head)
        self.set_clock(now_ms, 0, 0, 0)
        self.write(0x1398B, bytes((0, 1)))
        self.w16(0x13983, MODCHIP_SCREEN)
        self.w8(0xCE9, 0x1D)
        self.w8(0x139D7, 2)
        self.tick()
        self.release()
        self.page()

    # --- state accessors used alongside rendered assertions ---------------
    @property
    def owned(self) -> bool:
        return bool(self.lib.eui_state_owned())

    @property
    def editor_page(self) -> int:
        return int(self.lib.eui_editor_page())

    @property
    def editor_selected(self) -> int:
        return int(self.lib.eui_editor_selected())

    @property
    def owner(self) -> int:
        return int(self.lib.eui_owner())

    @property
    def channel(self) -> int:
        return int(self.lib.eui_channel())

    @property
    def badge(self) -> str:
        return chr(self.lib.eui_badge())

    @property
    def pushes(self) -> int:
        return int(self.lib.eui_pushes())

    @property
    def pops(self) -> int:
        return int(self.lib.eui_pops())

    def settings_interval(self, draft: bool = False) -> int:
        return int(self.lib.eui_settings_interval(1 if draft else 0))

    def modchip_request(self) -> int:
        return int(self.lib.eui_modchip_request_value())

    def work(self, band: int) -> int:
        return self.r32(A_WORK if band == 0 else B_WORK)
