# MAIN platform validation

The owner’s radio is running MAIN **1.58-E00** and CONTROLLER **1.25-000**.
See the [current paired build](#confirmation-key-bench-build) for its
native update order, rollback and panel checks.

1.54-E00 returned all four expected versions in physical QUICK mode and
returned to the normal 9600-baud debug link on reboot. The staged 1.55-E00
build adds the RAM input and status-request interface. Its updater contains
stock companion images and the original MAIN recovery blocks. Keep the
1.54 updater as the immediate rollback.

## Verify the release and rollback

From the repository root, check the updater, RAM modules and rollback against
the staged receipt. With the recorded 1.54 identity, the offline plan must
report `selected: MAIN`, `candidate_main: 1.55-E00` and zero protected blocks
sent. With MAIN already at 1.55, the plan should report `selected: null`.

```sh
release=work/releases/platform-1.55
candidate="$release/platform-integrated-1.55.exe"
sha256sum -c "$release/SHA256SUMS"
expected=$(awk -v name="$candidate" '$2 == name {print $1}' "$release/SHA256SUMS")
python3 tools/update_main.py dry-run "$candidate" --expect-sha256 "$expected" \
    --identity 1.54-E00,1.01-E00,1.21-000,1.14-000
```

## One install

Leave the radio at Home with stable power, the dummy load connected and
APRS disarmed. For the first native install, use the staged RAM entry
utility. It has already passed an identity-only entry and return on 1.54.
The same command then validates the actual update-mode identity and programs
MAIN. Allow several minutes for the transfer.

```sh
release=work/releases/platform-1.55
candidate="$release/platform-integrated-1.55.exe"
expected=$(awk -v name="$candidate" '$2 == name {print $1}' "$release/SHA256SUMS")
python3 tools/update_main.py write "$candidate" --expect-sha256 "$expected" \
    --enter-with "$release/update-entry.bin"
python3 tools/dbg.py ping
python3 tools/update_main.py readback "$candidate"
```

Expect MAIN 1.54-E00 → 1.55-E00, a single acknowledgment after the loader,
per-frame application acknowledgments, and the closing whole-image sum
accepted. After reset, expect NI7O4 and matching bytes
in every MAIN block that differs from stock, plus reference blocks. Add
`--full` for all 1 MiB. The native procedure passed on the MAIN-only
1.55-E00 → 1.56-E00 bench run, including readback of every changed block
and the boot reference blocks.

To exercise the remote handoff without flashing, run
`python3 tools/update_main.py check-entry "$release/update-entry.bin"`.
If a RAM module is loaded, use `dbg.py unload` before remote entry.
For physical QUICK, `update_main.py dry-run "$candidate"` sends only the
identity query, and `update_main.py write "$candidate"` can use that same
listener. The independent physical QUICK path remains available when the
running app or debug link is unavailable. See [stock recovery](../notes/BOOT-BLOCK.md).

The preserved Wine updater can install the same 1.55 artifact from QUICK
or roll back to 1.54.

```sh
WINEPREFIX="$HOME/.wine-rtsystems" wine work/releases/storage-1.54/platform-integrated-1.54.exe
```

## Swap UI in RAM

```sh
python3 tools/dbg.py load work/releases/platform-1.55/ui-demo.bin
```

At Home select F3 and tap the APRS slot. The stock top title reads **Version**.
**Platform dashboard** identifies the loaded module. QUICK opens the tools
list. Dial or Up/Down moves through the list, QUICK opens the selected item,
and Back returns. In **Service status**, QUICK reads the resident MAIN pass
counter again. In **Preview level**, change the value with either dial or
Up/Down, Back cancels, and QUICK applies for the current RAM session.

The usual APRS screen should reappear after unloading, with no reboot.

```sh
python3 tools/dbg.py unload
```

Confirm stock Version through the regular settings menu still works and
ordinary Back still exits to Home. Module reload clears the demo state.
Restart also clears the active module pointer.

An optional RAM build shows the stock INFORMATION title through the same
entry. It uses the same base and the same layout demo. This title was checked
through the stock head renderer in Unicorn and awaits a panel check.

```sh
make -C target/modules build/ui-info.bin
python3 tools/dbg.py load target/modules/build/ui-info.bin
```

## Host preview

The preview uses the same layout and input C routines as the RAM module.
Give it the button sequence you want to inspect.

```sh
make -C target/ui preview
work/ui-check/preview
work/ui-check/preview quick
work/ui-check/preview quick quick
work/ui-check/preview quick down quick up
```

The preview service counter is a fixture. Physical key and LCD acceptance
for 1.55 is pending.

The [dedicated head prototype and recovery drill](../notes/HEAD-UI.md)
have a separate bench sequence. Both host previews use fixture data.

## APRS head title bench build

This build adds the APRS title to the existing APRS screens. It uses the
stock text painter and the existing dial, Up/Down and QUICK/Back bindings.
The full custom renderer and touch navigation remain in the simulator.

On the spare radio, use the RTS05 cable, a dummy load and stable power.
The same updater contains MAIN `1.56-E00` and CONTROLLER `1.22-000`.
Starting at MAIN `1.55-E00` and stock CONTROLLER `1.21-000`, the updater
selects MAIN first. If it completes with the head still at `1.21-000`,
re-enter QUICK and run the same file again. Then it selects CONTROLLER.
Use the Wine prefix with COM1 mapped to the RTS05 cable.

```sh
release=work/releases/head-title-1.56
sha256sum -c "$release/SHA256SUMS"
WINEPREFIX="$HOME/.wine-rtsystems" wine "$release/platform-head-1.56.exe"
```

With the radio at Home on MAIN 1.56, the RAM entry helper can switch to the
stock update listener and print its identity before Wine opens COM1.

```sh
python3 tools/update_main.py enter work/releases/platform-1.55/update-entry.bin
```

For the native handshake trace, start at Home on MAIN 1.56 with stock head
1.21 and Wine closed. This stops after the loader length echo. Power-cycle
normally afterward to clear the relay. The native writer is opt-in and has
passed the head emulator and installed the title build on the spare. The
first build kept a separate startup version at 1.21. Trust the observed
APRS title for that particular artifact. The separately staged follow-up
also updates the startup version.

```sh
python3 tools/update_head.py work/releases/head-title-1.56/platform-head-1.56.exe \
    --enter-with work/releases/platform-1.55/update-entry.bin
```

On reboot, open Home → F3 → APRS and confirm that the top title reads APRS.
Check Last Heard, Back to Home, and the ordinary Version screen in settings.
The saved `1.55` updater selects MAIN on a fully updated radio. Running it
again with MAIN back at `1.55` selects the stock CONTROLLER. If the head
will no longer answer the updater, recovery requires direct head access.

To reproduce and independently audit the staged build:

```sh
python3 tools/target/build_integrated.py --trigger 1.56-E00 \
    --persistent-settings --aprs-head-title --manifest work/head-release-build/main.toml
python3 tools/target/audit_integrated.py work/patcher/platform-integrated-1.56.exe
python3 tools/controller/build_aprs_head.py work/patcher/platform-integrated-1.56.exe \
    work/head-release-build/main.toml work/releases/head-title-1.56-identity/platform-head-1.56.exe \
    --head-trigger 1.22-000
work/venv/bin/python tools/headsim/head_title_drill.py \
    work/releases/head-title-1.56-identity/candidate-head.bin --expect-version 122000
```

## MAIN UI toolkit panel build

MAIN `1.57-E00` tags its dashboard, list, detail and editor pages. Head
`1.23-000` uses the tags to paint the title strip, selected rows, detail
fields and action footer. The installed 1.56 head build remains the title
bench milestone. The native 1.57 install passed on the spare, with MAIN
readback, the head checksum and a fresh `1.23-000` identity. The new layouts
still need their panel check.

The staged bundle is `work/releases/panel-1.57/`. Check `SHA256SUMS`, then
use the native MAIN writer with `platform-main-1.57.exe`. Verify MAIN before
using the native head writer with `platform-panel-1.57.exe`. With the current
title bench image reporting head 1.21, the combined image selects only
CONTROLLER after MAIN is on 1.57. For head backout, the shipped text-layout
image keeps MAIN on 1.57 and replaces CONTROLLER only. Use
`rollback/platform-title-1.57.exe` with `--from-head 1.23-000`.

Open F3 → APRS and exercise status, Last Heard, a station detail and a settings
editor. Check dial, Up/Down, QUICK, Back and stock Version. Then load the staged
`ui-demo.bin` through the existing RAM module command. It uses the same layout
API and rendering path. Touch remains in the separate emulator prototype.

For host development, call `ui_dashboard`, `ui_list`, `ui_detail` or
`ui_editor` into a `struct ui_frame`, then publish it with `ui_text_page`.
The resident RMU1 interface supplies the same input events to every module.
Compile the demo preview, then send its format-9 bytes through the packaged
head's exact dispatcher. The test also exercises stock fallback.

```sh
make -C target/ui preview
release=work/releases/panel-1.57
work/ui-check/preview --wire quick > "$release/demo-list.wire"
work/venv/bin/python tools/headsim/head_panel_drill.py "$release/candidate-head.bin" \
    "$release/demo-list.wire" "$release/demo-list.pbm"
```

### Head-only Back fix

The head 1.24 bench candidate lives under `work/releases/panel-1.57-rail/`.
MAIN stays at 1.57. From head 1.23, the staged updater selects CONTROLLER
only. The new paint path leaves Icom's right-side Up, Down and Back controls
on the panel. The exact packed image emits the original Back event when
the right-bottom target is pressed in emulation. The physical panel check
is APRS status → Back → Home, then Last Heard → station detail → Back.

The native head writer takes `--from-head 1.23-000` for the update and
`--from-head 1.24-000` for the title-layout rollback. Select the artifact
and its exact digest from `SHA256SUMS`.

### Confirmation key bench build

`work/releases/panel-1.58/` contains MAIN `1.58-E00`, head `1.25-000`, and a
checksum receipt that also pins the previous build. From MAIN 1.57 and head
1.24, install `platform-main-1.58.exe` with the native MAIN writer and
`--from-head 1.24-000`. Verify MAIN readback, then use the native head writer
on `platform-panel-1.58.exe` with `--from-head 1.24-000`. Both writers can use
the staged `update-entry.bin`.

The bench transfer completed for both CPUs. MAIN sampled readback matched
all changed blocks, and the head accepted its checksum and reported 1.25-000
after reboot. The owner confirmed the panel looked smooth.

Test dashboard Menu, OK on a selected station, Apply on an edited settings
field, and the stock Back arrow. Dashboard Menu opens the APRS action list.
Apply keeps the field draft. The existing settings commands still control
when the draft is applied or saved. A read-only station detail uses Back.

To back out both CPUs, install the previous MAIN-only 1.57 artifact with
`--from-head 1.25-000`, then the original head-only 1.24 artifact with
`--from-head 1.25-000`. The stages are verified with the same identity checks.
