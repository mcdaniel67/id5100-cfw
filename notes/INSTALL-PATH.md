# Install path — static semantics of the E8 updater

Reference evidence; current installation and limits: [STATUS](STATUS.md).

This note closes the host-side install semantics of the E8 updater from the
binary alone: the 32-byte identity block, the model/version/variant
comparisons, CPU ordering, and the ACK/timeout/close flow. It also states which
image bytes the host compares, so a patch can be checked for side effects.

Everything here is static (Ghidra decompilation at `work/decomp/`, `objdump`,
and the E8 `.data` tables), with one addition: the install *selection* it
describes is also executed against the real EXE over a pty under Wine (see
"Install selection" below). No radio and no serial port is ever involved. Wire
framing details (escape/frame shapes, reconstruction of the captured MAIN
stream) stay in `notes/PROTOCOL.md`; this note does not repeat them.

## Session model

The updater writes **one CPU per boot cycle**. After a CPU finishes it resets
the boot lines and re-enters boot mode for the next one; it only returns to the
operator screen when no CPU is left or the operator aborts.

```
state 0x0b  send 34 84 04 (enter boot)
             radio replies exactly 32 bytes -> copied to clsMainSeq+0xd9
             +0xd8 == 0 ? state 0x0c : state 0x0d
state 0x0c  first 32-byte block: validate all four CPUs, decide "update needed"
state 0x0d  later blocks: pick the next CPU whose version differs
state 0x0e  load that CPU's loader+app from .data and decrypt
state 0x0f  comm timeouts; ~5 s line settle
state 0x10  send 34 84 <cpu>            M 00, S 01, F 02, D 03   reply 0xaa
state 0x11  send model string "ICOM3484M/F/S/D"                   reply 0x55
state 0x12  drain RX, send one 00
state 0x13  receive the 00 echo
state 0x14  send seed_byte = (Random() & 0x8000ffff); /0xff + %0xff
state 0x15  receive seed_byte ^ 0xff
state 0x16  send variant byte (see "Variant" below)
state 0x17  reply 0xaa
state 0x18  send 8-byte version frame (image version; "0.00-000" for DSP)
state 0x19  reply 0xaa
state 0x1a  send loader length, big-endian 16-bit
state 0x1b  receive length high byte
state 0x1c  receive length low byte
state 0x1d  send chain-encoded loader; echo handling is a host-path detail
state 0x1e  reply 0xaa
state 0x1f  progress accounting
state 0x20  progress timer
state 0x21  M/F/S -> 0x22, DSP -> 0x23
state 0x22  set the app cursor
state 0x23  addressed-region frames, 0xfb keepalives
state 0x24  bulk app frames, 0xfb keepalives
state 0x25  bulk app frames; DSP sends the closing sum before its last block
state 0x26  closing 16-bit sum packet, 0xfb keepalive
state 0x27  finish packet
state 0x28  wait one timeout, then state 0x0a (boot reset) for the next CPU
state 0x29  send 34 84 05 (leave boot mode)
state 0x2a  state = 4, session counter++, status 0x17
```

`+0xd8` is cleared in state 4 and set in state 0x0c, so the first identity block
of a run goes through 0x0c and every later one through 0x0d.

When the comm layer reports an error, `FUN_00408958` maps the current state to
an error index and state 3 (retry): 4=`Boot` for states 9/0x10/0x11, 6=`FirmUpload` for
0x13/0x15, 0xd=`Version` for 0x17, 7=`Product` for 0x1b–0x1e,
8=`RomData` for 0x22, 9=`WakeAgain` for 0x21/0x23–0x26, default 0xc=`Model`.
The error-name list is `None, RomImage_Open, RomImage_Format, ComOpen, Boot,
Bitrate, FirmUpload, Product, RomData, WakeAgain, MisMatch, Unknown, Model,
Version` (indexes 0–13). State 0x19 maps to index 0x0f, one past that list; E8
has no message there.

## The 32-byte identity block

State 0x0b reads exactly 32 bytes straight into the sequence object:

```
FUN_0040ab08(comm, clsMainSeq+0xd9, 0x20)
```

The block is four 8-byte ASCII records. They are **version strings**, not
separate model/region fields: byte `+5` of the string is the region letter.

| wire slot | object offset | CPU | parser index |
|---|---|---|---|
| 1 | `+0xd9` | MAIN | 1 |
| 2 | `+0xe1` | SUB | 3 |
| 3 | `+0xe9` | CONTROLLER | 2 |
| 4 | `+0xf1` | DSP | 4 |

So the wire order is **M, S, F, D**, while the record-index order used by the
rest of the app is **M, F, S, D**. The region letter is read at `+0xd9+5`
(`0xde`) for MAIN and `+0xe1+5` (`0xe6`) for SUB; MAIN's `+6` (`0xdf`) is the
`X` qualifier.

`FUN_00408400(seq, &flag, index)` per record:

1. **Region** (MAIN and SUB only):
   - `A` or `E` → region flag 0; `J` → 1; anything else → invalid.
   - SUB `X` is accepted only if MAIN `+6` is also `X`; otherwise it forces 0.
2. **Charset**: `FUN_0040855c` accepts alphanumerics plus `-`, `.` and space.
3. **Placeholder mask**: `FUN_004085ac` compares the record with a literal
   per-CPU mask. An exact match is **not** an error: the stock updater
   presented with the boot server's `X.XX-EXX` + 3× `X.XX-XXX` selects MAIN
   (PTY harness, then the real radio; `BOOT-BLOCK.md`). Masks:
   MAIN `X.XX-EXX` @ `0x4a6876`, F/S/D `X.XX-XXX` @ `0x4a687f`, `0x4a6888`,
   `0x4a6891`.
4. **Version**: the record is compared byte-for-byte with the version string
   stored in that CPU's image (next section).

The first block (state 0x0c) additionally requires that the region flags after
MAIN and SUB agree and that the final flag is 0. **A `J` (Japan) radio is
rejected** before any write; `A` and `E` are both accepted.

## Per-CPU metadata (record table at `0x6c1a38`, stride `0x68`)

| field | MAIN | CONTROLLER | SUB | DSP |
|---|---|---|---|---|
| model string | `ICOM3484M` | `ICOM3484F` | `ICOM3484S` | `ICOM3484D` |
| base `+0x0c` | 0 | `0x08000000` | 0 | 0 |
| write window `+0x04..+0x08` | `0xf00000–0xffffff` | `0–0xbf7ff`* | `0–0x17fff` | `0x10000–0x3ffff` |
| addressed region `+0x28..+0x2c` | `0xffc000–0xffffff` | `0–0x3fff` | `0–0x3fff` | none (`0,0`) |
| version address `+0x24` | `0xf00480` | `0xbf7f8` → ptr* | `0x41c4` | `0x1000e` |
| version bytes | `1.22-E00` | `1.21-000` | `1.01-E00` | UTF-16BE `1.14-000` |
| variant address `+0x20` | `0xffc000` | `-1` | `0x500` | `-1` |
| variant bytes | `CTCSS AGC\0` | — | `CTCSS AGC\0` | — |
| chunk `+0x00` | 256 | 128 | 256 | 256 |
| timeouts `+0x48..+0x54` | 8000/8000/12000/5000 | 8000/15000/8000/2000 | 8000/8000/5000/2000 | 16000/16000/8000/2000 |
| counter seed `+0x64` | `0x54` | `0x54` | `0x54` | `0x54` |

All addresses are in the stream's coordinate space (`flash address - base`),
which is the image offset for the CONTROLLER and the flash address for the
others. For the CONTROLLER the absolute window is
`0x08000000–0x080bf7ff` (`*` above): the record stores it relative to the
`0x08000000` base. The CONTROLLER version is indirect: the 4 bytes at
`0xbf7f8` are a little-endian **flash** pointer `0x08084c04`; subtracting the
base gives image offset `0x84c04`.

The write windows matter as much as the comparisons:

- MAIN and SUB are written in full.
- CONTROLLER is written `0x0–0x0bf7ff`: the last `0x20` bytes of the stored
  784 416-byte image are **not** written.
- DSP is written `0x10000–0x3ffff`: the first 64 KiB of the stored 256 KiB
  image is **not** written. The reason is not established (likely a
  boot/loader region); the updater itself only ever sends the upper 192 KiB.

## Checks

### Model / region (`FUN_00408400` group)

The host never receives a model string from the radio. The radio's model is
inferred from the identity block (four version records + region letters), and
the host *sends* its own model string in state 0x11 and waits for `0x55`. The
only model rejection paths are the identity parser's (charset, region,
placeholder) and the `Model` error from unrelated comm failures.

### Version (`FUN_004085ac`, state 0x0c/0x0d)

For each CPU the 8-byte identity record is `memcmp`'d against the image's
version string:

- MAIN/SUB/CONTROLLER: 8 bytes read at `+0x24`.
- CONTROLLER: the `+0x24` value is an image offset to a 4-byte pointer; the
  pointer minus base is the version offset.
- DSP: the record is expanded to 16 bytes (`00 <byte>` pairs) and compared
  with the UTF-16BE version in the image.

`FUN_00408510` walks records 1..4 (M, F, S, D) and returns the index of the
first record whose version differs from the image, or 5 if all four match (or
the first record with a parse/region error).

- State 0x0c: all four match → state 0x29 (nothing to do). Any negative
  mismatch (radio older) → state 5 with status 0x15; otherwise (radio newer) →
  state 5 with status 0x16. Both proceed to the Ready screen; the status code
  selects the operator page.
- State 0x0d: parse error → state 4 with status 0x0e and that CPU; Japan → state
  0x29 with status 0x10; return 5 → state 0x29 (done); return > current CPU →
  select it and advance; otherwise → state 4 with status 7 (a CPU that did not
  take the update).

So the app updates every CPU whose identity version differs, in M→F→S→D order,
and stops when the radio reports matching versions for all four.

### Variant byte (state 0x16)

Before the version frame, the app reads 10 bytes at `+0x20` from the image:

| image bytes | variant byte |
|---|---|
| `P-SCAN ON\0` | `0x63` |
| `CTCSS AGC\0` | `0x1e` |
| `MSK TRAIN\0` | `0x28` |
| anything else | `0x0a` → status 0x10, abort |

CONTROLLER and DSP have `+0x20 == -1` and are hard-coded to `0x1e`. All four
E8 images carry `CTCSS AGC`, so E8 always sends `0x1e`. The variant byte is
sent to the radio and also seeds the chain encoder (`prev = variant ^ seed`,
`counter = 0x54`).

### Flash / addressing

There is **no host-side flash-ID or flash-size query**. The host derives its
block list from the record table and the image contents. The only flash-related
host checks are:

- state 0x1d has an echo-comparison branch in the Windows host. The PTY
  capture supplied echoes in software. MAIN's stock receive code instead
  receives the entire loader and replies once after flash preprocessing.
  The native implementation follows the device-side trace;
- the closing 16-bit sum: `FUN_00409038` sums the plaintext over the write
  window (`+0x04..+0x08`) and `FUN_00408da0` wraps it as
  `FE FE 01 <sum16 BE> FD`. It is sent to the radio; the host does not read a
  result back.

## ACK / timeout / close

| step | ACK / reply |
|---|---|
| 0x10 CPU selector | `0xaa` |
| 0x11 model string | `0x55` |
| 0x13 sync byte | `0x00` |
| 0x15 seed | `seed ^ 0xff` |
| 0x17 variant | `0xaa` |
| 0x19 version frame | `0xaa` |
| 0x1b/0x1c length | high/low echo |
| 0x1d loader | no intermediate device reply in the MAIN boot code |
| 0x1e loader done | `0xaa` |
| 0x23–0x26 app / sum | `0xfb` keepalives |
| 0x28 after finish | **none read** |

Timeouts are used in phase order from the per-CPU record (`seq+0x4c..0x58`):

| phase | record field | MAIN / CONTROLLER / SUB / DSP |
|---|---|---|
| handshake / settle (0x10–0x17) | `+0x48` (`seq+0x4c`) | 8/8/8/16 s |
| loader phase (0x1a–0x1e) | `+0x4c` (`seq+0x50`) | 8/15/8/16 s |
| app write keepalive (0x23–0x26) | `+0x50` (`seq+0x54`) | 12/8/5/8 s |
| post-finish wait (0x28) | `+0x54` (`seq+0x58`) | 5/2/2/2 s |

The version-frame ACK (state 0x19) uses a hard-coded **500 ms** timer instead
(0x40703c), not a record value.

The stock host's close is **time-based**. Native MAIN write checks the
loader's FB checksum result before it sends finish. Native write also omits
the stock addressed compare phase to avoid the loader's tag-1 erase branch.
See [native transfer](PLATFORM-UPDATES.md).

The stock timing behavior is:

1. State 0x27 sends the literal finish packet `FE FE 0F 01 FD`.
2. State 0x28 does not read a byte; it waits the fourth per-CPU timeout
   (record `+0x54`: 5000 ms MAIN, 2000 ms others) and then goes to state 0x0a
   (Boot_Reset_On) and back to 0x0b for the next CPU. The captured 5.1 s gap
   after the finish packet is this timeout.
3. After the last CPU the next identity block matches everything, so state
   0x0d sends `34 84 05` (leave boot) and state 0x2a returns to the operator
   screen with the session counter incremented.

Anything a real radio sends after the finish packet is not consumed by the
close step.

## What patched image bytes change

Only these image bytes participate in host-side comparisons:

| image | offset | role | compared with |
|---|---|---|---|
| MAIN | `0x480` | version string | identity record 1 |
| MAIN | `0xfc000` | variant signature | variant table → sent byte |
| CONTROLLER | `0xbf7f8` | version pointer | read to locate the version |
| CONTROLLER | `0x84c04` | version string | identity record 2 |
| SUB | `0x41c4` | version string | identity record 3 |
| SUB | `0x500` | variant signature | variant table → sent byte |
| DSP | `0x1000e` | UTF-16BE version | identity record 4 (expanded) |

Consequences:

- **The offline marker is safe.** `tests/fixtures/patches/marker-ni7o.toml` writes at
  `0xf004d2`, outside every row above. `patcher.py install-check` reports
  `protected_hits: 0`, `install_triggers: 0`, verdict `safe-no-trigger`.
- **Patching a version string changes the updater's decision**, not just the
  image: it changes the identity comparison, the version frame sent in state
  0x18, and whether that CPU is considered "already up to date".
- **Patching a variant signature changes the handshake**: the sent variant byte
  changes (`0x63`/`0x28`), or an unknown signature aborts with `0x0a` before
  any data is sent.
- **The loader is echo-verified**, but against itself: a patched loader is
  echoed and compared consistently.
- **The closing sum follows the patch** because it is computed from the
  plaintext at run time; there is no stored image checksum to update.
- **Patches outside the write windows are inert**: DSP below `0x10000`,
  CONTROLLER above `0x0bf7ff`.
- The dead external `.mot` path, the `+0xd4` accumulator
  (`0xfd,0xc4,0x0a,0x57`) and the placeholder masks are not comparisons of
  patched bytes.

## Install selection: version triggers, and the guard around them

A patch that lands in a compared region is a mistake unless it says so. Every
manifest patch now carries a `role`:

| role | meaning |
|---|---|
| `payload` (default) | must not touch a compared region; overlap ⇒ verdict `flagged`, exit 1 |
| `install-trigger` | must replace *one complete version field, and nothing else* |

`classify_install_patches()` enforces the second row mechanically, on top of
the generic guards (`expect` must match the plaintext, same length, no
overlap):

1. exactly one compared region may overlap, and it must be a version field —
   the variant signatures and the CONTROLLER version pointer are never
   acceptable targets;
2. the patch must cover the whole field (`offset` and `length` equal to the
   region), not part of it;
3. `expect != replace`, so the comparison actually changes;
4. the replacement must still satisfy what `FUN_00408400`/`FUN_0040855c`/
   `FUN_004085ac` demand of the record the radio will report back: 8 characters
   from the accepted charset, not the per-CPU placeholder mask, and the region
   letter at byte 5 unchanged (that byte is parsed as A/E/J);
5. DSP's field is UTF-16BE, so its guard decodes both sides before checking.

Violations are hard errors (`ManifestError`), not warnings: a manifest cannot
label a partial version, a variant signature or a pointer edit as a trigger.

Two manifests use the role:

| manifest | patches | artifact SHA-256 |
|---|---|---|
| `tests/fixtures/patches/main-version-1.23-e00.toml` | MAIN `1.22-E00` → `1.23-E00` only | `ab8c8d17…d02d98df` |
| `tests/fixtures/patches/marker-ni7o-main-1.23.toml` | that trigger **plus** the NI7O banner payload | `fa25b471…5088e0b` |

### Selecting a CPU offline: `install-select`

`patcher.py install-select` models `FUN_00408510` over the bytes a given EXE
actually carries: it reads the four version fields out of the decrypted images,
compares them with an identity block (`--identity M,S,F,D`, default = stock
E8), and reports the first CPU in M,F,S,D order that differs. `--expect`
turns the answer into an exit code. It accepts a rebuild as well as the
official EXE (the container layout and keystream table are re-checked; only a
version field may have drifted).

| EXE | radio identity | selected | frame |
|---|---|---|---|
| stock E8 | stock (1.22-E00 …) | none | — (`34 84 05`) |
| `main-version-1.23-e00` | stock | **MAIN** | `34 84 00` |
| `marker-ni7o-main-1.23` | stock | **MAIN** | `34 84 00` |
| `payload-aprs-fixed` (trigger + cave code) | stock | **MAIN** | `34 84 00` |
| `marker-ni7o` (payload only) | stock | none | — |
| stock E8 | MAIN = 1.23-E00 | **MAIN** | `34 84 00` |
| `main-version-1.23-e00` | MAIN = 1.23-E00 | none | — |

The cave-code artifact carries the same complete version field as
`main-version-1.23-e00` — the trigger is a standalone patch entry in
`tests/fixtures/patches/payload-aprs-fixed.toml`, and a test pins it to the standalone
manifest byte for byte, so the payload lane cannot drift into a different
install decision. `patcher.py payload-check` verifies such an artifact end to
end (`notes/PATCHER.md`); it does not alter the selection rules above.

### The same thing, executed: PTY runs against Wine

`tools/harness/drive.py --stop-after-cpu --summary <path> --expect-cpu MAIN`
plays the radio side on a pty and stops the moment the updater emits a CPU
selector. The updater needs one operator press after it reads the identity — it
parks on the Ready page — which the harness sends with XTest while selection
runs (nothing is streaming then). Captures live in git-ignored
`work/harness/`; the numbers below are from the run that produced them.

| run | identity sent | selector observed | summary |
|---|---|---|---|
| stock EXE | 1.22-E00, 1.01-E00, 1.21-000, 1.14-000 | `34 84 05` (leave boot) | `select-stock-vs-stock.json` |
| `main-version-1.23.exe` | stock | `34 84 00` = MAIN | `select-patched-vs-stock.json` |
| stock EXE | MAIN = **1.23-E00**, rest stock | `34 84 00` = MAIN | `select-stock-vs-newer-radio.json` |
| `marker-ni7o-main-1.23.exe` | stock | `34 84 00` = MAIN | `select-installable-marker.json` |

So both directions are real, not just modelled: a patched updater treats the
stock radio as outdated, and the **stock** updater selects MAIN for a radio
that reports the patched version. That second row is the downgrade-selection
path — the updater does not gate flashing on direction, it only picks the
operator page from status `0x15` (radio older) or `0x16` (radio newer).

Safety in those runs: the harness makes its own pty the only reachable COM port
for the duration (every other `COM<n>` registry value is removed and restored,
and any `dosdevices/comN` pointing at a real UART is re-pointed at the pty).
The summary records what was isolated. No radio hardware and no physical serial
port is involved.

## Real-radio marker receipt (2026-12-03)

The MAIN-only `1.23-E00` artifact was installed through an RTS05 cable using
the official updater under Wine:

- artifact: `work/patcher/main-version-1.23-radio.exe`;
- SHA-256: `ab8c8d173a585797c60ac128e0ceeb5baf28eeaba4bf495c99aaff56d02d98df`;
- patch: MAIN image offset `0x483`, `1.22-E00` to `1.23-E00`, with no other
  changed range;
- result: update completed, the radio rebooted normally, and the updater exited
  normally;
- verification: a second run of the same artifact reported "This update is not
  needed."

The front-panel version page still reports `M 1.22` (with `S 1.01`, `C 1.21`,
`DSP 1.14`, `GPS 2.0`). Thus the MAIN field at `0x480` is conclusively the
updater identity, but not the version string used by that menu. No serial
transcript was captured during the real write, so the observed multi-stage
progress display does not by itself prove which unchanged CPU images were
rewritten. Stock restore remains untested.

## Real-radio stock restore (2026-12-03)

The guarded `1.24-E00` build (`BOOT-BLOCK.md`) left MAIN in its resident
boot server: dark display, flashing LED, updater "MAIN CPU updating failed".
The **stock** `5100_fu_release_e8.exe` (`081f1148…`) then recovered it. It
selected MAIN from the placeholder identity, rewrote it, and the radio booted
normally. This is the first executed stock restore.

## Residual unknowns

- **DSP has no loader**, and its addressed region is empty (`+0x28 == +0x2c`),
  so the app skips the loader length/write (0x1a–0x1d) and goes straight to
  state 0x1e, where it still expects one `0xaa`. Whether a real radio sends
  that byte after the version frame is not captured; the harness only reaches
  MAIN.
- **What the Ready page actually asks for** is not decoded. The harness had to
  send a second operator press after the identity block before the app emitted
  its selector, which matches "state 5 + status 0x15/0x16 → Ready screen", but
  the button wiring is unread. Selection is unaffected either way: the CPU was
  already decided in state 0x0c.
- The host never reads a byte after the finish packet, so "the real radio's
  closing ACK" is not part of the protocol the host implements. What the radio
  sends in that window is unknown and irrelevant to the host.
- The operator text for status codes 0x15/0x16 (older/newer) lives in the UI
  table at `0x4a6fa8`, not decoded here.
- Why the CONTROLLER tail (`0x0bf800–0x0bf81f`) and the DSP first 64 KiB are
  excluded from the write window is not established; the record table only
  states the windows.
- The `X` region qualifier's exact intent is inferred from the comparison
  logic; it is only seen on SUB, qualified by MAIN `+6`.

## Tooling

- `tools/patcher.py install-check <exe> <manifest.toml>` — verifies the pinned
  metadata against the decrypted images, resolves the manifest, and reports
  every patch that overlaps a compared region together with its role. Exit 0
  when no *unintended* overlap exists (an accepted `install-trigger` is exit
  0), 1 when something is flagged; `--json` writes the report.
- `tools/patcher.py install-select <exe> [--identity M,S,F,D] [--expect CPU]`
  — which CPU this EXE's own version bytes select for a given radio identity.
- `tools/patcher.py payload-check <artifact> <manifest> [--stock <exe>]` —
  re-reads a built artifact, re-checks the stock guards, and diffs its unpacked
  images against the official ones (see `notes/PATCHER.md`). Its report carries
  the handler vector and cave ranges that a combined artifact will write, so
  the install-side and payload-side views of one artifact can be compared
  directly.
- `tests/test_patcher.py::InstallPathTests` pins the metadata, the marker's
  safety, one flag per compared region, and the trigger guards;
  `::InstallSelectionTests` pins the offline selections in both directions.
- `tools/harness/drive.py` is the PTY side: `--identity-main/sub/controller/dsp`
  builds the synthetic identity block, `--stop-after-cpu` stops at the first
  selector, `--summary` writes the JSON evidence, `--expect-cpu` makes a
  mismatch exit 2. `tests/test_harness.py` covers identity parsing, frame
  classification, a pty loopback, serial isolation, and (with
  `ID5100_RUN_WINE=1`) the two Wine runs above.
- `tools/patcher.py external-rom <exe>` still reports the dead external ROM
  file path (see `notes/PATCHER.md`).
