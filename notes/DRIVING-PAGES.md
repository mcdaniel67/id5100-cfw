# Radio pages

MENU > APRS, below the station settings. The dial or arrows choose a row, OK or QUICK opens it, Back
returns. These pages only watch the radio: they never transmit, retune, scan or write memories. Code:
`target/ui/radio_pages.h`, `radio_data.h`, `drive_state.h`. Choices last until reboot.

- **Radar:** see [Radar](APRS-RADAR.md#radar). **Radar view** switches North up and Track up. Track up takes
  the course from successive GPS fixes and falls back to north up without a fix, after a long gap or
  after 30 s without movement.
- **Activity:** five frequencies seen on either band, each with ten 30-second columns, newest at right:
  blank not observed, dot quiet, plus busy, hash busy and strong. The number is the time since last busy.
  QUICK pins or unpins the selected one; the upper-right zone changes between three groups of pins.
  Labels come from an optional private memory list, matched by frequency.
- **Weather:** the two stations that last reported, the closer first. The dial changes station; QUICK
  goes through current values, temperature history and pressure history (up to twelve reports). It
  reads uncompressed and positionless APRS weather reports.
  [APRS format reference](https://www.aprs.org/doc/APRS101.PDF#page=74).
- **Network:** packets since boot or channel change, last full minute, direct and repeated, last relays.
  QUICK shows how busy side A was in the last minute, the farthest station heard direct, and three recent
  paths (`*` a used hop, `+` hops left out). Busy means squelch open, not decoded airtime. A relay
  repeating our call does not prove internet delivery.
- **Nearby repeaters:** the five closest from an optional private directory. QUICK filters All, FM, DV,
  Ahead (needs movement) and Local RSSI (signals seen near here). A heard age means activity on that
  frequency, not that repeater. The directory covers WA and OR only.
- **Messages, List order, SmartBeacon:** [APRS UI](APRS-UI.md#last-heard).

**Limits.** Signal values are raw and the two bands are not calibrated to each other. Only the two
operating frequencies are seen, every 50 ms; whether stock scanning updates them fast enough is
[still to be checked](ROADMAP.md#release-checks). Weather and Network name side A even when APRS is on B.

## Build and preview

Pass `--repeater-csv PATH` to `tools/target/build_integrated.py` with an
owner-local Icom repeater CSV (UTF-8, region filter in Sub Name). The importer
bounds record count to 1600 and emits only name, position, frequency and
mode under the ignored build directory. Without the option the firmware
displays a directory setup hint. Test-only entries never ship.
Pass `--memory-file PATH` to include the optional RT Systems ID-5100
frequency labels. Generated files, images and previews are private.
The two importers reject an empty result. No directory is fetched at runtime.

To create synthetic host blocks, set `ID5100_PREVIEW` to an existing
absolute directory for `make -C target/ui check`. Use
`tools/headsim/adl_drill.py` with that block directory and the installed
head image. Test input is synthetic even when the preview uses real
directory entries. Simulator output cannot prove dial ownership, sampling
cadence, receiver performance or touch operation on a radio.
