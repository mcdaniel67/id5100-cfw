# ID-5100 CFW

The Icom ID-5100 can beacon its GPS position and decode analog APRS packets
without an external TNC. This experimental firmware adds APRS on MAIN and
uses Icom’s existing hardware drivers.

**[Companion setup](docs/COMPANION.md)** · [Demo](#demo) · [Build](docs/BUILD.md) · [Roadmap](notes/ROADMAP.md)

> Back up your codeplug and keep the official updater before you flash. The
> official updater has restored MAIN after an interrupted write on the bench.
> The owner has confirmed a prior head (CONTROLLER) recovery; a repeatable
> bench restore remains unqualified. See the
> [recovery instructions](docs/INSTALL.md#stock-restore-and-limits).

This independent project distributes source, tests and patch descriptions.
The Linux build extracts stock bytes from **your official E8 updater EXE**
without running it. No Icom firmware or updater is included.

## Two build profiles

| Profile | Hardware | What you get |
|---|---|---|
| **Companion (modchip)**, the primary path | A XIAO ESP32-C5 wired to MAIN's SCI4 (three wires) | Everything in standalone, plus received APRS to APRSdroid over BLE KISS, a Wi-Fi map and heard list, a browser mirror of the head with taps and keys during a timed grant, opt-in phone messaging and a MENU > Modchip page. The link loads itself at boot and steps up to 153,600 baud for remote control. |
| **Standalone** | None | The radio's own APRS. SCI4 untouched. |

Both come from one tree; the companion profile is a build flag
(`--link-msg --link-autoload --modchip-menu`, see [Build](docs/BUILD.md)).
XIAO power is the open hardware limit: with the XIAO powered, radio state
survived a DC pull and latched an RX fault, and that path is not yet
understood ([details](docs/COMPANION.md#power-the-alpha-limit)).

## Features

- 1200-baud APRS TX and RX on 144.390 MHz with no external TNC.
- Beacons from live GPS: one pending beacon waits for a clear channel and is
  built from a fresh fix, with no backlog after a long wait. Voice PTT wins.
  Boot is disarmed.
- APRS on either side of dual watch: **F-3 → APRS** on the focused FM side.
  Its dial cycles three channels; press APRS again to return to your
  repeater. [Channel banks](notes/APRS-DIAL.md#optional-channel-bank) compile
  a custom receive list.
- Last Heard (12 stations with range and bearing) with AUTO and BEACON
  buttons, station detail and Radar.
- MENU > APRS: callsign, path, symbol, comment, interval, TX band and
  miles/km, saved to private data flash. The source defaults are the
  placeholder **NOCALL-0** with an empty comment; arm and TX require
  configuring a station in MENU > APRS first.
- Native Linux installer for MAIN and the head, RAM modules for UI work
  without reflashing, and a serial debug link.

RF-to-APRS-IS delivery has been confirmed once (a position packet heard by an
independent APRS-IS gateway). This is an owner-operated proof of concept, not
general release qualification.

## Demo

Pixels from the radio, not a camera. The PC renderer paints MAIN's display
data through the head firmware; `tools/headsim/record.py` samples the
320 × 128 framebuffer at 25 Hz and scales it 3× for the GIFs. The bridge
page clip also clicks the page itself while a clip drives the radio.

**APRS on the home screen, Last Heard and station detail**

![APRS side, Last Heard and station detail](notes/assets/aprs-side.gif)

**The bridge's own page: live map, heard list, raw log and mirrored head**

![XIAO web page with live map, heard list and mirrored head](notes/assets/xiao-page.gif)

**Station settings under MENU > APRS**

![MENU > APRS and station settings](notes/assets/aprs-menu.gif)

**Version and About**

![Version page and About](notes/assets/aprs-about.gif)

**MENU > Modchip: remote control, phone messages and the link**

![MENU > Modchip page](notes/assets/modchip.gif)

## Start here

| Need | Read |
|---|---|
| Set up the XIAO companion (v0.1) | [Companion setup](docs/COMPANION.md) |
| Build locally from an official updater | [Build guide](docs/BUILD.md) |
| Install (native, recommended), operate and restore | [Operator guide](docs/INSTALL.md) |
| Iterate with RAM modules and host previews | [Development](docs/DEVELOPMENT.md) |
| Reverse-engineering scripts | [Research](research/README.md) |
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
station settings in MENU > APRS before enabling TX; the NOCALL-0 and empty
comment defaults are placeholders. The current build uses 144.390 MHz
and receives APRS on VFO A. [Build guide](docs/BUILD.md)

The native updater uses the stock boot protocol. Physical QUICK entry and
MAIN recovery have hardware evidence. The owner has confirmed a prior head
recovery and successful multi-day driving; a repeatable documented head
restore, a logged soak and full daily-driver qualification remain open.
Preserve the protected boot and descriptor ranges and stock EEPROM.
[Operator guide](docs/INSTALL.md)

## Original project note (December 2026)

This is still what I'd consider beta software. I have a nice UI for APRS and send/recv working. I've had it tested on a dummy load and on my shack bench and it worked quite well.

I'm debating about what other features would be nice to open up. I'm thinking some sort of ESP32 based bluetooth chip could open some interesting possibilities?

## License

Original project code and documentation are provided under the [MIT license](LICENSE).
Icom firmware, updater binaries and owner-supplied private inputs are excluded
and are not licensed by this project.
