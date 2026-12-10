# APRS in the stock MENU (native integration)

Goal: APRS appears in the radio's own MENU list, and its settings are rows
drawn and edited by the stock menu engine. Today APRS settings live on our
Version-page panel behind the APRS page's Menu key.

Evidence class below is **static inference** from the E8 images plus the
recorded live walk `work/snap/menu-walk.log` (2026-12-04, private), unless
marked otherwise. Nothing here has been patched or run.

## How the stock menu is built

- MAIN holds structure. Index `FFFA8B70`: 137 records of 12 bytes, one per
  menu id; each points to a packed list of 3-byte `{type, id BE}` items
  (`tools/menu_tree.py`). Type 1 submenu, 2 setting, 3 action. The working
  list is `11068`, count `BF26`, cursor near `BF20`; the current menu id is
  `13DFF`.
- Submenu ids up to 136 index that table directly. Larger ids (215 MANAGE
  MEMORY, 258–261) are special screens without a list.
- Setting descriptors `FFFA5968`: 256 x 40 bytes (+0 value address, +4
  width/flags, +16 range, +20 formatter, +24 apply callback, +28 common
  handler, +32 layout). Values are option indexes; the head draws them.
- The head draws labels from ids. Submenu id n uses label row n-1 of the
  table at `0807B7F0` (296 x 20 bytes: flags, English primary/secondary,
  Japanese primary/secondary). The live top list resolves exactly: DUP/TONE,
  MANAGE MEMORY, SCAN, VOICE MEMO, VOICE TX, GPS, CALL SIGN, RX HISTORY, DV
  MEMORY, MY STATION, DV SET, SPEECH, DTMF, QSO/RX LOG, FUNCTION, DISPLAY,
  SOUNDS, TIME SET, SD CARD, BLUETOOTH SET, OTHERS (21 shown; 71 is hidden).
- Setting id s in 146..247 uses record s-146 of the head table at
  `08074A2C` (102 x 32 bytes: options pointer, max index, flags, English
  label, ..., Japanese label); 100 of 102 option ranges match MAIN's
  descriptors. Example: Units (menu 59) = settings 172–178; Altitude/Distance
  is 173, value byte `138FB` (0 m, 1 ft/mi). The bench radio reads `01`
  (live). Setting ids below 146 use other head tables, not yet mapped.

## Candidate resources

- Menu id **105**: empty list, blank label row 104, and no MAIN comparison
  of `13DFF` against 105. Screen id `0x69` is compared in FUN_fff2bc7f, so
  menu and screen ids may share numbers: prove live before reuse.
- Other empty-list ids with labels (22 NMEA SET, 99 GPS MEMORY DETAIL, 126,
  128, 130, 131) have code references or meaning; avoid.
- Setting descriptors with no value address: 23, 46–49, 58, 70, 80, 191,
  192, 194, 253–255. Only 191, 192 and 194 fall inside the 146..247 head
  label table; the rest need a head label source.

## Plan

1. **Entry (MAIN + head 1.27).** Copy the top list (menu 0) into a MAIN
   cave with one more `{1, 105}` item and repoint index record 0. Point
   index record 105 at an APRS list. Head: label row 104 -> "APRS".
   First list content: one action that opens our APRS Settings page (screen
   0x56, editor Settings), so the entry works before native rows do.
   Needs a hook-site change in MAIN: run the QUICK probe drill.
2. **Native rows.** Add setting descriptors for TX band, interval and path
   hops (option-index values) with our own value addresses and an apply
   callback that writes our draft and requests a journal save. Never let a
   stock apply callback write stock EEPROM for these. Head option lists and
   labels for those ids.
3. **Text rows.** Callsign, comment and path calls need the stock text
   editor (as MY CALL SIGN / GPS message use). Map that screen before
   promising it.

## Needed before patching

- A live walk on a radio whose MENU and touch work (the bench head's front
  inputs are dead): enter GPS, Units and an empty/hidden id; record
  `13DFF`, `13983`, the working list and the head block.
- The head simulator rendering the stock MENU from a captured block, then
  the same block with item 105 added, before any head flash.
