# Companion setup

A Seeed XIAO ESP32-C5 wired to the MAIN board gives the radio a phone page over Wi-Fi and a
Bluetooth TNC for APRSdroid. MAIN carries the matching link code (`--companion`) and keeps
it quiet until something needs it.

This is alpha hardware for people who already build and flash this firmware. Read
[Power](#power) before wiring one in. Open items: [release checks](../notes/ROADMAP.md#release-checks).

## Who can control the radio

Remote control is off until you turn it on at the radio: MENU > Modchip > Remote control steps
through Off, 30 min and Always. Always holds after power-off.

**While it is on, anyone on that Wi-Fi network or in Bluetooth range can tune the radio and edit
its memories and settings. There is no password.** It suits a home network, not a shared one.

It has no PTT: voice, DTMF and T-CALL keys are refused. Two things can still transmit, both switched on
separately: the Phone TNC, and the radio's own APRS buttons if someone taps them through the
[screen mirror](#screen-mirror-optional).

Even with remote control off, anyone on the network can read the page: heard stations, status
and the last screen. The page is plain HTTP. Firmware updates need the token from `local_config.h`,
sent in the clear. Requests from other web sites are refused.
Full list: [endpoints](../hardware/xiao-kiss/README.md#wi-fi-web-ui-and-ota).

## Parts

- Seeed XIAO ESP32-C5 with its **external antenna attached**. BLE failed to
  connect without it.
- Three wires to the MAIN debug pads, plus a USB-C cable and supply for the XIAO.
- RTS05 programming cable on the DATA jack, to install MAIN.
- Your official E8 updater EXE ([BUILD](BUILD.md)).

## Wiring

Pad locations and meter checks: [MAIN debug pads](../notes/HARDWARE.md#main-debug-pads-cp317cp327).

| MAIN pad | Signal | XIAO pin |
|---|---|---|
| CP317 | GND | GND |
| CP322 | P04 TxD4 (MAIN → XIAO) | D7 (GPIO12, UART1 RX) |
| CP326 | P05 RxD4 (XIAO → MAIN) | D6 (GPIO11), open-drain, driven only while replying |

Leave CP327 (3.3 V) unconnected. Do not power the XIAO from radio pads.

## Power

Power the XIAO from its own 5 V, never from the radio's pads. **Unproven:** what happens when one
board is off and the other is on. The signal wires are not isolated and off-state current was not
measured. Once, with the XIAO powered, the radio kept its memory through a DC pull and
receive then failed ([evidence](../notes/APRS-RX.md#known-bug-a-leftover-sampler-latches-rx_fault));
removing both supplies clears that. A switched, isolated supply is
[designed but not built](../notes/HARDWARE.md#xiao-power-design-not-built).

## 1. Install MAIN

Follow [BUILD](BUILD.md) and [INSTALL](INSTALL.md), with this build command:

```sh
python3 tools/target/build_integrated.py \
  --companion --manifest work/companion/main.toml
```

MENU > Modchip needs a head built with `--menu-slots` for its label. MAIN and the XIAO must come
from the same source: the link has one fixed rate and newer features need both ends.

## 2. Build and flash the XIAO

Create your config once. `cp -n` leaves an existing `local_config.h` alone:

```sh
cp -n hardware/xiao-kiss/main/local_config.example.h hardware/xiao-kiss/main/local_config.h
# edit it: WIFI_SSID, WIFI_PSK, a long random OTA_TOKEN
```

Build and test:

```sh
out="$PWD/work/xiao"; mkdir -p "$out"
make -C hardware/xiao-kiss host-check
( . "$HOME/esp/esp-idf/export.sh"; cd hardware/xiao-kiss
  IDF_TARGET=esp32c5 idf.py -B "$out/build" -D SDKCONFIG="$out/sdkconfig" build )
```

**First install only**, over USB. This writes the OTA partition layout:

```sh
( . "$HOME/esp/esp-idf/export.sh"; cd hardware/xiao-kiss
  idf.py -B "$out/build" -p /dev/ttyACM0 flash )
```

**Every later update**, over Wi-Fi:

```sh
xiao='YOUR_XIAO_ADDRESS'   # from your router
hardware/xiao-kiss/ota.sh "$xiao" "$out/build/xiao_kiss.bin"
```

A new image rolls back unless it rejoins Wi-Fi. The XIAO also pings the router every 15 s; if it goes
silent, the XIAO reconnects after a minute and restarts after three (`wifi` in `/api/status`).
`local_config.h` and every built image contain your credentials, so never
upload them.

## 3. Check it

Turn Remote control on at the radio and open the page. MENU > Modchip shows the XIAO's address, its
build and the link state. Then:

```sh
curl -s "http://$xiao/api/status" | jq '{version, ota_state, granted: .remote.granted, bad: .link.bad, wifi}'
```

Expect `ota_state` valid, `granted` 1 and `bad` 0.

## 4. Before every MAIN update

```sh
python3 tools/link0.py unload --image work/integrated-build/autoload/link4flash.bin
```

Use the file from the build **installed on the radio**, so keep it with each release. This stops the
link; the updater refuses to start while it runs. The next boot starts it again.

## The phone page

Open `http://id5100.local/`, or the address from MENU > Modchip. The page has four tabs.

### Radio

Works without internet, while remote control is on. Requests: [Radio API](../notes/LINK.md#radio-api).

- **Sides A and B:** frequency, memory, signal and busy. **Make main** picks
  the MAIN side. Below: − and + turn the knob one step, or repeat while held,
  faster in VFO. Type a frequency or memory between them and tap **Go**.
  **VFO / Mem** switches between the two.
- **APRS side:** shows the APRS channel and its name. − and + pick the channel;
  power, volume and squelch still work. The rest is APRS's until it is off.
- **Side controls:** power, duplex, tone mode, CTCSS frequency or DTCS code,
  skip (memory mode), tuning step (VFO mode), scan and monitor. Volume and squelch use steps 0–32.
  Operating mode offers FM/FM-N or air-band AM/AM-N where supported.
  Each control appears when MAIN reports the corresponding capability.
- **Edit memories:** **Edit** beside a memory, or **Add** for the lowest empty channel.
  Change the frequency, name, mode, duplex, tone, bank place or scan skip, then
  **Review** shows the old and new values side by side. Nothing is written until
  **Write to radio**. **Clear memory** erases one, after the same comparison.
  Clearing is refused while either side is showing that memory. **Undo**
  puts the last change back, until the page is reloaded.
- **Back up and restore memories:** **Back up** saves every memory to a spreadsheet
  file (CSV). **Restore** reads one, compares it with the radio and lists what would
  change; **Write to radio** then writes only those. Memories that are not in the
  file stay as they are. The file leaves out D-STAR call signs, and this page cannot
  create a D-STAR memory, so keep the radio's own SD card save as the full backup.
- **Radio settings:** open the list to read stored menu values, search by
  setting or group, and tap Reload to read them again. Display, sound, speech,
  units and scan timers can be changed here and are stored in the radio.
  Everything else, including all transmit settings, is read only.
- **F bar:** the radio's own F key and soft keys, at the bottom of the screen.
  They act on the MAIN side. Greyed keys could transmit or overwrite a memory.
  If a key opens another screen on the radio, the page offers **Back to Home**.
- **Memories:** search the programmed memories, or pick one bank from the
  list, and put one on either side.
- **Favorites:** ☆ on a side or in the memory list keeps that memory or VFO
  frequency at the top of the page. Tapping one puts it on the MAIN side. They
  are stored in that browser, not in the radio.

A tapped control shows as pending until the radio reports the result. The
page shows a new value only when the radio's status has it. It has no PTT or
other transmit control.

### APRS

A map and list of heard stations, decoded in the browser, with history kept there. Only the map needs
internet. Without it the list still works.

### Ships

Ship reports (AIS) on the same kind of map and list as the APRS tab: arrows point where a
ship is heading, dots are stopped. A row shows the number or name, the flag, speed,
heading and what the ship says it is doing. **Listen for ships** turns the APRS side to a
ship channel and **Back to APRS** returns it to 144.390; APRS is not received
meanwhile. It needs APRS on and remote control on. Reports older than ten minutes
are faint, and those older than an hour are hidden unless a time button is chosen. The
XIAO keeps the latest report of 48 ships, apart from the last 128 APRS frames, so ships
do not push stations out. The MarineTraffic link in a pop-up sends that site the ship's
number. Not for navigation.

The bar also counts the signals heard and how many could be read. The radio records each
signal and the XIAO decodes it ([AIS](../notes/APRS-RADAR.md#ais-ships)). Each half works on its own; ships
from antenna to page are still to be checked.

### Apps

Small read-only views of packets, traffic and the link: [Companion apps](APPS.md).

## APRSdroid

Use a BLE-capable build: Bluetooth LE, KISS, empty init string. Service
`00000001-ba2a-46c9-ae49-01b0961f68bb`, write `00000002-…`, notify
`00000003-…` (same suffix). The XIAO advertises `ID5100RX`. Leave
iGate and frequency control off.

**To transmit from the phone:** use your radio's callsign (any SSID) in the app,
start APRS on the radio, then switch on MENU > Modchip > Phone TNC. The app's
positions, status, messages and ACKs then go on the air when the channel is clear.
It is off after every power-up. Use either the app's beacon or the radio's AUTO,
not both.

## Screen mirror (optional)

The page can also show the radio's own screen and pass taps to it. This needs a PC on the same network
running your copy of a supported head image under Unicorn (`work/venv`, Unicorn 2.1.4):

```sh
work/venv/bin/python tools/headsim/live.py --xiao "$xiao" --head /path/to/your-head.bin
```

The XIAO only relays the display data; the PC draws it and works out what a tap means. **A mirrored
tap is a real touch**, including APRS AUTO and BEACON. Keep AUTO off and watch the radio.

For link development and bench measurements see [LINK](../notes/LINK.md).
