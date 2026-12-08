# ID-5100 CFW


# Human Note

This is still what I'd consider beta software. I have a nice UI for APRS and send/recv working. I've had it tested on a dummy load and on my shack bench and it worked quite well.

I'm debating about what other features would be nice to open up. I'm thinking some sort of ESP32 based bluetooth chip could open some interesting possibilities?

> **Warning:** this is experimental firmware. A bad flash or interrupted write
> can leave the radio unusable until recovered. Before installing, keep the
> official updater, know how to enter QUICK update mode, and read the
> [recovery section](docs/INSTALL.md#stock-restore-and-limits). The head
> (CONTROLLER) has no qualified recovery path.

# And now for our feature presentation...

Native analog APRS for the Icom ID-5100, using Icom's firmware as the driver
layer and adding our own behavior on MAIN. This is independent experimental
firmware research, not an Icom product.

**The radio sends its measured GPS position over RF to APRS-IS and receives
APRS without an external TNC.** The owner’s bench radio is running **MAIN
1.58-E00 and CONTROLLER 1.25-000**, with an APRS entry on the home screen
and a dedicated APRS layout.

This repository contains original source, patch descriptions, tests and research
notes. **Bring your own official E8 updater EXE** as the source of stock bytes;
it is unpacked, never run. Install with the native Linux installer, no Wine.
No Icom updater, firmware image, raw updater capture or personal radio dump is
distributed here.

## What works

- 1200-baud analog APRS TX/RX on the current fixed 144.390 MHz configuration.
- Live GPS validation; one pending beacon waits for channel clear and builds
  from a fresh position. No backlog burst after a long wait.
- F3's blank last slot opens APRS status. QUICK issues its displayed ARM or
  DISARM action. Back returns through the APRS pages without changing arming.
  The radio boots disarmed.
- Status shows GPS/locator, inhibition reason, next/last local TX, RX counts
  and latest received callsign.
- RX pauses for TX and resumes after release; serial debug, guarded patching
  and a historically demonstrated MAIN stock-restore path support development.

RF-to-APRS-IS delivery was confirmed on 1.42 (`NI7O-9>AP5100` heard by
`W7ACC-10`), with a 1.43 run of 32 local bursts and 447 received frames.
Later builds through 1.58 changed the UI and platform and have bench and
install evidence, not a fresh APRS-IS capture. This is an owner-operated
proof of concept, not general release qualification. [Current status and limits](notes/STATUS.md).

The installed build supports station settings, Beacon Now, and Last Heard.
One interval save has passed a reboot test. MAIN modules share dashboard,
list, detail, and editor layouts with native dial and touch events. Native
Linux updates have installed and verified MAIN and CONTROLLER from the stock
update listener. [Platform validation](docs/PLATFORM-VALIDATION.md)

## Start here

| Need | Read |
|---|---|
| Build locally from an official updater | [Build guide](docs/BUILD.md) |
| Install (native, recommended), operate and restore | [Operator guide](docs/INSTALL.md) |
| Test the native MAIN updater and live UI | [Platform validation](docs/PLATFORM-VALIDATION.md) |
| Contribute or run tests without a radio | [Contributing](CONTRIBUTING.md) |
| Technical addresses, hooks and RAM | [Architecture map](OVERVIEW.md) |
| Current work and nice-to-haves | [Roadmap](notes/ROADMAP.md) |
| Research and implementation evidence | [Notes index](notes/README.md) |
| Current manifest versus regression fixtures | [Patches](patches/README.md) |
| Publish a source-only snapshot | [Publishing](docs/PUBLISHING.md) |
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
