# ID-5100 for Android

Native companion for ID-5100 radios with the custom firmware and its modchip (a XIAO ESP32-C5 bridge). It
reaches the bridge over Wi-Fi (its HTTP API) or Bluetooth (its KISS service). See the [bridge implementation](../hardware/xiao-kiss/main/bridge.c).

It remembers any number of radios. Each has five pages:

- **Status**: whether the bridge answers, when the radio behind it was last heard, and Last Heard.
- **Control**: both sides, the dial, typing a frequency or memory, every setting the bridge's web page has,
  favorites and the soft keys. On Wi-Fi also the radio's screen and the bridge's companion apps.
- **Heard**: stations and ships on a map, as a list or as raw packets, and tuning to the ship channels.
- **Memories**: search, tune, edit with a review and undo, back up to a file and restore.
- **Settings**: the radio's menu settings.

Control, Memories and Settings need MENU > Modchip > Remote control on at the radio.

## Build and test

Use JDK 21 and the Android SDK via ANDROID_HOME or local.properties. Run these commands in android.
This directory imports id5100-android v0.4 at c8da8ec019e956aa0b5b248e86c3e553a2d69381.
The Gradle catalog and detekt rules are local copies from android-shared. Gradle packages
[the bridge settings](../hardware/xiao-kiss/main/settings.json) as radio_settings.json.

```sh
./gradlew assembleDebug                      # app/build/outputs/apk/debug/app-debug.apk
./gradlew testDebugUnitTest                  # everything, against a mock server on this computer
./gradlew testDebugUnitTest --tests '*BridgeMonitorTest'   # only the mock-server cases
./gradlew lintDebug detekt
python3 tools/mock_bridge.py --remote        # a pretend bridge and radio; from an emulator use 10.0.2.2:8100
```

`BridgeMonitorTest` runs the real HTTP client and database against `FakeBridge`: radio disconnected, live
peer, empty ring, two packets from one station, repeat polling, missed and malformed frames, a drop, restarts
with lower and higher sequence numbers, a changed phone clock, remote control states, and two radios at once.
`AprsGoldenTest` compares the decoder with the bridge's own web page on 407 synthetic frames
(`tools/make_golden.mjs` makes them again). `RadioControlTest` runs every page's logic against `FakeRadio`, a
pretend radio after `radio_api.h`, once over HTTP and once over KISS.

## How it works

- `data/BridgeMonitor.kt` reads a bridge only while a screen shows it. Over Wi-Fi it polls, one request at a
  time, because the bridge has little free memory: packets every 3 s, status and sides every fourth round, slower
  while it is away.
- A packet is identified by radio, sequence, bridge uptime and bytes. So when a restart is suspected the app
  reads everything again, and nothing is stored twice.
- "Skipped" counts missing sequence numbers. A bridge also drops a ship's older report when a newer one
  comes, so not every skipped number is a lost packet.
- Each radio keeps its newest 5,000 packets. Deleting a radio deletes them.

## Control

- The page is laid out like the radio's head: one display with A and B side by side and the MAIN side's soft keys,
  and under each half that side's DIAL and volume. Touch SUB to make that side MAIN, a frequency for the keypad.
  Everything else of a side is in its settings sheet; a new setting goes there, not on the page.
- The DIAL turns by finger, one step for each notch. Steps turned while the radio is busy go out together in VFO, at
  most 20, and one at a time for memories, at most 5.
- `data/RadioApi.kt` speaks the bridge's Radio API, the same requests over both links. The radio checks its own
  Remote control setting for every action; the app cannot get round it.
- An action goes out once and is done only when the radio's status says so. Actions wait in a queue of ten;
  when one fails the rest are dropped, and none is sent later than the page is open.
- **No action is repeated.** OkHttp may resend a question on a connection the bridge has closed. An action gets a
  new connection instead (`BridgeClient.once`): a second `dial` would be a second click.
- An edit is reviewed first and carries the tag of the memory it was made from. The app reads the memory again,
  leaves it alone if it has changed, and reads it back afterwards when the outcome is in doubt.
- Restore compares everything, shows what it would write, and never clears a memory that is not in the file.
  The file is the web page's CSV, so either can read the other's. D-STAR call signs are not in it.
- Soft keys that can transmit or overwrite a memory are greyed. The bridge decides which; it refuses them too.
- The names of the menu settings come from the bridge on Wi-Fi. For Bluetooth the app has a copy,
  `app/src/main/assets/radio_settings.json`: copy `hardware/xiao-kiss/main/settings.json` again when that changes.

## Map

osmdroid with OpenStreetMap's own tiles, as in the D878 app, so new areas need internet; seen ones stay in the
cache. OpenStreetMap sees which areas are looked at. The phone's own position is not shown, which would need the
location permission. Ship data is not for navigation.

## Bluetooth

Add or change a radio, then "Find over Bluetooth". A radio can have a Wi-Fi address, a Bluetooth one or both;
with both, its page has a switch. It uses one at a time and does not change over by itself.

- `data/ble/AndroidBle.kt` connects, subscribes and searches. `data/ble/BluetoothReader.kt` turns the bytes into
  packets and status, and reconnects after 3 s, then 6, 12 and 15 s. See [the BLE protocol](../hardware/xiao-kiss/main/bridge.c).
- **It sends no packets.** The service puts every KISS data frame it is given on the air when Phone TNC is on. The
  app's only encoder, `KissDecoder.radioRequest`, makes command 06 (Radio API) frames and nothing else.
- Everything works over Bluetooth except the radio's screen and the companion apps, which only the bridge's web
  server has.
- It needs the Nearby devices permission (search and connect), not location, and no pairing.
- Packets come only while connected. The bridge does not send older ones, numbers or times over Bluetooth, so
  "Skipped", uptime, build and Wi-Fi signal are missing there. Back on Wi-Fi, the bridge's last packets fill the
  gap; one already heard over Bluetooth is recognised by its bytes and a time within 5 s.
- A bridge takes **one** Bluetooth client. While this app shows a radio over Bluetooth, APRSdroid cannot connect,
  and the other way round. It lets go 5 s after the last screen closes.
- Remote control Off and a quiet radio look the same over Bluetooth, so the app says "No report".

`BluetoothReaderTest` runs the real reader and database against `FakeBle`; `GattTransportTest` runs the Android
calls against Robolectric's Bluetooth; `MigrationTest` updates a version 1 database.

## Android Auto (prototype)

Screens: the radios with their connection; one radio's connection, sides and last station; and Last Heard. They
only read. The code is in `app/src/debug`, so **release builds do not contain it**.

What the platform allows, from the [Android for Cars docs](https://developer.android.com/training/cars/apps) as
read on 2026-12-27:

- **No category fits exactly.** Apps must be navigation, POI, IOT, weather, media, messaging or calling. This one
  declares [IOT](https://developer.android.com/training/cars/apps/iot): its guidelines allow to "view the
  current state of devices" while driving. The connection and radio status fit that. Last Heard is a stretch, and
  a Play review could refuse it. Setting up radios while driving is not allowed, so that stays on the phone.
- **A sideloaded APK does not show up in a real car.** Android Auto's "unknown sources" switch does not cover
  this library. It takes a trusted source: Play's internal app sharing or internal testing track, neither
  of which is reviewed. The [Desktop Head Unit](https://developer.android.com/training/cars/testing/dhu) does run it.
- **Five steps per task.** A redraw is free only while the title, the number of rows and their titles stay the
  same. So the status rows have fixed titles, and Last Heard keeps the stations it opened with: their times and
  counts move, new stations appear when it is opened again. It lists the 6 rows every car allows.
- The debug service accepts every host. Before a release build gets one, `createHostValidator` needs the known hosts.

`CarScreensTest` drives the screens with the library's test host. To try it on the DHU: turn on developer mode
in Android Auto, start its head unit server, `adb forward tcp:5277 tcp:5277`, then
`~/Android/Sdk/extras/google/auto/desktop-head-unit` (an SDK Manager package, not installed here yet).

## Known limits

- Bridges do not report an identity yet. If two radios swap IP addresses, their packets are filed under the
  wrong radio. Give each a fixed address, and do not use `id5100.local` with more than one: they all claim it.
- Plain HTTP is allowed for every address, because Android cannot limit it to a local network. The app only
  contacts the addresses entered.
- On a Wi-Fi network without internet, Android may send the requests over mobile data instead.
- Tried on an emulator against `tools/mock_bridge.py`. On a phone, connecting over Bluetooth works; Control,
  Memories and Settings have not been tried on a real radio, nor the car screens on a head unit.
