# Companion (modchip) setup

The companion profile links MAIN to a Seeed XIAO ESP32-C5 wired to the MAIN
debug pads. MAIN embeds the link module (link4) and starts it quiet at boot.
Received APRS reaches APRSdroid over BLE KISS and the XIAO's Wi-Fi page.
The link runs at 153,600 baud. During a timed grant it carries a live
head-screen mirror plus web touch and key control; a PC renderer draws the
screen. MENU > Modchip on the radio shows the link and grants or revokes
remote control.

This is alpha hardware for people who already build and flash this
firmware, not a general release. Read the
[power warning](#power-the-alpha-limit) before wiring one in. Open items are
in the [roadmap](../notes/ROADMAP.md#1-companion-modchip).

## Profiles

| Profile | Built with | Needs | Gives you |
|---|---|---|---|
| **Companion** | `--companion` | XIAO; PC renderer with your head image for the mirror and taps | Received APRS and an opt-in phone KISS TNC, MENU > Modchip, and a screen mirror with web touch/HOME/DR/MENU/QUICK at 153,600 while granted |
| **Standalone** | no flag | Nothing | APRS on the radio. SCI4 untouched. Use it when no XIAO is wired. |

Remote input is off until you turn it on. MENU > Modchip > Remote control steps
through Off, 30 min and Always; Always holds after power-off. A debug-cable
`remote-auth` also grants a limited time. The embedder and the audit refuse an image that
starts granted.

**With Always, anyone on that Wi-Fi network, or in Bluetooth range, can tune the radio
and edit its memories and settings at any time.** There is no password. It
suits a home network, not a shared one. It cannot transmit: PTT and voice keys are refused,
and the phone TNC keeps its own switch, off at power-up. Pages of other web sites are refused.

**The renderer is required for the mirror and for touch.** The XIAO only
relays MAIN's 0x444-byte display block. `tools/headsim/live.py` runs on a PC
on the same LAN. It paints the block through **your own copy of a supported head
firmware image** under Unicorn (`work/venv`, Unicorn 2.1.4, see
[DEVELOPMENT](DEVELOPMENT.md)), posts the pixels back, and decodes taps
against the current screen. Without it the page still shows the heard list
and map, and hard keys still work once a screen class is known. The head
panel stays blank and taps go undecoded.

## Parts

- Seeed XIAO ESP32-C5 with its **external antenna attached**. BLE failed to
  connect without it.
- Three wires to the MAIN debug pads, plus a USB-C cable and supply for the XIAO.
- RTS05 programming cable on the DATA jack, for MAIN installs, debug-cable
  grants and RAM loads during development.
- Your official E8 updater EXE ([BUILD](BUILD.md)) and your head image for the
  renderer. Both are private inputs.

## Wiring

Pad locations and meter checks: [MAIN debug pads](../notes/HARDWARE.md#main-debug-pads-cp317cp327).

| MAIN pad | Signal | XIAO pin |
|---|---|---|
| CP317 | GND | GND |
| CP322 | P04 TxD4 (MAIN → XIAO) | D7 (GPIO12, UART1 RX) |
| CP326 | P05 RxD4 (XIAO → MAIN) | D6 (GPIO11), open-drain, driven only while replying |

Leave CP327 (3.3 V) unconnected. Do not power the XIAO from radio pads.

## Power: the alpha limit

The XIAO is powered from USB, and the off state is not qualified. With the
XIAO powered, MAIN RAM and DMA state survived a radio DC pull, and the
leftover sampler state latched RX_FAULT
([evidence](../notes/APRS-RX.md#known-bug-a-leftover-sampler-latches-rx_fault)).
Neither signal wire was isolated and off-state current was not measured,
so the path is not established. The known workaround is to remove XIAO power and radio DC
together. A USB supply that drops with the radio is the intended interim
arrangement, but it is untested. The isolated, switched carrier in the
[modchip plan](../notes/MODCHIP-PLAN.md#switched-power-and-mechanical-design)
is neither built nor measured.

## 1. Install MAIN (companion profile)

Follow [BUILD](BUILD.md) and [INSTALL](INSTALL.md). The source default is
the placeholder **NOCALL-0** with an empty comment. Configure your own station
in MENU > APRS before arming or transmitting.

```sh
python3 tools/target/build_integrated.py \
  --companion --manifest work/companion/main.toml
```

`--reuse-generated` adds optional private memory-name and regional lists. MENU >
Modchip needs a head built with `--menu-slots` for its label. Run the audit
and `install-select` against the radio's actual identity before writing. The
updater contains vendor bytes; keep it private.

## 2. Build and flash the XIAO

Create your config once. `cp -n` leaves an existing `local_config.h` alone:

```sh
cp -n hardware/xiao-kiss/main/local_config.example.h hardware/xiao-kiss/main/local_config.h
# edit it: WIFI_SSID, WIFI_PSK, a long random OTA_TOKEN
```

Build and test:

```sh
out="$PWD/work/xiao-v01"; mkdir -p "$out"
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

The XIAO pings the router every 15 s. If it goes silent, the XIAO reconnects after a minute and restarts
after three (`wifi` in `/api/status`).

An OTA image boots pending and rolls back unless it rejoins Wi-Fi.
`local_config.h` and every built image contain your credentials, so never
upload them.

## 3. The link module

`--companion` builds link4flash and embeds it; nothing needs loading. For link
development, build it on its own and load it into RAM over the debug cable:

```sh
img=work/link4/link4.bin
make -C target/modules BUILD="$PWD/work/link4" "$PWD/$img"
python3 tools/link0.py status --image "$img"
python3 tools/link0.py load   --image "$img"   # disables the running module, writes, verifies, enables
```

Keep `link4.elf` beside `link4.bin`: every `link0.py` command reads its
symbols, and `remote-auth`/`remote-revoke` refuse unless the radio holds that
exact build. For the embedded link, pass the build's
`work/integrated-build/autoload/link4flash.bin`: that form runs its code from
MAIN flash and only works on the MAIN build it was made with. `link4.bin` is
the all-RAM form for the bench, limited to the 5 KB module window. One process owns the RTS05 port at
a time: stop debug clients, watches and updaters first. Radio at Home and
disarmed.

`load` refuses with zero writes if SCI4 is busy (`not idle: 0x8c060 …`). If
another link4 build is streaming under a grant, revoke that build's grant
with its own `--image`, wait about 10 s, and load again. A RAM load does not
survive a power cycle; the embedded link starts again at boot.

## 4. Renderer


```sh
xiao='YOUR_XIAO_ADDRESS'
head='/path/to/your-head.bin'
work/venv/bin/python tools/headsim/live.py --xiao "$xiao" --head "$head"
```

The renderer takes the token from `hardware/xiao-kiss/main/local_config.h`
(`--config` to override) and polls every 20 ms. It writes nothing to the
radio. Keep it running while you use the page.

## 5. Grant, expiry and revoke

The link refuses all web input, and stays quiet, until granted from MENU >
Modchip or over the debug cable:

```sh
python3 tools/link0.py remote-auth --image "$img"                # ~30 minutes
```

`--minutes N` (1..240) sets another length. It counts main-loop passes,
so the length is approximate. While granted, MAIN streams the screen
and polls for input every ~50 ms. Run the checks in
step 6 now, while the grant is live.

**A granted tap is a real head touch.** It can do anything the head can
on the screen shown, including changing settings in MENU and pressing the
APRS AUTO and BEACON buttons. Keep AUTO disarmed, grant only while you are
watching, and revoke when done. MAIN refuses class `1D` hard keys other than
MENU and QUICK, and presses only while the real head's event pair is idle,
for 80–300 ms.

To end it early and release any press still held:

```sh
python3 tools/link0.py remote-revoke --image "$img"
```

When the grant ends by expiry or revoke, MAIN sends one last status frame.
The page then says "remote control expired", and MAIN goes
quiet. Run `remote-auth` again to resume.
MAIN also streams in `mirror` mode without a grant (inputs stay refused).
`tools/link0.py mirror`/`quiet` have not been exercised with a link4 image,
so use the grant.

## 6. Verify

```sh
python3 tools/link0.py status --image "$img"
#  link4 153600 baud, sent by DTC  DTC frames N  stalls 0  refused 0
#  return accepted/errors/invalid A 0 0
curl -s "http://$xiao/api/status" | jq '{baud, granted: .remote.granted, bad: .link.bad, ota_state}'
python3 tools/tap_latency.py --xiao "$xiao" --n 10   # MENU open/close, needs the renderer
```

Expect `stalls 0`, `invalid 0`, `bad 0`, `granted 1` while authorized and
`baud` 153600. **MAIN and the XIAO must be built with the same `LINK_BAUD`**
(`hardware/xiao-kiss/main/frames.h`) and updated together: builds from before
the fixed rate started at 9600 and do not hear newer ones.

## 7. Before any MAIN update

```sh
python3 tools/link0.py unload --image "$img"
```

`unload` clears the module pointer, releases any held press, then stops
the DTC and SCI4. `tools/update_main.py` refuses remote update entry while
a module is active; the update-entry utility uses `1E400`, inside link4's
transmit buffer. Remote entry is gated on the installed platform:
`update_main.py` reads it back and accepts only a platform with a known entry
receipt, plus the message-aware update-entry utility. Otherwise it says to
use QUICK. After the update, the new image's boot path decides what runs.

## Radio tab

Open `http://id5100.local/` on a LAN with multicast DNS, or use the XIAO’s DHCP
address. The web page opens on the Radio tab. It works from a phone without the
renderer and without internet, while remote control is on (MENU > Modchip >
Remote control). Requests are in [LINK](../notes/LINK.md#radio-api).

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

On the APRS tab only the map needs internet. It loads when the tab is opened
and appears later if internet comes back; the heard list works without it.

A tapped control shows as pending until the radio reports the result. The
page shows a new value only when the radio's status has it. It has no PTT or
other transmit control.

## Ships tab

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
signal and the XIAO decodes it ([AIS](../notes/APRS-RADAR.md#ais-ships)), so both need firmware with
this feature. The decoder reads recorded real signals; the whole path is not checked on a
radio yet.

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

## Network boundary

The XIAO serves plain HTTP on the LAN. Pages, frames, status and the head
block need no token. `POST /api/ota`, `POST /api/head/fb`,
`GET /api/touch/pending` and `POST /api/input` need the `X-Token`.
**`POST /api/touch` and `POST /api/key` do not**: any LAN client can queue a
tap or hard key. MAIN applies them only during a debug-cable grant, so the
grant is the authority for input. The LAN is trusted to see the radio's
screen and heard list and, during a grant, to press its keys. Use it on a
trusted home LAN only.

## Measured on the bench

- Transport: ~82 min, 251,231 DTC frames, 0 stalls, 0 fallbacks, return path
  3,588 accepted / 0 invalid, through one XIAO OTA reboot.
- A 1-minute grant cleared `remote.granted` after 64 s.
  19 polls/s measured while granted.
- Web key to change (MENU open/close, n=20): applied median 241 ms, screen
  259 ms, renderer paint 375 ms.
- Input codes captured live: MENU `01`, HOME `02`, DR `03` on Home (`03`) and
  MENU (`06`) screens; QUICK `04` on `1D`.
- APRSdroid receive over BLE: live RF frames matched by source and payload.
- Phone TX: one authorized on-air message through the earlier message-only path.
  The KISS TNC, an independent decode and an ACK round trip remain open.

Design and evidence: [LINK](../notes/LINK.md#link4-ram--dtc-transmit-at-153600).
Open checks: [roadmap](../notes/ROADMAP.md#1-companion-modchip).
