# ID-5100 CFW — technical map

Read first. Work order: [ROADMAP](notes/ROADMAP.md). Research index: [notes](notes/README.md).
Keep this map current; build-specific receipts belong in their topic notes.

## Architecture and boundaries

- Stock firmware owns drivers; our MAIN service owns APRS behavior.
- MAIN RX610 `R5F56106`, RXv1, 128 KB RAM, 1 MB code flash
  `FFF00000..FFFFFFFF`; ICLK/PCLK 49.152 MHz. Data big-endian, executable
  bytes word-swapped per 32-bit storage word. GCC `-mcpu=rx610
  -mbig-endian-data`; objcopy `-I elf32-rx-be-ns`; keep constants out of text.
- CONTROLLER/head STM32F101VF paints the LCD. MAIN produces page/link data.
  DSP AMBE remains stock; SUB unpopulated. Tagged format-9 layouts paint in
  the class-1D content area. Stock paints and decodes the right-side controls.
- Supported owner input E8 `5100_fu_release_e8.exe`; SHA pinned by patcher.
  `unpack.py` -> ignored `work/images/{M,F,S,D}_{app,loader}.bin`.
  Ghidra exports/decomp/listings are private under `work/`.
- No vendor binaries, raw updater captures, dumps or codeplugs in git/history.
  Build/operator/publishing procedures: `docs/`; agent rules: `CLAUDE.md`.

## Install and recovery (`BOOT-BLOCK`, `UPDATER` notes)

- Protected tail `FFFFBF00+`; resident boot block `FFFFC000+`. Never patch it,
  descriptor/signature `FFFFBFE8..FFFFBFF8`, boot strings or stock EEPROM.
- Reset compares `Icom Inc` at `FFFFBFF0`, then jumps via descriptor+7C to
  slot `FFF0047C` (stock `FFF024D3`); mismatch enters boot server.
- QUICK+power: `FFF631E3` -> update listener `FFF62EC3`, SCI5 38400 baud,
  `34 84 04` -> 32-byte identity, before operating loop.
- MAIN version `FFF00480` (8 bytes) is always `5100-E00`; the build record at
  `FFFCDD18` (`target/build_id.h`) names the build. Icom's updater selects by
  version difference; ours always writes MAIN. Heads need distinct 1.xx triggers.
- MAIN stock restore and physical/host-triggered QUICK identity have hardware evidence. Failed P86 reset guard is not a recovery mechanism.
- Native installers `update_main.py`/`update_head.py` are the supported path;
  official updater under Wine is the stock-restore fallback ([INSTALL](docs/INSTALL.md)).
  Native MAIN write omits addressed `08` frames (tag-1 erase risk). No SD-card
  firmware-update route. Head writes work; the owner reports a prior head
  recovery, but a repeatable restore is unqualified.

## Platform and permanent service

- `plat_entry` at `FFFFB000` clears pool header before jumping to stock.
- `plat_arm` hook `FFF63250` calls stock QUICK update check, replays displaced
  compare, then publishes `PLAT_MAGIC=4E49374F` at `1C000`.
- Every behavior hook checks the gate or runs stock. Permanent service resets
  private state after update check, before gate publication.
- Tick hooks `FFF63C4F`, `FFF63D2D` replace calls to stock SCI5 service
  `FFF42EF2`; stock runs first, then pass counter, permanent service/RAM tick.
- SCI5 parser hook `FFF42C2A`; page vector `FFFA5278`; key hook `FFF3ABF8`
  replaces `bsr.w FFF3A371; mov.l r1,r5` with gated BSR.A+NOP, replays MOV.
- Cave A `FFFCDD00..FFFFBF00`; platform reservation `FFFFB000..FFFFBE00`.
  Five fixed API stubs: `FFFCDD00` ISR, `04` tick, `08` reset, `0C` page,
  `10` UI input. Scheduler site `FFF63E2A` must stay stock (boot hang).
- `target/service`: receiver + timed TX + CMT0 clock + UI, one coordinator.
  CMT0 100 Hz / 10 ms source; warm-reset ownership recovery is implemented.
  Dead-man in the CMT0 IRQ: keyed (`12422` bit7 or `11FDD`) with no
  foreground pass for 1 s forces the watchdog reset (needs interrupts on).
- `build_integrated.py` rebuilds service/platform,
  writes the manifest under `work/`, creates owner-local updater. Independent
  `audit_integrated.py` checks protected/other images, five hooks/APIs, actual
  compiled UI revision guard, code/RAM bounds and untouched scheduler site.

## RAM map (addresses hexadecimal)

| Range/address | Owner/contract |
|---|---|
| `1C000..1C00F` | Platform header/gate, module pointer at +0C |
| `1C010`, `1C090` | Debug RX 128 B, TX 256 B |
| `1C200` | Overlay 80 B |
| `1C260..1C27F` | Debug watchdog DLK1, 32 B |
| `1C2F0`, `1C300` | Baud parameter, diagnostic tick count |
| `1C310..1C35F` | RUN1 timed rev 4, 80 B; pending timestamps and wait reason |
| `1C360`, `1C380` | Service coordinator, qualified clock state, dead-man ticks at +14 |
| `1C3A0..1C3C3` | UIV1 36 B; input/ownership and suspension diagnostics |
| `1C3C8..1C3EF` | APRS session rev 1, side, tune state and origin snapshot (APRS-DIAL) |
| `1C3F0`, `1C3F4`, `1C3F8` | SVC1 cookie, clock start flag, explicit A/D command |
| `1C400`, `1C440`, `1C450` | TX state, ignored legacy command, APIX record |
| `1C480`, `1C500`, `1C600`, `1C680` | Staged metadata, packed NRZI, frame, build scratch |
| `1C7E0..1C7EE` | Optional F-list swap, 15 source IDs fixed at boot |
| `1C800..1C93F`, `1C940..1CBBF`, `1CBC0..1CBFF` | Settings (list view state at `1C930`), driving history/options and message inbox, FCU context |
| `0FD4..10D3` | Display-block tail: APRS draw list (ADL v1), home or panel |
| `1CC00..1CC9F`, `1CCA0..1CCFF` | APRS editor, passive frequency watch table |
| `1CD00..1CFFF` | Bounded Last Heard history and detail snapshot; own motion at `1CFE0` |
| `1B700..1B76F`, `1B770`, `1B780..1B7BF`, `1B800` | RX control, AIS burst hand-over (`ais_tap.h`), memory edit staging (`radio_set.c`), DMA ring of 1024 u16 |
| `1D000..1E7FF` | NI7O3/NI7O4 RAM module region, 6 KB |
| `1E800..1F7FF` | Permanent RX/module writable state, 4 KB |
| `1F800+` | Headerless debug utilities |

Highest stock task stack top `1B6A4`; do not infer other free RAM by absence of
one reference. `target/service/layout.h` asserts private reservation boundaries.
RUN1 offsets: old prefix 56 B; now/key/progress +56/+60/+64; pending_since /
clear_deadline / last_tx +68/+72/+76. Flags pending/clear/ready 10/20/40 hex;
reserved u16 +54 is wait reason. State revisions must match all readers.

## TX, RX, position

- Live GPS source `13909`: 1/2 receiver, 3 manual; validity `14D00` bit 5;
  committed ASCII lat/lon `14D0F/14D18`. Coherent double snapshot, validated
  container/fix; old manual record `13B8A` is not live GPS. Unknown altitude
  omitted. `aprs_gps.c` is authority; `GPS-LIVE.md` records evidence.
- Compiled station config `aprs_packet.c` (defaults are placeholder NOCALL-0
  with an empty comment; arm/TX require MENU > APRS station configuration),
  channel/180000 ms `beacon_run.c`. Boots disarmed. Due -> one pending;
  500 ms clear + 0..500 ms jitter; every inhibition resets clear
  qualification. Fresh GPS/build after RX stop ACK.
- Confirmed APRS owner must match stock TX band (`FFF45941`), Hz at `670+20*band`,
  144390000 +/-200 Hz. Busy bit7 at BOTH `685` and `6A5` inhibits; other-band
  relaxation is unqualified. Voice/mode/resource gates never bypassed.
- TX `FFF44506(1)` every pass -> keyed flags `12422/65C` bit7, `11FDD=0` ->
  stock route `FFF1B65A` -> dynamic ISR -> cleanup `FFF1B545` -> request 0.
  Never write DTMUTE `8C030` bit3; stock owns its recomputation.
- TPU8 supplies DMA samples, TPU3 refill ISR through `FFF001E8`. Samples
  153600 Hz, 128 per Bell 202 symbol, eight samples/refill. Restore on finish.
- Stream deadline independent of ISR progress; faults latch/disarm; explicit
  disarm cancels pending, may finish an active bounded frame. Next interval
  starts after release, not original due time. No catch-up queue.
- RX AN11 on A or AN0 on B, 9600 Hz (9600-baud and ship channels 38400 Hz) via CMT2/DMAC3 -> ADI2 or ADI0/DMAC2 -> ring.
  [DMR bench](notes/DMR.md) uses side A at 9600 Hz, session profile bit 2.
  It hides the frame pointer and reuses the eight slots for one 2560-byte clip.
  FIR compensates analog ladder attenuation; bounded foreground demodulation.
  Coordinator keeps RX running while pending, pauses/ACKs before TX, resumes
  after release. CRC-good frame ring 8 circular slots; no station timestamps.

## UI and debug

- Text page: `D1C`, 9-byte header + 7 rows x26. Screen id u16 `13983`,
  class `CE9`; Version screen 56 hex / class1D. Home id0/class1..4, not class0.
- Real home labels `E28` header + five 5-byte slots at `E2D..E45`. F3 final
  blank slot `E41` can show APRS; never replace an assigned stock action.
  The optional Home key trial checks the selected slot with `FFF39B15`
  and rechecks it before deferred actions. See [APRS UI](notes/APRS-UI.md#home-key-trial).
  Stock label/action table `FFFA9754` stride12; mode-filter through FFF41EBC.
- Input stock mapper `FFF3A371` runs first. Claim blank live==latched03:17:00
  event21 or matching home class. Dual-watch APRS toggles on the focused side.
  Dial hook `FFF3B6E5` claims only its Home steps. A focused tap defers the
  stock page push `FFF5423E(56,0)` to tick. Back/pop stays stock.
  QUICK live/latched1D:04:00 sends DISPLAYED A/D once; event22 holds consumed.
- Current shared model uses content rows 0,2,3,4,5; binding alone owns row1
  Back marker and row6 explicit QUICK command. Header/CPU-M guards stay stock.
  Stock head title follows the page header's phrase index. Version and an
  optional INFORMATION alias share the same painter; see `HEAD-UI`.
- Draw list: MAIN writes `aprs_adl.h` records at block `+0x340`; head 1.26
  executes them after the stock home (classes 1–4) and Version painters,
  CRC-guarded, stock on any mismatch. APRS side on dual-watch home; see
  `APRS-UI#aprs-side`, `HEAD-UI`. Stock rebuilds `memset(0xC9C, 0, 0x438)`
  then send; MAIN 1.61 patches the four clears to 0x338 so the tail persists.
- Stock stack depth `139D7`; ownership may suspend under deeper stock screen,
  resumes only at saved depth. UIV1 counters distinguish this from Back/leave.
- Debug `FE FE 7E 7E <ASCII> FD`, ping NI7O3, read <=120/write <=56 B, call in
  module region. NI7O4 adds RMU1 page/input and a read-only status request. Host flock is exclusive; W/C side effects are not retried.
  `dbg.py`, `combined.py status`, `aprsrx.py`, `ui_capture.py` share one port.
- DLK1 progress watchdog recovers stalls; after a host timeout allow recovery
  and reopen known baud before rebooting. Default owner bench SCI5 9600.

## Other systems

- SD SCI0 task-owned asynchronous FAT (`SD-FAT`); never synchronous FS calls
  from hooks. APRS persistence uses a private data-flash journal outside stock EEPROM (`SETTINGS-STORAGE`).
- MAIN/head SCI1 (`MAIN-LINK`); UT-133 SCI6, sibling project not a dependency.
- XIAO link on SCI4 (`LINK`, `docs/COMPANION.md`): standalone builds leave
  SCI4 alone; `--companion` runs link4 from flash (`FFFCDD40`) with its state at `1D000`, quiet at boot. One fixed rate on both ends (`LINK_BAUD`), so MAIN and the
  XIAO update together. RAM: state from `1D000`, `1E448..1E6DF` TX buffer, DTC
  vector at `1D3A0`. It overlaps the wired update-entry utility at `1E400`:
  unload before update. MENU > Modchip (head 1.28+) switches remote control Off/30 min/Always and the
  phone TNC through the companion block at `1E7C0`; MAIN checks that grant for every remote action
  (`LINK`, `MENU-NATIVE`). The screen mirror needs the PC renderer and a private head image.
- Hardware pads/recovery: `HARDWARE`, `HEAD-UI` evidence notes.
