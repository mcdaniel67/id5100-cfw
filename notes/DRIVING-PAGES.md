# APRS displays

## MAIN 1.73 candidate

MENU > APRS retains Radar, APRS channel, Activity, Weather, Network
and Nearby repeaters. QUICK on Radar view toggles North up and Track up
until reboot. Cycle Activity groups with the upper-right zone. Back returns
to settings. The stock dual-watch layout retains the APRS side. Truck,
Driving options and Waterfall below describe older firmware only.

## Earlier 1.71 displays

Open MENU > APRS and scroll beyond APRS channel. Select with QUICK or the
settings list's OK button. Back returns to the list or to Truck when it
opened the view. The pages observe the existing radio. They never request
PTT, retune, start a scan or write memories.

## Using MAIN 1.71 with head 1.27

**Driving options** uses the dial to select a row and QUICK to cycle it.
Settings here reset on reboot. Stock leaves the usual dual-watch layout
and the existing APRS side in place. Truck emphasizes both frequencies.
Names emphasizes the memory labels. The two layouts replace the middle of
dual-watch home, preserving the stock top and bottom controls. Tap the APRS
side to open Truck. They yield while transmitting or under a stock overlay.
Day and Night select normal or inverted pixels for Truck. Auto uses the
local clock from 20:00 to 06:00. Set it first with Clock +30m (starts at
noon). It advances from the foreground clock and resets on reboot. This
does not change the radio's clock or backlight.

- **Radar** shows weather as a larger hollow circle. The selected moving
  station gets a short course line when the uncompressed position includes
  a valid course and nonzero speed. NEXT cycles contacts and OPEN opens
  the highlighted station using stock right-hand zones. Arbitrary dot taps
  are unavailable on 1.27. Track up derives course from successive valid
  local fixes with displacement rounding to at least 0.1 km. It falls back
  to north up on fix loss, a long sampling gap or 30 s without movement.
- **Activity** has three independent groups of five pin slots. Change group
  in Driving options or use the upper-right zone on Activity. Labels come
  from a private backup keyed by receive frequency. First label wins on
  duplicates. They are not live memory IDs. Pinning preserves a frequency
  across group changes, while activity history starts over.
- **Waterfall** uses the upper-right zone to switch between rolling bins
  and peak raw RSSI since centering. QUICK freezes sample collection.
  Changing band or spacing clears peaks. Neither view retunes.
- **Weather** uses QUICK to cycle through current data, temperature history
  and pressure history for the displayed station. Up to twelve reports per
  station, oldest at left, missing samples blank, pressure in tenths of hPa.
- **Network** uses QUICK to switch to sampled A busy percentage for the
  previous minute, greatest direct range at receipt, and three recent paths.
  Busy uses only observed matching-frequency samples outside local TX.
  It is a squelch indicator, not decoded airtime. Direct means no used
  digipeater bit. Asterisk marks used hops. Plus marks omitted hops.
- **Nearby repeaters** uses QUICK for All, FM, DV, Ahead and Local RSSI.
  Ahead requires a fresh travel direction. Local RSSI ranks observations
  near the current fix, using a twelve-cell RAM cache of busy frequencies
  and their strongest raw values. Cell spacing is 0.01 degree and the
  search includes adjacent cells. Signals do not identify a specific
  repeater. Coverage is lost at reboot. The list shows five results.

## Base displays and observation limits

- **Activity** follows five frequencies observed on either band. Select
  with a dial and press QUICK to pin or unpin that slot until reboot.
  Each column is a 30-second interval, newest on the right. Blank means
  unobserved, dot quiet, plus busy, hash busy with raw RSSI at least 512.
  The age is time since observed busy. Peak is the highest raw busy reading
  since the slot was allocated. The two bands are uncalibrated. Frequencies
  shared by different memories count together.
- **Waterfall** stores 20 frequency bins by five three-second intervals.
  Dial through A/B at 12.5 or 25 kHz per bin. Changing this setting clears
  the trace and centers on the next observed frequency. QUICK freezes or
  resumes. The vertical line marks the center. The newest row is on top.
  Horizontal baselines show sampled bins, medium and tall bars show the
  two busy levels. Dense data falls back to the Activity symbols to fit
  the 248-byte display list. Only the operating frequencies observed at
  50 ms intervals contribute. A parked receiver gives one column. Which
  stock scan modes update these words fast enough is unverified.
- **Weather** keeps two recently reporting calls. With a fix, the closer
  located report appears first. Dial to switch. It accepts uncompressed
  position and positionless APRS WX, including negative Fahrenheit, wind
  direction and mph, gusts, hourly rain in inches, RH and pressure. Pressure
  direction compares the previous retained reading for that call.
  [APRS format reference](https://www.aprs.org/doc/APRS101.PDF#page=74).
- **Network** counts other stations' packets since boot or profile switch,
  the last complete minute, direct versus repeated paths, three named last
  relays with counts while retained, and own-source receptions separately.
  The last relay name for our call does not establish APRS-IS delivery.
- **Nearby repeaters** ranks up to five regional entries by approximate
  local planar distance, then displays range and bearing using the same
  geometry as Radar. Dial to see mode and frequency in the title. A heard
  age means activity on that frequency and cannot identify a repeater.
  The candidate uses an owner-supplied regional export.
  Coordinates are approximate and the listings may be outdated.
- **Truck** shows GPS, beacon state, both frequencies and last station.
  The two existing right-hand zones open Radar and Nearby. Use the dial
  and QUICK for the other views. This page leaves the stock home intact.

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
