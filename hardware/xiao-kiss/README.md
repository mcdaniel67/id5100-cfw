# ID5100RX · XIAO ESP32-C5 companion

ESP-IDF application for a Seeed XIAO ESP32-C5 wired to the
[MAIN debug pads](../../notes/HARDWARE.md#xiao-esp32-c5-wired-test). It is a
BLE KISS TNC for APRSdroid, the phone page and radio API, the ship decoder and the relay
for the head-screen mirror, and it updates itself over Wi-Fi.
**Setup and use:
[Companion setup](../../docs/COMPANION.md).** This page covers the XIAO itself.

| MAIN side | Link | What this app does with it |
|---|---|---|
| link4 (`--companion` build) | 153,600 (`LINK_BAUD`) | Frames, display block, status, grant flag, web input, phone frame offers |
| Standalone build | none | Nothing; leave the XIAO unwired |

## Data path

MAIN sends SLIP-framed records on SCI4 (CP322 to D7) with a fresh
CRC-16/X-25: AX.25 frames, display runs and commits, stats, polls and
results ([protocol](../../notes/LINK.md)). The XIAO replies on D6, driven
open-drain only while it sends, and paces each byte at 2.5 ms because MAIN
reads one byte per pass. Replies answer a poll's challenge. Inputs go first,
and routine replies stay at most one per 0.5 s.

Received AX.25 goes out as KISS port 0 over BLE notifications, split at
ATT MTU minus three. One client can subscribe, with or without pairing.
Pairing is Just Works, and bonds persist in NVS across reboots and OTA. A
phone with a stale key triggers repeat pairing. Any nearby client can take
the slot and see received frames. UART congestion or a slow phone can drop
packets; the USB log reports queueing, not phone delivery.

KISS data frames from the phone are offered to MAIN, which refuses them until
Phone TNC is switched on at the radio
([KISS TNC](../../notes/LINK.md#phone-kiss-tnc)).
Boot messages may appear on D6 during reset.

Use the APRSdroid BLE KISS profile with service
`00000001-ba2a-46c9-ae49-01b0961f68bb`, writable characteristic
`00000002` and notify characteristic `00000003` with the same suffix.

## Wi-Fi, web UI and OTA

The XIAO joins the Wi-Fi in `main/local_config.h` (gitignored; copy
`local_config.example.h`, the build fails without it) as station `id5100`.
Find its address from your router. `local_config.h` holds the SSID,
passphrase and `OTA_TOKEN`, and every built image contains them.

| Path | Purpose |
|---|---|
| `GET /` | The phone page: radio control, APRS and ship maps and lists, raw log. AX.25/APRS decoding runs in the browser: uncompressed, compressed and Mic-E positions, objects, items and third-party frames. History is kept in that browser's `localStorage`. Map tiles and Leaflet load from the internet. |
| `GET /settings.json` | Names and options of the radio settings the page shows |
| `GET /apps`, `GET /api/apps` | [Companion apps](../../docs/APPS.md) and their read-only 320 × 128 display |
| `GET /api/frames?since=N` | Raw frames as hex from a 128-entry ring, with XIAO uptime timestamps |
| `GET /api/status` | Uptime, frame count, BLE subscriber, RSSI, Wi-Fi power-save mode (`ps`, 0 = off), heap, slot, build, return-path receipts and age, link rate (`baud`), remote input counters (`remote`) |
| `POST /api/ota` | Raw app image with `X-Token`. Rejects non-`xiao_kiss` images before writing. |
| `GET /api/head?since=SEQ` | Last committed 0x444-byte head display block, as hex. Omitted when unchanged. |
| `POST /api/head/fb` | 5,120-byte head framebuffer from `tools/headsim/live.py`, with `X-Token` and `X-Seq` |
| `GET /api/head/fb?since=N` | That framebuffer raw, or 204 when unchanged. `X-Fb-Age` and `X-Behind` report freshness. |
| `GET /api/radio`, `POST /api/radio` | Both sides live; knobs and main side ([Radio API](../../notes/LINK.md#radio-api)) |
| `POST /api/touch?x=&y=` | A tap on the 320×128 head screen; the renderer decodes it with the head firmware ([remote input](../../notes/LINK.md#remote-head-input)) |
| `POST /api/key?k=menu\|home\|dr\|quick` | A hard key for the screen shown; 409 until a screen is mirrored |
| `GET /api/touch/pending`, `POST /api/input` | Renderer side of tap decoding, with `X-Token` |

Wi-Fi modem sleep is off (`esp_wifi_set_ps(WIFI_PS_NONE)`): HTTP round
trips dropped from ~83 to ~26 ms. Status `ps` shows the mode actually in
force, in case BLE coexistence refuses it.

The [screen mirror](../../docs/COMPANION.md#screen-mirror-optional) needs the PC renderer: the XIAO only
relays the display block and the renderer's framebuffer.

Update with `hardware/xiao-kiss/ota.sh <xiao-ip> [image.bin]`. It pushes the
image and waits for the new slot to report in. A new image boots pending.
It marks itself valid only after it gets an IP and starts the HTTP server,
so a build that can't get back on Wi-Fi rolls back at the next reset. Only
the first installation needs USB.

### Trust boundary

Plain HTTP on a trusted home LAN, nothing wider. Anyone on it can read everything the page shows.
While remote control is on at the radio, anyone on the LAN can also use `POST /api/radio`, `/api/touch`
and `/api/key`, and anyone in Bluetooth range the same radio requests. MAIN checks that switch for every
action. The first needs an `X-Radio` header and the other two refuse a foreign `Origin`, which keeps
other web sites out. `POST /api/ota`, `POST /api/head/fb`, `GET /api/touch/pending` and `POST /api/input`
need the `X-Token` (`OTA_TOKEN`), sent in the clear.

## Build from the repository root

Use ESP-IDF 6.1.1 and RX GCC 15.2.0. Pick a new output directory per review.
`partitions.csv` holds two 1.875 MiB OTA slots and no factory app. The
bootloader enables app rollback.

```sh
out="$PWD/work/xiao-review"; mkdir -p "$out"
make -C hardware/xiao-kiss host-check        # framing, link module, messaging, remote input
(
  . "$HOME/esp/esp-idf/export.sh"
  cd hardware/xiao-kiss
  IDF_TARGET=esp32c5 idf.py -B "$out/build" -D SDKCONFIG="$out/sdkconfig" build
)
```

The matching MAIN side comes with a `--companion` build ([Companion setup](../../docs/COMPANION.md)).

## XIAO-specific checks

Open system checks are in the [roadmap](../../notes/ROADMAP.md#release-checks). For the XIAO alone:

1. Keep AUTO off. The XIAO advertises ID5100RX with the expected
   characteristics and a notification descriptor, and the USB log reports
   subscription.
2. A received station appears in APRSdroid with the same callsign and
   payload as the radio's record.
3. Disconnect and resubscribe; check slow-client drops and range with the
   cover installed. With Phone TNC off, nothing the phone writes is
   transmitted.
4. OTA: the new slot reports valid. A deliberately broken Wi-Fi config
   rolls back at the next reset.
