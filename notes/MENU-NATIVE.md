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
- Setting id s uses record s-146 of the head table at `08074A2C`; the table
  starts at id 0, before that address (32 bytes each: options pointer, max index, flags, English
  label, ..., Japanese label); 100 of 102 option ranges match MAIN's
  descriptors. Example: Units (screen 66, index record 59) = settings 172–178; Altitude/Distance
  is 173, value byte `138FB` (0 m, 1 ft/mi). The bench radio reads `01`
  (live). In 1.32 a record's options pointer is the first word
  of the next record.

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

## How a list screen finds its list (open)

`13DFF` holds the **index record** of the open list (0 on the top MENU) and
also indexes per-list cursor memory at `139D8` (3 bytes per record). Reads are
in FUN_fff2b75b (item visibility, keyed on the record), fff2bad2, fff2c7bf
and others; no direct byte store was found, and no flat table maps screen id
to record or back (searched strides 1–16, both directions). The shared list
handler `FFF2E11B` builds the class-6 page from the already loaded working
list `11068`; it also checks `138FB` for settings 53, 63 and 75.

## Preferred design: our screen, stock look

Avoid the stock list engine (and its unknown screen -> record map):

- A **free screen id** gets our handler in the page-handler table
  (`FFFA4FC8 + 8 * id`, as the Version page already uses `page_entry`).
  Free (handler 0): 36–41 and 248–296.
- Our handler writes the class-6/5 menu page format at `D1C` (block
  `+0x88`), so the head's stock painter draws it with the native look; our
  existing key hook (`aprs_ui_action`) drives it on that screen.
- The top list (index record 0) is copied to a cave with one more
  `{1, screen}` item; selecting it opens screen = id, as for every submenu.
- Label: the free screens' label rows are in use (LATITUDE, NAME, ...), so
  don't repoint a row. A small head hook in the label lookup returns
  "\x0dAPRS" / "APRS" for our row only (head 1.27; 132 bytes of cave left).

## Live proof and the built design (2026-12-10)

- **Selecting a submenu item pushes the screen named by its id.** A RAM-only
  test put `{1, 0x56}` into the top MENU working list (`110A7`), with count
  `BF26` 0x16 and last index `BF22` 0x15 (the cursor bound). Selecting it
  pushed screen 0x56 at depth 2 (our About page); Back returned to MENU.
  The menu then rebuilt its own list. `13DFF` stayed 0.
- Index records are `FFFA8B6C + 12 * r` = `{count, pad[3], list ptr BE,
  flags}`; the top list is record 0, 22 items (one hidden at run time).
- Screen stack: entries `{screen u16, state u16}` from `13987`, depth
  `139D7`, current screen `13983`.

Built as MAIN 1.66 + head 1.27 (`work/releases/aprs-menu-1.66/`):
- MAIN copies the top list to `FFFFAF00` with `{1, 0x56}` appended, sets
  record 0 to 23 items there, and points screen 1's page-handler word
  (`FFFA4FD0`, stock `FFF2E062`) at the gated service entry `FFFCDD14`.
  Armed, it calls the stock builder and moves our cell's label row from 85
  (Version) to row 1, only on a head 1.27+.
- When the Version screen opens with screen 1 under it, MAIN adopts it on
  APRS Settings (never arming); Back there is stock and returns to MENU.
  Opened any other way it stays About.
- Head 1.27 gives label row 1 (stock: blank) "APRS" with the GPS icon
  (`0x0D`); strings at `08084FE8`. The packed head passes `adl_drill.py`, and
  the captured MENU renders the APRS cell.
- Open checks: the setting editor (screen 2, class 7) crashes the simulator,
  so whether anything else draws row 1 is unproven; check a setting
  editor's title on hardware. This changes a page-handler word: run the
  QUICK probe drill.

## Slots: MENU > Modchip (MAIN 1.87 + head 1.28)

Later entries need no head change per item. Head 1.28 points the four string
pointers of three stock-blank label rows (101, 104, 148; flags `01 01 01 00`)
into the head's published copy of the display block (`20001850`), at block
`+0x3F0 + 24*k` (upper text) and `+12` (icon byte + mixed text);
`target/ui/menu_slots.h` is the single source for both builders. MAIN writes
the slot text there only while the top MENU builds, so other screens keep
the tail for draw lists. The simulator draws MAIN's text in the cell, both
with the row pointers patched by hand and with the packed 1.28 head
(`work/plan187/candidate/work/release/menu-modchip-1.28.png`).

- **Entry.** `--companion` appends `{1, 0x24}` (24 items) and gives free
  screen 36 (record `FFFA50E8`: handler 0, class 1D) the platform `page_entry`
  word, the same handler as Version, so `page_wrap` and our page hook draw it.
  The service tells the pages apart by screen id (`13983`), not by cursor.
  The audit checks the list, the count and the screen-36 word.
- **Older heads.** Below 1.28 MAIN drops the item from the end of the
  working list (count `BF26`, last `BF22`, cursor `BF1E`, top `BF20`) before
  the stock builder runs, so no blank cell appears.
- **Page.** Remote control (30 minutes) and Phone TNC (arrows choose; OK or
  QUICK toggles), then link rate, XIAO address and XIAO build
  (`notes/LINK.md` "Modchip menu"). BACK and MENU stay stock.
- Open checks: hardware. This changes a page-handler word, so run the QUICK
  probe drill.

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

1. Head: find the label lookup routine and size a row hook; render the
   top MENU with the APRS item through it in the simulator.
2. MAIN: pick the screen id, write the page-handler patch and our page
   builder; prove on the simulator, then the QUICK probe drill and bench.
3. ~~Capture the top MENU block~~: done; APRS renders in the simulator.

## Needed before patching

- Live walk: done for MENU, GPS, GPS SET, DISPLAY, Units and the setting
  editor (bench radio after its ribbon repair) plus the top MENU block.
- Head label row choice: prove row 104 (or the chosen one) is unused by any
  screen before patching it.
