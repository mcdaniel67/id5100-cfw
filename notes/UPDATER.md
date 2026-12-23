# E8 updater: container, protocol and native installer

Reference for the official `5100_fu_release_e8.exe` (SHA-256 `081f1148…aa4f`)
and our native replacement for running it. Recovery rules and the resident
boot server are in [BOOT-BLOCK](BOOT-BLOCK.md); install commands in
[INSTALL](../docs/INSTALL.md). Everything is E8-specific; other releases are
unqualified. Sources: Ghidra decompilation of the EXE, word-swapped RX
listings of MAIN, a stock-updater PTY capture and hardware installs.

## Container

The EXE is a 32-bit Delphi/VCL program. Firmware is not in `.rsrc`; it is a
run of typed constants in `.data` (VA `0x004a4000`, file offset `0x000a3200`).
A table at VA `0x6c1a38` holds four per-CPU records (stride `0x68`):

| field | MAIN | CONTROLLER | SUB | DSP |
|---|---|---|---|---|
| model `+0x60` | `ICOM3484M` | `ICOM3484F` | `ICOM3484S` | `ICOM3484D` |
| base `+0x0c` | 0 | `0x08000000` | 0 | 0 |
| write window `+0x04..+0x08` | `0xf00000–0xffffff` | `0–0xbf7ff`* | `0–0x17fff` | `0x10000–0x3ffff` |
| addressed region `+0x28..+0x2c` | `0xffc000–0xffffff` | `0–0x3fff` | `0–0x3fff` | none |
| version `+0x24` | `0xf00480` | `0xbf7f8` → ptr* | `0x41c4` | `0x1000e` (UTF-16BE) |
| E8 version | `1.22-E00` | `1.21-000` | `1.01-E00` | `1.14-000` |
| variant `+0x20` | `0xffc000` | — | `0x500` | — |
| chunk `+0x00` | 256 | 128 | 256 | 256 |
| timeouts ms `+0x48..+0x54` | 8000/8000/12000/5000 | 8000/15000/8000/2000 | 8000/8000/5000/2000 | 16000/16000/8000/2000 |

\* CONTROLLER addresses are relative to its `0x08000000` base. Its version is
indirect: `0xbf7f8` holds little-endian flash pointer `0x08084c04` (offset
`0x84c04`). CONTROLLER's last `0x20` bytes and DSP's first 64 KiB are outside
the write window and never sent.

Seven images are stored, sized exactly to their windows:

| image | VA | size | SHA-256 (plaintext, prefix) |
|---|---|---|---|
| M app | `0x4aa200` | 1,048,576 | `c69ea05a03ff9fad` |
| M loader | `0x4a95a4` | 860 (RAM `0x290`) | `483b17f2ff0c8406` |
| F app | `0x5aa208` | 784,416 | `976440304d6bb841` |
| F loader | `0x4a9908` | 1,080 | `5a19ea35f0cb3f4e` |
| S app | `0x669a30` | 98,304 | `adc325ce74bde053` |
| S loader | `0x4a9d48` | 1,198 | `4418e6a15ce95a13` |
| D app | `0x681a38` | 262,144 | `4983182336d011ee` |

**Obfuscation:** `plain[i] = cipher[i] ^ K[i mod 6912]`. `FUN_0040597c`
generates K as a running byte sum over the 27-byte ASCII table
`"printf.sprintf.fopen.fclose"` (VA `0x4a67d0`); the sum is odd, so the
period is 27 × 256. The PC decrypts in state `0x0e`; the radio receives
plaintext and holds no keystream. `tools/patcher.py` generates K from the
table; `tools/unpack.py` also recovers it statistically (mode per residue,
XOR `0xff`), which works for MAIN/SUB/DSP but not the dense CONTROLLER image.

There is no container CRC (PE `CheckSum` is 0), so a re-encrypted patched
image splices back without resealing. A no-op `patcher.py` rebuild reproduces
the EXE byte for byte. Dormant `*.mot`/`FLASHW.FRM` dialog data is never
opened or parsed; the embedded images are the only source
([PATCHER](PATCHER.md)).

## Session

The updater writes one CPU per boot cycle at **38400 8N1** on the radio's
SCI5 (DATA jack). DTR/RTS are enabled in state `0x0a` and stay asserted (cable
power, inferred); they are not a strap. Entry is purely `34 84 04`.

| state | host sends | radio replies |
|---|---|---|
| `0x0b` | `34 84 04` (enter) until exactly 32 bytes arrive | identity block |
| `0x0c`/`0x0d` | — first/later block: choose CPU | — |
| `0x0e` | — load and decrypt that CPU's loader and app | — |
| `0x10` | `34 84 <cpu>`: M `00`, S `01`, F `02`, D `03` | `AA` |
| `0x11` | model string | `55` |
| `0x12`/`0x13` | `00` | `00` |
| `0x14`/`0x15` | seed byte (random) | `seed ^ FF` |
| `0x16`/`0x17` | variant byte; seeds the encoder | `AA` |
| `0x18`/`0x19` | 8-byte version (DSP `0.00-000`); 500 ms timeout | `AA` |
| `0x1a`–`0x1c` | loader length, 16-bit big-endian | each byte echoed |
| `0x1d`/`0x1e` | chain-encoded loader | one `AA` after flash preprocessing |
| `0x23`–`0x26` | addressed frames, bulk frames, closing sum | `FB` per frame |
| `0x27`/`0x28` | finish `FE FE 0F 01 FD`; wait timeout `+0x54`, read nothing | — |
| `0x29` | `34 84 05` (leave) when nothing is left | `AA` |

MAIN's stock receive loop takes the whole loader and replies once; the per-
byte echo branch in the host only mattered for the PTY harness. DSP has no
loader and goes straight to `0x1e`. Comm errors map to the error names
`Boot`, `FirmUpload`, `Version`, `Product`, `RomData`, `WakeAgain` or `Model`
and retry from state 3.

### Identity and selection

The 32-byte reply is four 8-byte ASCII version records in wire order
**M, S, F, D** (the app's own order is M, F, S, D). Byte 5 of MAIN and SUB is
the region: `A`/`E` accepted, `J` rejected before any write; SUB `X` needs MAIN
byte 6 `X`. Records must be alphanumeric plus `-`, `.`, space. The resident
boot server's placeholders (`X.XX-EXX`, 3× `X.XX-XXX`) are accepted and select
MAIN; that is how stock restore works.

Each record is compared byte for byte with the image's version
(DSP expanded to UTF-16BE). `FUN_00408510` returns the first differing CPU in
M, F, S, D order; the updater writes it, re-reads identity and continues until
all four match. Direction is not a gate: the stock updater selects MAIN for a
radio reporting a newer MAIN, which is our downgrade and restore path.

**The MAIN version must read as 1.22 or higher.** MAIN's own copy (`FFF00480`) is
only sent out (`FFF03DB7`). The boot block parses the version the host sends
(`FFFFC3E2`): each character is one hex nibble, `-`, `.`, `A`, `E` and `J` count
as 0, and any other character makes the whole result 0. `FFFFC423` compares that
with the stock minimum, `1.20-000` or `1.22-000`; a lower value gets `FF` instead
of `AA` unless the variant is `0x63`. `1.99-E00` was accepted and `CFW1-E00`
refused on hardware. The refusal comes before the loader and any erase, but the
boot block then waits in the handshake: send nothing more and restart the radio.
`patcher.check_boot_version()` applies the rule before a write starts.

The variant byte comes from 10 bytes at `+0x20`: `CTCSS AGC` → `0x1e`
(all E8 images), `P-SCAN ON` → `0x63`, `MSK TRAIN` → `0x28`, anything else
aborts. CONTROLLER and DSP are hard-coded to `0x1e`.

### Wire format

Handshake frames are bare bytes with no header or checksum. Loader and
application bytes pass through a chained encoder (`FUN_00408c6c`), continuous
from the loader into the app:

```
start:   prev = variant ^ seed, counter = 0x54
encode:  out = ((prev + counter) & 0xFF) ^ plain; prev = plain; counter += 1
```

Inside the encoded stream, application blocks are framed and escaped. Bytes
`FA`–`FF` inside the address and payload are sent as `FF` + low nibble;
sync `FE FE` and terminator `FD` stay literal:

```
addressed   FE FE 08 <addr24 BE> <256 bytes> FD     MAIN 0xffc000–0xffffff
bulk        FE FE 00 <addr24 BE> <256 bytes> FD     MAIN 0xf00000–0xffbf00
sum         FE FE 01 <sum16 BE> FD                  plaintext sum over the window
finish      FE FE 0F 01 FD
```

MAIN image offset is `addr24 - 0xf00000`. Stock sends all 64 addressed
blocks first, then ascending bulk blocks, omitting all-`FF` blocks. The sum
is computed from plaintext at run time, so patches need no stored checksum.
`tools/wirecodec.py` reproduces the captured 953,985-byte stock stream:
3,358 frames (64 addressed + 3,294 bulk), 738 omitted erased blocks, closing
sum `0x1EC4`, and a reconstruction matching `M_app` SHA-256.

### Image bytes the host compares

| image | offset | role |
|---|---|---|
| MAIN | `0x480` | version: identity record and version frame |
| MAIN | `0xfc000` | variant signature |
| CONTROLLER | `0xbf7f8` → `0x84c04` | version pointer and version |
| SUB | `0x41c4`, `0x500` | version, variant signature |
| DSP | `0x1000e` | UTF-16BE version |

Patches anywhere else do not change selection. A manifest patch on one of
these must declare `role = "install-trigger"` and replace one complete version
field with a valid, non-placeholder value of the same region; variant and
pointer edits are always rejected ([PATCHER](PATCHER.md)). MAIN `0x480` is the
updater identity only; the front-panel version page reads a different string.

## Native installer

`tools/update_main.py` (MAIN) and `tools/update_head.py` (CONTROLLER) replace
running the EXE. Each unpacks the candidate, pins every other CPU image and
the loader against official E8, and refuses changes to MAIN `0xFFFFBF00+`,
the boot handshake strings, or the head boot block/trailer. One serial lock
covers the identity probe and the write.

MAIN write differs from stock on purpose:

- Sends the stock loader, then waits for the single `AA`. The boot block
  erases the whole app (tag 0, `FFF00000–FFFFBFFF`, high to low) **before**
  that ACK, so the loader always starts on blank app flash.
- Sends only non-erased bulk blocks in ascending order, so the signature block
  `0xFFFFBF00` is programmed last. An interruption leaves the radio in the
  resident boot server.
- **Omits addressed (`08`) frames.** The stock loader compares them with the
  resident blocks and, on a mismatch at the last block, jumps to the relocated
  tag-1 erase stub at RAM 0, which can erase the recovery code.
- Checks `FB` for every frame and the closing sum; `FA`, a wrong byte or a
  timeout stops the session (no retry, no finish after a rejected sum).
  Finish has no ACK. Afterwards it probes identity; if the app listener
  answers with the expected versions it sends `34 84 05`, otherwise the
  debug link is checked after reboot. `readback` compares actual flash.

Hardware evidence: native MAIN writes 1.55 → 1.58 with readback; native head
writes through 1.25-000; physical QUICK identity drills; official-updater
stock restore from the resident server. After an interrupted native MAIN
write, the resident server accepted a fresh native 1.71-E00 MAIN transfer.
Checksum, reboot and sampled readback passed.
Native stock restore remains untested.

### Entering update mode without QUICK

The startup gate `FFF62EC3` enters the app's update listener when QUICK is held
(checked via `FFF2608F`, four knob/voltage bytes in `0x1C..0x3A` plus the key
code) or when watchdog reset flag `8802B` bit 7 is set and `8C289` is zero.
`FFF62F40` clears reset status and `FFF62F45` stores `02` in `8C289`. The
listener's table at `FFFCD414` maps `34 84 04` to identity (`FFF03F8E`) and
`34 84 05` to `AA`, ~2 s, watchdog reset (`FFF04020`). The stock loader's
finish clears `8C289` and resets.

`target/modules/util/update-entry.c` is a ≤1 KiB RAM utility staged at
`0x1E400` over the debug link. It refuses unless the stock layout matches and
no voice, APRS TX or settings operation is active, then sets the one-shot flag
and issues the watchdog reset. The host keeps the port, switches to 38400 and
verifies the expected identity. `update_main.py check-entry` does the round
trip without writing.

**Gate.** Up to 1.83 the tool allowed remote entry by version string. From
1.84 on it reads the installed platform (`0xFFFFB000`, 2,504 B) and requires
a hash in `QUALIFIED_PLATFORMS`, each with a live entry receipt, plus the
message-aware utility (`c82cb943…`). A new platform needs QUICK until its own
`check-entry --qualify` passes and its hash is added. That option admits an
unlisted platform to the no-write cycle only; `write` still refuses it.

## Unknowns

- What a real radio sends after finish (the host never reads it).
- Whether the updater also rewrites SUB/CONTROLLER/DSP after a placeholder
  MAIN restore.
- Why CONTROLLER's tail and DSP's first 64 KiB are excluded from the windows.
- DSP's `AA` at state `0x1e` without a loader has not been captured.
- Keystream and offsets for releases other than E8.

## Tools

| Command | Purpose |
|---|---|
| `tools/unpack.py <exe> <dir>` | Decrypt all seven images |
| `tools/patcher.py install-check <exe> <manifest>` | Patches touching compared bytes, with roles |
| `tools/patcher.py install-select <exe> --identity M,S,F,D [--expect CPU]` | Offline CPU selection |
| `tools/wirecodec.py --selftest` / `tools/test_wirecodec.py` | Encoder and capture reconstruction |
| `tools/update_main.py dry-run/write/readback/identity/check-entry` | Native MAIN install |
| `tools/update_head.py` | Native CONTROLLER install |
| `tools/harness/drive.py` | PTY radio for the stock updater under Wine (isolates real COM ports) |
