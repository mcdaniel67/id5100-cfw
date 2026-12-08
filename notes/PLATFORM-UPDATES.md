# Native MAIN updates and RAM UI

Operator checks and commands: [platform validation](../docs/PLATFORM-VALIDATION.md).
The physical QUICK listener reported 1.54-E00, 1.01-E00, 1.21-000 and
1.14-000 in M/S/F/D order, then a normal power cycle restored NI7O3.
Stock MAIN overwrite from the resident recovery server has separate earlier
hardware proof. Native programming of the candidate is a bench qualification.

## Native MAIN transfer

- `tools/update_main.py` loads the E8 EXE through the existing patcher. It
  pins the loader and all other CPU images against official E8, checks MAIN
  tail from FFFFBF00 onward and checks the boot handshake strings. In live
  dry run and write, one serial lock covers the identity probe and any MAIN
  selection. Equal MAIN version is a no-op for planning. The four exact
  resident placeholders select MAIN for recovery; an incomplete placeholder
  identity fails validation. RTS/DTR stay asserted through the reset wait.
- The existing codec reproduces the stock 953,985-byte captured application
  stream, including comparator frames and the restart query. Native write
  sends the MAIN handshake and the entire chain-encoded stock loader, then
  waits for AA after preprocessing. The device emits no intermediate
  loader-byte echoes. The earlier PTY capture's echoes were harness input.
  Word-swapped MAIN disassembly at FFFFC56C..FFFFC590 and FFFFC282 confirms
  that the receive-and-decode loop writes only its RAM destination. It sends non-erased bulk blocks in ascending
  order through FFFFBF00 and checks raw FB for each. It also waits for
  FB after the closing 16-bit sum. FA, a wrong reply or timeout halts the
  sequence. There is no frame retry, automatic next CPU, or finish after a
  rejected sum. The finish has no ACK. After the loader resets, query for identity. If it
  reports the exact candidate and stock companion versions in the app
  listener, send wake-mode-off and expect AA. If it has already returned to
  normal mode, verify there with the debug link. Reboot readback compares
  the actual bytes.
- Boot static trace: FFFFC463 copies FFFFE0D0..FFFFE35B to RAM 0 and copies
  24 twelve-byte flash descriptors from FFFFC044 to RAM 0x78C. At FFFFC5DE,
  `bsr.a 0x228` reaches relocated FFFFE2F8 with tag 0, before the loader ACK.
  Tag 0 covers FFF00000..FFFFBFFF. The erase walks high to low, so the
  signature block is in the first erased block and the last programmed
  256-byte frame. The resident blocks FFFFC000..FFFFFFFF are tagged 1.
- Loader dispatcher RAM 0x359 routes command 00 straight to programming
  and immediate 256-byte readback. It returns FB or FA and has no dependency
  on having received address comparisons. Command 08 compares boot bytes in
  RAM handler 0x40C and latches any mismatch. On the final address, a latch
  branches through RAM 0. This is the relocated **tag 1 erase stub** from
  FFFFE0D0, so presenting mismatched boot bytes can erase the resident
  recovery blocks. Native write excludes command 08 entirely. The closing
  sum still covers all 1 MiB, including untouched boot blocks. The release
  audit and normal-mode readback provide independent byte comparisons. A live
  read covered all 16,640 protected bytes on 1.54 and matched pinned E8.
- The checksum is additive. Hardware acceptance requires readback after
  reboot. Simulated ACK/NAK tests exercise order, loader chaining, payload,
  checksum and early termination. The first native write, actual loader ACK
  timing and interruption recovery on the native path remain hardware tests.

## Getting past the physical QUICK gesture

Runtime UI updates use RAM. For a MAIN flash, the native host can enter
the stock listener without a panel gesture. The no-transfer round trip
was exercised on 1.54 from normal operation, through the genuine QUICK
identity and AA wake-off, and back to NI7O3.

The startup gate at FFF62EC3 accepts QUICK via FFF2608F or the stock watchdog
request when 8802B bit 7 is set and 8C289 is zero. Startup can also divert
based on 12036/12037. QUICK itself checks four voltage/knob bytes in the
range 0x1C..0x3A and the QUICK key code. A normal radio reported 8802B=DF,
8C289=02 and link pair 00:03. On entry, FFF62F40 clears reset status and
FFF62F45 stores 02 at 8C289. Use the word-swapped RX listing for these
writes; the first-pass decompilation misidentified the values.

At the end of a stock update, the RAM loader clears 8C289 and issues the
watchdog reset sequence. The app listener's FFFCD414 jump table maps
34 84 04 to FFF03F8E (identity) and 34 84 05 to FFF04020 (AA, about 2 s,
then watchdog reset with 8C289 left at 02). The signature-missing resident
server recognizes 04 and 00, with physical power cycle for exit.

The host stages `update-entry.bin` at 1E400, verifies it byte-for-byte and
calls it once through the existing debug link. It checks the runner, saved
settings state, stock voice/TX and link state before writing the stock
one-shot flag and executing the watchdog reset. The host keeps the serial
lock, changes baud and verifies the expected identity. This uses the normal
stock update startup sequence rather than calling the startup listener in a
running foreground task. It needs an idle radio and an unloaded RAM module.

The proved remote round trip sent identity and wake-off only. Native flash
transfer and interruption recovery still need qualification. Normal-mode
code-flash programming remains a separate RAM-resident experiment.

## UI module ABI 1

NI7O4 retains the NI7O3 RAM map and the 16-byte RMOD page/tick ABI. RMU1 is a
separate 20-byte header with required paint and input callbacks and zero
tick slot. The loader validates callbacks against the uploaded image before
publishing it. Resident code checks module bounds and ABI before dispatch.
A module is trusted RX code, so the contract limits the resident interface
rather than sandboxing the executable.

The resident checked F3 slot, Version page ID/class, exact owned stack depth,
and rendered marker are required for module input. Stock key mapping runs
first. The module sees previous, next, select and back, with signed dial
motion converted to direction plus step count. Held keys do not repeat.
A stock overlay suspends module paint and input. A request for service status
returns the resident foreground pass counter only. Output, settings and RF
remain with the existing resident service.

`target/ui/layout.c` builds a transport-independent fixed text frame for
dashboard, scrollable list, detail and editor. The Version adapter copies rows
into 9+7×26, with the resident transport owning row 1. The host preview and
the RX demo use the same rendering and state reducer. A RAM-only smoke
call ran this reducer and renderer on the 1.54 RX610 and verified navigation,
status formatting, range clamp and editor cancel. The new key dispatcher and
screen ownership have host tests. The native readback compared 33,280 bytes
on 1.54, including all stock-different blocks. Physical rendering and input of 1.55
await the base install. A dedicated screen is gated by
[CONTROLLER recovery](HEAD-UI.md).
