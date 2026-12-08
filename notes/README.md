# Technical notes

Start with [STATUS](STATUS.md), [ROADMAP](ROADMAP.md) and the
[architecture/RAM map](../OVERVIEW.md). Build, operation and publication guides
are in [docs](../README.md#start-here). Firmware stays C/RX assembly.

The notes were consolidated from 65 files into 25. Superseded plans, session
transcripts and repeated build receipts were removed; unique architecture,
protocol and storage tables remain. Older text is recoverable from Git, not
another archive directory: for example `git show 7a60f6d:notes/PROGRESS.md`.
That commit belongs to the clean published source history. Do not push the
separate local research archive, which contains excluded vendor captures.

## Current implementation

- [Native MAIN updates and RAM UI](PLATFORM-UPDATES.md)

| Note | Purpose |
|---|---|
| [STATUS](STATUS.md) | Current build, actual evidence and acceptance limits |
| [ROADMAP](ROADMAP.md) | Single todo/nice-to-have list |
| [APRS readiness](APRS-READINESS.md) | Component/check entry point |
| [Service](APRS-SERVICE.md) | Clock, coordinator, pending beacon, status ABI |
| [Transmit](APRS-TX.md) | Packet/refill path, stock routing, ABI and pitfalls |
| [Receive](APRS-RX.md) | ADC/DMA tap, demodulator and measured optimization |
| [ACARS](ACARS.md) | Airband ACARS decoder, head page and laptop-fed demo |
| [GPS](GPS-LIVE.md) | Live source/validity/cache contract and position policy |
| [APRS UI](APRS-UI.md) | Layout, entry/actions, ownership and diagnostics |
| [Debug](DEBUG-CHANNEL.md) | Serial protocol, module boundaries and recovery |
| [QoL comparison](APRS-QOL-COMPARISON.md) | Manufacturer sources behind priorities |
| [Platform direction](PLAN-B.md) | Stable principles; not a second roadmap |

## Reference findings

These are image-specific static/live research findings, not current operating
instructions or hardware authorization. Their old measured values describe
those experiments; current limits and acceptance always come from STATUS.

| Note | Purpose |
|---|---|
| [MAIN architecture](FIRMWARE-ARCH.md) | Import, peripherals, pins, tasks and timing |
| [Target code](TARGET-CODE.md) | Caves, word order, calling conventions and linker constraints |
| [Hardware](HARDWARE.md) | Device inventory and interfaces |
| [Debug pads](DEBUG-PORT-HW.md) | CP317..327 map and unqualified access options |
| [Boot/recovery](BOOT-BLOCK.md) | Protected MAIN boot, restore evidence and failed guard |
| [Container](CONTAINER.md) | E8 image layout and transform |
| [Wire protocol](PROTOCOL.md) | Framing/escaping/loader/application exchanges |
| [Install semantics](INSTALL-PATH.md) | Identity/selection/ACK rules and stock restore |
| [Patcher](PATCHER.md) | Manifest roles, validation and active entry point |
| [MAIN/head link](MAIN-LINK.md) | Framing, shared store, inbound field map |
| [Head UI](HEAD-UI.md) | Menus/labels, rendering limits and recovery gate |
| [Settings](SETTINGS-STORAGE.md) | Stock EEPROM/defaults map; APRS storage not implemented |
| [SD/FAT](SD-FAT.md) | Task-owned asynchronous file jobs and field evidence |
