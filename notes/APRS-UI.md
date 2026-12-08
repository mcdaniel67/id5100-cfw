# Native APRS screen and controls

Current [status](STATUS.md); implementation `target/ui/`, dashboard adapter
`target/modules/dashboard/dashboard.c`, page composition in
`target/service/integrated.c`. Firmware remains MAIN C/assembly; no head patch.

## Staged settings UI

The feature branch adds MENU → actions/settings to the APRS status page.
QUICK selects; either dial moves lists. In text fields the left dial moves the
cursor and the right dial changes characters. MENU accepts a field; Back
cancels. Numeric fields use either dial. The existing status QUICK action
remains explicit ARM/DISARM. Beacon Now queues one bounded request without
arming AUTO, with the existing fresh GPS/channel/voice gates and a 30-second
minimum since the last completed TX. Boot still disarms.

Settings cover callsign/SSID, symbol, comment, two path entries, interval
(60–3600 seconds) and TX band. RX remains band A; frequency remains 144.390.
Apply requires disarmed, idle, fault-free state. Drafts can be canceled;
invalid inputs are rejected. UI-only builds label changes as RAM-only.
Persistent builds expose Save & apply, with RX stopped before flash commands.
New modal controls are host-tested, not yet device-accepted. See the
[staged update procedure](../docs/STAGED-UPDATE.md).

## Installed 1.43 operator contract and layout

F3's final **blank** home slot becomes APRS. Assigned stock actions win.
Entry never arms. QUICK executes the displayed explicit ARM/DISARM command,
once per fresh qualified press; holds/repeats cannot toggle. Back stays stock
navigation and does not disarm. Boot disarms. Head title is still **Version**.

Version text geometry: 9-byte header + seven rows of 26 characters at D1C.
Each row has one writer:

| Page row | Content / owner |
|---|---|
| 0 | APRS state; TX phase or named fault / view |
| 1 | APRS STATUS / BACK TO EXIT / binding and visibility marker |
| 2 | GPS FIX + locator, or GPS WAIT; RX state / view |
| 3 | Local TX count and last age; skip count if it fits / view |
| 4 | NEXT seconds or PEND reason + age / view |
| 5 | RX count/overruns and newest callsign when it fits / view |
| 6 | QUICK: ARM TX or QUICK: DISARM TX / binding |

Shared content rows map to 0,2,3,4,5. Composition runs stock status/RX page,
then dashboard, then command binding. Preserve CPU-M signature recognition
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

1.41 entry failure was a stale target object checking RUN1 rev3 against rev4;
1.42 fixed generated dependencies/clean builds and audits actual guard bytes.
1.43 layout has owner feedback and live local-TX/RX evidence. A passing host
suite alone did not catch the stale-object release defect.

DR/DPRS visual reuse is unqualified. MAIN text transport does not provide
arbitrary graphics/touch registration; true title/painter changes need head
recovery first. Static investigation and next boundaries: [HEAD-UI](HEAD-UI.md).


## Last Heard

APRS → MENU → Last Heard displays 12 source callsigns with SSID, newest
first. Either dial scrolls. QUICK snapshots the selected station's details:
age, packet length and an AX.25 UI payload preview. Back returns to the list.
A repeat source refreshes its entry; the oldest station is evicted at capacity.
History is RAM-only and clears at reboot. Ages start when MAIN consumes the
existing CRC-good RX ring. 1.53 displays great-circle distance in km and true bearing in details when
both positions are available. It understands unambiguous compressed and
uncompressed station positions, including timestamped reports. Mic-E,
objects and ambiguous positions have no range in this version. The page
still uses the Version text transport.

Up and Down were captured on the APRS screen as `1D:06:00` and
`1D:07:00`. 1.52 uses them to move through action, settings and Last Heard
lists and to increase/decrease the current editable value. Each press
moves one step. Dial controls, text cursor movement and stock overlays
retain their existing behavior.

The F3 home soft key shows **APRSA** or **APRSB** when AUTO is armed, using
the configured APRS TX band. It remains visible while APRS waits in the
background. **APRS** means AUTO is disarmed. This uses the existing five-byte
label slot and leaves the power and S-meter area to the stock head.

The next Last Heard revision uses compact ages in seconds, minutes, hours
or days. Detail shows the last frame length, the packet count for that
retained station entry and a compass direction alongside the true bearing.
