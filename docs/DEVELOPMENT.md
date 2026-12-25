# Development without reflashing

RAM modules and host previews let UI and service work iterate without a
flash cycle. Building: [BUILD](BUILD.md). Installing: [INSTALL](INSTALL.md).
The module ABI is in [APRS-UI](../notes/APRS-UI.md#rmu1-module-abi).

RAM modules cannot replace the permanent ISR, runner or input hook. A change
to those needs a flashed build.

## Load a module

The radio must be running an integrated build (debug reply `pNI7O4`). Leave it
at Home, disarmed.

```sh
make -C target/modules                       # builds target/modules/build/*.bin
python3 tools/dbg.py load target/modules/build/ui-demo.bin
```

Open F3 → APRS. The demo replaces the APRS pages: QUICK opens its tools list,
dial or Up/Down moves, Back returns. Unload to get the normal APRS pages back
with no reboot. A restart also clears the module pointer.

```sh
python3 tools/dbg.py unload
```

Unload before any remote update entry. `tools/dbg.py` also provides `ping`,
`peek`, `dump`, `snap`, `watch` and `tick`; see
[DEBUG-CHANNEL](../notes/DEBUG-CHANNEL.md). Set `ID5100_PORT` or pass `--port`
if the RTS05 cable is not detected.

## Host preview

The preview runs the same layout and input code as the radio build. Give it
a button sequence:

```sh
make -C target/ui preview
work/ui-check/preview
work/ui-check/preview quick down quick up
```

To check how the packaged head paints a page, send the preview's wire bytes
through the head image in the emulator (needs the head build and the
`work/venv` Unicorn environment):

```sh
work/ui-check/preview --wire quick > work/demo-list.wire
work/venv/bin/python tools/headsim/head_panel_drill.py <candidate-head.bin> \
    work/demo-list.wire work/demo-list.pbm
```

## Simulated UI end-to-end tests

The UI suite runs MAIN's host-buildable UI code against the real head image
in Unicorn and asserts on decoded pixels, so the head startup identity gates,
the draw-list executor and the panel/editor pages are exercised together.

```sh
work/venv/bin/python -m unittest tests.test_ui_e2e -v
```

It skips cleanly when `cc`, Unicorn (the `work/venv` environment), the
extracted stock head `extracted/5100_fu_release_e8.exe` or the Arm GNU tools
are absent. At test setup it builds a head 1.30 image
(`--adl --menu-slots --fb`) with `tools/controller/build_aprs_head.py` into
`work/ui-e2e/`; set `ID5100_HEAD_IMAGE=<candidate-head.bin>` to use an
existing image instead. The head image supplies the stock font tables at test
time; no glyph bitmaps are committed. `tools/headsim/screen.py` is the Tier 1
screen reader: decode text at any `(x, y, font)` from a 320x128 framebuffer,
plus structured readers for panel list/detail/editor pages, main-page buttons
and focus rings, dual-watch home sides/soft keys, the stock top MENU and the
radar page.

Tier 2 (`tools/headsim/main_ui.py` + `main_ui_engine.c`) compiles
`target/ui/aprs_target.c` with `APRS_UI_HOST_TEST` into a fresh temporary
shared library on every run (and `adl_preview` likewise), so edits to any
included `.c`/header always rebuild; a harness test checks that an included
`aprs_target.c` edit changes the built library. Fixtures live in the fake
128 KB RAM; keys, dials,
ticks, `aprs_ui_page` and top-MENU page builds run the same code as the radio.
The resulting display block is published through `tools/headsim/live.py`'s
`Renderer` and read back with `screen.py`. Scenarios cover the head identity
matrix (1.21/1.25/1.26/1.27/1.28/1.30/1.31 and a malformed identity), the APRS
home side on A and B, channel cycling, Last Heard/list/detail, Radar, MENU >
APRS settings edit/cancel/Apply and stock distance units, MENU > Modchip with
and without a connected XIAO, and the AUTO/BEACON button states/focus. They
assert rendered text, inverted focus rows and button state; the TX command
byte is checked to remain clear and no transmit path is executed.

To add a scenario, add a method to `SimulatedE2ETests`: reset the fixture
(`MainUI.reset` / `open_view` / `open_from_menu` / `open_modchip`), drive
`key`/`action`/`release`/`tick`/`dial_*`, call `page()`, render `ui.block()`
with `render_screen()` and assert on `panel()`, `text()`, `buttons()`, `home()`,
`radar()` or `menu()`. Prefer decoded-screen assertions over new RAM-offset
assertions; host state accessors exist only for checks the screen cannot show.

## Writing a module

Fill a `struct ui_frame` with `ui_dashboard`, `ui_list`, `ui_detail` or
`ui_editor`, then publish it with `ui_text_page`. The resident RMU1 interface
delivers the same input events to every module.
