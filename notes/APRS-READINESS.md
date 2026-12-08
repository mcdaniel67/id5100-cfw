# APRS readiness and entry point

Read [OVERVIEW.md](../OVERVIEW.md) first. [STATUS.md](STATUS.md) owns the
current checkpoint; [ROADMAP.md](ROADMAP.md) owns the work order. This page
maps components to evidence and gives the validation order.

| Component | Contract/evidence | Remaining qualification |
|---|---|---|
| Integrated service/clock/RX handoff | [service](APRS-SERVICE.md) | Full voice/mode/overload matrix |
| Measured GPS | [GPS adapter](GPS-LIVE.md) | Loss/recovery and driving |
| AX.25/Bell 202 TX | [packet](APRS-TX.md), [runner](APRS-SERVICE.md) | Repeatable per-build RF receipts |
| RX | [receiver and optimization](APRS-RX.md) | Sustained mixed voice/TX/RX load |
| Native entry/QUICK/display | [controls and UI](APRS-UI.md) | Exact TX-time screen transition |
| Debug recovery | [robustness](DEBUG-CHANNEL.md) | Cable/disconnect soak |
| MAIN install/restore | [install](INSTALL-PATH.md), [boot](BOOT-BLOCK.md) | Current drill owner-deferred |
| Settings storage | [storage map](SETTINGS-STORAGE.md) | 1.50 Save and reboot validation |
| Head rendering/recovery | [head/rendering boundary](HEAD-UI.md) | Recovery before any head patch |

## Development order

1. Start with source-only host tests and read-only inspection. Do not open the
   serial port just to orient. Use isolated `BUILD=` directories for parallel
   experiments; one driver owns a radio/updater at a time.
2. Use RAM page/tick modules where their interface suffices. They do not replace
   the permanent runner, ISR vector or input hook; say when a flash is required.
3. Follow the [build guide](../docs/BUILD.md): platform/module/service checks,
   Python suite, clean target rebuild, independent unpack/diff, hook/API/actual
   UI-revision verification, MAIN selection and distinct install trigger.
4. Owner performs the flash. Read identity and state; verify disarmed boot,
   native entry/QUICK/Back, GPS and RX without initiating RF yourself.
5. Owner-authorized dummy-load burst, independent decode, cleanup/RX resume;
   then the [daily-use matrix](ROADMAP.md), soak and driving.

Source-only CI needs neither vendor images nor a radio. Some tests explicitly
skip without local prerequisites. Earlier raw captures/dumps are private under
`work/`; references to them in evidence notes are receipts, not shipped inputs.
