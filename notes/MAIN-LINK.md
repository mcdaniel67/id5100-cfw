# MAIN-LINK — the MAIN side of the MAIN↔CONTROLLER protocol

Reference evidence; current installation and limits: [STATUS](STATUS.md).

What the MAIN (RX600) firmware does on the serial link to the CONTROLLER: how
frames are framed, where their payloads land, the 0x444-byte settings store, the
dirty/busy flags, and what is *not* proven.

Companion: `notes/HEAD-UI.md` (the controller's side; not edited here).
Its open item 3 — "map the receive dispatcher for offsets below 0x444" — is
partly answered below, and partly shown to be **the wrong shape**: on MAIN there
is no per-offset handler table for inbound frames.

Excluded by instruction: scheduler internals, keying and audio.

Reproduce:

```sh
# which instructions reference each link constant
python3 tools/rx/main_link_map.py --listing work/rx/M_app.lst
# field map of the 0x444-byte store (offsets + reference counts)
python3 tools/rx/main_link_map.py --decomp work/rx/M_app.decomp
```

---

## 1. Link hardware and state variables (proof)

| item | value |
|---|---|
| link | **SCI1**, registers at `0x88248` (`TX_DATA`/`RX_DATA` = P26/P25) |
| init | `FUN_FFFFC1BB` — `SMR 0x13`, `BRR 0x30`, `SCMR 0xF2`, `SEMR 0x10`, then `SCR 0x30` |
| RX byte counter | `0x17CBB` |
| RX buffer | `0x17875` (TX) / `0x17877` (payload) |
| TX length | `0xD51E` (16-bit) |
| TX index | `0xD520` |
| TX state | `0x17CBC` (`0xFF` idle, `0xFD` done) |
| link flags | `0x1207A` (see §5) |
| link "reload" flag | `0x12423` bit 0 |

Both directions share one buffer pair at `0x17875`; RX and TX are time-separated
by a handshake on `0x1207A` bit 0.

## 2. Framing — the two directions are *not* symmetric (proof)

### CONTROLLER → MAIN (receive, `FUN_FFF8FBAD`)

```
FE  <offset:1>  <data …>  FD
```

- `offset` ≤ `0x43`; the data is copied to **RAM `0x12036 + offset`**, a **0x44-byte
  block**. Out-of-range offsets (`offset > 0x43`, or `offset + len - 1 > 0x43`)
  are dropped, as is any frame longer than `0x45` bytes.
- If the first payload byte is **`0xF0`**: `0x1207A = 0` and `FUN_FFF6440B`
  runs (clears `0x12049`, `0x1204A`, `0x12005`, `0x10D4`).
- If it is **`0xF1`**: clears `0x1207A` bit 7.
- `0xFF` has separate handling in the byte loop (handshake/escape); `0xFE`
  restarts a frame, `0xFD` closes one.

**There is no offset dispatch table on this path.** MAIN treats the inbound
block as one flat 0x44-byte structure and copies by offset; consumers read
fields out of `0x12036` later (§4).

### MAIN → CONTROLLER (transmit, `FUN_FFF8FAE3`)

```
FE  <offset_hi> <offset_lo>  <data …>  FD
```

- `offset` is **16-bit** here, unlike the inbound 1-byte offset.
- `FUN_FFF8FAE3(offset, buf, len)` stores `offset>>8`, then `offset&0xFF`, then
  the data, sets `0xD51E = len + 2`, and starts the transfer with `0xFE`.
  The TX ISR at FFF8FB45 encodes literal FD, FE and FF as FF followed by
  their low nibble. The head's USART3 handler and publish copies are
  exercised by [the head display drill](HEAD-UI.md).
- Two payloads are proven:
  - `FUN_FFF8F944` — **the whole 0x444-byte settings block** from RAM `0xC94`
    (offset `0`), after copying it to `0x10D8` as a staging buffer;
  - `FUN_FFF8FAAB` — a **17-byte record at offset `0x444`** whose last two bytes
    are `0x0D 0x0A` (`CR LF`), body otherwise zeroed.

So the MAIN→CONTROLLER offset space is `0 … 0x443` = settings block,
`0x444` = the small record. This matches `HEAD-UI.md`: "copies `data` to
`inbound + offset` when `offset < 0x444`".

### Delta sender (`FUN_FFF8F980`)

When `0x12423` bit 0 is set, the sender compares the live block (`0xC94`)
with its shadow (`0x10D8`) region by region and sends each changed run with
`FUN_FFF8FAE3`: `+0x000` (7), `+0x008` (0x60), `+0x068` (0x14C), `+0x1B4`
(0x190), `+0x344` (0xFC), `+0x440` (1). The APRS draw list at `+0x340..+0x43F`
travels this way; MAIN sets bit 0 after changing it. Every caller of the
sender is foreground (main loop FFF63B9C/FFF63D29, apply routines, startup
sync FFF8F79A); no vector reaches it. Besides the sender, the reset clear
FFF643E3 and four screen rebuilds touch the whole block by pointer: FUN_fff14fa4,
fff15035, fff150b8 and fff16feb each `memset(0xC9C, 0, 0x438)` (+0x008..+0x43F)
before refilling stock fields. FUN_fff14b7a runs the rebuild on `0x12423` bit
0x20 (about twice a second on dual-watch home) and FUN_fff63d29 calls the
sender right after it, so a cleared draw list reached the head before MAIN's
tick could restore it (bench, 2026-12-10: the side flickered). MAIN 1.61
shortens the four clears to 0x338, so they stop at +0x33F; MAIN clears its own
home record off home.

## 3. The 0x444-byte store (RAM `0xC94`) — MAIN owns it

| fact | evidence |
|---|---|
| size `0x444`, cleared to zero on reset | `FUN_FFF643E3` (`for 0x444: *p = 0` at `0xC94`), then `FUN_FFF25676`, `FUN_FFF255CC` |
| staged and sent whole to the controller | `FUN_FFF8F944`: copy `0xC94`→`0x10D8`, `FUN_FFF8FAE3(0, 0x10D8, 0x444)` |
| per-unit defaults live in flash, not EEPROM | see `notes/SETTINGS-STORAGE.md` (0x24C settings block is a *different* store) |

### Field map method

The store is one contiguous RAM object (`0xC94` … `0x10D7`), so **every global
the decompiler names inside that range is a field of it**. Counting named
references per byte gives a field map without inventing anything:

- **98 distinct bytes** of the 1092 are referenced by name somewhere;
- the remaining **994 bytes have no named access** — they only move as part of
  the whole-block copy. Unattributed is not the same as unused.

Contiguous runs with named references, offset relative to `0xC94`
(`refs` = total named references across the run):

```
+0x0000..+0x0001     2 B  refs  26 *
+0x0003..+0x0005     3 B  refs  13
+0x0008..+0x0009     2 B  refs   6
+0x002f..+0x002f     1 B  refs   1
+0x0055..+0x0056     2 B  refs  76 *
+0x005f..+0x005f     1 B  refs   1
+0x0063..+0x0063     1 B  refs   1
+0x0067..+0x0068     2 B  refs  17
+0x0088..+0x008d     6 B  refs  32 *
+0x0090..+0x0090     1 B  refs   2
+0x0093..+0x0094     2 B  refs   2
+0x009b..+0x009c     2 B  refs   3
+0x00a1..+0x00a1     1 B  refs   1
+0x00a3..+0x00a4     2 B  refs   3
+0x00a6..+0x00a6     1 B  refs   2
+0x00a9..+0x00a9     1 B  refs   1
+0x00ab..+0x00ab     1 B  refs   1
+0x00ad..+0x00ad     1 B  refs   2
+0x00bc..+0x00bc     1 B  refs   1
+0x00c0..+0x00c0     1 B  refs   1
+0x00c9..+0x00c9     1 B  refs   2
+0x00cd..+0x00cd     1 B  refs   1
+0x00d7..+0x00d7     1 B  refs   1
+0x00e0..+0x00e0     1 B  refs   2
+0x00e8..+0x00e9     2 B  refs   2
+0x00ed..+0x00ed     1 B  refs   1
+0x00f2..+0x00f2     1 B  refs   1
+0x00fb..+0x00fb     1 B  refs   1
+0x011c..+0x011c     1 B  refs   1
+0x0120..+0x0120     1 B  refs   1
+0x0128..+0x0128     1 B  refs   2
+0x0149..+0x0149     1 B  refs   1
+0x014d..+0x014d     1 B  refs   1
+0x015b..+0x015b     1 B  refs   1
+0x0169..+0x0169     1 B  refs   1
+0x016d..+0x016d     1 B  refs   1
+0x017c..+0x017c     1 B  refs   1
+0x0180..+0x0180     1 B  refs   1
+0x0188..+0x0188     1 B  refs   2
+0x0194..+0x0194     1 B  refs   4
+0x0196..+0x0196     1 B  refs   3
+0x0199..+0x0199     1 B  refs   1
+0x01b2..+0x01b2     1 B  refs   1
+0x01b4..+0x01b7     4 B  refs  23 *
+0x01bf..+0x01bf     1 B  refs   1
+0x01c7..+0x01c8     2 B  refs   2
+0x01dd..+0x01de     2 B  refs   2
+0x01e4..+0x01ed    10 B  refs  41 *
+0x01f0..+0x01f0     1 B  refs   2
+0x01f5..+0x01f5     1 B  refs   1
+0x01f7..+0x01f7     1 B  refs   2
+0x01fb..+0x01fb     1 B  refs   1
+0x01ff..+0x01ff     1 B  refs   3
+0x0202..+0x0202     1 B  refs   1
+0x0205..+0x0205     1 B  refs   4
+0x020b..+0x020b     1 B  refs   2
+0x020f..+0x020f     1 B  refs   1
+0x0212..+0x0212     1 B  refs   1
+0x0215..+0x0215     1 B  refs   3
+0x0217..+0x0217     1 B  refs   1
+0x021a..+0x021a     1 B  refs   1
+0x02a8..+0x02a8     1 B  refs   1
+0x02ac..+0x02ad     2 B  refs   2
+0x0328..+0x032a     3 B  refs  13
+0x033a..+0x033a     1 B  refs   2
+0x0440..+0x0440     1 B  refs   1
```

The starred runs are the hot ones. Note the shape of the map: a handful of dense
fields (`+0x55..+0x56`, `+0x88..+0x8d`, `+0x1b4..+0x1b7`, `+0x1e4..+0x1ed`)
among a long tail of isolated single-byte flags.

### Sampled characterisation (what the code shows, no names)

| store offset | symbol | observed behaviour |
|---|---|---|
| `+0x0000` | `0xC94` | compared with `2` to select a path in `FUN_FFF14B2D` |
| `+0x0005` | `0xC99` | set to `1` by both apply routines |
| `+0x0056` | `0xCEA` | bit field: `& 0x3f ∨ 0xc0`, bits 7 and 6 driven from `0x138F9`/`FUN_FFF2C62E` |
| `+0x0088` | `0xD1C` | 1-byte boolean, assigned `param >> 31` (i.e. flag from an argument) |
| `+0x01b4` | `0xE48` | 1-byte flag, cleared in `FUN_FFF16CB7` |
| `+0x01e4` | `0xE78` | 1-byte boolean, same `param >> 31` idiom |

These are *the kind of thing* the field is (selector / flag / bit field), which
is all the code supports. Nothing here justifies a name like "channel name" or
"APRS enable".

The controller note's `0x50`-offset/`0x11`-byte note refers to the controller's
own outgoing block, not this one.

## 4. Offset → consumer map for the inbound 0x44-byte block (`0x12036`)

Only offsets with a reader in the code are listed. Names are deliberately not
invented.

| offset | read by | observed use |
|---|---|---|
| `+0x00` (`0x12036`) | `FUN_FFF15222`, `FUN_FFF35800`, `FUN_FFF62EE0`, `FUN_FFF633C1`, `FUN_FFF63F62`, `FUN_FFF643F9` | compared against `0`, `3`, `4`; `FUN_FFF643F9` walks the whole block |
| `+0x01` (`0x12037`) | `FUN_FFF62EC3` | compared against `3` |

`HEAD-UI.md` documents its field `0x00` as "state; writes 4 or 5 from
key/PTT conditions — TX meaning unproven". The MAIN-side comparisons with `0`,
`3`, `4` are consistent with that, but **no MAIN-side code observed here gives
the byte a TX meaning**, so the earlier caution stands.

`FUN_FFF643F9` turns out **not** to be a reader: it copies 0x44 bytes from
flash `0xFFFC9AA9` into `0x12036`, i.e. it installs the default live-state block.
That flash image is the best reference for the block's shape:

```
+0x00  00 03 30 30 30 30 30 30 30 30 30 30 30 30 00 00   |..000000000000..|
+0x10  00 00 00 00 00 01 80 01 80 00 00 00 20 20 20 20   |............    |
+0x20  .. 0x43 all 0x20 (spaces)
```

So the defaults show a 12-character field starting at `+0x02` (filled with
ASCII `0`), two byte pairs at `+0x15..+0x18` (`01 80 01 80`), and a blank
(space-filled) tail from `+0x1c`. Recorded as **defaults**, not as meanings.

**Live observation (debug channel, 2026-12-03)** of the inbound block while
the owner turned both dials and pressed keys (`dbg.py watch 0x12036 68`):

| offset | RAM | meaning | observed |
|---|---|---|---|
| `+0x10`, `+0x11` | `0x12046`, `0x12047` | key/touch event, nonzero only while held | `1D 04` and `1D 01` for hard keys (QUICK, MENU in that order); `06 09`, `05 05`, `05 06` for screen touches (coarse grid) |
| `+0x13` | `0x12049` | first dial: running click counter | 0→4→0 for 4 clicks and back |
| `+0x14` | `0x1204A` | second dial: running click counter | 0→4→0 |
| `+0x01` | `0x12037` | `3` at rest | the update-check gate reads it |

Exact key-code ↔ key naming beyond QUICK/MENU needs one press per key.

All other offsets of the 0x44 block: **no reader found** in this pass. Reads
could still happen through computed pointers, which this scan cannot resolve.

## 5. Dirty / busy semantics (proof of mechanism, partial proof of meaning)

`0x1207A` (byte) is the link's state word:

| bit | evidence |
|---|---|
| `0x01` | set when a frame completes without having been consumed — the RX handshake bit checked by `FUN_FFF8FBAD` |
| `0x02` | TX in progress: `FUN_FFF8FAE3` sets it before starting a transfer, `FUN_FFF8F81C` refuses to start while it is set |
| `0x04` | set after an inbound offset-frame is applied |
| `0x08`, `0x10`, `0x20`, `0x40`, `0x80` | each selects a different *outbound* kind in `FUN_FFF8F81C` (whole block, small record, "delta", others). Scheduler detail — out of scope, listed only so the bits are not mistaken for data |

Apply paths are additionally selected by `0x7A4` bits `0x01/0x02/0x04` in
`FUN_FFF14B2D`, and both apply routines (`FUN_FFF14C49`, `FUN_FFF14DAD`) spin on
`0x1207A & 0x10` and `0x12423 & 1` — i.e. **the settings apply waits for the
link to drain before and after**. That is the dirty/update contract in one
sentence: *MAIN mutates its 0x444 store, marks a kind bit, and applies only when
the link is idle.*

## 6. Display items — not resolved, and not guessed

`HEAD-UI.md` notes that the display vocabulary is MAIN's. On the link I
found **no request/response ID table** for display items. The nearest candidate
is the 17-byte `offset 0x444` record (`CR LF` terminated, otherwise zero), which
looks text-like but whose purpose is unproven; `FUN_FFF6442B` only zeroes it.

So: **display-item IDs remain unknown on the MAIN side.** Recording that is more
useful than inventing a numbering.

## 7. Proof / inference / unknown

| claim | status |
|---|---|
| link is SCI1 at `0x88248`, init `FUN_FFFFC1BB` | **proof** |
| controller→MAIN frame `FE <off:1> <data> FD`, applied at `0x12036+off`, limit `0x43` | **proof** |
| MAIN→controller frame `FE <off_hi> <off_lo> <data>`, `len+2` in `0xD51E` | **proof** |
| MAIN sends the whole 0x444 block from `0xC94`, plus a 17-byte record at `0x444` | **proof** |
| no per-offset handler table exists on the MAIN receive path | **proof** (the parser copies; nothing dispatches) |
| inbound offsets `0x00`/`0x01` are state bytes with values 0/3/4 | **proof of comparison**, meaning unknown |
| `0x1207A` bit meanings | **proof of mechanism**, meaning of `0x08`–`0x80` partial |
| apply waits for link idle | **proof** |
| the 0x444 block's field layout beyond `+0x00/+0x05/+0x56` | **unknown** |
| display-item request/response IDs | **unknown** — not found |
| who initiates a whole-block sync (MAIN push vs controller request) | **unknown** — both directions have the plumbing |

## 8. Next evidence that would close the gaps

1. **Offset usage sweep on MAIN.** Find every reader of `0x12036..0x12079` —
   including computed accesses (`FUN_FFF643F9` iterates the block) — to attribute
   the remaining inbound fields. That is static work on the existing exports.
2. **Writer sweep on `0xC94...0x10D7`.** The 0x444 store's field sizes can only
   be established by the code that writes each range; nothing so far justifies
   naming fields.
3. **Display transport.** Search the controller image (`work/images/F_app.bin`)
   for the counterpart of the `0xF0`/`0xF1` commands and for any ID that MAIN
   echoes back — the controller note's open item.
4. **Bench (later):** capture one sync at both ends and diff against the frame
   layouts above; that would confirm the 16-bit vs 8-bit offset asymmetry, which
   is unusual enough to be worth verifying before anything is built on it.
