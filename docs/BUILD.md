# Build and verification

The supported input is the owner's official **E8** updater
`5100_fu_release_e8.exe`, pinned SHA-256
`081f1148391b8a6c219dbf762d236101b3c164fb9da65a77303b905914f0aa4f`.
Other models, regions and releases are not qualified by this checkout.
No vendor download, installer, image or raw capture is included.

## Requirements

- Linux/POSIX, Python **3.11+** (`tomllib`), GNU make, host C compiler with
  ASan/UBSan. Standard host tools use Python's standard library.
- GNU `rx-elf` GCC/binutils under `~/rx` for integrated target builds.
  Owner-tested versions: GCC 15.2.0 and binutils 2.44. These versions are
  recorded, not a claim that all versions produce byte-identical output.
- RX610 compile flags include `-mcpu=rx610 -mbig-endian-data`; objcopy must
  support `elf32-rx-be-ns`. Code bytes are word-swapped; data bytes are not.
- GNU `arm-none-eabi` GCC and binutils for the optional CONTROLLER build.
- No Windows or Wine is needed. The official EXE is unpacked for stock bytes,
  never run; install with the native writers in [INSTALL.md](INSTALL.md).
  Wine is only for the optional official-updater recovery path. Building
  never opens a serial port.

`bash tools/target/check_rx_toolchain.sh` inspects the toolchain and prints
freestanding GNU RX configure/build commands. Target makefiles generally
accept `RX_PREFIX=...`; the integrated builder and some checks still expect
`~/rx`, so custom toolchain installation paths are not universally supported.
A one-command pinned toolchain bootstrap is roadmap infrastructure work.

## Host-only checks (no vendor image or radio)

See [CONTRIBUTING.md](../CONTRIBUTING.md) for the full host command set.
Source-only checkouts skip tests that require an RX toolchain, private capture
or vendor image. A passing run with skips is not a firmware qualification.

## Supply and unpack the updater

Place the official EXE at `extracted/5100_fu_release_e8.exe` (create the
folder if needed); the owner acquires it independently. Then, at repo root:

```sh
sha256sum extracted/5100_fu_release_e8.exe
python3 tools/unpack.py extracted/5100_fu_release_e8.exe work/images
```

`extracted/`, `original/` and `work/` are ignored. Never stage their contents.
Local captures, IQ/audio files, codeplugs and dumps stay private too.

## Review station configuration before building

`target/aprs_packet.c:aprs_config_default()` contains the owner example
**NI7O-9**, destination AP5100, WIDE1-1 path, comment and symbol.
`target/beacon_run.c` contains the compiled **144.390 MHz** channel and
**180000 ms** interval. Change identity for your own authorized station and
review local frequency/path policy before transmitting. Tests include the
NI7O golden vector; do not silently rewrite that fixed fixture into live data.
The integrated build can include saved operator settings and Beacon Now.
Verify the effective settings on the radio before arming.

## Build a candidate

```sh
make -C target/platform check
make -C target/modules check
make -C target/service check
python3 -m unittest discover -s tests
python3 -m unittest discover -s tools -p test_wirecodec.py
python3 tools/target/build_integrated.py --trigger 1.58-E00 \
  --persistent-settings --aprs-head-panel --manifest work/build-check/main.toml
python3 tools/target/audit_integrated.py work/patcher/platform-integrated-1.58.exe
python3 tools/controller/build_aprs_head.py work/patcher/platform-integrated-1.58.exe \
  work/build-check/main.toml work/build-check/platform-panel-1.58.exe \
  --head-trigger 1.25-000 --panel
```

These versions match the current bench build. For an installable candidate,
use explicit eight-byte triggers that differ from the installed versions of
the CPUs being updated. Querying identity and flashing are separate,
owner-coordinated actions. The builder forces a clean service/platform compile.
The explicit manifest path keeps the generated manifest under `work/`.

The audit independently unpacks the updater, compares protected tail and
other CPU images, disassembles five hooks and five API stubs, checks the
actual UI revision guard, leaves the rejected scheduler site stock, and checks
payload/RAM bounds. Its receipts are under `work/integrated-audit/`.

Verify installer selection against the **actual complete radio identity**:

```sh
python3 tools/patcher.py install-select work/patcher/platform-integrated-1.58.exe \
  --identity M_VERSION,S_VERSION,F_VERSION,D_VERSION --expect MAIN
```

Those four values are eight-byte identity strings from the device, not literal
placeholders. Comparing against a measured MAIN version plus stock other-CPU
identity is a documented partial check, not a fresh full identity read.
The generated artifact contains vendor material and must not be uploaded.
Follow [INSTALL.md](INSTALL.md) for owner flashing/recovery and acceptance.

## Persistence and rollback

`build_integrated.py` links the private data-flash backend when
`--persistent-settings` is supplied. One interval save has survived reboot
on the owner's radio. Preserve matching artifacts and audit receipts for
the [staged MAIN and head rollback](PLATFORM-VALIDATION.md#confirmation-key-bench-build).
