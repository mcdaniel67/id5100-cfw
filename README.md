# ID-5100 CFW

[Development map](docs/LAYOUT.md) · [Android and Android Auto](android/README.md) · [ESP32-C5](hardware/xiao-kiss/README.md)

Run `make help` at this repository root. Open `android/` in Android Studio.

Experimental firmware for the Icom ID-5100. It adds APRS with no external TNC, and, with
a small Wi-Fi/Bluetooth board inside, control from a phone. Icom's own firmware keeps
running the radio hardware.

**[Build](docs/BUILD.md)** · **[Install](docs/INSTALL.md)** · **[Phone companion](docs/COMPANION.md)** · [Demo](#demo) · [Roadmap](notes/ROADMAP.md)

> Back up your codeplug and keep the official updater before you flash. The official
> updater has restored MAIN on the bench. Try new head (front panel)
> builds only with a spare head. See [recovery](docs/INSTALL.md#stock-restore-and-limits).

No Icom firmware is included. The build takes stock bytes from **your own official E8 updater
EXE**, without running it.

## Two build profiles

| Profile | Hardware | What you get |
|---|---|---|
| **Standalone** | None | APRS on the radio itself. |
| **Companion** (`--companion`), the primary path | A XIAO ESP32-C5 on three wires to the MAIN board | The same, plus the phone page, APRSdroid over Bluetooth and ship reports. |

## Features

**On the radio**
- 1200-baud APRS transmit and receive on 144.390 MHz, on either side of dual watch:
  **F-3 → APRS**. That side's dial picks the channel; press APRS again to return to where you were.
- Position beacons from live GPS, by hand or on a timer (AUTO). A beacon waits for a clear
  channel, and voice PTT wins. AUTO is always off after power-up.
- Last Heard with range and bearing, station details, Radar, received messages, weather.
- MENU > APRS for callsign, path, symbol, comment and interval, saved in the radio. Nothing
  transmits until you set a callsign.

**With the companion**
- **Phone page:** tune both sides, pick and edit memories, back them up, change display and
  sound settings. No PTT.
- APRS map and heard list, and a Ships tab for AIS.
- **APRSdroid** over Bluetooth, receiving always and transmitting only when switched on at the radio.

### Bench options

- [Custom F-list](notes/APRS-UI.md#multiple-swaps) starts with APRS in F-1
  position 3 and MW in F-3 position 5. Use **Swap keys** to change assignments.
  Standard builds keep APRS in F-3 position 5.
- [DMR receive](notes/DMR.md) records short discriminator clips on side A.
  A computer checks for group call IDs. Capture and return to APRS worked on
  hardware. Caller identification has been verified with synthetic signals only.
  There is no DMR speaker audio or live call display.

**Experimental:** 9600-baud APRS receive and AIS ships. One position packet is confirmed heard by an independent
internet gateway, and the owner has driven with it for days. The full
[release checks](notes/ROADMAP.md#release-checks) are still open.

## Demo

These simulated screens use synthetic stations. The host preview sends MAIN
display blocks through the head firmware in Unicorn. The unpopulated stock
fields are outside the APRS preview.

**APRS on either side of dual watch and a beacon heard by a digipeater**

![APRS on the home screen](notes/assets/aprs-side.gif)

**Last Heard, station settings and callsign editing**

![APRS settings and callsign editor](notes/assets/aprs-menu.gif)

## Start here

| Need | Read |
|---|---|
| Build from an official updater | [Build](docs/BUILD.md) |
| Install, operate, restore | [Install](docs/INSTALL.md) |
| Add the XIAO and use the phone page | [Companion](docs/COMPANION.md) |
| What is unfinished or unproven | [Roadmap](notes/ROADMAP.md) |
| Try changes without flashing | [Development](docs/DEVELOPMENT.md) |
| Contribute, or run the tests without a radio | [Contributing](CONTRIBUTING.md) |
| Addresses, hooks and RAM | [Architecture map](OVERVIEW.md) |
| Evidence behind each part | [Notes](notes/README.md) |
| Reverse-engineering scripts | [Research](research/README.md) |
| A board for the UT-133 socket (idea only) | [UT-133 replacement](hardware/ut133-esp32/README.md) |

## Original project note (December 2026)

This is still what I'd consider beta software. I have a nice UI for APRS and send/recv working. I've had it tested on a dummy load and on my shack bench and it worked quite well.

I'm debating about what other features would be nice to open up. I'm thinking some sort of ESP32 based bluetooth chip could open some interesting possibilities?

## License

Original project code and documentation are provided under the [MIT license](LICENSE).
Icom firmware, updater binaries and owner-supplied private inputs are excluded
and are not licensed by this project.
