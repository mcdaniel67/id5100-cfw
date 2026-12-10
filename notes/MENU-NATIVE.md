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
- **Live (2026-12-10 walk, `work/bench/menu-walk-20261210-112244.log`):** a
  submenu item's id is the **screen id** it opens (`13983`): MENU is screen
  1, GPS 17, GPS SET 18, DISPLAY 63, Units 66; the setting editor is screen
  2 with the setting id in the state word (`00 AD` = 173). Index records are
  **not** keyed by screen id: screen 17 loads record 15, 18 record 16, 66
  record 59, 1 record 0 (with one item hidden). No flat byte/halfword table
  holds that map. Every list screen's page-handler record (table `FFFA4FC8`,
  8 bytes: handler, class) is handler `FFF2E11B`, class 05, so the map lives
  in or behind that handler (not decompiled yet). `tools/menu_tree.py`
  prints index positions, not screen ids, and its gap-derived list lengths
  are unreliable where records are out of address order (record 105).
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
  descriptors. Example: Units (screen 66, index record 59) = settings 172–178; Altitude/Distance
  is 173, value byte `138FB` (0 m, 1 ft/mi). The bench radio reads `01`
  (live). Setting ids below 146 use other head tables, not yet mapped.

## Head side (simulator, 2026-12-10)

A read-only snapshot of the display block on the top MENU
(`work/bench/menu-block-20261210-113324/`) renders in the head simulator
exactly as the radio showed it: page 2/3, DV Memory … Display, with Display
selected. The menu page is class 6 at block `+0x88`: an 8-byte header (page,
pages, cursor), then 4-byte item records `{01, label row, 00, ..}` at
`+0x90`, one per visible cell; the row is the label row (screen id - 1).
Label rows hold flags, uppercase English, mixed-case English with a leading
**icon byte** (`0x0D` GPS, `0x11` SPEECH, `0x05` Display, ...), then
Japanese. Pointing an unused row (104) at "APRS" / "\x11APRS" in head
free space and putting that row in an item record draws **APRS** in the
stock MENU with its icon. Painting needed the block written to the visible
copy directly: the simulated publish step declined this block (not
investigated).

## Candidate resources

- ~~Menu id 105~~: retracted. That analysis used index positions as ids.
  A free entry needs a free **screen id** (page-handler record), a head label
  row for it, and an index record its handler will load.
- Other empty-list ids with labels (22 NMEA SET, 99 GPS MEMORY DETAIL, 126,
  128, 130, 131) have code references or meaning; avoid.
- Setting descriptors with no value address: 23, 46–49, 58, 70, 80, 191,
  192, 194, 253–255. Only 191, 192 and 194 fall inside the 146..247 head
  label table; the rest need a head label source.

## Plan

1. **Entry (MAIN + head 1.27).** Copy the top list (index record 0) into a
   MAIN cave with one more `{1, screen}` item for a free screen id, give that
   screen a class-05 page-handler record and an index record holding the
   APRS list, and give its head label row the text "APRS". First list
   content: one action that opens our APRS Settings page (screen 0x56,
   editor Settings), so the entry works before native rows do. Needs a
   hook-site change in MAIN: run the QUICK probe drill.
2. **Native rows.** Add setting descriptors for TX band, interval and path
   hops (option-index values) with our own value addresses and an apply
   callback that writes our draft and requests a journal save. Never let a
   stock apply callback write stock EEPROM for these. Head option lists and
   labels for those ids.
3. **Text rows.** Callsign, comment and path calls need the stock text
   editor (as MY CALL SIGN / GPS message use). Map that screen before
   promising it.

## Next

1. Decompile `FFF2E11B` (the shared list handler) and find how it picks
   the index record for a screen.
2. Find unused screen ids with class-05 records (or blank records) and
   unused head label rows.
3. ~~Capture the top MENU block~~: done; APRS renders in the simulator.

## Needed before patching

- Live walk: done for MENU, GPS, GPS SET, DISPLAY, Units and the setting
  editor (bench radio after its ribbon repair) plus the top MENU block.
- Head label row choice: prove row 104 (or the chosen one) is unused by any
  screen before patching it.
