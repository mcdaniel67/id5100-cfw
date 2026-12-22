# Standalone and companion firmware

Design proposal for the ID-5100. [Link protocol](LINK.md) covers the RAM experiment. The hardware
below is a design to qualify, not an installation pinout.

## Preserve the existing radio

Standalone means the existing custom MAIN firmware without a soldered board.
The reference UI uses the previously installed 1.27 controller. Qualify a
stock controller independently before advertising equivalent controls there.
No ESP-IDF, external TNC, phone, account or Wi-Fi should be required.

Keep one development tree with two repeatable release profiles. Make
standalone the default and require an explicit companion build option.
Freeze the 1.83 recovery changes as the baseline before merging messaging.
All MAIN builds share one updater version; the build record tells them apart.
Keep a tested path in both directions, including moving back to standalone
with a board attached. Never save temporary transmit permission.

| Contract | Standalone | Companion |
|---|---|---|
| RF, GPS, native APRS, settings, controls | Shared | Shared and always available |
| SCI4, D6, peer handling | No resident pin setup or polling | Quiet boot and bounded discovery on demand |
| Radio RAM modules | Existing 6 KiB window | Explicit versioned smaller window if needed |
| Missing or incompatible XIAO | No effect | Local radio works, remote requests refused |
| Updates | Existing wired recovery | Wired recovery independent of XIAO and Wi-Fi |

Ship tagged source, build instructions and a compatibility matrix. Keep the
vendor E8 input, generated updaters, credentials and private directories
local. Remove the example identity from live production defaults, require
the operator to configure their own station before enabling RF, and keep
the example as a test fixture. Verify schema migration and downgrade with
saved settings. Run source-only CI for each profile and private clean builds
with independent unpack, hook and protection audits. Bench-test on a truly
unmodified unit with no XIAO, then test a connected unit with the peer
missing, rebooting or on an older protocol. Include stock restore and both
profile transitions.

## Make the radio independent of link timing

MAIN owns real-time work, the radio UI and final authority over every RF
request. The XIAO owns BLE, Wi-Fi, browser history, phone queues and its
own OTA rollback. Use a versioned capability exchange and bounded messages.
Return separate results for acceptance, local completion and peer ACK.
Keep the phone responsible for end-to-end message retries. Never replay a
partly accepted request on boot or reconnect.

Make quiet the default. Persist the link code in flash, never a live module
pointer. Stream new packets when available, poll status only on demand,
and lease the expensive display stream to an active viewer with a timeout.
Prefer structured station and display changes over repeatedly copying the
screen. The current pixel renderer still needs a host with the private
controller image. Start with the proven 9600 link, count drops, latency,
overruns and deadline misses under simultaneous GPS, RX and display load.
Consider faster DMA/DTC transport only after those measurements.

**Memory and updater constraints.** The 1.83 RX region has 56 bytes free.
The present link uses 2,260 bytes including the 1,092-byte display shadow.
A small status-only parser would fit a 2 KiB reservation with 104 bytes to
spare. That estimate excludes messaging. Budget parser, mailboxes, buffers,
alignment and interrupt stack before accepting any new layout. A streaming
encoder and a mode-specific display buffer can reclaim RAM. Never overlay
live message state with display or updater storage. Review whether to keep
full mirroring as an optional diagnostic module.

The proposed 1E000–1E7FF reservation contains the wired entry utility at
1E400–1E513 and the first messaging draft's mailbox at 1E460. Resolve the
overlap before integration. Version ABI bounds, loader, updater, linker
assertions and module checks together. An older host must refuse incompatible
writes. Quiesce SCI4 before entering the updater and test the return to
debug. Check RXI4 and TXI4 DTC ownership as well as IRQ enables.

## Switched power and mechanical design

The [Icom service manual](https://fccid.io/m/c2b41e81921bebb2776d2fa359b7bb670fad7938d57a24548b1d5c6f338abe43.pdf)
shows the voltage diagram on PDF page 16, PCON on page 18 and the MAIN
schematic on page 55. PCON is high for power on. Q301 drives Q302/Q306.
IC313 and IC321 provide 8V and CONT8V. Verify one as a high-impedance
on/off indication, including power save, boot and update modes. PSC controls
5VS in power save. BT_SW follows the Bluetooth option. Neither is a reliable
proxy for front-panel power without measurements.

C1340, IC323 and D333 show a backup path toward IC311, the CPU regulator.
This is an alternative explanation for retention. It does not establish
how long the processor stays powered. Earlier joint power removal is not
proof of a specific D6 leakage path.

Proposed carrier:

- Protected, fused radio input branch to a low-noise, low-standby-current
  5 V converter. A conditioned radio-on sense enables it. Default off on
  an open sense lead. Keep converter switching currents out of signal returns.
  Do not use CP327 or the Bluetooth supply as the XIAO power source.
- Separate USB service power from the converter with reverse-current blocking
  or a physical service disconnect. The [XIAO C5 pin map](https://wiki.seeedstudio.com/xiao_esp32c5_getting_started/)
  labels 5V as VBUS. Verify the actual carrier power path in both directions.
  [Espressif's C5 design guide](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32c5/esp-hardware-design-guidelines-en-master-esp32c5.pdf)
  specifies at least 600 mA for a single 3.3 V chip supply. That is not a
  measured load on this carrier or an available radio rail budget.
- Both UART directions high impedance whenever either endpoint is off or
  resetting. Evaluate a dual-supply buffer such as the
  [TI TXU0202](https://www.ti.com/product/TXU0202) with hardware output
  enable qualified by radio-on and local power good. Verify idle bias on
  both sides, especially the current open-drain D6. Ioff alone does not
  cover a partially powered rail. Block unsolicited boot output.
- Keyed, strain-relieved connector to a removable exterior XIAO pod.
  Expose USB-C and BOOT/RESET for service. Leave the antenna clear of
  metal, fan and cables. Normal operation needs only radio power. USB service
  is an explicit exception and must never keep MAIN alive.

Before choosing a tap, measure the sense signal with DC present and the
front panel off, on, in power save, during restart and in QUICK. Compare
stock and modified off current. Test radio-only, USB-only, both, neither
and power transitions. Check for unintended rail voltage on both boards,
Wi-Fi current peaks, brownouts, OTA interruption and rollback, thermal rise,
audio noise and receiver sensitivity with the case closed. For the noise
test vary the programming cable, UART traffic and Wi-Fi separately.
