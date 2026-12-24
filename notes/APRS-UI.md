# Native APRS screen and controls

Implementation `target/ui/`, dashboard adapter
`target/modules/dashboard/dashboard.c`, page composition in
`target/service/integrated.c`. Firmware remains MAIN C/assembly; no head patch.

## Operator contract

On MAIN 1.80 with the native dial hook and a 1.26+ head, F3's final
**blank** home slot toggles APRS on the focused dual-watch side. An
assigned stock action wins. Turning that side's dial cycles the APRS
channels. The other dial stays stock. Press APRS on the other side twice
within four seconds to move it. The first side restores before transfer.
A focused tap opens Last Heard, on either side (the head's touch codes name the MAIN half
and the other half, not left and right; some spots between its zones send nothing). Back from Last Heard preserves the mode.
Entry never arms. Exiting, moving or changing channels disarms. A due
beacon waits if the stock TX selector is elsewhere. See [APRS-DIAL](APRS-DIAL.md).

From 1.64 the page is **Last Heard** on the left (title plus five stations,
page rows 0 and 2..6; age, range, compass) ruled off from two buttons on the
right. **AUTO** latches: outlined "off", filled with the next-beacon
countdown when on, outlined "FAULT / re-arm" after a latched fault.
**BEACON** is filled when ready, outlined "SENT" for 3 s after a press and
"QUEUED" while a manual beacon waits. TX band and sent count sit between.
The buttons sit on the stock Version touch zones `1D:0A` (top right, Auto)
and `1D:0C` (bottom right, Beacon), drawn and claimed only on a 1.26+ head.
The title shows the channel unless a wait, fault, TX or notice needs it.
The opposite knob and Up/Down walk Auto, Beacon, then the stations; QUICK acts on the
focus (a ring marks a focused button). The page opens on Auto, so QUICK does
what it did on the old Monitor page. Each button acts on what it last
showed (`displayed_auto`, `displayed_beacon`), never a fresh toggle; a just
sent or armed-and-queued Beacon is inert, and nothing acts while settings
save or the row-1 marker is not MAIN's. A station opens its detail; Back
returns to it, and the highlight follows it as new ones arrive. Menu opens
Settings, which includes Status details. Beacon Now queues one
bounded request without arming, behind the same GPS/channel/voice gates and
a 30-second minimum since the last completed TX.

Settings (title shows unsaved edits / saving / RAM only) cover callsign/SSID,
symbol, comment, two path entries and interval (60–3600 s). The source
defaults are placeholder NOCALL-0 with an empty comment; arming AUTO and
sending a beacon require configuring station settings in MENU > APRS first.
The saved legacy band bit has no role in routing. Distances follow the radio's
Menu > Units > Altitude/Distance (stock setting 173, byte `138FB`: 0 m/km,
1 ft/mi; head label index + 146 = MAIN setting id). 1.63–1.64 had a Distance
row of their own (preference `band` bit 1, record byte 76), now unused. Apply requires disarmed, idle and fault-free; Save & apply stops RX
before flash commands. In text fields the left dial moves the cursor and the
right dial changes characters; Menu accepts, Back cancels. Up (`1D:06:00`)
and Down (`1D:07:00`) step lists and values.

The radio's own Version page (Menu, unowned by APRS) shows **About** on a
1.26 head: callsign, MAIN and head versions, heard and sent counts, uptime,
over a small tower drawing. MAIN tags the page and writes the draw list;
the stock rows stay underneath for older heads.

MAIN pages are dashboard, list, detail and editor layouts from
`target/ui/layout.c`. Head 1.25 paints them with a title strip, selected rows
and an action footer, keeps the stock right-side Up/Down/Back, and adds
Menu, OK or Apply when the page advertises one. Without the head build the
same rows render through the stock Version text page.

## Text transport

Version text geometry: 9-byte header + seven rows of 26 characters at D1C.
Each row has one writer:

| Page row | Content / owner |
|---|---|
| 0 | APRS state; TX phase or named fault / view |
| 1 | `APRS MENU / BACK: STATUS` binding marker on every APRS page (never drawn) |
| 2 | GPS FIX + locator, or GPS WAIT; RX state / view |
| 3 | Local TX count and last age; skip count if it fits / view |
| 4 | NEXT seconds or PEND reason + age / view |
| 5 | RX count/overruns and newest callsign when it fits / view |
| 6 | fifth list row; help/footer on editor and detail pages |

The table is the Status details (dashboard) page; lists use rows 0 and 2..6.
Composition runs stock status/RX page, then dashboard, then the APRS page. Preserve CPU-M signature recognition
before APRS text overwrites it; preserve header/page ownership boundaries.
Counters mean local completions; source callsign is newest CRC-good frame,
not a deduplicated station table. RX slots have no timestamp: do not invent age.
Validated live position supplies Maidenhead locator; no GPS-memory writes.

## Confirmed MAIN input/navigation

Screen u16 at 13983, class CE9. Home id0/class1..4; Version id56/class1D.
Real home label row is E28 header then E2D/E32/E37/E3C/E41 (five bytes each).
D1C's other overlapping legends are mode-dependent, not spare global text.
Action/label table FFFA9754 stride12: +0 u16 action, +4 pointer, +8 attributes;
stock FFF39B15 plus FFF41EBC resolves current mode-filtered slots.

Permanent hook FFF3ABF8 wraps stock mapper FFF3A371. Invoke stock first;
claim only mapped action0, event21, live matches latched 03:17:00, or 01/02/04:17:00 when the home class matches, F3/header/home/
mode/stack guards. Tick defers stock push FFF5423E(56,0); FFF54081 is pop.
Stock push saves current screen/state on 13987+4*depth; depth is 139D7.
FFF52902 Version init only copies six bytes 12038->11FF4 when13E04=0.
FFF0DD17 is **not** a safe generic close: it resets radio/config state.

Live QUICK is 1D:04:00; event21 press can issue displayed A/D at1C3F8.
Event22 hold is consumed while owned but cannot issue a fresh command.
Require service magic/revision and visible marker/command text; an external
disarm must not turn a displayed DISARM press into ARM. No command while
initial paint is incomplete. Unrelated events retain stock behavior.

## Ownership and diagnostics

UIV1 at1C3A0, 36 bytes (ends1C3C3; cookie at1C3F0). Original offsets preserved:
opens/commands/suppressed u32 at+12/+16/+20. Appended open_depth+24,
suspended+25, suspends/resumes u16+26/+28, last_screen/last_depth u16+30/+32.

A different screen at deeper depth suspends; no paint/command/keys claimed.
Returning screen56 resumes **only at the saved depth**, without pushing again.
A shallower/equal replacement or screen56 at any other depth clears ownership.
This prevents a stock Version-page instance inheriting APRS control ownership.

Owner reported TX-time flicker, but no MAIN push was captured. Suspend/resume
counters remained zero at the recorded soak, so that mechanism is not proven
to explain the flicker. Do not blindly reopen after Back or claim it fixed.

## Tests and limits

Seven ASan/UBSan UI programs cover bounds, wait states/countdown wrap,
locator, ring-pointer rejection, row/header guards, explicit displayed actions,
held/stale input, failed push, stock overlays and exact-depth return cases.
The pre-fix resume implementation failed the new depth regression.
`make -C target/ui check` runs them. Device tests still include menu/Back,
holds, mode/voice transitions and watching an automatic burst.

A passing host suite does not catch a stale target object (1.41 checked RUN1
rev3 against rev4); release builds are clean and audit the actual guard bytes.

DR/DPRS visual reuse is unqualified. MAIN text transport does not provide
arbitrary graphics or touch registration; further head painter changes run
on a non-primary unit (recovery by swap; see CLAUDE.md risk posture).
Boundaries: [HEAD-UI](HEAD-UI.md).


## Last Heard

The main list carries 12 source callsigns with SSID, newest first; a repeat
source refreshes its entry and the oldest is evicted. OK opens details:
age, packet length, count, AX.25 payload preview, and great-circle distance
(miles or km) with true bearing and compass direction when both positions are known.
Unambiguous compressed and uncompressed positions are parsed, including
timestamped reports, and so are Mic-E reports. Ambiguous positions
show no range. Details also show speed and course (true, in two-degree steps)
from Mic-E, a `ccc/sss` extension or compressed `csT` bytes, and the Mic-E
status (En route, EMERGENCY and so on) on the last row. Speed uses km/h or mph
with the distance setting; a stopped station shows none. For Mic-E the preview
is the comment, without the radio type bytes or altitude. Radar shows the
selected station's speed. `aprs_geo_report()` decodes all of it; host tests use
the APRS 1.01 examples, and no received Mic-E frame has been checked on a radio.
History is RAM-only and clears at reboot. Ages start when MAIN consumes the
CRC-good RX ring. Range and bearing still need a hardware check.

A status or message from a listed station no longer erases its position: the
last one stays for 30 minutes and details mark it (`12m old`). Radar ages
stations by position, not by last packet. Objects and items (`;` and `)`) get
their own entry behind the station that sent them, named by the object, with
`sender comment` as the preview. At most four are kept and they never evict a
station; a killed object is removed. Third-party wrapped objects are ignored.

MENU > APRS > List order switches between Newest and Nearest (RAM only, like
Radar view). Stations without a position follow the rest. The highlight stays
on its station when traffic reorders the list, and OK opens the station that
was drawn.

## Messages (receive only)

Messages to our base callsign, any SSID, are kept in RAM: the newest two, with
sender, age and the full 67 characters, under MENU > APRS > Messages. Gateway
traffic inside one third-party header counts, with the original sender. Acks,
rejects and `?` queries are not shown. Home shows a card for 8 seconds and then
an unread count. **No ack is sent**, so a sender may retry; repeats only refresh
the time. They need a configured callsign. Code: `target/ui/message_data.h`.

## SmartBeaconing

MENU > APRS > SmartBeacon, off by default and saved with the station settings.
It moves the next slot of an armed Auto and nothing else: it cannot arm, and
every slot still passes the frequency, GPS, voice and clear-channel gates.

| Motion (measured GPS, 8 s window) | Next beacon after the last |
|---|---|
| Stopped (under 4 knots) | 30 min, or the saved interval if longer |
| Moving | 90 s x 52 / knots, no slower than the saved interval |
| 52 knots (60 mph) or faster | 90 s, or the saved interval if shorter |
| Turn of 28 + 226/knots degrees since the last beacon | At once, 30 s minimum |
| No estimate for 20 s | The saved interval |

While moving, the beacon also carries `course/speed` after the symbol. Motion
comes from committed fixes (`target/aprs_motion.h`), not a GPS speed field.
Host tests cover the schedule and frame; no such beacon has been transmitted.

## RMU1 module ABI

NI7O4 keeps the NI7O3 RAM map and the 16-byte RMOD page/tick ABI. RMU1 is a
separate 20-byte header with required paint and input callbacks and a zero
tick slot. The loader validates callbacks against the uploaded image; resident
code checks bounds and ABI before dispatch. A module is trusted RX code: the
contract limits the resident interface, it does not sandbox.

Module input requires the checked F3 slot, Version page ID/class, exact owned
stack depth and rendered marker. Stock key mapping runs first. Modules see
previous, next, select and back, with dial motion as direction plus step
count; held keys do not repeat. A stock overlay suspends paint and input.
Service status returns only the resident foreground pass counter. Output,
settings and RF stay with the resident service. The host preview
(`make -C target/ui preview`) and the RX build share the same reducer and
renderer.

## Feature comparison

From the Yaesu FTM-500 APRS manual and the Kenwood TH-D75 manual (manual
review, not device tests). Both defer a due beacon while busy, offer manual
one-shot beacons, configurable intervals, SmartBeaconing with stationary
decay, station and message lists, raw packet view, APRS-band mute and
notifications, and a data-band frequency/PTT lock. Kenwood adds USB/Bluetooth
KISS. Implemented here: one pending current-position beacon with busy
deferral, named wait reasons, Beacon Now separate from AUTO, persistent
station settings and Last Heard. Remaining items are in the
[roadmap](ROADMAP.md): independent data-band operation, message ACK/retry, QSY
and KISS.

## APRS side

Owner-approved target UI (2026-12-09). The display is a 320×128 monochrome
LCD with resistive touch, and dual-watch places band A left and band B right.
The APRS side replaces the APRS band's half on home (B right, A left); the
other band, your voice band, is never covered. Receive is band A only today,
so the working setup is APRS on A, covering A's frequency and meter.

- Driving view: state and NEXT countdown, newest station (call, direction,
  distance, age), heard count, last TX with the digipeater that heard it, and
  a mini compass with the newest station as a solid dot.
- Hierarchy uses only size, weight and inversion: no color, no gray.
- Events invert the APRS half for about two seconds. Modal pop-ups never
  appear, and messages are the only thing allowed to chime.
- Problems are instructions ("Select B to send"); F3 reads `APRS!`. While
  that bar shows, taps on the half stay stock so the same gesture can
  select the band (stock touch semantics unverified on hardware).
- A tap opens the DR-style full screen: station list left, compass right,
  soft keys BEACON / SORT / MSG / SETUP / BACK; tap a row for detail.
- Native D-PRS screens (RX History, GPS Position RX) are plumbing candidates,
  not the presentation.

Concept mockups: the private "ID-5100 APRS Side" artifact,
https://claude.ai/artifact/RXw4EJyuT9XoMD726ke1d2.

### Implementation (MAIN 1.60 + head 1.26, simulation-verified)

MAIN composes every APRS pixel as a draw list (`target/ui/aprs_adl.h`) and
writes it into the display block tail at `+0x340` (MAIN RAM `0xFD4`); the
stock delta sender carries it. The head runs the stock painter, then executes
the list only if magic, version, screen, length and CRC all check. Anything
else leaves the stock screen. Two lists exist:

- **Home** (`ADL_SCREEN_HOME`): written each 250 ms while home is dual-watch
  (class 3/4, `+0x68` bit 6, no overlay, depth 0), the service is up and the
  APRS session is active. It covers that side's
  half (A: x 0–158, B: x 160–319) between y 19 and 107. The record is retained
  across non-home classes the head will not paint (MENU 06, Version/About 1D,
  INFORMATION 05), so returning home paints the side immediately instead of
  exposing stock VFO for a frame. Stock changes the screen id before the block
  class (the rebuild runs about twice a second), so pressing MENU passes
  through a gap where the head still paints home (classes 1–4 with dual-watch)
  but MAIN no longer refreshes it. The record is kept through that gap and
  cleared only if it lasts 1 s (`SIDE_GAP_MS`), so ages cannot freeze on
  screen; it is also cleared when the APRS side stops. The panel owns the region while visible.
- **Panel** (`ADL_SCREEN_PANEL`): our tagged Version page. Editor and detail
  pages reproduce the 1.25 head painter pixel for pixel; lists use five 17 px
  rows (1.63), the main page adds its buttons (1.64) and About is its own
  layout. `tools/headsim/adl_drill.py` checks
  both, plus a stock rail and stock fallback for a corrupt record.

Events: a new station puts a bar behind its callsign for 2.5 s (1.62; the
whole half inverted before and was distracting while driving). Any frame with our
call/SSID as source is ours (we never hear ourselves while keyed): it is not
added to Last Heard and shows a "Beacon heard" card with an inverted title for 3 s, naming the
last path entry with the H bit that is not a WIDEn/RELAY/TRACE-style alias,
or "repeated on the air" for an untraced path. A due beacon held on band
focus shows an inverted "Select B to send 4m" bar; a wrong frequency on the
APRS band removes the side instead (F3 `APRS!`).

Touch: on the APRS half, the stock head sends class 3/4 with codes
`06 23 24 25 26 27 2D` (right) or `0C 0D 0E 0F 10 1C` (left)
(`tools/headsim/home_drill.py --touch`). MAIN claims those press and hold
events on the focused half and opens Last Heard. A warning or lack of
focus leaves the touch to stock. The side
and the claim both require head 1.26+; with an older head home stays fully
stock. Top chips and soft keys stay stock. The head startup identity at
`12038` is six ASCII digits — major `1`, two-digit minor, then `000`
(`126000` is 1.26-000, `130000` is 1.30-000); the gates parse the minor
numerically. The single-digit form rejected 1.30 and disabled the draw
list, panel keys and MENU labels on it.

Fonts with full ASCII: 8 (16 px proportional, callsign), 5 (12 px, distance),
12 (6 px fixed body). Fonts 1, 2, 6 and 7 lack `- . :` and lowercase.

Limits: receive is band A only (AN11); with the APRS band on B the side shows
but hears nothing until AN0 receive is brought up. Beacons still need the
APRS band focused. Heard counts are the 12-entry Last Heard.
No liveness signal: if MAIN's service stops on home, the head keeps the last
list. The 1.60/1.26 baseline above is historical; current open hardware checks
are in the roadmap.
