# SD / FAT — the card, the filesystem stack, and who owns it

Reference evidence; current installation and limits: [STATUS](STATUS.md).

How MAIN reaches the SD card, which purposes the layers serve, the
asynchronous request model that owns the work, and what must be true before our
code touches the card. Static evidence from `work/rx/` plus one live read on
1.28-E00 (session with no card activity).

The practical answer for PLAN-B 2.2 is in §7: **the FS is task-owned and
asynchronous, so there is no `fopen` we may call.** Our settings stay in data
flash; SD stays the editing path, reached by submitting the same job stock
submits.

## 1. Hardware and bus

| item | evidence |
|---|---|
| SD card on **SCI0 in clock-synchronous mode** (`TxD0`/`RxD0`/`SCK0` = **P20/P21/P22**), SCI0 register block `0x8824x` | `FIRMWARE-ARCH.md` pin table (service manual) |
| data CRC through the CRC unit (`0x88280` `CRCCR`, `0x88281` `CRCDIR`, `0x88282` `CRCDOR`) in the transfer helpers `FUN_fff9187e`, `FUN_fff919ba`, called from `FUN_fff925d9`, `FUN_fff926ee`, `FUN_fff923dd` | `TARGET-CODE.md` (byte-exact, it is not an image check) |
| card detect, chip select, and card power (`SD_CS`, `SD_SW`, `SD_SENC`, `SD_PTC`) | **unresolved**: the service manual names the balls but not the ports. Do not guess; see §6 |

Because the card is bit-banged/clock-synchronous SPI rather than SDIO, a card
operation is **not fast and not interrupt-driven**: expect it to block the task
that performs it for tens of milliseconds per 512-byte block.

## 2. Layers, named by their own strings

MAIN carries a complete filesystem stack. The strings identify it:

| layer | functions | proof |
|---|---|---|
| SCI0 SD transport | `FUN_fff9187e`, `FUN_fff919ba`, `FUN_fff923dd`, `FUN_fff925d9`, `FUN_fff926ee` | SCI0 registers + CRC unit use |
| FAT12/16/32 | volume probe writes the `FAT12   ` / `FAT16   ` / `FAT32   ` labels (`FUN_fff97331`, inside `FUN_fff97209`); cluster/FAT edits at `FUN_fff93d78`, `FUN_fff9402c`, `FUN_fff940b2`; directory freeing at `FUN_fff96549`; `FAT: ...` diagnostics at `0xFFFCCAF6`–`0xFFFCCCA` | string references in `M_app.strings.tsv` |
| file objects | `FUN_fff97209` builds a record `{0xFF, 0x00, 0x90, "GR-FILE ", ...}` — a **file handle** tagged `GR-FILE ` (8 bytes), size/flags at `+0x0B...` | the tag string is written at `0xFFFADAB8` |
| GRP_FS device/buffer layer | `FUN_fff980b7` ("no task environment"), `FUN_fff984ff` (buffer refs), `FUN_fff986c5` (file refs / busy / open count), `FUN_fff98c3a` (write failed), `FUN_fff98d5b` | `GRP_FS: ...` diagnostics at `0xFFFCCD01`–`0xFFFCCE5A` |
| request submission | `FUN_fff768d3` and the `0xFFF767xx`–`0xFFF76Exx` cluster | each copies a path, fills parameter slots, then activates a task (§3) |
| CSV / settings app layer | `FUN_fff11503` (dispatch), handlers `FUN_fff8046c`, `FUN_fff83a7c`, `FUN_fff84ef5`, context block `0x072C`–`0x0768` | §5 |

`FUN_fff9cb96` is a **`memcmp`**, not a path comparator: it is called with
lengths `0xC` (position records), `4`, `0x16`, `0x18`, `0x19` (paths). The label
"path compare" in `PLAN-B.md` is loose; it is a generic block compare.

## 3. The request model: asynchronous, task-owned

A submitter never touches the FAT layer. It fills a request and wakes a task:

1. Copy the path/name into RAM **`0x15B1D`** (second name `0x15B04`).
2. Fill parameter slots — observed sets: `0x29EC`, `0x29F0`, `0x29F4`, `0x2A04`
   (`FUN_fff768d3`), or `0x2A10`/`0x2A14`/`0x2A18`/`0x2A7C`/`0x2AC4`
   (`FUN_fff76B34`, `FUN_fff76D50`, `FUN_fff76DE3`).
3. `FUN_fff766f6()` definitively does exactly one thing:
   `FUN_fff00658(6)` → `FUN_fff005a6(6)`, i.e. **activate task 6**.
4. Poll `0x15AFA` (0 = idle/done, `0xFF` = error, low bit in `0x15AFB`) and the
   busy flag `0x15B84`, through `FUN_fff76e93`/`FUN_fff75b30`.

**Consequences, all proved by the above:**

- the FS needs a task environment (`GRP_FS: no task environment(%d)`) — calling
  the FAT/GRP_FS layer from a RAM module or a tick hook is not "just slow", it
  is unsupported;
- our code must not spin on `0x15AFA` inside a hook: the tick hook runs ~1130
  times/s in the operating loop and a blocking wait there stalls the radio;
- two requesters serialize through one task, so a settings import cannot race
  the GPS logger, voice recorder or CSV export *by design* — but it can be
  starved by them, and there is no queue depth to inspect yet.

**Not yet identified:** the task-6 executor — the function that reads those
parameter slots, decodes the operation, calls the FAT layer and writes
`0x15AFA`. It is in the `0xFFF767xx`–`0xFFF76Exx`/`0xFFF78xxx`–`0xFFF79xxx`
region, but the naive call graph cannot name it: see the tooling caveat in §8.

## 4. Paths

`C:` is the SD card. The directory table at `0xFFFCBF00`–`0xFFFCBF8E` (and a
second copy at `0xFFFCC248`–`0xFFFCC3C5`) names:

```
C:\ID-5100            C:\ID-5100\Csv            C:\ID-5100\Csv\RptList
C:\ID-5100\Setting    C:\ID-5100\Csv\YourMemory C:\ID-5100\Csv\GpsMemory
C:\ID-5100\Voice      C:\ID-5100\VoiceRec       C:\ID-5100\VoiceTx
C:\ID-5100\Gps        C:\ID-5100\QsoLog         C:\ID-5100\RxLog
C:\ID-5100\Reply
```

Confirmed against a real card (owner's, after the §6 runs): every one of those
directories exists, and file naming is `<prefix><date>_<nn>.<ext>` with the
sequence incrementing per save:

```
Setting\Set20000401_01.icf  Set20000401_02.icf   410791 bytes
Csv\RptList\Rpt20000401_01.csv                    191404 bytes
Csv\YourMemory\Your20221126_01.csv
Csv\GpsMemory\Gps20221126_01.csv
```

Two consequences worth carrying: the date comes from the RTC (this radio's is at
the default **2000-04-01**, which the file names and mtimes both show), and the
radio's own `Set*.icf` is **exactly the RT Systems format and size**
(410 791 bytes), so the settings-import path can target that format instead of
inventing one.

`C:\ID-5100\VoiceTx\voicetx1.wav` … `voicetx4.wav` are fixed literals
(`0xFFFCA00C`–`0xFFFCA06C`), i.e. voice memories are indexed names, not
directory scans.

## 5. CSV / settings dispatch (live-verified shape)

`FUN_fff11503(path)` memcmp's the path against the three CSV base names
(`0xFFFCA848` `C:\ID-5100\Csv\RptList`, `0xFFFCA85F` `YourMemory`,
`0xFFFCA879` `GpsMemory`, lengths `0x16`/`0x19`/`0x18`), picks a per-file
handler (`FUN_fff8046c`, `FUN_fff83a7c(0)`, `FUN_fff84ef5`), then fills a
**CSV context block**:

| address | field |
|---|---|
| `0x0730` | path pointer (the caller's buffer) |
| `0x0750` | per-file count/state from the handler |
| `0x075C` | constant `0x0D` |
| `0x0760` | zeroed |
| `0x0764`–`0x0766` | flag bytes derived from `FUN_fff8a219` output |
| `0x0768` | `0x13B88 >> 15` (a status bit from the fix block) |

The three CSV files are the memory-channel lists, so "Import CSV" and "Export
CSV" share this path dispatch — which is exactly the mechanism our settings
editor would use.

## 6. Live state on 1.28-E00

### 6.1 Idle, before any card activity

| address | value | reading |
|---|---|---|
| `0x0ACD8` (a global the C-library-shaped functions dereference) | `00000000` | unset: the FS has not been initialised/used |
| `0x15AFA`–`0x15B0F` (status/name block) | all `00` | no pending job, status idle |
| `0x2A10`–`0x2A2F` (request slots) | all `00` | request block empty |

### 6.2 A stock **SAVE SETTING** captured in RAM

One owner-driven save (SD CARD → SAVE → SETTING) left the whole job visible in
RAM *after* it finished, which is the useful part: no live polling was needed.

| address | value | reading |
|---|---|---|
| `0x15AFA` | `00` | status idle: the worker consumed it |
| `0x15AFB` | `FB` | **not the error flag it first looked like**: a second save that produced a new file left the same `FB`. `FUN_fff76e93` hands bit 7 to callers, but its meaning is unresolved |
| `0x15AFE`/`0x15AFF` | `02` `"ICF"` | name-type byte, then the **extension** |
| `0x15B03`/`0x15B04` | `02` `"Setting"` | second name field: the base name |
| `0x15B1D` | `"C:\ID-5100\Setting\Set20000401_01.icf"` | the full path the stock UI built |
| `0x2A10` | `0x401` (1025) | shared with the export (§6.3) |
| `0x2A14` | `0x634` (1588) | a **low-RAM pointer**, not a length (see §6.3) |
| `0x2A18` | `1` | shared with the export |
| `0x2A1C` | `0xE439` (58425) | not a length: the export reads `0x0704DACA` here |
| `0x2A20` | `0x26` (38) | operation-specific |
| `0x2A24` | `0x638` (1592) | pointer, 4 above `0x2A14` |

The filename's date field is **2000-04-01**, i.e. the radio's RTC is at a
default; every stock save will be stamped that way until the clock is set.

**A second save incremented the name.** Same operation, and the path became
`Set20000401_02.icf` → the radio had seen `_01`, so **the first save did create
a file**. Everything else was identical except `0x2A03`, which read `02` then
`03`; the parameter slots `0x2A10…0x2A24` did not change. So `0x2A03` is a
sequence/job id or a UI mode byte, not an operation code — unresolved.

**A save re-initialises the serial port — it does not restart MAIN.** Both
saves left the channel answering at the stock 9600, yet the pool's module
pointer (`0x1C00C`, zeroed only by `plat_entry`) was still `0x0001D000`
afterwards, and `0x1C000` still held `NI7O`. So there was **no reset**: the
settings-apply path re-initialised SCI5 at the configured DATA-jack rate, which
kills our 153600 switch. The export (§6.3) left 153600 intact, so this belongs
to the save/apply path specifically.

Two rules follow: after a `SAVE SETTING`, re-run `dbg.py baud 153600`; and use
`peek 0x1C00C 4` (`0` = a reset happened) rather than the baud rate to tell a
restart from a serial re-init — the rate alone reads like a reboot and misled
me once.

**The link can go silent during a save.** A 98 KB sweep aborted mid-way: the
main-loop hook that answers us lives in the task doing the write, and `dbg.py`
(three tries, 0.6 s each) is still too impatient. `snap --resume` continues
where a sweep stopped; do not poll during a card operation at all — read the
request block afterwards, as above.

### 6.4 What the card showed (ground truth for §6.2/§6.3)

| check | result |
|---|---|
| both `SAVE SETTING` runs | **wrote**: `Set20000401_01.icf`, `_02.icf`, 410 791 bytes each, same size as the RT Systems pull |
| the two saves | differ at **one text field** (offset 405 886, inside the settings hex dump) plus block checksums → a faithful snapshot with something time- or counter-dependent, not a fixed blob |
| repeater-list export | **wrote** `Csv\RptList\Rpt20000401_01.csv`, 191 404 bytes, header seen = the channel CSV format |
| `\ID-5100\Voice\` | **empty** → the `Voice\<date>` path captured in RAM produced no file |
| mtimes | 2000-03-31/04-01 → the RTC default is visible end to end |

So `0x15AFB = FB` is **not** the export's or the save's error status in any way
we can prove: saves wrote and the export wrote. It may belong to the
`Voice\<date>` job that produced nothing. Leave it unresolved rather than
assigning a meaning.

Same reading method, done immediately after the saves:

| address | value | reading |
|---|---|---|
| `0x15AFA` / `0x15AFB` | `00` / `FB` | idle, same `FB` as the saves — **not** an error flag |
| `0x15AFE` / `0x15AFF` | `01` / `"CSV"` | so `0x15AFE` is a **file type**: `01` CSV, `02` ICF |
| `0x15B04` | `00` then stale `"etting"` | empty base name, tail of the previous job not cleared |
| `0x15B1D` | `"C:\ID-5100\Voice\20000401"` NUL `"20000401_01.csv"` | directory path, then the short name in the same buffer |
| `0x2A10` / `0x2A18` | `0x401` / `1` | unchanged from the saves |
| `0x2A14` / `0x2A24` | `0x734` / `0x758` | pointers that moved with the job — these slots hold RAM addresses |
| `0x2A1C` | `0x0704DACA` | **cannot be a length** (117 624 010); a hash, stamp or counter |
| `0x2A20` | `0x89` (137) | operation-specific |
| `0x2A03` | `03` | also `03` on the second save → a **sequence counter**, not the operation code |
| MAIN restart | **no** | still 153600 afterwards (and see §6.2's pool test) |

Three corrections this forces on the earlier reading: `0x15AFB = FB` is benign,
`0x2A1C` is not a file length, and `0x2A03` does not encode the job type. The
operation must be encoded elsewhere (the `0x15AFE` file type, or the wrapper that
built the job) — the next comparison is two exporters that differ in one axis.

**One unresolved oddity, now with the card's answer:** the export block's path
read `C:\ID-5100\Voice\20000401` + `20000401_01.csv`, but the card shows the
export wrote **`Csv\RptList\Rpt20000401_01.csv`** and `\ID-5100\Voice\` is
**empty**. So the job whose path was left in `0x15B1D` is *not* the export, or a
second job (same `<date>_<nn>` naming, `Voice` directory) ran afterwards and
produced nothing. Either way:

- **post-hoc buffer reads are reliable for `SAVE SETTING`** (that path matched
the card exactly, twice), **but not for the export**;
- treat the **card as ground truth** whenever both are available;
- a `Voice\<date>` job with the same naming scheme exists and needs naming
  (candidates: the voice recorder's "next free name" query, or a log index).
  `FUN_fff59090` is the only code that references `C:\ID-5100\Voice`
  (`0xFFFCBF00`), so start there.

## 7. Next: what remains of the map

The card (§6.4) settled what the RAM could not. Remaining, in order:

1. **The operation code.** `0x15AFE` separates CSV (`01`) from ICF (`02`), so it
   is the closest thing to an opcode; confirm by exporting `YourMemory` or
   `GpsMemory` and reading the same block (same type byte, different path and
   parameters). The wrapper that *builds* the job is the other candidate: the
   `0xFFF767xx`–`0xFFF76Exx` submitters differ in which slots they fill.
2. **The `Voice\<date>` job** that left the export's buffer without writing a
   file (§6.3). `FUN_fff59090` is the only reference to the `Voice` path.
3. **The FAT volume/cache.** `0x0ACD8` was still zero after a successful write,
   so the FS does not keep its volume struct there; `snap` before/after a known
   write and diff for 512-byte-aligned changes instead.

Then the executor (§3) can be named from the opcode it dispatches on.

## 8. Tooling caveat for whoever picks this up

`work/rx/M_app.functions.tsv` **sizes are unreliable at boundaries** (they
disagree with the listing; e.g. a function reported as 91 bytes is referenced
hundreds of bytes away). A call graph built from that table attributes calls to
the wrong function — this is what blocked naming the task-6 executor here. Use
the Ghidra project's function list, or derive boundaries from the listing, when
attribution matters.

## 9. What this means for our settings (PLAN-B 2.2)

- **Data flash is ours** (32 KB, no stock reference): A/B records with
  magic/seq/CRC, written from our hook. No FS involvement, no task dependency.
  That remains the recommendation for the APRS settings store.
- **SD is the editing path only**: submit the same job stock submits, or have
  the owner prepare the file and read it once at boot. Do not call the FAT layer
  from a hook, and never `busy`-wait inside the tick.
- Before relying on any of it, the executor and opcode encoding must be named
  (§7) — otherwise we are reverse-engineering by trial on the owner's card.
