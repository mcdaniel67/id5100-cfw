# Container — how the E8 updater carries firmware

Reference evidence; current installation and limits: [STATUS](STATUS.md).

Everything here was derived statically from
`5100_fu_release_e8.exe` (SHA-256 `081f1148…aa4f`), the sole file inside
`5100_firmup_release_e8.zip`. No updater execution against a radio has
happened.

## Layout

The EXE is a 32-bit Delphi/VCL GUI program (PE32, Borland, file version
`8.0.0.9`, image timestamps 2014–2022). The firmware is not in `.rsrc`
(that is only icons, bitmaps, string tables and four form streams) — it is a
run of typed-constant bytes in `.data`:

| PE section | VA | file offset |
|---|---|---|
| `.text` | `0x00401000` | `0x00000600` |
| `.data` | `0x004a4000` | `0x000a3200` |

At VA `0x6c1a38` sits a table of **four records, stride `0x68`**, one per CPU.
Each record carries the flash window and pointers to the descriptor dwords that
immediately precede a stored image. Field offsets used by
`FUN_0040607c` (`case 0xe`, the "select CPU / prepare buffers" step):

| offset | meaning |
|---|---|
| `+0x30` | ptr → `{app start addr, app end addr}` dwords; image data begins at `end_ptr + 4` |
| `+0x3c` | same for the small loader/second image (`0,0,0` = none) |
| `+0x48,0x4c,0x50,0x54` | timeouts / bitrate params — `8000, 8000, 12000, 5000` etc. |
| `+0x58,0x5c` | per-CPU small integers (M `5/0x30`, F `8/0xA2`, S `1/2`, D `0/0xC`) |
| `+0x60` | ptr → model string `ICOM3484M` / `F` / `S` / `D` |

Model code last letter: **M = MAIN, F = CONTROLLER, S = SUB, D = DSP** (matches
the updater's own error strings "Cannot transfer the firmware of MAIN CPU" etc.).

## The seven stored images

Sizes are *exactly* the declared flash-window sizes — this is a
length-preserving transform, not compression.

| image | VA in EXE | size | declared window |
|---|---|---|---|
| M app | `0x4aa200` | 1 048 576 | `0x00f00000–0x00ffffff` |
| M loader | `0x4a95a4` | 860 | `0x00000290–0x000005eb` |
| F app | `0x5aa208` | 784 416 | `0x08000000–0x080bf81f` |
| F loader | `0x4a9908` | 1 080 | `0x20000008–0x2000043f` |
| S app | `0x669a30` | 98 304 | `0x00000000–0x00017fff` |
| S loader | `0x4a9d48` | 1 198 | `0x00ffe0fc–0x00ffe5a9` |
| D app | `0x681a38` | 262 144 | `0x00000000–0x0003ffff` |

The DSP record has no loader descriptor. The four app images are stored back to
back, each after its address pair; the loaders live in a separate run near
`0x4a95a4`.

## The transform

**XOR with a fixed 6912-byte (`0x1b00`) keystream, applied cyclically from
offset 0 of each image.**

`plain[i] = cipher[i] ^ K[i mod 6912]`

How it was found:

1. Ciphertext autocorrelation of every image peaks hard at shifts that are
   multiples of 6912 (SUB: 0.79 at 6912, 0.82 at 13824, 0.83 at 20736),
   i.e. the *ciphertext itself* repeats because most plaintext is erased flash
   (`0xff`) and the keystream repeats.
2. The most frequent ciphertext byte in each residue class mod 6912, XOR `0xff`,
   gives the keystream.
3. The keystream derived independently from SUB (14 rows) and DSP (37 rows) is
   **byte-identical for all 6912 positions**, and equals the one derived from
   MAIN's 1 MB.

The keystream is *not stored* as a table in the EXE. It is **generated**: the
updater XORs each buffer in place in `FUN_0040597c`, accumulating one byte per
step from a 27-byte ASCII table at VA `0x4a67d0` (`"printf.sprintf.fopen.fclose"`):

```
acc = 0
for i: acc = (acc + table[i % 27]) & 0xFF;  K[i] = acc
```

`sum(table) & 0xFF` is `183` (odd), so the running sum only returns to its
start after `27 × 256 = 6912` bytes — the measured period is a consequence of
the table, not a stored constant. `FUN_0040597c` is called on each image buffer
in state `0x0e`, immediately after the `memcpy` from the stored image, so the
decryption is on the PC side. The statistical recovery (mode per residue) that
`tools/unpack.py` uses still reproduces the same bytes from MAIN, SUB and DSP;
the CONTROLLER app is dense code, so its own statistical recovery is wrong and
must not be used as the primary source. `tools/patcher.py` generates the
keystream from the table and keeps the statistical form as a cross-check.

## Validation

| image | check |
|---|---|
| F app | byte 0 is a clean Cortex-M vector table: SP `0x20014000`, reset `0x08001009` (Thumb bit set), `0x08001005`, …; ASCII `ICOM3484F`, `DX3484 V0.10-000`, `ICOM INC. (C) 2013` |
| F loader | valid Thumb: `push {r4,lr}` (`10 b5`), `ldr r4,=…`, BL pairs |
| M loader | valid Renesas RX instruction stream |
| M app | ASCII `*-----*Smalight OS for RX600(BIG) Ver3.10 *-----*`, `DX3484 V0.20`, `DX3484 V3.73`, `DX3484 V3.991` |
| S app | ASCII `ICOM3484S`, `DX3484 SUB V3.15-E001.01-E00` |
| D app | TI DSP image, no ASCII identity part |

Decrypted SHA-256 (first 16 hex digits here; full values from `tools/unpack.py`):

```
M_app   c69ea05a03ff9fad    F_app   976440304d6bb841
S_app   adc325ce74bde053    D_app   4983182336d011ee
M_loader 483b17f2ff0c8406   F_loader 5a19ea35f0cb3f4e
S_loader 4418e6a15ce95a13
```

## Rebuild facts

- The transform is length-preserving, and the PE optional-header `CheckSum`
  field is `0x00000000`; there is no container-level CRC or digest around the
  image runs. Re-encrypting a patched image and splicing it back over its
  original file offset therefore needs no resealing. The one checksum in the
  transfer — the closing 16-bit sum of the plaintext image (`FUN_00409038`) —
  is computed by the updater from that buffer at run time, not stored in the
  container.
- A no-op rebuild with `tools/patcher.py` reproduces this EXE byte for byte
  (same SHA-256, zero differing ranges). Evidence, manifest format and the
  install-path evidence are in `notes/PATCHER.md`.
- The embedded `.data` images are the **only** image source. The build carries
  the data for an external `*.mot` ROM image (config keys `App_Dialog_FOpen`,
  `Seq_File_Flashw` → `FLASHW.FRM`, a real `TOpenDialog`), but no code opens
  or parses it: the filter key is never looked up, and the selected/default
  path lands in write-only `clsMainSeq` fields `+0x9c`/`+0x98`. There is no
  S-record parser and no application-level file read. See
  `PATCHER.md`.

## Limits and resolved questions

The PC decrypts the image in state0E; the observed wire loader is
chain(plaintext), not a raw copy of embedded ciphertext. Model/version/variant
selection and sums are in INSTALL-PATH. An explicit differing MAIN identity
is the established install trigger; it is no longer an open experiment.
Cross-release keystream/offset stability remains unqualified: this map is E8
only. Dormant external-ROM strings do not provide a working file loader.

## Tools

- `tools/unpack.py <exe> [outdir]` — extracts and decrypts all seven images,
  writes `keystream.bin`.
- `work/` holds the Ghidra decompilation harness and the scratch analysis
  (git-ignored).
