# Update protocol — what the E8 updater says it does

Reference evidence; current installation and limits: [STATUS](STATUS.md).

The updater is a step machine (`clsMainSeq`, dispatch in `FUN_0040607c`, user
messages in an embedded table at VA `0x4a489a`…`0x4a54de`). The table is stored
as `"<tag>  @<message>"` entries, `@` and `$` being line/blank markers. This is
the app describing its own sequence — the step names below are Icom's, not ours.

## Steps, in order

```
WaitEcho  Opening  Reset  Standby
RomFile_Open      @$@Loading ROM Image File.....
RomFile_Load  RomFile_Ok   @[OK]
Ready             @$@=========================@$@Then Push [OK] to Start Writing.
Start  CommOpen   @$@COM Open.....
Boot_Reset_On     @[OK]@$@Connecting.....
Boot_Mode_ON  Boot_Reset_Off  Boot_Check_Setup  MoveFirmupMode  Boot_Check_Loop
BitRate_00_First  BitRate_00_Next  Bitrate_Send55  Bitrate_WaitAA
ModelChk  ModelChk_WaitAA
VerChk    VerChk_WaitAA
FlachChk_Setup  FlachChk
Firm_SendAdr      @[OK]@$@Pre Processing.....
Firm_ReplyAdr_U  Firm_ReplyAdr_L  Firm_SendData  Firm_WaitAA
RomW_Setup  RomW_Setup_Wait  RomW_ChkRig  RomW_Key  RomW_StartAddChk
RomW_LoaderData   @[OK]@$@Writing System Data.....
RomW_Data         @[OK]@$@Writing Application Data.....
RomW_Sum
Wake_Reset_Req    @[OK]@$@Disconnecting.....
Wake_Reset_On  Wake_Mode_Off  Wake_Reset_Off
Completed         @[OK]@$@$@Completed @(No.@%C@).
```

Named error paths: `None, RomImage_Open, RomImage_Format, ComOpen, Boot,
Bitrate, FirmUpload, Product, RomData, WakeAgain, MisMatch, Unknown, Model,
Version`.

Notable operator-facing strings:

- "For ID-5100 ONLY." / "NEVER write to *** transceivers."
- "Also, all previous settings, the memory contents, and other data will be lost
  when making a firmware update."
- "Set both the left and right [VOL] and [SQL] controls to the 9 o'clock position."
- "Turn the DC power supply OFF then ON, and try again to update."
- "Illegal ESN. Firmware update was cancelled." (`Product` error)
- "The currently installed ID-5100's firmware is a newer version. This update is
   not needed."

## Transport

- The QUICK and resident listeners use **38400 N81**. The updater's 9600
  string and the normal debug link refer to other serial states.
- COM port is chosen by the operator (`COM Port`, "Specify the COM port number.
  (1 - 256)").
- The updater's historical step names say `Bitrate_Send55` / `Bitrate_WaitAA`,
  but the decoded E8 exchange uses `34 84 <cpu>`, the model string and the
  replies tabulated below. Application writes use `0xFB` keepalives, not one
  `0xAA` per data block.
- The host asserts DTR/RTS for the cable. The app enters the stock listener
  via QUICK at boot or the stock watchdog request. In update mode,
  `34 84 04` returns identity. See [entry trace](PLATFORM-UPDATES.md).

## ROM image file

- The binary contains dormant dialog data for
  `ROM image files (*.mot)|*.mot|All files (*.*)|*.*` and `FLASHW.FRM`, but the
  filter/default-name path is never installed and no opener or S-record parser
  consumes it. See `PATCHER.md` for the reference audit.
- The four images and three loaders embedded in the EXE are the only evidenced
  source. A patched updater must therefore rebuild those embedded runs.

## What this implies for us

The stock protocol decryption, handshake, loader transform and MAIN
application stream support the native Linux implementation. The physical
QUICK and remote identity cycles passed on hardware. See
[native MAIN transfer](PLATFORM-UPDATES.md) for the native write choices and
[platform validation](../docs/PLATFORM-VALIDATION.md) for the operator commands.

## State machine index (from `FUN_0040607c`)

`*param_1` is the state; `param_1[0x18]` is the index into the step-name list
used for operator messages and error text. Extracted mechanically from the
decompilation (`work/decomp/0040607c_FUN_0040607c.c`); "reply" is the byte the
state compares the received byte against.

| state | waits for reply | what it does |
|---|---|---|
| `0x01`–`0x06` | — | opening / reset / standby, no serial traffic |
| `0x07`,`0x08` | — | `FUN_0040ac70` — pushes a value into the comm object (line state / timeout) |
| `0x0b` | 32-byte identity | sends boot-entry `34 84 04` until exactly 32 bytes arrive |
| `0x0c`,`0x0d` | — | branch per CPU id (`param_1[0x34]` 1..4 = M/F/S/D), sets the flash window |
| `0x0e` | — | loads the two image descriptors, allocates the chunk buffer |
| `0x10` | `0xAA` | sends the 3-byte frame `34 84 <cpu>` where `<cpu>` = M:0, F:2, S:1, D:3 |
| `0x11` | `0x55` | sends the CPU model string (`ICOM3484M/F/S/D`) |
| `0x12` | — | drains RX and sends one `0x00` byte |
| `0x13` | `0x00` | waits for the echoed byte |
| `0x14` | — | sends `seed_byte = r/0xFF + r%0xFF` where `r = Random()` (31-bit) |
| `0x15` | `seed_byte ^ 0xFF` | radio must echo the inverted seed byte |
| `0x16` | — | sends the image variant byte (`0x1E` for all E8 images) and seeds the data encoder with `prev = variant ^ seed_byte`, `counter = 0x54` |
| `0x17` | `0xAA` | variant ACK |
| `0x18` | — | sends the image's 8-byte version record |
| `0x19` | `0xAA` | version ACK |
| `0x1a` | — | sends the image length as two bytes, **big-endian** |
| `0x1b` | `len >> 8` | radio echoes the high byte |
| `0x1c` | `len & 0xFF` | radio echoes the low byte |
| `0x1d` | — | sends chain-encoded loader; the stock MAIN receive loop does not echo each chunk |
| `0x1e` | `0xAA` | loader-complete ACK |
| `0x1f` | — | progress accounting (`(sent*0xFF)/total`), chunk size = record `+0x00` (256 or 128) |
| `0x23`–`0x26` | `0xFB` | addressed data, bulk data and closing sum |
| `0x27` | — | sends `FE FE 0F 01 FD` finish packet |
| `0x29` | — | sends wake-mode-off `34 84 05` |

Error/step-name indices seen in the machine: `4,5,6,7,9,10,0x0d,0x0e,0x0f,0x10,0x12,0x13,0x14,0x15,0x16,0x17`.

The name/state mapping is proven by the step-table anchors and the deterministic
PTY transcript below.

## Wire format (verified from the disassembly)

Two different things travel on the line: small **raw** handshake frames, and
**transformed** firmware bytes.

### Raw frames

| step | bytes | reply |
|---|---|---|
| `0x10` | `34 84 <cpu>` — cpu byte M:`00` F:`02` S:`01` D:`03`; `34 84 04` is the separate boot-entry frame at state `0x0b` | `0xAA` |
| `0x11` | `ICOM3484M/F/S/D` model string | `0x55` |
| `0x12` | `00` | `00` echoed |
| `0x14` | random seed byte | `seed ^ 0xFF` |
| `0x16` | variant byte | `0xAA` |
| `0x18` | 8-byte version record | `0xAA` |
| `0x1a` | `<len_hi> <len_lo>` big-endian image length | see below |
| `0x1b` | — | `len_hi` echoed |
| `0x1c` | — | `len_lo` echoed |

There is **no framing header, no length prefix and no checksum** around these:
each is a bare sequence sent with `WriteFile` (`FUN_0040aa9c` → thunk
`0x4a331e`). Loader chunks are echoed; application states use `0xFB`
keepalives.

### Firmware data

Every firmware byte is transformed **individually before transmission** by an
in-place chained map (`FUN_00408c6c`):

```
encode:  out = ((prev + counter) & 0xFF) ^ plain
         prev = plain                     # previous plaintext byte
         counter = (counter + 1) & 0xFF
```

Seeded per CPU image by `FUN_00408c58`, with `prev = outcome ^ seed_byte` and
`counter = 0x54` (that 0x54 is record field `+0x64`, identical for all four
CPUs). `seed_byte` comes from the random exchange in states `0x14`/`0x15`, so
the stream differs per run — the radio learns the seed because it echoes it
before the session starts.

The write loop (state `0x1d`) reads the image byte by byte, transforms it, and
sends it; the chunk size in the progress accounting is record field `+0x00`
(256 for M/S/D, 128 for F).

`tools/wirecodec.py` implements this (with a self-test):
`python3 tools/wirecodec.py --selftest`.

### Provenance of the bytes on the wire — MEASURED, corrects an earlier claim

Captured from the **stock, unpatched** updater against the pty
(`work/private-harness/capture-stock-main-loader.{log,payload}`): the 860 bytes of the
MAIN loader it sends are byte-for-byte

```
chain(plaintext M_loader)          # plaintext = work/images/M_loader.bin
```

0 mismatches over all 860 bytes, predicted by `tools/wirecodec.py` with only the
seed and version byte taken from the capture:

```python
Session.from_handshake(verchk=0x1e, seed=<captured>).encode(plain) == captured
```

**Correction:** `notes/CONTAINER.md` and an earlier revision of this file said
the wire carries `chain(K(image))` — the stored bytes. That is wrong. The
updater decrypts the embedded image before transmitting; the wire carries the
*plaintext* image, chain-encoded. The earlier reading only followed the
`memcpy` from the descriptor pointer and missed the decode that happens on the
stream (the buffer handed to the write loop holds plaintext).

Consequence for the project: a patcher should build images the way the
*updater* consumes them (XOR-6912 format on disk), and the radio receives
plaintext — so the radio does not need a keystream table at all, which explains
why none was found in the firmware.

## Deterministic read of the boot-mode exchange (supersedes the guessing)

Mechanical extraction of every `call 0x40aa9c` (the send routine) inside
`FUN_0040607c`, cross-referenced with the step-name list, gives an exact
state -> frame table. The state number **is** the index into the step-name
list; verified at four independent anchors (`0x0b`=Boot_Mode_ON,
`0x14`=ModelChk, `0x1d`=Firm_SendData, `0x1e`=Firm_WaitAA, `0x29`=Wake_Mode_Off).

### There are three different `34 84 xx` frames

| state | name | frame | notes |
|---|---|---|---|
| `0x0b` | Boot_Mode_ON | `34 84 04` | hardcoded `04`; *enter* boot mode |
| `0x10` | BitRate_00_First | `34 84 <cpu>` | `cpu` = M:00 F:02 S:01 D:03 from the record table |
| `0x29` | Wake_Mode_Off | `34 84 05` | hardcoded `05`; *leave* boot mode |

Other sends in the same table: `0x11` sends the model string (buffer from
record `+0x60`, length = stream size) and expects `0x55`; `0x12` sends a single
`00`; `0x14` sends `seed_byte`; `0x16` seeds the chain then sends one byte;
`0x18` sends an 8-byte frame; `0x1a` sends the length as two bytes big-endian;
`0x1d` streams the chain-encoded image; `0x23`–`0x27` send ROM-write packets
built by `FUN_0040819c`.

### Why the pty harness looped

State `0x0b` does not accept an ACK. It polls the receive count and branches:

```
n = RX bytes available
n < 1      -> send 34 84 04, clear RX, wait
n == 0x20  -> read one byte, branch (param[0x36] chooses state 0x0c or 0x0d)
n > 0x20   -> drain and do nothing
```

So the radio answers `34 84 04` with **exactly 32 bytes**. A flood of `0xAA`
lands in the `> 0x20` branch, which drains and waits, so every cycle timed out
(~16 s), fell through to state `0x29` (`34 84 05`), and `0x2a` reset the machine
to state 4 — the retry loop observed in the emulator.

### What the 32 bytes are

The reply is four 8-byte ASCII version records in wire order **M, S, F, D**.
MAIN and SUB carry the region letter at byte 5; `A` and `E` are accepted, `J`
is rejected by this updater, and the optional `X` qualifier must agree. The
updater validates the charset and compares each record byte-for-byte with the
version stored in the corresponding embedded image. Exact offsets, the
indirect CONTROLLER lookup and DSP UTF-16BE handling are in `INSTALL-PATH.md`.

## Captured transcript (stock updater + PTY, no radio)

`tools/harness/drive.py` supplies a valid synthetic identity block, so the
unpatched updater reaches its real transfer path without bypassing parser side
effects. The capture confirms the complete MAIN handshake, `ICOM3484M`/`0x55`
exchange, zero-byte echo, random seed with inverted echo, variant and version
exchange, 860-byte loader upload, and the full application stream below.

## The application-image phase

The loader (860 bytes) is sent bare: chain-encoded only, no framing. The
*application* image that follows sits inside three layers, all measured from
the live stream (`work/private-harness/capture-main-app.stream`):

1. **Chain transform** — continuous with the loader; the session is not
   re-seeded between the loader and the application image.
2. **Escaping.** Bytes `0xFA`–`0xFF` are sent as `0xFF` followed by the low
   nibble: `0xFA` -> `FF 0A`, `0xFB` -> `FF 0B`, `0xFF` -> `FF 0F`
   (`FUN_00408c9c`). Sync words and the terminating `0xFD` stay literal.
3. **Block framing.** After a literal `FE FE`, one type byte, then a 24-bit
   big-endian address and a 256-byte payload, both escaped:

   ```
   addressed   FE FE 08 <addr24> <256 bytes> FD
   bulk        FE FE 00 <addr24> <256 bytes> FD
   ```

### The `00 F0` address rule

The `F0` in the first bulk frame is **not** a frame constant — it is the high
byte of a 24-bit address. Both frame types carry the **absolute** flash
address in the CPU's window, so the image offset is always
`addr24 - 0xF00000` for MAIN:

| type | address range (MAIN) | resolved image offset |
|---|---|---|
| addressed (`08`) | `0xFFC000`…`0xFFFFFF` | `addr24 - 0xF00000` |
| bulk (`00`) | `0xF00000`…`0xFFBF00` | `addr24 - 0xF00000` |

The `08` is the addressed frame's type byte. Its first address byte is `0xFF`,
sent escaped as `FF 0F`, so the wire begins `FE FE 08 FF 0F C0 00` for
`0xFFC000`; the old reading treated `FE FE 08 FF` as a four-byte sync and then
read `0F C0 00`, which happened to give the image offset by accident but hid
the real address. Bulk addresses always have a zero low byte and a stride of
`0x100`.

The updater sends the last 16 KiB first as 64 addressed frames
(`0xFFC000`…`0xFFFFFF`, i.e. offsets `0x0FC000`…`0x0FFFFF`, every block
including erased ones), then bulk-streams `0xF00000`…`0xFFBF00`. A bulk block
whose 256-byte payload is entirely `0xFF` is omitted — that is the
erased-flash optimisation, not a capture gap.

### Why parsing broke at offset 749,496

The old deframer skipped four bytes after `FE FE 00` and read a 2-byte
little-endian index, so escaped address bytes were invisible to it. The first
bulk address with a high byte in `0xFA`–`0xFF` is `0xFA0000`; it starts at
decoded stream offset **749,213**, with `FF 0A` at 749,216–749,217. The old
reader drifted and stopped at 749,496, two bytes before the `0xFA0100` frame at
749,498. The same misreading affected the addressed frames: `FE FE 08 FF` is
type `08` plus the escaped first address byte `FF`, not a sync word.
`tools/wirecodec.deframe_stream()` now unescapes the 3-byte address before
consuming the payload and parses the whole stream.

### End of stream

The last data frame is the bulk block at `0xFFBF00` (image offset `0xFBF00`).
Two chain-encoded closing packets follow:

- `FE FE 01 1E C4 FD` — the 16-bit **sum of the plaintext image**, big-endian.
  `0x1EC4` equals `sum(M_app) & 0xFFFF` over all 1 048 576 bytes, including the
  omitted erased blocks. Built by `FUN_00409038` + `FUN_00408da0`.
- `FE FE 0F 01 FD` — the literal finish packet from `FUN_00408e14`.

The wire then switches back to unencoded handshake: raw `34 84 04`
(Boot_Mode_ON, state `0x0b`), not `34 84 05` (Wake_Mode_Off, state `0x29`).
It arrives 5.1 s after the closing packets (70.95 s → 76.04 s in the capture
log), consistent with a timeout and a sequence restart. The app then went
idle; the harness never presented another 32-byte identity block.

The capture therefore proves the complete image transfer and the updater's own
completion checksum, but **not** a normal post-transfer close-out. It ends at
953,985 stream bytes.

### Byte-exact reconstruction

`python3 tools/test_wirecodec.py` (or `tools/wirecodec.py --verify-capture`)
rebuilds the image and asserts:

- 3358 data frames: 64 addressed + 3294 bulk;
- 738 omitted blocks (`0x0CDD00`…`0x0FBEFF`), all `0xFF` in the image;
- addressed set = every block of `0x0FC000`…`0x0FFFFF`;
- bulk set = exactly the non-`0xFF` blocks below `0x0FC000`;
- reconstruction SHA-256 = `M_app.bin`
  `c69ea05a03ff9fad80c96e3259d877d8f4127afbaf9e8d85071124e53f1b4c9e`,
  zero mismatched bytes;
- closing sum `0x1EC4` = `sum(M_app) & 0xFFFF`.

So the image is fully recovered. The stream is not "954 KB of 1 MiB": it is
953,985 wire bytes carrying 1,048,576 plaintext bytes, because escaped bytes
cost one extra wire byte and 738 erased blocks are omitted.

The host-side close is decoded in `INSTALL-PATH.md`: after the finish packet it
waits the per-CPU timeout and reads no final ACK. Still unobserved are the exact
keepalive timing of a real radio and whether other CPU images use the same
addressed-region-first ordering.
