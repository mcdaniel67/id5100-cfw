# Technical notes

Start with [ROADMAP](ROADMAP.md) and the
[architecture map](../OVERVIEW.md). Build, install and development guides are in
[docs](../README.md#start-here). One topic per note; update facts in place.
Older text is in Git history, not an archive folder.

## Components

| Component | Note | Still to qualify on hardware |
|---|---|---|
| APRS displays | [Radio pages](DRIVING-PAGES.md) | Dial and touch, passive scan observations, weather and activity |
| Service, clock, pending beacon, status ABI | [APRS-SERVICE](APRS-SERVICE.md) | Voice, mode and overload matrix; dead-man bench test |
| Transmit path and ABI | [APRS-TX](APRS-TX.md) | Repeatable per-build RF receipts |
| Receive tap and demodulator | [APRS-RX](APRS-RX.md) | Sustained mixed voice/TX/RX load |
| Measured GPS | [GPS-LIVE](GPS-LIVE.md) | Loss/recovery and recorded driving receipts |
| Side ownership, knob, temporary FM and channel banks | [APRS-DIAL](APRS-DIAL.md) | A/B dial ownership, restoration and menus on both sides |
| Screens, controls, Last Heard, module ABI | [APRS-UI](APRS-UI.md) | TX-time screen transition; range/bearing |
| Settings journal and stock EEPROM map | [SETTINGS-STORAGE](SETTINGS-STORAGE.md) | Other fields, corruption, interrupted writes |
| Debug link and recovery | [DEBUG-CHANNEL](DEBUG-CHANNEL.md) | Cable/disconnect soak |
| Updater, native installer | [UPDATER](UPDATER.md) | Native stock restore; interrupted native write |
| MAIN boot block and recovery | [BOOT-BLOCK](BOOT-BLOCK.md) | Boot-mode (pad) recovery unproven |
| Head rendering and recovery | [HEAD-UI](HEAD-UI.md) | Debug-board under-reset attach and repeatable head restore |
| APRS in the stock MENU | [MENU-NATIVE](MENU-NATIVE.md) | Live menu walk on a radio with working MENU/touch |

Development order: host tests and read-only inspection first; RAM modules
where their interface suffices ([DEVELOPMENT](../docs/DEVELOPMENT.md)); then a
full candidate per [BUILD](../docs/BUILD.md); the owner flashes; read
identity and disarmed state; only then an owner-authorized dummy-load burst
with independent decode, followed by the [roadmap](ROADMAP.md) matrix, soak
and recorded driving receipts.

## Reference findings

Image-specific static and live research. These are not operating
instructions or hardware authorization; open checks are in the roadmap.

| Note | Contents |
|---|---|
| [FIRMWARE-ARCH](FIRMWARE-ARCH.md) | Ghidra import, peripherals, pins, tasks, TX/GPS/PTT traces |
| [TARGET-CODE](TARGET-CODE.md) | Caves, word order, calling conventions, linker constraints |
| [Companion setup](../docs/COMPANION.md) | Companion and standalone profiles, wiring, XIAO, grants, measurements |
| [ID5100RX](../hardware/xiao-kiss/README.md) | XIAO app: BLE KISS, Wi-Fi page, OTA, trust boundary |
| [HARDWARE](HARDWARE.md) | CPU and part inventory, MAIN debug pads (CP317–CP327), [XIAO ESP32-C5 wired test](HARDWARE.md#xiao-esp32-c5-wired-test) |
| [Research tools](../research/README.md) | Ghidra and static-analysis scripts behind these findings |
| [MODCHIP-PLAN](MODCHIP-PLAN.md) | Standalone and companion releases, RAM budget, switched power and USB service |
| [LINK](LINK.md) | MAIN to XIAO SCI4 link: framing, mirror, the link module's generations, boot-loaded link, remote input |
| [PATCHER](PATCHER.md) | Manifest roles, validation, active entry point |
| [MAIN-LINK](MAIN-LINK.md) | MAIN↔head framing, shared store, inbound field map |
| [SD-FAT](SD-FAT.md) | Task-owned asynchronous file jobs |
