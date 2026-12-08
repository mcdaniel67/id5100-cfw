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

## Writing a module

Fill a `struct ui_frame` with `ui_dashboard`, `ui_list`, `ui_detail` or
`ui_editor`, then publish it with `ui_text_page`. The resident RMU1 interface
delivers the same input events to every module. ACARS (`target/modules/acars`,
`acarsrx`) is a worked example with a host decoder and laptop feed; see
[ACARS](../notes/ACARS.md).
