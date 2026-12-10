# ID-5100 CFW


# Human Note

This is still what I'd consider beta software. I have a nice UI for APRS and send/recv working. I've had it tested on a dummy load and on my shack bench and it worked quite well.

I'm debating about what other features would be nice to open up. I'm thinking some sort of ESP32 based bluetooth chip could open some interesting possibilities?

> Back up your codeplug and keep the official updater before you flash. The
> official updater restored MAIN after an interrupted write on the bench.
> Recovery for the head (CONTROLLER) still needs a bench test. See the
> [recovery instructions](docs/INSTALL.md#stock-restore-and-limits).

# And now for our feature presentation...

Native analog APRS for the Icom ID-5100, using Icom's firmware as the driver
layer and adding our own behavior on MAIN. This is independent experimental
firmware research, not an Icom product.

The radio beacons its GPS position and decodes received APRS packets without
an external TNC.

This repository contains original source, patch descriptions, tests and research
notes. **Bring your own official E8 updater EXE** as the source of stock bytes;
it is unpacked, never run. Install with the native Linux installer, no Wine.
No Icom updater, firmware image, raw updater capture or personal radio dump is
distributed here.

## Demo

Recorded on the bench with MAIN 1.68-E00 and head 1.27-000.

**APRS on the home screen, Last Heard and station detail**

![APRS side, Last Heard and station detail](notes/assets/aprs-side.gif)

**Station settings under MENU > APRS**

![MENU > APRS and station settings](notes/assets/aprs-menu.gif)

**Version and About screens**

![Version page and About](notes/assets/aprs-about.gif)

## What works

- 1200-baud APRS TX and RX on 144.390 MHz (RX on VFO A), no external TNC.
- Beacons from live GPS: one pending beacon waits for a clear channel and is
  built from a fresh fix, with no backlog after a long wait. Voice PTT wins.
- F3 opens APRS: Last Heard (12 stations with range and bearing) beside an
  AUTO latch button and a BEACON button; Menu opens Settings (callsign,
  path, symbol, comment, interval, TX band, miles/km; saved to private data
  flash) and Status details. Boot is disarmed.
- The dual-watch home screen can show APRS on one side. APRS pages use the
  stock right-side controls.
- MENU > APRS opens Settings directly.
- Native Linux installer for MAIN and the head; RAM modules for UI work
  without reflashing; serial debug link.

RF-to-APRS-IS delivery was confirmed on 1.42 (`NI7O-9>AP5100` heard by
`W7ACC-10`). Later builds have bench and install evidence but no fresh
APRS-IS capture. This is an owner-operated proof of concept, not general
release qualification: [status and limits](notes/STATUS.md).

## Start here

| Need | Read |
|---|---|
| Build locally from an official updater | [Build guide](docs/BUILD.md) |
| Install (native, recommended), operate and restore | [Operator guide](docs/INSTALL.md) |
| Iterate with RAM modules and host previews | [Development](docs/DEVELOPMENT.md) |
| Contribute or run tests without a radio | [Contributing](CONTRIBUTING.md) |
| Technical addresses, hooks and RAM | [Architecture map](OVERVIEW.md) |
| Current work and nice-to-haves | [Roadmap](notes/ROADMAP.md) |
| ESP32 Bluetooth board for the UT-133 socket (design conjecture) | [UT-133 replacement](hardware/ut133-esp32/README.md) |
| Research and implementation evidence | [Notes index](notes/README.md) |
| Current manifest versus regression fixtures | [Patches](patches/README.md) |
| Push rules for this public repo | [Publishing](docs/PUBLISHING.md) |
| Agent entry point | [AGENTS.md](AGENTS.md) |

## Before using another radio

The build is an experimental bench firmware. Configure and verify your
station settings before enabling TX. The current build uses 144.390 MHz
and receives APRS on VFO A. [Build guide](docs/BUILD.md)

The native updater uses the stock boot protocol. Physical QUICK entry and
MAIN recovery have hardware evidence. Independent head recovery and a full
daily-driver qualification remain open. Preserve the protected boot and
descriptor ranges and stock EEPROM. [Operator guide](docs/INSTALL.md)

## License

Original project code and documentation are provided under the [MIT license](LICENSE).
Icom firmware, updater binaries and owner-supplied private inputs are excluded
and are not licensed by this project.
